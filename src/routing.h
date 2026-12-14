#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>

struct ResourceRule {
    QString address;
    QString comment;
    bool enabled = true;
    bool isDomain() const;
    QJsonObject json() const;
};

struct RoutingPolicy {
    bool selectedOnly = false;
    QVector<ResourceRule> rules;
    QJsonObject json() const;
    QStringList domains() const;
    QStringList networks() const;
    static std::optional<RoutingPolicy> parse(const QJsonObject &object, QString *error);
};

void applyResourceRouting(QJsonObject &config, const RoutingPolicy &policy, bool useTun,
                          bool ipv4OnlyDns, bool xray);
