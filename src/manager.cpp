#include "manager.h"
#include "subscription.h"
#include "diagnostics.h"

#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusServiceWatcher>
#include <QDateTime>
#include <QFile>
#include <QFileDevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QMap>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <QUrlQuery>
#include <utility>
#include <memory>

namespace {

QString newApiSecret()
{
    // QRandomGenerator::system() uses the operating system CSPRNG.
    QByteArray bytes;
    bytes.reserve(32);
    auto *rng = QRandomGenerator::system();
    for (int i = 0; i < 8; ++i) {
        const quint32 number = rng->generate();
        for (int j = 0; j < 4; ++j)
            bytes.append(char((number >> (8 * j)) & 0xff));
    }
    return QString::fromLatin1(bytes.toHex());
}
}

Manager::Manager(QObject *parent, ManagerOptions options)
    : QObject(parent), m_options(std::move(options))
{
    loadProfiles();
    loadSettings();
    m_xrayProbeNetwork.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    m_probeTimer.setInterval(30000);
    connect(&m_probeTimer, &QTimer::timeout, this, &Manager::startProbe);

    m_stopTimer.setSingleShot(true);
    m_validationTimer.setSingleShot(true);
    m_startTimer.setSingleShot(true);
    connect(&m_stopTimer, &QTimer::timeout, this, [this] {
        if (m_core.state() != QProcess::NotRunning) m_core.kill();
        if (m_validator.state() != QProcess::NotRunning) m_validator.kill();
    });
    connect(&m_validationTimer, &QTimer::timeout, this, [this] {
        m_validator.kill();
        m_activeId.clear(); m_activeEngine.clear(); m_apiSecret.clear();
        failed(QStringLiteral("Проверка конфигурации превысила 10 секунд."));
        QFile::remove(m_options.nextConfig);
    });
    connect(&m_startTimer, &QTimer::timeout, this, [this] {
        m_core.kill();
        failed(QStringLiteral("Истекло время запуска ядра."));
    });
    connect(&m_validator, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this](int, QProcess::ExitStatus) { startValidatedCore(); });
    connect(&m_validator, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        if (m_stopping) {
            if (m_core.state() == QProcess::NotRunning) finishStop();
            return;
        }
        m_validationTimer.stop();
        m_activeId.clear(); m_activeEngine.clear(); m_apiSecret.clear();
        QFile::remove(m_options.nextConfig);
        failed(QStringLiteral("Не удалось запустить проверку конфигурации."));
    });
    connect(&m_core, &QProcess::started, this, [this] {
        m_startTimer.stop();
        if (m_stopping) { m_core.terminate(); return; }
        m_state = QStringLiteral("running");
        emit Changed();
        const quint64 generation = m_generation;
        QTimer::singleShot(1200, this, [this, generation] {
            if (generation != m_generation || m_core.state() != QProcess::Running) return;
            m_probeTimer.start(); startProbe();
        });
    });
    m_core.setProcessChannelMode(QProcess::SeparateChannels);
    // Never journal core output: it can include private keys and server addresses.
    connect(&m_core, &QProcess::readyReadStandardError, this, [this] {
        const auto hint = classifyCoreDiagnostic(m_core.readAllStandardError());
        if (!hint.isEmpty()) m_coreDiagnostic = hint;
    });
    connect(&m_core, &QProcess::readyReadStandardOutput, this, [this] {
        const auto hint = classifyCoreDiagnostic(m_core.readAllStandardOutput());
        if (!hint.isEmpty()) m_coreDiagnostic = hint;
    });
    connect(&m_core, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this](int, QProcess::ExitStatus) {
        m_startTimer.stop();
        if (m_stopping) {
            if (m_validator.state() == QProcess::NotRunning) finishStop();
            return;
        }
        const QString engine = m_activeEngine == QLatin1String("xray")
            ? QStringLiteral("Xray") : QStringLiteral("sing-box");
        cancelProbe();
        m_activeId.clear();
        m_activeEngine.clear();
        m_apiSecret.clear();
        QFile::remove(m_options.currentConfig);
        failed(QStringLiteral("%1 завершился неожиданно. VPN отключён. ").arg(engine) + m_coreDiagnostic);
    });
    connect(&m_core, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (m_stopping) {
            if (error == QProcess::FailedToStart && m_validator.state() == QProcess::NotRunning) finishStop();
            return;
        }
        if (error == QProcess::Crashed) return;
        m_startTimer.stop();
        if (error == QProcess::FailedToStart) {
            const QString engine = m_activeEngine == QLatin1String("xray")
                ? QStringLiteral("Xray") : QStringLiteral("sing-box");
            cancelProbe();
            m_activeId.clear();
            m_activeEngine.clear();
            m_apiSecret.clear();
            QFile::remove(m_options.currentConfig);
            failed(QStringLiteral("Не удалось запустить %1. Проверь пакет и разрешения сервиса.").arg(engine));
        }
    });
}

