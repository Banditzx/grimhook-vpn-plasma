#include "vpnclient.h"
#include "subscription.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkProxy>
#include <QNetworkRequest>
#include <QUrl>
#include <QVariantMap>
#include <QProcess>

namespace {
const QString kService = QStringLiteral("org.cachyvpn.Manager1");
const QString kPath = QStringLiteral("/org/cachyvpn/Manager1");
const QString kInterface = QStringLiteral("org.cachyvpn.Manager1");
constexpr qsizetype kMaxSubscriptionBytes = 512 * 1024;
}

VpnClient::VpnClient(QObject *parent)
    : QObject(parent)
{
    // Test the CURRENT USER's ordinary HTTPS path, not the privileged daemon's
    // private Clash API or Xray health proxy. No proxy credentials are used.
    m_systemNetwork.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    QDBusConnection::systemBus().connect(kService, kPath, kInterface,
                                         QStringLiteral("Changed"), this, SLOT(refresh()));
    connect(&m_timer, &QTimer::timeout, this, &VpnClient::refresh);
    m_timer.start(3000);
    refresh();
}

void VpnClient::resetSystemNetwork()
{
    m_lastSystemCheck = 0;
    if (m_systemReply) {
        QNetworkReply *reply = m_systemReply;
        m_systemReply.clear();
        reply->abort();
        reply->deleteLater();
    }
    m_systemReachability = QStringLiteral("unknown");
}

void VpnClient::checkSystemNetwork()
{
    if (m_systemReply || !m_running || !m_verified || !m_useTun) return;
    m_lastSystemCheck = QDateTime::currentMSecsSinceEpoch();
    m_systemReachability = QStringLiteral("checking");
    const QString checkedId = m_activeId;
    QNetworkRequest request(QUrl(QStringLiteral("https://cp.cloudflare.com/generate_204")));
    request.setTransferTimeout(8000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    m_systemReply = m_systemNetwork.get(request);
    QNetworkReply *reply = m_systemReply;
    reply->setReadBufferSize(65536);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] { reply->readAll(); });
    QTimer::singleShot(8000, reply, [reply] { if (!reply->isFinished()) reply->abort(); });
    connect(reply, &QNetworkReply::finished, this, [this, reply, checkedId] {
        const bool isCurrent = m_systemReply == reply && checkedId == m_activeId;
        if (m_systemReply == reply) m_systemReply.clear();
        if (!isCurrent || !m_running || !m_verified || !m_useTun) {
            reply->deleteLater();
            return;
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool passed = reply->error() == QNetworkReply::NoError && status == 204;
        m_systemReachability = passed ? QStringLiteral("ok") : QStringLiteral("failed");
        reply->deleteLater();
        emit changed();
    });
    emit changed();
}

QVariantList VpnClient::protocols() const
{
    // Fixed order makes the UI stable when subscriptions are updated.
    const QStringList types{QStringLiteral("VLESS"), QStringLiteral("TROJAN"),
                            QStringLiteral("TUIC"), QStringLiteral("HYSTERIA2")};
    QVariantList groups;
    for (const QString &type : types) {
        QString first;
        int count = 0;
        for (const QVariant &entry : m_profiles) {
            const QVariantMap profile = entry.toMap();
            if (profile.value(QStringLiteral("type")).toString() != type) continue;
            if (first.isEmpty()) first = profile.value(QStringLiteral("id")).toString();
            ++count;
        }
        if (count != 0) {
            groups.push_back(QVariantMap{{QStringLiteral("type"), type},
                                         {QStringLiteral("count"), count},
                                         {QStringLiteral("firstId"), first}});
        }
    }
    return groups;
}

QVariantList VpnClient::manualProfiles() const
{
    QVariantList filtered;
    for (const QVariant &entry : m_profiles) {
        if (entry.toMap().value(QStringLiteral("sourceName")).toString().isEmpty())
            filtered.push_back(entry);
    }
    return filtered;
}

QDBusMessage VpnClient::readRequest(const QString &method) const
{
    return QDBusMessage::createMethodCall(kService, kPath, kInterface, method);
}

