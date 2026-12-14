#include <QDBusConnection>
#include <QDBusMessage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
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
    if (message.contains("/contents/ui/") && (message.contains("Unable to assign") ||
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
    QQuickItem *configurationPage = nullptr;
    if (argc == 4) {
        QQmlComponent pageComponent(qmlEngine(item), QUrl::fromLocalFile(path + "/contents/ui/" + app.arguments()[3]));
        auto *page = qobject_cast<QQuickItem *>(pageComponent.create());
        if (!page || pageComponent.isError()) { std::puts("FAIL: configuration page cannot load"); return 1; }
        configurationPage = page;
        item->setVisible(false);
        page->setParentItem(window.contentItem());
        page->setWidth(440); page->setHeight(720);
    }
    window.show();
    if (configurationPage && qEnvironmentVariable("CACHYVPN_UI_EDITOR_CHECK") == "1") {
        QTimer::singleShot(400, &app, [&] {
            auto *editor = configurationPage->findChild<QObject *>("routingEditor");
            auto *mode = configurationPage->findChild<QObject *>("routingMode");
            auto *save = configurationPage->findChild<QObject *>("routingSaveButton");
            if (!editor || !mode || !save) { ++qmlErrors; return; }
            mode->setProperty("currentIndex", 0);
            bool ok = QMetaObject::invokeMethod(mode, "activated", Q_ARG(int, 0));
            // Exercise the same editor operation used by the address field.
            ok &= QMetaObject::invokeMethod(editor, "updateRow", Q_ARG(QVariant, 0),
                Q_ARG(QVariant, QStringLiteral("address")), Q_ARG(QVariant, QStringLiteral("Saved.Example.Test")));
            ok &= QMetaObject::invokeMethod(editor, "updateRow", Q_ARG(QVariant, 1),
                Q_ARG(QVariant, QStringLiteral("enabled")), Q_ARG(QVariant, true));
            ok &= QMetaObject::invokeMethod(save, "clicked");
            if (!ok) ++qmlErrors;
        });
        QTimer::singleShot(1300, &app, [&] {
            auto request = QDBusMessage::createMethodCall("org.cachyvpn.Manager1", "/org/cachyvpn/Manager1",
                "org.cachyvpn.Manager1", "StatusJson");
            const auto reply = QDBusConnection::systemBus().call(request, QDBus::Block, 1000);
            const auto data = QJsonDocument::fromJson(reply.arguments().value(0).toString().toUtf8()).object();
            const auto rules = data.value("routingRules").toArray();
            const bool ok = data.value("routingMode") == "all" && rules.size() == 2 &&
                rules[0].toObject().value("address") == "saved.example.test" && rules[1].toObject().value("enabled").toBool();
            if (!ok) { ++qmlErrors; std::puts("FAIL: routing editor did not save through D-Bus"); }
        });
    }
    QTimer::singleShot(1800, &app, [&] {
        if (configurationPage && qEnvironmentVariable("CACHYVPN_UI_INSTALLER_CHECK") == "1" &&
            !configurationPage->property("installerDone").toBool()) {
            ++qmlErrors;
            std::puts("FAIL: installer runner did not return the synthetic result");
        }
        auto *full = item->fullRepresentationItem();
        if (!full) { std::puts("FAIL: full representation unavailable"); app.exit(1); return; }
        const auto shot = window.grabWindow();
        const bool ok = qmlErrors == 0 && !shot.isNull() && shot.save(app.arguments()[2]);
        std::printf("%s: plasmoid rendered %dx%d\n", ok ? "PASS" : "FAIL", shot.width(), shot.height());
        app.exit(ok ? 0 : 1);
    });
    return app.exec();
}
