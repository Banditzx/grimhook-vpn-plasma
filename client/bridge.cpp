#include "bridge.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

ClientBridge::ClientBridge(QObject *parent) : QObject(parent)
{
    m_lastAccess.start();
    connect(&m_client, &VpnClient::changed, this, [this] {
        if (!m_dispatching) checkCompletion();
        emit Changed();
    });
    connect(&m_idle, &QTimer::timeout, this, [this] {
        // Leaving the bridge does not stop the independent system VPN daemon.
        if (m_lastAccess.elapsed() > 60000 && m_requestId.isEmpty() && !m_client.busy() && !m_client.reconnecting())
            QCoreApplication::quit();
    });
    m_idle.start(15000);
}

QString ClientBridge::SnapshotJson()
{
    m_lastAccess.restart();
    const QJsonObject data{
        {"apiVersion", 1}, {"bridgeVersion", QCoreApplication::applicationVersion()},
        {"initialized", m_client.initialized()}, {"available", m_client.available()},
        {"running", m_client.running()}, {"verified", m_client.verified()}, {"busy", m_client.busy()},
        {"canCancel", m_client.canCancel() || (m_command == "Reconnect" && !m_client.busy())},
        {"transitioning", m_client.transitioning()}, {"latencyMs", m_client.latencyMs()},
        {"lastChecked", m_client.lastChecked()}, {"state", m_client.state()},
        {"activeId", m_client.activeId()}, {"engine", m_client.engine()}, {"error", m_client.error()},
        {"profiles", QJsonArray::fromVariantList(m_client.profiles())},
        {"manualProfiles", QJsonArray::fromVariantList(m_client.manualProfiles())},
        {"subscriptions", QJsonArray::fromVariantList(m_client.subscriptions())},
        {"protocols", QJsonArray::fromVariantList(m_client.protocols())},
        {"importSummary", m_client.importSummary()}, {"useTun", m_client.useTun()},
        {"ipv4OnlyDns", m_client.ipv4OnlyDns()}, {"routingMode", m_client.routingMode()},
        {"routingRules", QJsonArray::fromVariantList(m_client.routingRules())},
        {"tunPresent", m_client.tunPresent()}, {"systemReachability", m_client.systemReachability()},
        {"pendingRequest", m_requestId}, {"completed", m_completed}};
    return QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact));
}

void ClientBridge::complete(bool success, const QString &error)
{
    if (m_requestId.isEmpty()) return;
    m_completed.append(QJsonObject{{"id", m_requestId}, {"command", m_command},
                                   {"success", success}, {"error", error}});
    while (m_completed.size() > 32) m_completed.removeFirst();
    m_requestId.clear(); m_command.clear();
    emit Changed();
}

void ClientBridge::checkCompletion()
{
    if (!m_requestId.isEmpty() && !m_client.busy() && !m_client.reconnecting())
        complete(m_client.error().isEmpty(), m_client.error());
}

QString ClientBridge::Dispatch(const QString &requestId, const QString &command, const QString &argumentsJson)
{
    m_lastAccess.restart();
    auto result = [](bool accepted, const QString &error = {}) {
        return QString::fromUtf8(QJsonDocument(QJsonObject{{"accepted", accepted}, {"error", error}}).toJson(QJsonDocument::Compact));
    };
    static const QRegularExpression idPattern(QStringLiteral("^[A-Za-z0-9_-]{1,96}$"));
    if (!calledFromDBus() || !idPattern.match(requestId).hasMatch() || argumentsJson.size() > 256 * 1024)
        return result(false, QStringLiteral("Некорректный запрос."));
    if (requestId == m_requestId) return result(true);
    for (const auto &item : m_completed) if (item.toObject().value("id") == requestId) return result(true);
    if (!m_client.available()) return result(false, QStringLiteral("Системная служба недоступна."));
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(argumentsJson.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isArray()) return result(false, QStringLiteral("Некорректные параметры."));
    const auto args = doc.array();
    const bool stringArgument = args.size() == 1 && args[0].isString();
    const bool boolArgument = args.size() == 1 && args[0].isBool();
    const bool noArguments = args.isEmpty();
    const bool valid =
        ((command == "Activate" || command == "ImportUrl" || command == "ImportSubscription" || command == "Remove" || command == "RemoveSubscription") && stringArgument) ||
        ((command == "SetTunMode" || command == "SetIpv4OnlyDns") && boolArgument) ||
        ((command == "Deactivate" || command == "Reconnect" || command == "ProbeNow" || command == "OpenProxySettings" || command == "TestSystemNetwork") && noArguments) ||
        (command == "SetRoutingPolicy" && args.size() == 2 && args[0].isString() && args[1].isArray());
    if (!valid) return result(false, QStringLiteral("Неизвестная команда или неверные параметры."));
    const bool cancel = command == "Deactivate" && (m_client.canCancel() || (m_client.reconnecting() && !m_client.busy()));
    if ((!m_requestId.isEmpty() || m_client.busy()) && !cancel)
        return result(false, QStringLiteral("Дождись завершения текущего действия."));
    if (command == "Activate" && (m_client.running() || m_client.transitioning()))
        return result(false, QStringLiteral("Сначала отключи текущее соединение."));
    if (command == "Reconnect" && (!m_client.running() || m_client.activeId().isEmpty()))
        return result(false, QStringLiteral("Нет подключения для повторного запуска."));
    if (cancel) complete(false, QStringLiteral("Операция отменена."));
    m_client.clearError();
    m_requestId = requestId; m_command = command;
    m_dispatching = true; // Immediate changed() emissions must not finish a multi-stage call early.
    if (command == "Activate") m_client.activate(args[0].toString());
    else if (command == "Deactivate") m_client.deactivate();
    else if (command == "Reconnect") m_client.reconnect();
    else if (command == "ImportUrl") m_client.importLink(args[0].toString());
    else if (command == "ImportSubscription") m_client.importSubscription(args[0].toString());
    else if (command == "Remove") m_client.removeProfile(args[0].toString());
    else if (command == "RemoveSubscription") m_client.removeSubscription(args[0].toString());
    else if (command == "ProbeNow") m_client.probeNow();
    else if (command == "SetTunMode") m_client.setTunMode(args[0].toBool());
    else if (command == "SetIpv4OnlyDns") m_client.setIpv4OnlyDns(args[0].toBool());
    else if (command == "SetRoutingPolicy") m_client.setRoutingPolicy(args[0].toString(), args[1].toArray().toVariantList());
    else if (command == "OpenProxySettings") m_client.openProxySettings();
    else if (command == "TestSystemNetwork") m_client.testSystemNetwork();
    m_dispatching = false;
    checkCompletion();
    emit Changed();
    return result(true);
}
