#include <QPalette>
#include <QImage>
#include <QApplication>
#include <QQuickWindow>
#include <QTimer>
#include <QAction>
#include <QQmlEngine>
#include <QQmlComponent>
#include <Plasma/Applet>
#include <Plasma/Containment>
#include <Plasma/Corona>
#include <Plasma/PluginLoader>
#include <PlasmaQuick/AppletQuickItem>
#include <cstdio>

class AuditCorona : public Plasma::Corona {
public:
    QRect screenGeometry(uint) const override { return QRect(0, 0, 1280, 1024); }
};

static int qmlErrors = 0;
static void auditMessage(QtMsgType, const QMessageLogContext &, const QString &message)
{
    if (message.contains("/plasmoid/") && (message.contains("Unable to assign") ||
        message.contains("ReferenceError") || message.contains("TypeError") ||
        message.contains("Cannot assign") || message.contains("is not a type"))) {
        ++qmlErrors;
        std::fprintf(stderr, "%s\n", message.toUtf8().constData());
    }
}

int main(int argc, char **argv)
{
    qInstallMessageHandler(auditMessage);
    QApplication app(argc, argv);
    if (argc < 3 || argc > 4 || qEnvironmentVariable("CACHYVPN_UI_FIXTURE") != "1") return 2;
    const QString path = app.arguments()[1];
    AuditCorona corona;
    auto *containment = corona.createContainment("org.kde.desktopcontainment");
    if (!containment) return 2;
    auto *applet = containment->createApplet(path);
    auto *item = PlasmaQuick::AppletQuickItem::itemForApplet(applet);
    if (!item) { std::puts("FAIL: cannot instantiate plasmoid"); return 1; }
    QQuickWindow window;
    window.resize(440, 720);
    window.setColor(app.palette().color(QPalette::Window));
    item->setParentItem(window.contentItem());
    item->setWidth(440); item->setHeight(720);
    item->setPreferredRepresentation(item->fullRepresentation());
    item->setExpanded(true);
    if (!applet->hasConfigurationInterface() || !applet->internalAction("configure")) {
        std::puts("FAIL: native configure action is unavailable"); return 1;
    }
    if (argc == 4) {
        QQmlComponent pageComponent(qmlEngine(item), QUrl::fromLocalFile(path + "/contents/ui/" + app.arguments()[3]));
        auto *page = qobject_cast<QQuickItem *>(pageComponent.create());
        if (!page || pageComponent.isError()) { std::puts("FAIL: configuration page cannot load"); return 1; }
        item->setVisible(false);
        page->setParentItem(window.contentItem());
        page->setWidth(440); page->setHeight(720);
    }
    window.show();
    QTimer::singleShot(1800, &app, [&] {
        auto *full = item->fullRepresentationItem();
        if (!full) { std::puts("FAIL: full representation unavailable"); app.exit(1); return; }
        const auto shot = window.grabWindow();
        const bool ok = qmlErrors == 0 && !shot.isNull() && shot.save(app.arguments()[2]);
        std::printf("%s: plasmoid rendered %dx%d\n", ok ? "PASS" : "FAIL", shot.width(), shot.height());
        app.exit(ok ? 0 : 1);
    });
    return app.exec();
}