void Manager::sendErrorReply(QDBusError::ErrorType type, const QString &text)
{
    if (m_dispatching) {
        m_dispatchFailed = true;
        QDBusConnection::systemBus().send(m_dispatchRequest.createErrorReply(type, text));
    } else {
        QDBusContext::sendErrorReply(type, text);
    }
}

QVariant Manager::dispatchAuthorized(const QDBusMessage &request)
{
    const auto args = request.arguments();
    const auto method = request.member();
    if (method == "ProfilesJson") return ProfilesJson();
    if (method == "SourcesJson") return SourcesJson();
    if (method == "StatusJson") return StatusJson();
    if (method == "ImportUrl") return ImportUrl(args[0].toString());
    if (method == "ImportSubscription") return ImportSubscription(args[0].toString(), args[1].toString(), args[2].toString());
    if (method == "Activate") return Activate(args[0].toString());
    if (method == "Deactivate") return Deactivate();
    if (method == "Remove") return Remove(args[0].toString());
    if (method == "RemoveSubscription") return RemoveSubscription(args[0].toString());
    if (method == "ProbeNow") return ProbeNow();
    if (method == "SetTunMode") return SetTunMode(args[0].toBool());
    if (method == "SetRoutingPolicy") return SetRoutingPolicy(args[0].toString());
    if (method == "SetIpv4OnlyDns") return SetIpv4OnlyDns(args[0].toBool());
    return false;
}

bool Manager::authorize(const char *actionId)
{
    // Only the callback below can enter this branch; it runs synchronously on
    // this object's thread, never via processEvents or a nested event loop.
    if (m_dispatching) return true;
    if (!calledFromDBus() || message().service().isEmpty()) return false;
    if (message().member() == QLatin1String("Deactivate")) {
        // A caller can cancel its own pending start, even before Polkit returns.
        for (auto *pending : std::as_const(m_authorizations)) {
            if (pending->property("sender").toString() == message().service() &&
                pending->property("method").toString() == QLatin1String("Activate")) {
                pending->setProperty("cancelled", true);
                pending->kill();
            }
        }
    }
    if (m_authorizations.size() >= 16) {
        sendErrorReply(QDBusError::LimitsExceeded, QStringLiteral("Too many pending authorization requests."));
        return false;
    }
    const auto request = message();
    const quint64 generation = m_generation;
    setDelayedReply(true);
    auto *check = new QProcess(this);
    m_authorizations.insert(check);
    check->setProperty("sender", request.service());
    check->setProperty("method", request.member());
    // pkcheck uses the caller's unique bus name, never a caller-provided PID.
    auto *watcher = new QDBusServiceWatcher(request.service(), QDBusConnection::systemBus(),
                                          QDBusServiceWatcher::WatchForUnregistration, check);
    auto expired = std::make_shared<bool>(false);
    auto *timeout = new QTimer(check);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, check, [check, expired] { *expired = true; check->kill(); });
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, check,
            [check, expired] { *expired = true; check->kill(); });
    auto complete = [this, check, request, expired, timeout, generation](bool success) {
        if (!m_authorizations.remove(check)) return;
        timeout->stop();
        check->readAllStandardError(); check->readAllStandardOutput();
        check->deleteLater();
        if (!success || *expired || check->property("cancelled").toBool() ||
            (request.member() == QLatin1String("Activate") && generation != m_generation)) {
            QDBusConnection::systemBus().send(request.createErrorReply(QDBusError::AccessDenied,
                QStringLiteral("Authorization denied, cancelled or timed out.")));
            return;
        }
        m_dispatchRequest = request;
        m_dispatchFailed = false;
        m_dispatching = true;
        const QVariant result = dispatchAuthorized(request);
        if (!m_dispatchFailed) {
            if (result.metaType().id() == QMetaType::Bool && !result.toBool())
                sendErrorReply(QDBusError::Failed, m_error.isEmpty() ? QStringLiteral("Operation failed.") : m_error);
            else QDBusConnection::systemBus().send(request.createReply(QVariantList{result}));
        }
        m_dispatching = false;
        m_dispatchRequest = QDBusMessage();
    };
    connect(check, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [complete](int code, QProcess::ExitStatus status) { complete(status == QProcess::NormalExit && code == 0); });
    connect(check, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) complete(false);
    });
    QStringList args{QStringLiteral("--action-id"), QString::fromLatin1(actionId),
                     QStringLiteral("--system-bus-name"), request.service()};
    if (qstrcmp(actionId, "org.cachyvpn.manage") == 0) args << QStringLiteral("--allow-user-interaction");
    timeout->start(m_options.authorizationTimeoutMs);
    check->start(m_options.pkcheck, args);
    return false;
}

