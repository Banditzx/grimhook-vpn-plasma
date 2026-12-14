#pragma once

#include "routing.h"
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <optional>

struct Profile {
    QString id;
    QString name;
    QString type;
    QString engine = QStringLiteral("singbox"); // XHTTP profiles use the Xray core.
    QString sourceId;   // Stable opaque subscription hash, empty for manual links.
    QString sourceName; // Public hostname only; never the token-bearing URL.
    QString server;
    int port = 0;
    QJsonObject outbound;
    QStringList warnings;

    QJsonObject stored() const;
    QJsonObject publicInfo() const;
    static std::optional<Profile> fromStored(const QJsonObject &object);
};

// Parses a single, percent-encoded VLESS/Trojan/TUIC/Hysteria2 share link.
// Never returns or logs the original credential-bearing URL.
std::optional<Profile> parseShareLink(const QString &link, QString *error);
QJsonObject buildSingBoxConfig(const Profile &profile, bool useTun = true, const QString &clashApiSecret = {}, bool ipv4OnlyDns = false, const RoutingPolicy &routing = {});
QJsonObject buildXrayConfig(const Profile &profile, bool useTun = true, const QString &healthToken = {}, const RoutingPolicy &routing = {});
