#include "routing.h"
#include <QHostAddress>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

bool ResourceRule::isDomain() const
{
    QHostAddress ip;
    return !address.contains(QLatin1Char('/')) && !ip.setAddress(address);
}
QJsonObject ResourceRule::json() const
{
    return {{"address", address}, {"comment", comment}, {"enabled", enabled}};
}
QJsonObject RoutingPolicy::json() const
{
    QJsonArray list;
    for (const auto &rule : rules) list.append(rule.json());
    return {{"mode", selectedOnly ? "selected" : "all"}, {"rules", list}};
}
QStringList RoutingPolicy::domains() const
{
    QStringList result;
    for (const auto &rule : rules) if (rule.enabled && rule.isDomain()) result.append(rule.address);
    return result;
}
QStringList RoutingPolicy::networks() const
{
    QStringList result;
    for (const auto &rule : rules) {
        if (!rule.enabled || rule.isDomain()) continue;
        QString network = rule.address;
        if (!network.contains(QLatin1Char('/'))) {
            const QHostAddress ip(network);
            network += ip.protocol() == QAbstractSocket::IPv4Protocol ? QLatin1String("/32") : QLatin1String("/128");
        }
        result.append(network);
    }
    return result;
}
std::optional<RoutingPolicy> RoutingPolicy::parse(const QJsonObject &object, QString *error)
{
    auto fail = [error](const QString &message) -> std::optional<RoutingPolicy> {
        if (error) *error = message;
        return std::nullopt;
    };
    const auto mode = object.value("mode");
    if (!mode.isString() || (mode != "all" && mode != "selected") || !object.value("rules").isArray())
        return fail(QStringLiteral("Некорректный режим маршрутизации."));
    const auto list = object.value("rules").toArray();
    if (list.size() > 256) return fail(QStringLiteral("Можно добавить не более 256 ресурсов."));
    RoutingPolicy policy;
    policy.selectedOnly = mode == "selected";
    QSet<QString> seen;
    static const QRegularExpression label(QStringLiteral("^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?$"));
    static const QRegularExpression numeric(QStringLiteral("^[0-9.]+$"));
    for (const auto &value : list) {
        if (!value.isObject()) return fail(QStringLiteral("Некорректная запись ресурса."));
        const auto row = value.toObject();
        if (!row.value("address").isString() || !row.value("enabled").isBool() || !row.value("comment").isString())
            return fail(QStringLiteral("У ресурса нужны адрес, комментарий и признак включения."));
        QString address = row.value("address").toString().trimmed();
        QString comment = row.value("comment").toString().trimmed();
        if (address.isEmpty() || address.size() > 253 || comment.size() > 120 || comment.contains(QChar::Null))
            return fail(QStringLiteral("Адрес слишком длинный или пустой; комментарий — до 120 символов."));
        if (address.contains(QLatin1Char('%'))) return fail(QStringLiteral("Адрес с зоной интерфейса не поддерживается."));
        if (address.contains(QLatin1Char('/'))) {
            const auto subnet = QHostAddress::parseSubnet(address);
            if (subnet.second < 0) return fail(QStringLiteral("Нужен домен, IP-адрес или подсеть CIDR, без URL и пути."));
            address = subnet.first.toString() + QLatin1Char('/') + QString::number(subnet.second);
        } else {
            QHostAddress ip;
            if (ip.setAddress(address)) {
                address = ip.toString();
            } else {
                if (address.startsWith(QLatin1String("*."))) address.remove(0, 2);
                if (address.endsWith(QLatin1Char('.'))) address.chop(1);
                address = QString::fromLatin1(QUrl::toAce(address)).toLower();
                if (address.isEmpty() || address.size() > 253 || numeric.match(address).hasMatch()) return fail(QStringLiteral("Некорректный адрес ресурса."));
                for (const auto &part : address.split(QLatin1Char('.')))
                    if (!label.match(part).hasMatch()) return fail(QStringLiteral("Нужен домен без протокола, порта и пути."));
            }
        }
        if (seen.contains(address)) return fail(QStringLiteral("Такой ресурс уже есть в списке."));
        seen.insert(address);
        policy.rules.append({address, comment, row.value("enabled").toBool()});
    }
    return policy;
}

namespace {
QJsonArray array(const QStringList &values) { return QJsonArray::fromStringList(values); }
QJsonArray domainPatterns(const RoutingPolicy &policy)
{
    QJsonArray result;
    for (QString domain : policy.domains()) {
        domain.replace(QLatin1String("."), QLatin1String("\\."));
        result.append(QStringLiteral("(?i)(^|\\.)") + domain + QLatin1Char('$'));
    }
    return result;
}
const QJsonArray fakeRanges{QStringLiteral("198.18.0.0/15"), QStringLiteral("2001:2::/48")};
}