void Manager::loadProfiles()
{
    QFile file(m_options.profilesPath);
    if (!file.exists()) return;
    auto invalidStorage = [this] {
        m_profileStorageHealthy = false;
        failed(QStringLiteral("Хранилище профилей повреждено или недоступно. Запись заблокирована, исходный файл сохранён."));
    };
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) { invalidStorage(); return; }
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isArray() || document.array().size() > 250) {
        invalidStorage(); return;
    }
    QSet<QString> ids;
    for (const auto &item : document.array()) {
        const auto profile = item.isObject() ? Profile::fromStored(item.toObject()) : std::nullopt;
        if (!profile || ids.contains(profile->id)) { invalidStorage(); continue; }
        ids.insert(profile->id);
        m_profiles.push_back(*profile);
    }
}

void Manager::loadSettings()
{
    QFile file(m_options.settingsPath);
    if (!file.exists()) return;
    auto invalidSettings = [this] {
        m_settingsHealthy = false;
        failed(QStringLiteral("Настройки сети повреждены или недоступны. Подключение заблокировано, исходный файл сохранён."));
    };
    if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024) { invalidSettings(); return; }
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject() ||
        !document.object().value(QStringLiteral("useTun")).isBool()) { invalidSettings(); return; }
    const auto dns = document.object().value(QStringLiteral("ipv4OnlyDns"));
    if (!dns.isUndefined() && !dns.isBool()) { invalidSettings(); return; }
    const auto routing = document.object().value(QStringLiteral("routing"));
    if (!routing.isUndefined()) {
        QString reason;
        const auto parsed = routing.isObject() ? RoutingPolicy::parse(routing.toObject(), &reason) : std::nullopt;
        if (!parsed) { invalidSettings(); return; }
        m_routing = *parsed;
    }
    m_useTun = document.object().value(QStringLiteral("useTun")).toBool();
    m_ipv4OnlyDns = dns.toBool(true);
}

bool Manager::writeJson(const QString &path, const QJsonObject &object)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    const QByteArray data = QJsonDocument(object).toJson(QJsonDocument::Indented);
    if (data.size() > 4 * 1024 * 1024 || file.write(data) != data.size()) return false;
    if (!file.commit()) return false;
    return QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