void VpnClient::refresh()
{
    // Coalesce Changed + timer refreshes. Do not accumulate calls or discard
    // every response merely because a newer 3-second tick has occurred.
    if (m_refreshPending) { m_refreshAgain = true; return; }
    m_refreshPending = 3;
    const quint64 serial = ++m_serial;
    auto *statusWatcher = new QDBusPendingCallWatcher(
        QDBusConnection::systemBus().asyncCall(readRequest(QStringLiteral("StatusJson")), 5000), this);
    auto refreshDone = [this](QDBusPendingCallWatcher *) {
        if (--m_refreshPending == 0 && m_refreshAgain) {
            m_refreshAgain = false;
            QTimer::singleShot(0, this, &VpnClient::refresh);
        }
    };
    connect(statusWatcher, &QDBusPendingCallWatcher::finished, this, refreshDone);
    connect(statusWatcher, &QDBusPendingCallWatcher::finished, this,
            [this, serial](QDBusPendingCallWatcher *watcher) {
        QDBusPendingReply<QString> reply = *watcher;
        watcher->deleteLater();
        if (serial != m_serial) return;
        m_initialized = true;
        if (reply.isError()) {
            m_reconnectId.clear();
            m_reconnectActive = false;
            m_available = false;
            m_running = false;
            m_verified = false;
            m_latencyMs = -1;
            m_activeId.clear();
            m_engine.clear();
            m_tunPresent = false;
            m_state = QStringLiteral("offline");
            resetSystemNetwork();
            m_error = QStringLiteral("Системная служба Grimhook VPN недоступна.");
            emit changed();
            return;
        }
        const auto json = QJsonDocument::fromJson(reply.value().toUtf8());
        if (!json.isObject()) {
            m_reconnectId.clear(); m_reconnectActive = false; m_available = false;
            m_error = QStringLiteral("Системная служба вернула некорректное состояние.");
            emit changed(); return;
        }
        const auto data = json.object();
        m_available = true;
        const bool oldRunning = m_running;
        const QString oldId = m_activeId;
        m_running = data.value(QStringLiteral("running")).toBool();
        m_verified = data.value(QStringLiteral("verified")).toBool();
        m_latencyMs = data.value(QStringLiteral("latencyMs")).toInt(-1);
        m_lastChecked = data.value(QStringLiteral("lastChecked")).toString();
        m_state = data.value(QStringLiteral("state")).toString();
        m_activeId = data.value(QStringLiteral("activeId")).toString();
        m_engine = data.value(QStringLiteral("engine")).toString();
        m_useTun = data.value(QStringLiteral("useTun")).toBool(true);
        m_routingMode = data.value(QStringLiteral("routingMode")).toString(QStringLiteral("all"));
        m_routingRules = data.value(QStringLiteral("routingRules")).toArray().toVariantList();
        m_ipv4OnlyDns = data.value(QStringLiteral("ipv4OnlyDns")).toBool(true);
        m_tunPresent = data.value(QStringLiteral("tunPresent")).toBool(false);
        if (m_state == QLatin1String("error") || m_state == QLatin1String("offline")) {
            m_reconnectId.clear(); m_reconnectActive = false;
        }
        const QString serviceError = data.value(QStringLiteral("error")).toString();
        m_error = !m_actionError.isEmpty() ? m_actionError : serviceError;
        if (!m_running || !m_useTun || !m_verified || oldId != m_activeId || !oldRunning) {
            resetSystemNetwork();
        }
        emit changed();
        if (m_state == QLatin1String("stopped") && !m_reconnectId.isEmpty() && !m_busy) {
            const QString retryId = m_reconnectId;
            m_reconnectId.clear();
            execute(QStringLiteral("Activate"), {retryId});
        }
    });

    auto *profileWatcher = new QDBusPendingCallWatcher(
        QDBusConnection::systemBus().asyncCall(readRequest(QStringLiteral("ProfilesJson")), 5000), this);
    connect(profileWatcher, &QDBusPendingCallWatcher::finished, this, refreshDone);
    connect(profileWatcher, &QDBusPendingCallWatcher::finished, this,
            [this, serial](QDBusPendingCallWatcher *watcher) {
        QDBusPendingReply<QString> reply = *watcher;
        watcher->deleteLater();
        if (serial != m_serial || reply.isError()) return;
        const auto json = QJsonDocument::fromJson(reply.value().toUtf8());
        if (!json.isArray()) return;
        m_profiles = json.array().toVariantList();
        emit changed();
    });

    auto *sourceWatcher = new QDBusPendingCallWatcher(
        QDBusConnection::systemBus().asyncCall(readRequest(QStringLiteral("SourcesJson")), 5000), this);
    connect(sourceWatcher, &QDBusPendingCallWatcher::finished, this, refreshDone);
    connect(sourceWatcher, &QDBusPendingCallWatcher::finished, this,
            [this, serial](QDBusPendingCallWatcher *watcher) {
        QDBusPendingReply<QString> reply = *watcher;
        watcher->deleteLater();
        if (serial != m_serial || reply.isError()) return;
        const auto json = QJsonDocument::fromJson(reply.value().toUtf8());
        if (!json.isArray()) return;
        m_subscriptions = json.array().toVariantList();
        emit changed();
    });
}

