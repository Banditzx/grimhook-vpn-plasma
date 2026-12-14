#pragma once

#include <QDBusMessage>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

class QNetworkReply;

class VpnClient : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool verified READ verified NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool canCancel READ canCancel NOTIFY changed)
    Q_PROPERTY(bool transitioning READ transitioning NOTIFY changed)
    Q_PROPERTY(int latencyMs READ latencyMs NOTIFY changed)
    Q_PROPERTY(QString lastChecked READ lastChecked NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString activeId READ activeId NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY changed)
    Q_PROPERTY(QVariantList manualProfiles READ manualProfiles NOTIFY changed)
    Q_PROPERTY(QVariantList subscriptions READ subscriptions NOTIFY changed)
    Q_PROPERTY(QVariantList protocols READ protocols NOTIFY changed)
    Q_PROPERTY(QString importSummary READ importSummary NOTIFY changed)
    Q_PROPERTY(bool useTun READ useTun NOTIFY changed)
    Q_PROPERTY(QString routingMode READ routingMode NOTIFY changed)
    Q_PROPERTY(QVariantList routingRules READ routingRules NOTIFY changed)
    Q_PROPERTY(bool ipv4OnlyDns READ ipv4OnlyDns NOTIFY changed)
    Q_PROPERTY(QString systemReachability READ systemReachability NOTIFY changed)
    Q_PROPERTY(bool tunPresent READ tunPresent NOTIFY changed)
    Q_PROPERTY(QString engine READ engine NOTIFY changed)

public:
    explicit VpnClient(QObject *parent = nullptr);
    bool initialized() const { return m_initialized; }
    bool reconnecting() const { return m_reconnectActive; }
    bool available() const { return m_available; }
    bool running() const { return m_running; }
    bool verified() const { return m_verified; }
    bool busy() const { return m_busy; }
    bool canCancel() const { return m_busy && m_pendingMethod == "Activate"; }
    bool transitioning() const { return m_state == "validating" || m_state == "starting" || m_state == "stopping"; }
    int latencyMs() const { return m_latencyMs; }
    QString lastChecked() const { return m_lastChecked; }
    QString state() const { return m_state; }
    QString activeId() const { return m_activeId; }
    QString error() const { return m_error; }
    QVariantList profiles() const { return m_profiles; }
    QVariantList manualProfiles() const;
    QVariantList subscriptions() const { return m_subscriptions; }
    QVariantList protocols() const;
    QString importSummary() const { return m_importSummary; }
    bool useTun() const { return m_useTun; }
    QString routingMode() const { return m_routingMode; }
    QVariantList routingRules() const { return m_routingRules; }
    bool ipv4OnlyDns() const { return m_ipv4OnlyDns; }
    QString systemReachability() const { return m_systemReachability; }
    bool tunPresent() const { return m_tunPresent; }
    QString engine() const { return m_engine; }

public slots:
    void refresh();

public:
    Q_INVOKABLE void importLink(const QString &link);
    Q_INVOKABLE void importSubscription(const QString &url);
    Q_INVOKABLE void activate(const QString &id);
    Q_INVOKABLE void deactivate();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void removeProfile(const QString &id);
    Q_INVOKABLE void removeSubscription(const QString &sourceId);
    Q_INVOKABLE void probeNow();
    Q_INVOKABLE void clearError();
    Q_INVOKABLE void testSystemNetwork();
    Q_INVOKABLE void setTunMode(bool enabled);
    Q_INVOKABLE void setRoutingPolicy(const QString &mode, const QVariantList &rules);
    Q_INVOKABLE void setIpv4OnlyDns(bool enabled);
    Q_INVOKABLE void openProxySettings();

signals:
    void changed();
    void importSucceeded();
    void subscriptionImported();
    void routingPolicySaved();

private:
    void execute(const QString &method, const QVariantList &args);
    void failAction(const QString &text);
    void checkSystemNetwork();
    void resetSystemNetwork();
    QDBusMessage readRequest(const QString &method) const;
    int m_refreshPending = 0;
    bool m_refreshAgain = false;
    QNetworkAccessManager m_network;
    QNetworkAccessManager m_systemNetwork;
    QPointer<QNetworkReply> m_systemReply;
    QTimer m_timer;
    QVariantList m_profiles;
    QVariantList m_subscriptions;
    QString m_activeId;
    QString m_reconnectId;
    QString m_pendingMethod;
    quint64 m_actionSerial = 0;
    QString m_engine;
    QString m_state = QStringLiteral("stopped");
    QString m_error;
    QString m_actionError;
    QString m_lastChecked;
    QString m_importSummary;
    int m_latencyMs = -1;
    bool m_running = false;
    bool m_available = false;
    bool m_initialized = false;
    bool m_reconnectActive = false;
    bool m_verified = false;
    bool m_busy = false;
    quint64 m_serial = 0;
    qint64 m_lastSystemCheck = 0;
    QString m_systemReachability = QStringLiteral("unknown");
    bool m_useTun = true;
    bool m_ipv4OnlyDns = true;
    QString m_routingMode = QStringLiteral("all");
    QVariantList m_routingRules;
    bool m_tunPresent = false;
};
