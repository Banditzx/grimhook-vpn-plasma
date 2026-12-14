#pragma once

#include "profile.h"

#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusError>
#include <QSet>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QTimer>
#include <QVector>

class QNetworkReply;

// C++ dependency injection for offline tests; never configurable over D-Bus.
struct ManagerOptions {
    QString profilesPath = QStringLiteral("/var/lib/cachyvpn/profiles.json");
    QString settingsPath = QStringLiteral("/var/lib/cachyvpn/settings.json");
    QString nextConfig = QStringLiteral("/run/cachyvpn/singbox.next.json");
    QString currentConfig = QStringLiteral("/run/cachyvpn/singbox.json");
    QString singBox = QStringLiteral("/usr/bin/sing-box");
    QString xray = QStringLiteral("/usr/bin/xray");
    QString pkcheck = QStringLiteral("/usr/bin/pkcheck");
    QString otherTun = QStringLiteral("/sys/class/net/neko-tun");
    bool enableProbes = true;
    int authorizationTimeoutMs = 90000;
};

// Privileged system-bus endpoint. No credential-bearing profile contents are
// returned by any read-only method.
class Manager : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.cachyvpn.Manager1")
public:
    explicit Manager(QObject *parent = nullptr, ManagerOptions options = {});

public slots:
    QString ProfilesJson();
    QString SourcesJson();
    QString StatusJson();
    QString ImportUrl(const QString &url);
    QString ImportSubscription(const QString &sourceId, const QString &sourceName, const QString &payload);
    bool Activate(const QString &id);
    bool Deactivate();
    bool Remove(const QString &id);
    bool RemoveSubscription(const QString &sourceId);
    bool ProbeNow();
    bool SetTunMode(bool enabled);
    bool SetIpv4OnlyDns(bool enabled);
    bool SetRoutingPolicy(const QString &json);

signals:
    void Changed();

private:
    bool authorize(const char *actionId);
    void loadProfiles();
    void loadSettings();
    bool saveProfiles();
    bool saveSettings();
    bool stopCore();
    bool writeJson(const QString &path, const QJsonObject &object);
    void startValidatedCore();
    QVariant dispatchAuthorized(const QDBusMessage &request);
    void sendErrorReply(QDBusError::ErrorType type, const QString &text);
    void finishStop();
    void failed(const QString &message);
    void startProbe();
    void startProbeWithIndex(int index);
    void cancelProbe();

    ManagerOptions m_options;
    QVector<Profile> m_profiles;
    QProcess m_core;
    QProcess m_validator;
    QTimer m_stopTimer;
    QTimer m_validationTimer;
    QTimer m_startTimer;
    QSet<QProcess *> m_authorizations;
    bool m_dispatching = false;
    bool m_dispatchFailed = false;
    QDBusMessage m_dispatchRequest;
    QNetworkAccessManager m_xrayProbeNetwork;
    QElapsedTimer m_probeClock;
    QTimer m_probeTimer;
    QPointer<QNetworkReply> m_probeReply;
    QString m_activeId;
    QString m_activeEngine;
    QString m_apiSecret;
    QString m_state = QStringLiteral("stopped");
    QString m_error;
    QString m_coreDiagnostic;
    QString m_lastChecked;
    int m_latencyMs = -1;
    bool m_useTun = true;
    bool m_ipv4OnlyDns = true;
    RoutingPolicy m_routing;
    bool m_profileStorageHealthy = true;
    bool m_settingsHealthy = true;
    quint64 m_generation = 0;
    bool m_stopping = false;
};