void VpnClient::failAction(const QString &text)
{
    m_busy = false;
    m_reconnectActive = false;
    m_actionError = text;
    m_error = text;
    emit changed();
}

void VpnClient::execute(const QString &method, const QVariantList &args)
{
    if (m_busy && method != QLatin1String("Deactivate")) return;
    const quint64 actionSerial = ++m_actionSerial;
    m_pendingMethod = method;
    m_busy = true;
    m_error.clear();
    m_actionError.clear();
    emit changed();
    QDBusMessage message = QDBusMessage::createMethodCall(kService, kPath, kInterface, method);
    message.setArguments(args);
    auto *watcher = new QDBusPendingCallWatcher(
        QDBusConnection::systemBus().asyncCall(message, 95000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, method, actionSerial, args](QDBusPendingCallWatcher *watcher) {
        const QDBusMessage reply = watcher->reply();
        watcher->deleteLater();
        if (actionSerial != m_actionSerial) return;
        m_pendingMethod.clear();
        m_busy = false;
        if (reply.type() == QDBusMessage::ErrorMessage) {
            m_reconnectId.clear();
            m_reconnectActive = false;
            m_actionError = reply.errorMessage();
            m_error = m_actionError;
            emit changed();
        } else if (!reply.arguments().isEmpty() &&
                   reply.arguments().first().metaType().id() == QMetaType::Bool &&
                   !reply.arguments().first().toBool()) {
            m_reconnectId.clear();
            failAction(QStringLiteral("Сервис отклонил операцию. Обнови состояние."));
            refresh();
        } else {
            m_actionError.clear();
            m_error.clear();
            if (method == QLatin1String("Activate")) m_reconnectActive = false;
            if (method == QLatin1String("ImportUrl")) {
                m_importSummary = QStringLiteral("Сервер добавлен. Ограничения параметров показаны в списке серверов.");
                emit importSucceeded();
            }
            if (method == QLatin1String("ImportSubscription")) {
                const QJsonDocument summary = reply.arguments().isEmpty()
                    ? QJsonDocument() : QJsonDocument::fromJson(reply.arguments().first().toString().toUtf8());
                if (summary.isObject()) {
                    const auto data = summary.object();
                    const int count = data.value(QStringLiteral("added")).toInt();
                    const int skipped = data.value(QStringLiteral("skipped")).toInt();
                    const int replaced = data.value(QStringLiteral("replaced")).toInt();
                    const int xhttp = data.value(QStringLiteral("xhttpSkipped")).toInt();
                    const int xhttpImported = data.value(QStringLiteral("xhttpImported")).toInt();
                    m_importSummary = QStringLiteral("Добавлено узлов: %1").arg(count);
                    if (replaced) m_importSummary += QStringLiteral(" · обновлено: %1").arg(replaced);
                    if (skipped) m_importSummary += QStringLiteral(" · пропущено: %1").arg(skipped);
                    const auto reasons = data.value(QStringLiteral("skippedReasons")).toObject();
                    for (auto it = reasons.begin(); it != reasons.end(); ++it)
                        m_importSummary += QStringLiteral("\n%1: %2").arg(it.key()).arg(it.value().toInt());
                    for (const auto &warning : data.value(QStringLiteral("warnings")).toArray())
                        m_importSummary += QLatin1Char('\n') + warning.toString();
                    if (xhttpImported) m_importSummary += QStringLiteral(
                        "\nVLESS XHTTP: %1 узл. (Xray-core).").arg(xhttpImported);
                    if (xhttp) m_importSummary += QStringLiteral(
                        "\nНекорректных XHTTP ссылок: %1.").arg(xhttp);
                } else {
                    m_importSummary = QStringLiteral("Подписка импортирована.");
                }
                emit subscriptionImported();
            }
            if (method == QLatin1String("SetRoutingPolicy")) {
                // Match the daemon's canonical form before notifying the editor.
                QString error;
                const auto policy = RoutingPolicy::parse(QJsonDocument::fromJson(args[0].toString().toUtf8()).object(), &error);
                if (policy) {
                    m_routingMode = policy->selectedOnly ? QStringLiteral("selected") : QStringLiteral("all");
                    m_routingRules = policy->json().value("rules").toArray().toVariantList();
                    m_useTun = true;
                }
                emit routingPolicySaved();
            }
            emit changed();
            refresh();
        }
    });
}

void VpnClient::importLink(const QString &link)
{
    if (!link.trimmed().isEmpty()) execute(QStringLiteral("ImportUrl"), {link});
}

