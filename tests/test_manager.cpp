#include "manager.h"
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <cstdio>

namespace {
int errors = 0;
void check(bool value, const char *label) {
    std::printf("%s: %s\n", value ? "PASS" : "FAIL", label);
    if (!value) ++errors;
}
void write(const QString &path, const QByteArray &data, bool executable = false) {
    QFile f(path); if (!f.open(QIODevice::WriteOnly)) std::abort();
    f.write(data); f.close();
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | (executable ? QFile::ExeOwner : QFile::Permissions{}));
}
QDBusMessage call(const QString &method, QVariantList args = {}) {
    auto message = QDBusMessage::createMethodCall("org.cachyvpn.Manager1", "/org/cachyvpn/Manager1",
                                                "org.cachyvpn.Manager1", method);
    message.setArguments(args);
    return QDBusConnection::systemBus().call(message, QDBus::Block, 15000);
}
QJsonObject status() {
    const auto reply = call("StatusJson");
    return reply.arguments().isEmpty() ? QJsonObject() :
        QJsonDocument::fromJson(reply.arguments()[0].toString().toUtf8()).object();
}
bool waitState(const QString &wanted, int ms = 3000) {
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < ms) {
        if (status().value("state").toString() == wanted) return true;
        QThread::msleep(20);
    }
    return false;
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().contains("--serve")) {
        const QString dir = app.arguments().last();
        ManagerOptions options;
        options.profilesPath = dir + "/profiles.json";
        options.settingsPath = dir + "/settings.json";
        options.nextConfig = dir + "/next.json";
        options.currentConfig = dir + "/current.json";
        options.singBox = options.xray = dir + "/fake-core";
        options.pkcheck = dir + "/fake-auth";
        options.otherTun = dir + "/conflict";
        options.enableProbes = false;
        options.authorizationTimeoutMs = 1000;
        Manager manager(nullptr, options);
        auto bus = QDBusConnection::systemBus();
        if (!bus.registerService("org.cachyvpn.Manager1") ||
            !bus.registerObject("/org/cachyvpn/Manager1", &manager,
                QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals)) return 3;
        return app.exec();
    }
    QTemporaryDir directory;
    const QString dir = directory.path();
    write(dir + "/fake-auth", R"(#!/usr/bin/python3
import pathlib,sys,time
d=pathlib.Path(__file__).parent
manage='org.cachyvpn.manage' in sys.argv
if manage: time.sleep(30 if (d/'slow-auth').exists() else 0.35)
sys.exit(1 if manage and (d/'deny').exists() else 0)
)", true);
    write(dir + "/fake-core", R"(#!/usr/bin/python3
import pathlib,sys,time,signal,os
d=pathlib.Path(__file__).parent
if 'check' in sys.argv or '-test' in sys.argv:
    if (d/'slow').exists(): time.sleep(30)
    sys.exit(1 if (d/'reject').exists() else 0)
if (d/'crash').exists(): sys.exit(7)
(d/'core-pid').write_text(str(os.getpid()))
signal.signal(signal.SIGTERM, signal.SIG_IGN if (d/'stubborn').exists() else lambda *_:sys.exit(0))
while True: time.sleep(0.05)
)", true);
    QProcess server;
    server.start(app.applicationFilePath(), {"--serve", dir});
    check(server.waitForStarted(2000), "test daemon starts on isolated bus");
    QElapsedTimer ready; ready.start();
    while (ready.elapsed() < 3000 && !QDBusConnection::systemBus().interface()->isServiceRegistered("org.cachyvpn.Manager1"))
        QThread::msleep(20);
    check(status().value("state") == "stopped", "initial state stopped");
    check(status().value("ipv4OnlyDns").toBool(), "IPv4 compatibility is the default for new/legacy settings");
    check(call("SetIpv4OnlyDns", {false}).type() != QDBusMessage::ErrorMessage,
          "DNS policy can change while disconnected");
    write(dir + "/deny", "1");
    check(call("SetTunMode", {false}).type() == QDBusMessage::ErrorMessage, "authorization denial is a D-Bus error");
    check(status().value("useTun").toBool(), "denied mutation leaves settings intact");
    check(call("SetRoutingPolicy", {"{\"mode\":\"selected\",\"rules\":[]}"}).type() == QDBusMessage::ErrorMessage,
          "unauthorized routing mutation is rejected");
    check(status().value("routingMode") == "all", "denied routing mutation keeps full mode");
    QFile::remove(dir + "/deny");
    auto mutation = QDBusMessage::createMethodCall("org.cachyvpn.Manager1", "/org/cachyvpn/Manager1", "org.cachyvpn.Manager1", "SetTunMode");
    mutation.setArguments({false});
    QDBusPendingCallWatcher pending(QDBusConnection::systemBus().asyncCall(mutation, 5000));
    QElapsedTimer responsive; responsive.start();
    const auto duringAuth = status();
    check(!duringAuth.isEmpty() && responsive.elapsed() < 300 && !pending.isFinished(), "status responds while Polkit is pending");
    pending.waitForFinished();
    check(!QDBusPendingReply<bool>(pending).isError() && !status().value("useTun").toBool(), "authorized setting persisted");
    write(dir + "/slow-auth", "1");
    check(call("SetTunMode", {true}).type() == QDBusMessage::ErrorMessage, "authorization deadline kills hung Polkit helper");
    check(!status().value("useTun").toBool(), "authorization timeout leaves settings unchanged");
    QFile::remove(dir + "/slow-auth");
    const QString uri = "trojan://synthetic-password@vpn.example.org:443?security=tls#Synthetic";
    const auto imported = call("ImportUrl", {uri});
    const QString id = imported.arguments().value(0).toString();
    check(!id.isEmpty(), "synthetic node imported");
    check(call("Activate", {"unknown"}).type() == QDBusMessage::ErrorMessage, "unknown server returns error");
    auto pendingStart = QDBusMessage::createMethodCall("org.cachyvpn.Manager1", "/org/cachyvpn/Manager1", "org.cachyvpn.Manager1", "Activate");
    pendingStart.setArguments({id});
    QDBusPendingCallWatcher starting(QDBusConnection::systemBus().asyncCall(pendingStart, 5000));
    call("Deactivate");
    starting.waitForFinished();
    check(QDBusPendingReply<bool>(starting).isError() && waitState("stopped"), "cancel pending Polkit start cannot launch later");
    check(call("Activate", {id}).type() != QDBusMessage::ErrorMessage && waitState("running"), "validation then launch reaches running");
    check(!status().value("verified").toBool(), "process launch never means verified VPN");
    check(call("SetIpv4OnlyDns", {true}).type() == QDBusMessage::ErrorMessage,
          "DNS policy cannot change during connection");
    check(call("SetTunMode", {true}).type() == QDBusMessage::ErrorMessage, "mode cannot change during connection");
    check(call("Remove", {id}).type() == QDBusMessage::ErrorMessage, "cannot delete active node");
    call("Deactivate"); check(waitState("stopped"), "graceful asynchronous stop");
    check(!QFile::exists(dir + "/current.json"), "stop removes runtime credentials");
    call("SetIpv4OnlyDns", {true});
    call("Activate", {id});
    check(waitState("running"), "IPv4 compatibility launch reaches running");
    QFile compatibilityConfig(dir + "/current.json");
    check(compatibilityConfig.open(QIODevice::ReadOnly), "compatibility config is readable");
    const auto dnsConfig = QJsonDocument::fromJson(compatibilityConfig.readAll()).object().value("dns").toObject();
    compatibilityConfig.close();
    check(dnsConfig.value("strategy") == "ipv4_only", "manager applies persisted DNS policy to generated core config");
    call("Deactivate"); check(waitState("stopped"), "compatibility connection stops");
    call("SetIpv4OnlyDns", {false});
    const QString splitPolicy = QString::fromUtf8(QJsonDocument(QJsonObject{{"mode", "selected"}, {"rules", QJsonArray{
        QJsonObject{{"address", "Example.COM"}, {"comment", "Synthetic"}, {"enabled", true}}}}}).toJson());
    check(status().value("routingMode") == "all", "legacy settings retain full routing");
    check(call("SetRoutingPolicy", {splitPolicy}).type() != QDBusMessage::ErrorMessage, "split policy saves while disconnected");
    check(status().value("useTun").toBool() && status().value("routingMode") == "selected", "routing selection enables TUN without starting VPN");
    check(!status().value("running").toBool(), "saving policy does not connect");
    check(call("SetRoutingPolicy", {"{bad-json"}).type() == QDBusMessage::ErrorMessage, "invalid policy rejected");
    check(status().value("routingMode") == "selected", "invalid policy leaves previous settings intact");
    call("Activate", {id}); check(waitState("running"), "selected mode launches through normal validator");
    QFile splitConfig(dir + "/current.json"); check(splitConfig.open(QIODevice::ReadOnly), "split config is readable");
    check(QJsonDocument::fromJson(splitConfig.readAll()).object().value("route").toObject().value("final") == "direct", "manager passes split policy to factory"); splitConfig.close();
    check(call("SetRoutingPolicy", {"{\"mode\":\"all\",\"rules\":[]}"}).type() == QDBusMessage::ErrorMessage, "running policy cannot change");
    call("Deactivate"); check(waitState("stopped"), "selected connection stops");
    write(dir + "/reject", "1"); call("Activate", {id});
    check(waitState("error"), "invalid core config reaches error");
    check(!status().value("running").toBool(), "validation failure never starts core");
    QFile::remove(dir + "/reject");
    write(dir + "/slow", "1"); call("Activate", {id});
    check(status().value("state") == "validating", "slow validation visible");
    responsive.restart(); status();
    check(responsive.elapsed() < 300, "daemon remains responsive during validation");
    call("Deactivate"); check(waitState("stopped"), "cancel terminates validator");
    check(!QFile::exists(dir + "/next.json"), "cancel removes candidate credentials");
    call("Activate", {id});
    check(waitState("error", 12000), "validation deadline terminates hung process");
    QFile::remove(dir + "/slow");
    write(dir + "/crash", "1"); call("Activate", {id});
    check(waitState("error"), "unexpected core exit produces error");
    check(status().value("activeId").toString().isEmpty(), "crash clears active identity");
    QFile::remove(dir + "/crash");
    write(dir + "/stubborn", "1"); call("Activate", {id});
    check(waitState("running"), "stubborn core starts");
    QThread::msleep(100);
    call("Deactivate"); check(waitState("stopped", 6000), "TERM-ignoring core is killed on deadline");
    QFile::remove(dir + "/stubborn");
    call("SetTunMode", {true}); write(dir + "/conflict", "1");
    check(call("Activate", {id}).type() == QDBusMessage::ErrorMessage, "NekoBox conflict prevents TUN start");
    QFile::remove(dir + "/conflict");
    const QString source(64, 'a');
    check(call("ImportSubscription", {source, "synthetic.example", uri}).type() != QDBusMessage::ErrorMessage, "subscription imported");
    check(call("ImportSubscription", {source, "synthetic.example", uri}).type() != QDBusMessage::ErrorMessage, "subscription updated");
    const auto profiles = call("ProfilesJson");
    const auto list = QJsonDocument::fromJson(profiles.arguments().value(0).toString().toUtf8()).array();
    check(list.size() == 2, "repeated subscription import does not accumulate nodes");
    check(call("RemoveSubscription", {source}).type() != QDBusMessage::ErrorMessage, "subscription removed");
    server.kill(); server.waitForFinished(2000);
    server.start(app.applicationFilePath(), {"--serve", dir}); server.waitForStarted(2000);
    QThread::msleep(150);
    check(status().value("useTun").toBool(), "TUN setting survives daemon restart");
    check(!status().value("ipv4OnlyDns").toBool(), "DNS policy survives daemon restart");
    check(status().value("routingMode") == "selected" &&
          status().value("routingRules").toArray().first().toObject().value("address") == "example.com", "normalized resource rules survive restart");
    check(QJsonDocument::fromJson(call("ProfilesJson").arguments().value(0).toString().toUtf8()).array().size() == 1,
          "profiles survive daemon restart");
    server.kill(); server.waitForFinished(2000);
    const QByteArray corrupt = "not-json-synthetic-data";
    write(dir + "/profiles.json", corrupt);
    server.start(app.applicationFilePath(), {"--serve", dir}); server.waitForStarted(2000);
    QThread::msleep(150);
    check(waitState("error"), "corrupt profile storage is reported");
    check(call("ImportUrl", {uri}).type() == QDBusMessage::ErrorMessage, "corrupt storage cannot be overwritten by import");
    QFile damaged(dir + "/profiles.json");
    check(damaged.open(QIODevice::ReadOnly), "corrupt storage remains readable for recovery");
    check(damaged.readAll() == corrupt, "original corrupt storage remains intact"); damaged.close();
    server.kill(); server.waitForFinished(2000);
    write(dir + "/profiles.json", "[]"); write(dir + "/settings.json", "{}");
    server.start(app.applicationFilePath(), {"--serve", dir}); server.waitForStarted(2000);
    QThread::msleep(150);
    check(waitState("error"), "corrupt settings do not silently default to TUN");
    const auto newId = call("ImportUrl", {uri}).arguments().value(0).toString();
    check(call("Activate", {newId}).type() == QDBusMessage::ErrorMessage, "invalid network settings prevent connection");
    check(call("SetRoutingPolicy", {splitPolicy}).type() == QDBusMessage::ErrorMessage,
          "unhealthy storage prevents routing save");
    check(status().value("routingMode") == "all", "failed routing save rolls memory back");
    QFile invalidSettingsFile(dir + "/settings.json");
    check(invalidSettingsFile.open(QIODevice::ReadOnly), "invalid settings remain readable");
    check(invalidSettingsFile.readAll() == "{}", "failed routing save preserves original settings bytes");
    invalidSettingsFile.close();
    server.kill(); server.waitForFinished(2000);
    write(dir + "/settings.json", "{\"useTun\":true,\"routing\":{\"mode\":\"bad\",\"rules\":[]}}");
    server.start(app.applicationFilePath(), {"--serve", dir}); server.waitForStarted(2000);
    QThread::msleep(150);
    check(waitState("error"), "corrupt routing policy never silently falls back to full/direct mode");
    server.kill(); server.waitForFinished(2000);
    return errors ? 1 : 0;
}
