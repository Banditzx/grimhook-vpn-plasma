#pragma once
#include "vpnclient.h"
#include <QDBusContext>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QObject>
#include <QTimer>

// Per-user session service. All privileged mutations still require the system
// manager's Polkit authorization; no shell, paths or executable names arrive over IPC.
class ClientBridge : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.grimhook.VpnClient1")
public:
    explicit ClientBridge(QObject *parent = nullptr);
public slots:
    QString SnapshotJson();
    QString Dispatch(const QString &requestId, const QString &command, const QString &argumentsJson);
signals:
    void Changed();
private:
    void checkCompletion();
    void complete(bool success, const QString &error = {});
    VpnClient m_client;
    QJsonArray m_completed;
    QString m_requestId;
    QString m_command;
    bool m_dispatching = false;
    QElapsedTimer m_lastAccess;
    QTimer m_idle;
};