void VpnClient::importSubscription(const QString &link)
{
    if (m_busy) return;
    const QString trimmed = link.trimmed();
    const QUrl url(trimmed, QUrl::StrictMode);
    if (trimmed.size() > 2048 || !url.isValid() || url.scheme() != QLatin1String("https") ||
        url.host().isEmpty() || !url.userInfo().isEmpty()) {
        failAction(QStringLiteral("Нужна корректная HTTPS-ссылка на подписку SUB."));
        return;
    }
    m_busy = true;
    m_actionError.clear();
    m_error.clear();
    m_importSummary.clear();
    emit changed();

    QNetworkRequest request(url);
    request.setRawHeader("Accept", "text/plain, application/octet-stream");
    // Ask providers for a v2rayN-compatible SUB feed, not a Clash YAML profile.
    request.setRawHeader("User-Agent", "v2rayN/7.0 (CachyVPN)");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(20000);
    QNetworkReply *reply = m_network.get(request);
    QTimer::singleShot(20000, reply, [reply] { if (!reply->isFinished()) reply->abort(); });
    connect(reply, &QNetworkReply::downloadProgress, this,
            [reply](qint64 received, qint64) {
        if (received > kMaxSubscriptionBytes) reply->abort();
    });
    connect(reply, &QNetworkReply::readyRead, this, [reply] {
        if (reply->bytesAvailable() > kMaxSubscriptionBytes) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto error = reply->error();
        const QByteArray body = reply->read(kMaxSubscriptionBytes + 1);
        reply->deleteLater();
        if (error != QNetworkReply::NoError || status < 200 || status >= 300 ||
            body.size() > kMaxSubscriptionBytes) {
            failAction(QStringLiteral("Не удалось загрузить подписку по HTTPS (HTTP %1). ")
                       .arg(status) + QStringLiteral("Проверь URL и доступность сервера."));
            return;
        }
        QString parseError;
        if (!parseSubscriptionPayload(body, &parseError)) {
            failAction(parseError);
            return;
        }
        // Only a hash and public host identify the subscription on the root service;
        // the token-bearing URL is never stored, displayed, or logged.
        const QString id = QString::fromLatin1(QCryptographicHash::hash(
            url.toString(QUrl::FullyEncoded).toUtf8(), QCryptographicHash::Sha256).toHex());
        m_busy = false;
        execute(QStringLiteral("ImportSubscription"),
                {id, url.host().left(96), QString::fromUtf8(body)});
    });
}

void VpnClient::activate(const QString &id)
{
    // The disabled QML buttons are not a security boundary; enforce here too.
    if (m_running || transitioning()) return;
    execute(QStringLiteral("Activate"), {id});
}
void VpnClient::deactivate()
{
    if (m_busy && !canCancel()) return;
    m_reconnectId.clear();
    m_reconnectActive = false;
    execute(QStringLiteral("Deactivate"), {});
}
void VpnClient::reconnect()
{
    if (m_busy || !m_running || m_activeId.isEmpty()) return;
    m_reconnectId = m_activeId;
    m_reconnectActive = true;
    execute(QStringLiteral("Deactivate"), {});
}
void VpnClient::removeProfile(const QString &id) { execute(QStringLiteral("Remove"), {id}); }
void VpnClient::removeSubscription(const QString &sourceId)
{
    execute(QStringLiteral("RemoveSubscription"), {sourceId});
}
void VpnClient::probeNow() { execute(QStringLiteral("ProbeNow"), {}); }
void VpnClient::clearError()
{
    m_actionError.clear();
    m_error.clear();
    emit changed();
}

void VpnClient::setTunMode(bool enabled)
{
    if (m_useTun == enabled) return;
    execute(QStringLiteral("SetTunMode"), {enabled});
}

// Opt-in only: direct HTTPS may bypass a broken TUN and expose the public IP
// to the test endpoint. Never send this request automatically.
void VpnClient::testSystemNetwork()
{
    if (!m_running || !m_verified || !m_useTun || m_systemReply) return;
    checkSystemNetwork();
}

void VpnClient::openProxySettings()
{
    // Native KDE session UI. The daemon never edits a user's proxy settings.
    if (!QProcess::startDetached(QStringLiteral("/usr/bin/kcmshell6"), {QStringLiteral("kcm_proxy")}))
        failAction(QStringLiteral("Не удалось открыть штатные настройки прокси KDE."));
}

void VpnClient::setRoutingPolicy(const QString &mode, const QVariantList &rules)
{
    execute(QStringLiteral("SetRoutingPolicy"), {QString::fromUtf8(QJsonDocument(QJsonObject{
        {QStringLiteral("mode"), mode}, {QStringLiteral("rules"), QJsonArray::fromVariantList(rules)}}).toJson(QJsonDocument::Compact))});
}

void VpnClient::setIpv4OnlyDns(bool enabled)
{
    if (m_ipv4OnlyDns == enabled) return;
    execute(QStringLiteral("SetIpv4OnlyDns"), {enabled});
}
