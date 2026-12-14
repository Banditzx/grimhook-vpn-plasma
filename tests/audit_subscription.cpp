#include "profile.h"
#include "subscription.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QDir>
#include <cstdio>

// Local, offline schema audit. Never print nodes, URLs, credentials or core output.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 4) return 2; // payload, private output directory, Xray executable
    QFile input(app.arguments()[1]);
    if (!input.open(QIODevice::ReadOnly) || input.size() > 524288) return 2;
    QString error;
    const auto subscription = parseSubscriptionPayload(input.readAll(), &error);
    if (!subscription) { std::puts("FAIL: subscription parser"); return 1; }
    std::printf("Imported=%lld skipped=%d duplicates=%d\n",
                static_cast<long long>(subscription->profiles.size()), subscription->skipped,
                subscription->duplicates);
    int failures = 0;
    int index = 0;
    for (const auto &profile : subscription->profiles) {
        for (bool tun : {false, true}) {
            const bool xray = profile.engine == "xray";
            const auto config = xray ? buildXrayConfig(profile, tun, "audit-only-token")
                                     : buildSingBoxConfig(profile, tun, "audit-only-token");
            const QString path = QDir(app.arguments()[2]).filePath(QString::number(index++) + ".json");
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly)) return 2;
            file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
            file.write(QJsonDocument(config).toJson());
            file.close();
            QProcess check;
            check.start(xray ? app.arguments()[3] : "/usr/bin/sing-box",
                        xray ? QStringList{"run", "-test", "-config", path}
                             : QStringList{"check", "-c", path});
            const bool done = check.waitForFinished(15000);
            const bool ok = done && check.exitStatus() == QProcess::NormalExit && check.exitCode() == 0;
            // Deliberately discard output, which may contain secrets on validation failure.
            if (!done) { check.kill(); check.waitForFinished(1000); }
            check.readAllStandardError(); check.readAllStandardOutput();
            std::printf("%s %s %s\n", profile.type.toUtf8().constData(), tun ? "tun" : "proxy",
                        ok ? "PASS" : "FAIL");
            if (!ok) ++failures;
        }
    }
    return failures ? 1 : 0;
}
