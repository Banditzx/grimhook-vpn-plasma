#include "bridge.h"
#include <QCoreApplication>
#include <QDBusConnection>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("grimhook-vpn-client"));
    app.setApplicationVersion(QStringLiteral(GRIMHOOK_VERSION));
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) return 2;
    ClientBridge bridge;
    if (!bus.registerObject(QStringLiteral("/org/grimhook/VpnClient1"), &bridge,
                            QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals)) return 3;
    if (!bus.registerService(QStringLiteral("org.grimhook.VpnClient1"))) return 2;
    return app.exec();
}