void applyResourceRouting(QJsonObject &config, const RoutingPolicy &policy, bool useTun,
                          bool ipv4OnlyDns, bool xray)
{
    if (!policy.selectedOnly) return; // Legacy/full mode keeps its exact existing configuration.
    const auto domains = policy.domains();
    const auto networks = policy.networks();
    if (!xray) {
        auto dns = config.value("dns").toObject();
        auto servers = dns.value("servers").toArray();
        servers.append(QJsonObject{{"type", "https"}, {"tag", "direct-dns"}, {"server", "1.0.0.1"},
            {"tls", QJsonObject{{"enabled", true}, {"server_name", "cloudflare-dns.com"}}}});
        QJsonArray dnsRules;
        if (!domains.isEmpty()) {
            servers.append(QJsonObject{{"type", "fakeip"}, {"tag", "selected-fakeip"},
                {"inet4_range", "198.18.0.0/15"}, {"inet6_range", "2001:2::/48"}});
            dnsRules.append(QJsonObject{{"domain_regex", domainPatterns(policy)},
                {"query_type", QJsonArray{"A", "AAAA"}}, {"action", "route"},
                {"server", "selected-fakeip"}, {"rewrite_ttl", 1}});
            // Non-address DNS records for selected domains also stay inside the VPN.
            dnsRules.append(QJsonObject{{"domain_regex", domainPatterns(policy)},
                {"action", "route"}, {"server", "remote"}});
        }
        dns.remove("strategy"); // IPv4 compatibility applies to VPN targets, not unrelated direct sites.
        dns.insert("servers", servers); dns.insert("rules", dnsRules); dns.insert("final", "direct-dns");
        config.insert("dns", dns);
        QJsonArray rules;
        {
            if (ipv4OnlyDns) rules.append(QJsonObject{{"inbound", QJsonArray{"health-in"}},
                {"action", "resolve"}, {"server", "remote"}, {"strategy", "ipv4_only"}});
            rules.append(QJsonObject{{"inbound", QJsonArray{"health-in"}}, {"action", "route"}, {"outbound", "proxy"}});
        }
        if (!domains.isEmpty()) {
            QJsonObject resolve{{"domain_regex", domainPatterns(policy)}, {"action", "resolve"}, {"server", "remote"}};
            if (ipv4OnlyDns) resolve.insert("strategy", "ipv4_only");
            rules.append(resolve);
            rules.append(QJsonObject{{"domain_regex", domainPatterns(policy)}, {"action", "route"}, {"outbound", "proxy"}});
        }
        // Stale synthetic DNS answers must fail, never escape through the direct default.
        rules.append(QJsonObject{{"ip_cidr", fakeRanges}, {"action", "reject"}});
        if (!networks.isEmpty()) {
            rules.append(QJsonObject{{"action", "resolve"}, {"server", "direct-dns"}});
            rules.append(QJsonObject{{"ip_cidr", array(networks)}, {"action", "route"}, {"outbound", "proxy"}});
        }
        auto route = config.value("route").toObject();
        route.insert("rules", rules); route.insert("final", "direct");
        route.insert("default_domain_resolver", "direct-dns");
        config.insert("route", route);
        return;
    }

    QJsonArray names;
    for (const auto &domain : domains) names.append(QStringLiteral("domain:") + domain);
    QJsonArray dnsServers{QStringLiteral("https+local://1.0.0.1/dns-query")};
    if (!names.isEmpty()) {
        dnsServers.prepend(QJsonObject{{"address", "fakedns"}, {"domains", names}, {"skipFallback", true}});
        config.insert("fakedns", QJsonArray{
            QJsonObject{{"ipPool", "198.18.0.0/15"}, {"poolSize", 65535}},
            QJsonObject{{"ipPool", "2001:2::/48"}, {"poolSize", 65535}}});
    }
    config.insert("dns", QJsonObject{{"servers", dnsServers}, {"disableFallbackIfMatch", true}, {"tag", "routing-dns"}});
    auto inbounds = config.value("inbounds").toArray();
    for (qsizetype i = 0; i < inbounds.size(); ++i) {
        auto inbound = inbounds[i].toObject();
        if (inbound.value("tag") != "health-in" && !names.isEmpty())
            inbound.insert("sniffing", QJsonObject{{"enabled", true}, {"destOverride", QJsonArray{"fakedns"}}, {"metadataOnly", true}});
        if (inbound.value("tag") == "tun-in") {
            auto settings = inbound.value("settings").toObject();
            settings.insert("autoSystemDnsToGateway", true);
            inbound.insert("settings", settings);
        }
        inbounds[i] = inbound;
    }
    config.insert("inbounds", inbounds);
    auto outbounds = config.value("outbounds").toArray();
    auto direct = outbounds[1].toObject();
    direct.insert("streamSettings", QJsonObject{{"sockopt", QJsonObject{{"domainStrategy", "UseIP"}}}});
    const QJsonObject proxy = outbounds[0].toObject();
    outbounds[0] = direct;
    outbounds[1] = proxy; // Xray defaults to its first outbound; split must default direct.
    outbounds.append(QJsonObject{{"tag", "routing-dns-out"}, {"protocol", "dns"}});
    outbounds.append(QJsonObject{{"tag", "unmapped-fake"}, {"protocol", "blackhole"}});
    config.insert("outbounds", outbounds);
    QJsonArray rules{
        QJsonObject{{"type", "field"}, {"inboundTag", QJsonArray{"health-in"}}, {"outboundTag", "proxy"}},
        QJsonObject{{"type", "field"}, {"inboundTag", QJsonArray{"tun-in"}}, {"port", "53"}, {"outboundTag", "routing-dns-out"}},
        QJsonObject{{"type", "field"}, {"inboundTag", QJsonArray{"routing-dns"}}, {"outboundTag", "direct"}}};
    if (!names.isEmpty()) rules.append(QJsonObject{{"type", "field"}, {"domain", names}, {"outboundTag", "proxy"}});
    rules.append(QJsonObject{{"type", "field"}, {"ip", fakeRanges}, {"outboundTag", "unmapped-fake"}});
    if (!networks.isEmpty()) rules.append(QJsonObject{{"type", "field"}, {"ip", array(networks)}, {"outboundTag", "proxy"}});
    rules.append(QJsonObject{{"type", "field"}, {"network", "tcp,udp"}, {"outboundTag", "direct"}});
    config.insert("routing", QJsonObject{{"domainStrategy", networks.isEmpty() ? "AsIs" : "IPOnDemand"}, {"rules", rules}});
}