bool Manager::saveProfiles()
{
    if (!m_profileStorageHealthy) return false;
    QJsonArray array;
    for (const Profile &profile : m_profiles) array.append(profile.stored());
    QSaveFile file(m_options.profilesPath);
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    const QByteArray data = QJsonDocument(array).toJson(QJsonDocument::Indented);
    if (data.size() > 4 * 1024 * 1024 || file.write(data) != data.size()) return false;
    if (!file.commit()) return false;
    return QFile::setPermissions(m_options.profilesPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

bool Manager::saveSettings()
{
    if (!m_settingsHealthy) return false;
    return writeJson(m_options.settingsPath, QJsonObject{{QStringLiteral("useTun"), m_useTun},
        {QStringLiteral("ipv4OnlyDns"), m_ipv4OnlyDns}, {QStringLiteral("routing"), m_routing.json()}});
}

QString Manager::ProfilesJson()
{
    if (!authorize("org.cachyvpn.view")) return {};
    QJsonArray array;
    for (const Profile &profile : m_profiles) array.append(profile.publicInfo());
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QString Manager::SourcesJson()
{
    if (!authorize("org.cachyvpn.view")) return {};
    struct Group { QString name; int count = 0; };
    QMap<QString, Group> grouped;
    for (const Profile &profile : m_profiles) {
        if (profile.sourceId.isEmpty()) continue;
        auto &group = grouped[profile.sourceId];
        group.name = profile.sourceName;
        ++group.count;
    }
    QJsonArray array;
    for (auto it = grouped.cbegin(); it != grouped.cend(); ++it) {
        array.append(QJsonObject{{QStringLiteral("id"), it.key()},
                                 {QStringLiteral("name"), it.value().name},
                                 {QStringLiteral("count"), it.value().count}});
    }
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QString Manager::StatusJson()
{
    if (!authorize("org.cachyvpn.view")) return {};
    const QJsonObject status{{QStringLiteral("state"), m_state},
                             {QStringLiteral("running"), m_core.state() == QProcess::Running},
                             {QStringLiteral("verified"), m_state == QLatin1String("proxy_ready")},
                             {QStringLiteral("latencyMs"), m_latencyMs},
                             {QStringLiteral("lastChecked"), m_lastChecked},
                             {QStringLiteral("activeId"), m_activeId},
                             {QStringLiteral("engine"), m_activeEngine},
                             {QStringLiteral("error"), m_error},
                             {QStringLiteral("useTun"), m_useTun},
                             {QStringLiteral("ipv4OnlyDns"), m_ipv4OnlyDns},
                             {QStringLiteral("routingMode"), m_routing.selectedOnly ? "selected" : "all"},
                             {QStringLiteral("routingRules"), m_routing.json().value("rules")},
                             {QStringLiteral("tunPresent"), m_core.state() == QProcess::Running &&
                              m_useTun && QFile::exists(m_activeEngine == QLatin1String("xray")
                                ? QStringLiteral("/sys/class/net/cachyvpnx0")
                                : QStringLiteral("/sys/class/net/cachyvpn0"))}};
    return QString::fromUtf8(QJsonDocument(status).toJson(QJsonDocument::Compact));
}

QString Manager::ImportUrl(const QString &url)
{
    if (!authorize("org.cachyvpn.manage")) return {};
    QString error;
    const auto profile = parseShareLink(url, &error);
    if (!profile) {
        sendErrorReply(QDBusError::InvalidArgs, error);
        return {};
    }
    for (const Profile &existing : m_profiles) {
        if (existing.sourceId.isEmpty() && existing.engine == profile->engine && existing.outbound == profile->outbound)
            return existing.id;
    }
    if (m_profiles.size() >= 250) {
        sendErrorReply(QDBusError::LimitsExceeded, QStringLiteral("Maximum 250 profiles in MVP."));
        return {};
    }
    m_profiles.push_back(*profile);
    if (!saveProfiles()) {
        m_profiles.pop_back();
        sendErrorReply(QDBusError::Failed, QStringLiteral("Cannot save private profile storage."));
        return {};
    }
    emit Changed();
    return profile->id;
}

QString Manager::ImportSubscription(const QString &sourceId, const QString &sourceName,
                                    const QString &payload)
{
    if (!authorize("org.cachyvpn.manage")) return {};
    // Never receive or persist the original subscription URL. Only a SHA-256 ID
    // and a sanitized hostname arrive from the unprivileged user process.
    static const QRegularExpression sourcePattern(QStringLiteral("^[0-9a-f]{64}$"));
    if (!sourcePattern.match(sourceId).hasMatch() || sourceName.isEmpty() ||
        sourceName.size() > 96 || sourceName.contains(QLatin1Char('\n')) ||
        payload.toUtf8().size() > 512 * 1024) {
        sendErrorReply(QDBusError::InvalidArgs, QStringLiteral("Неверные данные подписки."));
        return {};
    }

    QString parseError;
    const auto subscription = parseSubscriptionPayload(payload.toUtf8(), &parseError);
    if (!subscription) {
        sendErrorReply(QDBusError::InvalidArgs, parseError);
        return {};
    }

    QVector<Profile> newList;
    int removed = 0;
    for (const Profile &profile : m_profiles) {
        if (profile.sourceId == sourceId) {
            if (m_activeId == profile.id) {
                sendErrorReply(QDBusError::Failed,
                               QStringLiteral("Сначала отключи VPN для обновления активной подписки."));
                return {};
            }
            ++removed;
        } else {
            newList.push_back(profile);
        }
    }
    if (newList.size() + subscription->profiles.size() > 250) {
        sendErrorReply(QDBusError::LimitsExceeded,
                       QStringLiteral("Максимум 250 узлов. Удали ненужные профили."));
        return {};
    }
    QJsonObject counts;
    QStringList warnings;
    for (Profile profile : subscription->profiles) {
        // Re-importing the same subscription keeps selection IDs stable.
        for (const Profile &existing : m_profiles) {
            if (existing.sourceId == sourceId && existing.engine == profile.engine && existing.outbound == profile.outbound) {
                profile.id = existing.id;
                break;
            }
        }
        profile.sourceId = sourceId;
        profile.sourceName = sourceName;
        warnings.append(profile.warnings);
        const QString label = profile.type.toUpper();
        counts.insert(label, counts.value(label).toInt() + 1);
        newList.push_back(std::move(profile));
    }

    const auto oldList = std::move(m_profiles);
    m_profiles = std::move(newList);
    if (!saveProfiles()) {
        m_profiles = oldList;
        sendErrorReply(QDBusError::Failed, QStringLiteral("Не удалось записать профили подписки."));
        return {};
    }
    emit Changed();
    warnings.removeDuplicates();
    const QJsonObject summary{
        {QStringLiteral("added"), subscription->profiles.size()},
        {QStringLiteral("replaced"), removed},
        {QStringLiteral("skipped"), subscription->skipped},
        {QStringLiteral("skippedReasons"), subscription->skippedReasons},
        {QStringLiteral("duplicates"), subscription->duplicates},
        {QStringLiteral("xhttpSkipped"), subscription->xhttpSkipped},
        {QStringLiteral("xhttpImported"), subscription->xhttpImported},
        {QStringLiteral("counts"), counts},
        {QStringLiteral("warnings"), QJsonArray::fromStringList(warnings)}
    };
    return QString::fromUtf8(QJsonDocument(summary).toJson(QJsonDocument::Compact));
}


void Manager::failed(const QString &message)
{
    m_state = QStringLiteral("error");
    m_error = message;
    m_latencyMs = -1;
    emit Changed();
}

void Manager::cancelProbe()
{
    ++m_generation;
    m_probeTimer.stop();
    if (m_probeReply) {
        QNetworkReply *reply = m_probeReply;
        m_probeReply.clear();
        reply->abort();
        reply->deleteLater();
    }
    m_latencyMs = -1;
    m_lastChecked.clear();
}

void Manager::finishStop()
{
    m_stopTimer.stop();
    m_startTimer.stop();
    m_stopping = false;
    m_coreDiagnostic.clear();
    m_activeId.clear(); m_activeEngine.clear(); m_apiSecret.clear();
    m_error.clear();
    m_state = QStringLiteral("stopped");
    QFile::remove(m_options.nextConfig); QFile::remove(m_options.currentConfig);
    emit Changed();
}

bool Manager::stopCore()
{
    cancelProbe();
    m_stopping = true;
    m_state = QStringLiteral("stopping");
    m_startTimer.stop(); m_validationTimer.stop();
    if (m_validator.state() != QProcess::NotRunning) m_validator.kill();
    if (m_core.state() != QProcess::NotRunning) m_core.terminate();
    if (m_core.state() == QProcess::NotRunning && m_validator.state() == QProcess::NotRunning)
        finishStop();
    else m_stopTimer.start(4000);
    emit Changed();
    return true; // accepted; stopped is emitted only after both children exit
}

void Manager::startValidatedCore()
{
    m_validationTimer.stop();
    const auto hint = classifyCoreDiagnostic(m_validator.readAllStandardError() + m_validator.readAllStandardOutput());
    if (!hint.isEmpty()) m_coreDiagnostic = hint;
    if (m_stopping) {
        if (m_core.state() == QProcess::NotRunning) finishStop();
        return;
    }
    if (m_state != QLatin1String("validating")) return;
    if (m_validator.exitStatus() != QProcess::NormalExit || m_validator.exitCode() != 0) {
        QFile::remove(m_options.nextConfig);
        m_activeId.clear(); m_activeEngine.clear(); m_apiSecret.clear();
        failed(QStringLiteral("Ядро отклонило конфигурацию. ") + (m_coreDiagnostic.isEmpty()
            ? QStringLiteral("Проверь параметры узла и версию ядра.") : m_coreDiagnostic));
        return;
    }
    QFile::remove(m_options.currentConfig);
    if (!QFile::rename(m_options.nextConfig, m_options.currentConfig)) {
        m_activeId.clear(); m_activeEngine.clear(); m_apiSecret.clear();
        failed(QStringLiteral("Cannot activate validated configuration."));
        return;
    }
    m_state = QStringLiteral("starting");
    emit Changed();
    m_startTimer.start(5000);
    const bool xray = m_activeEngine == QLatin1String("xray");
    m_core.start(xray ? m_options.xray : m_options.singBox, xray
        ? QStringList{QStringLiteral("run"), QStringLiteral("-config"), m_options.currentConfig}
        : QStringList{QStringLiteral("run"), QStringLiteral("-c"), m_options.currentConfig});
}

void Manager::startProbe()
{
    if (m_options.enableProbes) startProbeWithIndex(0);
}

void Manager::startProbeWithIndex(int index)
{
    if (m_core.state() != QProcess::Running || m_activeId.isEmpty() || m_probeReply) return;

    const quint64 generation = m_generation;
    const QString id = m_activeId;
    // An actual HTTPS CONNECT through the selected outbound is more useful
    // than a Clash API delay metric. It still cannot prove system TUN routing.
    const QString target = index == 0
        ? QStringLiteral("https://cp.cloudflare.com/generate_204")
        : QStringLiteral("https://example.com/");
    QNetworkRequest request{QUrl(target)};
    request.setTransferTimeout(7000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    m_probeClock.start();
    m_probeReply = m_xrayProbeNetwork.get(request);
    QNetworkReply *reply = m_probeReply;
    // TransferTimeout is an inactivity timeout. Bound the total probe as well,
    // even if an endpoint dribbles response bytes forever.
    reply->setReadBufferSize(65536);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] { reply->readAll(); });
    QTimer::singleShot(7000, reply, [reply] { if (!reply->isFinished()) reply->abort(); });
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, id, index] {
        const bool current = generation == m_generation && m_activeId == id &&
                             m_core.state() == QProcess::Running;
        if (m_probeReply == reply) m_probeReply.clear();
        if (!current) {
            reply->deleteLater();
            return;
        }
        const auto networkError = reply->error();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool passed = networkError == QNetworkReply::NoError &&
                            (status == 200 || status == 204);
        const int latency = int(m_probeClock.elapsed());
        reply->readAll();
        reply->deleteLater();
        if (!passed && index == 0) {
            startProbeWithIndex(1);
            return;
        }
        m_lastChecked = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        if (passed) {
            m_latencyMs = latency;
            m_error.clear();
            m_state = QStringLiteral("proxy_ready");
        } else {
            m_latencyMs = -1;
            m_state = QStringLiteral("unverified");
            switch (networkError) {
            case QNetworkReply::ConnectionRefusedError:
            case QNetworkReply::ProxyConnectionRefusedError:
                m_error = QStringLiteral("Локальный проверочный прокси не отвечает. Ядро запущено, но входной порт недоступен.");
                break;
            case QNetworkReply::ProxyAuthenticationRequiredError:
                m_error = QStringLiteral("Локальный проверочный прокси отверг авторизацию.");
                break;
            case QNetworkReply::TimeoutError:
            case QNetworkReply::ProxyTimeoutError:
                m_error = QStringLiteral("Тайм-аут HTTPS через выбранный сервер. Проверь конфигурацию и доступность узла.");
                break;
            case QNetworkReply::HostNotFoundError:
            case QNetworkReply::ProxyNotFoundError:
                m_error = QStringLiteral("Не удалось разрешить адрес через VPN-прокси (DNS).");
                break;
            case QNetworkReply::SslHandshakeFailedError:
                m_error = QStringLiteral("TLS-проверка HTTPS через VPN не прошла.");
                break;
            default:
                m_error = status > 0
                    ? QStringLiteral("HTTPS через VPN вернул HTTP %1. Подключение не подтверждено.").arg(status)
                    : QStringLiteral("HTTPS через выбранный сервер недоступен. Проверь узел или трассировку TUN.");
                break;
            }
        }
        if (!passed && !m_coreDiagnostic.isEmpty()) m_error += QLatin1Char(' ') + m_coreDiagnostic;
        emit Changed();
    });
    if (m_state == QLatin1String("running") || m_state == QLatin1String("starting") || m_state == QLatin1String("unverified")) {
        m_state = QStringLiteral("checking");
        emit Changed();
    }
}

bool Manager::Activate(const QString &id)
{
    if (!authorize("org.cachyvpn.manage")) return false;
    if (!m_settingsHealthy) {
        sendErrorReply(QDBusError::Failed, QStringLiteral("Нельзя подключаться с повреждёнными настройками сети."));
        return false;
    }
    const Profile *selected = nullptr;
    for (const Profile &profile : m_profiles) {
        if (profile.id == id) { selected = &profile; break; }
    }
    if (!selected) {
        sendErrorReply(QDBusError::InvalidArgs, QStringLiteral("Unknown profile ID."));
        return false;
    }
    if (!m_activeId.isEmpty() || m_core.state() != QProcess::NotRunning ||
        m_validator.state() != QProcess::NotRunning || m_stopping) {
        if (m_activeId == id && m_core.state() == QProcess::Running && !m_stopping) return true;
        sendErrorReply(QDBusError::Failed,
                       QStringLiteral("Для смены сервера или протокола сначала отключи VPN."));
        return false;
    }
    if (m_useTun && QFile::exists(m_options.otherTun)) {
        sendErrorReply(QDBusError::Failed,
            QStringLiteral("Обнаружен NekoBox TUN. Отключи его перед запуском CachyVPN в режиме TUN."));
        return false;
    }
    const bool xray = selected->engine == QLatin1String("xray");
    const QString coreBinary = xray ? m_options.xray : m_options.singBox;
    if (!QFile::exists(coreBinary)) {
        sendErrorReply(QDBusError::Failed, xray
            ? QStringLiteral("Для VLESS XHTTP нужен Xray-core: установи пакет xray (например, paru -S xray).")
            : QStringLiteral("Не найден sing-box. Установи пакет sing-box."));
        return false;
    }

    // sing-box uses authenticated Clash API; Xray uses a randomly credentialled
    // local HTTP proxy and a real HTTPS request through the selected node.
    const QString candidateSecret = newApiSecret();
    const QJsonObject candidateConfig = xray
        ? buildXrayConfig(*selected, m_useTun, candidateSecret, m_routing)
        : buildSingBoxConfig(*selected, m_useTun, candidateSecret, m_ipv4OnlyDns, m_routing);
    if (!writeJson(m_options.nextConfig, candidateConfig)) {
        sendErrorReply(QDBusError::Failed, QStringLiteral("Не удалось записать временную конфигурацию VPN."));
        return false;
    }
    m_coreDiagnostic.clear();
    m_state = QStringLiteral("validating");
    m_error.clear();
    m_latencyMs = -1;
    m_activeId = id;
    m_activeEngine = selected->engine;
    m_apiSecret = candidateSecret;
    if (xray) {
        m_xrayProbeNetwork.setProxy(QNetworkProxy(QNetworkProxy::HttpProxy,
            QStringLiteral("127.0.0.1"), 19084,
            QStringLiteral("cachyvpn"), candidateSecret));
    } else {
        // This is a local HTTP inbound and NOT the authenticated Clash API.
        const quint16 port = m_useTun || m_routing.selectedOnly ? 19083 : 2080;
        m_xrayProbeNetwork.setProxy(QNetworkProxy(QNetworkProxy::HttpProxy,
            QStringLiteral("127.0.0.1"), port));
    }
    emit Changed();
    m_validationTimer.start(10000);
    m_validator.start(coreBinary, xray
        ? QStringList{QStringLiteral("run"), QStringLiteral("-test"), QStringLiteral("-config"), m_options.nextConfig}
        : QStringList{QStringLiteral("check"), QStringLiteral("-c"), m_options.nextConfig});
    return true;
}

bool Manager::Deactivate()
{
    if (!authorize("org.cachyvpn.manage")) return false;
    return stopCore();
}

bool Manager::Remove(const QString &id)
{
    if (!authorize("org.cachyvpn.manage")) return false;
    for (qsizetype i = 0; i < m_profiles.size(); ++i) {
        if (m_profiles[i].id != id) continue;
        if (m_activeId == id) {
            sendErrorReply(QDBusError::Failed, QStringLiteral("Сначала отключи активный профиль."));
            return false;
        }
        const auto removed = m_profiles.takeAt(i);
        if (!saveProfiles()) {
            m_profiles.insert(i, removed);
            sendErrorReply(QDBusError::Failed, QStringLiteral("Cannot save profile storage."));
            return false;
        }
        emit Changed();
        return true;
    }
    sendErrorReply(QDBusError::InvalidArgs, QStringLiteral("Unknown profile ID."));
    return false;
}

bool Manager::RemoveSubscription(const QString &sourceId)
{
    if (!authorize("org.cachyvpn.manage")) return false;
    static const QRegularExpression sourcePattern(QStringLiteral("^[0-9a-f]{64}$"));
    if (!sourcePattern.match(sourceId).hasMatch()) {
        sendErrorReply(QDBusError::InvalidArgs, QStringLiteral("Неверный идентификатор подписки."));
        return false;
    }
    QVector<Profile> retained;
    bool found = false;
    for (const Profile &profile : m_profiles) {
        if (profile.sourceId == sourceId) {
            found = true;
            if (m_activeId == profile.id) {
                sendErrorReply(QDBusError::Failed,
                               QStringLiteral("Отключи активный VPN перед удалением подписки."));
                return false;
            }
        } else {
            retained.push_back(profile);
        }
    }
    if (!found) {
        sendErrorReply(QDBusError::InvalidArgs, QStringLiteral("Подписка не найдена."));
        return false;
    }
    const auto previous = std::move(m_profiles);
    m_profiles = std::move(retained);
    if (!saveProfiles()) {
        m_profiles = previous;
        sendErrorReply(QDBusError::Failed, QStringLiteral("Не удалось удалить подписку."));
        return false;
    }
    emit Changed();
    return true;
}

bool Manager::SetTunMode(bool enabled)
{
    if (!authorize("org.cachyvpn.manage")) return false;
    if (!m_activeId.isEmpty() || m_core.state() != QProcess::NotRunning ||
        m_validator.state() != QProcess::NotRunning || m_stopping) {
        sendErrorReply(QDBusError::Failed,
                       QStringLiteral("Отключи VPN перед сменой сетевого режима."));
        return false;
    }
    if (m_useTun == enabled) return true;
    const bool previous = m_useTun;
    m_useTun = enabled;
    if (!saveSettings()) {
        m_useTun = previous;
        sendErrorReply(QDBusError::Failed, QStringLiteral("Не удалось сохранить режим сети."));
        return false;
    }
    emit Changed();
    return true;
}

bool Manager::SetIpv4OnlyDns(bool enabled)
{
    if (!authorize("org.cachyvpn.manage")) return false;
    if (!m_activeId.isEmpty() || m_core.state() != QProcess::NotRunning ||
        m_validator.state() != QProcess::NotRunning || m_stopping) {
        sendErrorReply(QDBusError::Failed, QStringLiteral("Отключи VPN перед сменой режима DNS."));
        return false;
    }
    if (m_ipv4OnlyDns == enabled) return true;
    const bool previous = m_ipv4OnlyDns;
    m_ipv4OnlyDns = enabled;
    if (!saveSettings()) {
        m_ipv4OnlyDns = previous;
        sendErrorReply(QDBusError::Failed, QStringLiteral("Не удалось сохранить режим DNS."));
        return false;
    }
    emit Changed();
    return true;
}

bool Manager::SetRoutingPolicy(const QString &json)
{
    if (!authorize("org.cachyvpn.manage")) return false;
    if (!m_activeId.isEmpty() || m_core.state() != QProcess::NotRunning ||
        m_validator.state() != QProcess::NotRunning || m_stopping) {
        sendErrorReply(QDBusError::Failed, QStringLiteral("Отключи VPN перед изменением правил."));
        return false;
    }
    if (json.size() > 192 * 1024) {
        sendErrorReply(QDBusError::InvalidArgs, QStringLiteral("Список ресурсов слишком большой."));
        return false;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(json.toUtf8(), &parseError);
    QString error;
    const auto policy = parseError.error == QJsonParseError::NoError && document.isObject()
        ? RoutingPolicy::parse(document.object(), &error) : std::nullopt;
    if (!policy) {
        sendErrorReply(QDBusError::InvalidArgs, error.isEmpty() ? QStringLiteral("Некорректный список ресурсов.") : error);
        return false;
    }
    const auto previous = m_routing;
    const bool previousTun = m_useTun;
    m_routing = *policy;
    m_useTun = true;
    if (!saveSettings()) {
        m_routing = previous;
        m_useTun = previousTun;
        sendErrorReply(QDBusError::Failed, QStringLiteral("Не удалось сохранить правила. Исходные настройки сохранены."));
        return false;
    }
    emit Changed();
    return true;
}

bool Manager::ProbeNow()
{
    if (!authorize("org.cachyvpn.view")) return false;
    if (m_core.state() != QProcess::Running) {
        sendErrorReply(QDBusError::Failed, QStringLiteral("sing-box is not running."));
        return false;
    }
    startProbe();
    return true;
}
