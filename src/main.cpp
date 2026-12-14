#include "manager.h"
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDebug>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("cachyvpn-daemon"));

    if (!QDBusConnection::systemBus().isConnected()) {
        qCritical() << "System D-Bus unavailable";
        return 2;
    }
    if (!QDBusConnection::systemBus().registerService(QStringLiteral("org.cachyvpn.Manager1"))) {
        qCritical() << "Failed to acquire org.cachyvpn.Manager1";
        return 3;
    }
    Manager manager;
    if (!QDBusConnection::systemBus().registerObject(
            QStringLiteral("/org/cachyvpn/Manager1"), &manager,
            QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals)) {
        qCritical() << "Failed to publish manager object";
        return 4;
    }
    return app.exec();
}
