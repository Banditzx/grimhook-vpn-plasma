#include "profile.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QStringList>
#include <QSet>
#include <QUuid>
#include <QUrl>
#include <QUrlQuery>
#include <initializer_list>

namespace {
QString queryValue(const QUrlQuery &query, std::initializer_list<const char *> keys)
{
    for (const char *key : keys) {
        if (query.hasQueryItem(QLatin1String(key)))
            return query.queryItemValue(QLatin1String(key), QUrl::FullyDecoded);
    }
    return {};
}

bool truthy(const QString &value)
{
    return value == QLatin1String("1") || value.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
}

bool uuidValid(const QString &value)
{
    static const QRegularExpression uuidPattern(
        QStringLiteral("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    return uuidPattern.match(value).hasMatch();
}

QJsonObject makeTls(const QUrlQuery &query, const QString &host, bool reality, bool quic = false)
{
    QJsonObject tls{{QStringLiteral("enabled"), true}};
    const QString sni = queryValue(query, {"sni", "peer", "serverName"});
    tls.insert(QStringLiteral("server_name"), sni.isEmpty() ? host : sni);

    if (truthy(queryValue(query, {"allowInsecure", "allow_insecure", "insecure", "skip-cert-verify"})))
        tls.insert(QStringLiteral("insecure"), true);

    const QString ech = queryValue(query, {"ech"});
    if (!ech.isEmpty()) {
        // URI ECH is a Base64 ECHConfigList; sing-box expects PEM, not the URI value.
        const QString pem = QStringLiteral("-----BEGIN ECH CONFIGS-----\n") + ech +
                            QStringLiteral("\n-----END ECH CONFIGS-----\n");
        tls.insert(QStringLiteral("ech"), QJsonObject{
            {QStringLiteral("enabled"), true},
            {QStringLiteral("config"), QJsonArray{pem}}});
    }

    const QString alpnString = queryValue(query, {"alpn"});
    if (!alpnString.isEmpty()) {
        QJsonArray alpn;
        for (const QString &item : alpnString.split(QLatin1Char(','), Qt::SkipEmptyParts))
            alpn.append(item.trimmed());
        if (!alpn.isEmpty()) tls.insert(QStringLiteral("alpn"), alpn);
    }

    const QString fingerprint = queryValue(query, {"fp", "fingerprint"});
    if (!fingerprint.isEmpty() && !quic)
        tls.insert(QStringLiteral("utls"), QJsonObject{{QStringLiteral("enabled"), true},
                                                         {QStringLiteral("fingerprint"), fingerprint}});
    if (reality)
        tls.insert(QStringLiteral("reality"), QJsonObject{
            {QStringLiteral("enabled"), true},
            {QStringLiteral("public_key"), queryValue(query, {"pbk", "publicKey"})},
            {QStringLiteral("short_id"), queryValue(query, {"sid", "shortId"})}});
    return tls;
}

std::optional<QJsonObject> makeTransport(const QUrlQuery &query, QString *error)
{
    const QString transport = queryValue(query, {"type"}).toLower();
    if (transport.isEmpty() || transport == QLatin1String("tcp")) return QJsonObject{};
    if (transport == QLatin1String("ws")) {
        QJsonObject ws{{QStringLiteral("type"), QStringLiteral("ws")}};
        QString path = queryValue(query, {"path"});
        if (!path.isEmpty()) ws.insert(QStringLiteral("path"), path);
        const QString host = queryValue(query, {"host"});
        if (!host.isEmpty())
            ws.insert(QStringLiteral("headers"), QJsonObject{{QStringLiteral("Host"), host}});
        return ws;
    }
    if (transport == QLatin1String("grpc")) {
        QJsonObject grpc{{QStringLiteral("type"), QStringLiteral("grpc")}};
        const QString service = queryValue(query, {"serviceName", "service_name"});
        if (!service.isEmpty()) grpc.insert(QStringLiteral("service_name"), service);
        return grpc;
    }
    if (error) *error = QStringLiteral("MVP supports tcp, ws and grpc transports only.");
    return std::nullopt;
}
// Converts a VLESS XHTTP share URL to the current flat Xray outbound format.
// This is an alternative backend, not a sing-box transport alias.
std::optional<QJsonObject> makeXrayOutbound(const QUrlQuery &query,
                                            const QString &server, int port,
                                            const QString &uuid, QString *error)
{
    const QString security = queryValue(query, {"security"}).toLower();
    if (security != QLatin1String("reality") && security != QLatin1String("tls")) {
        if (error) *error = QStringLiteral("XHTTP requires security=tls or security=reality.");
        return std::nullopt;
    }
    const QString mode = queryValue(query, {"mode"}).toLower();
    if (!mode.isEmpty() && mode != QLatin1String("auto") &&
        mode != QLatin1String("packet-up") && mode != QLatin1String("stream-up") &&
        mode != QLatin1String("stream-one")) {
        if (error) *error = QStringLiteral("Unsupported XHTTP mode.");
        return std::nullopt;
    }
    const QString sid = queryValue(query, {"sid", "shortId"});
    static const QRegularExpression sidPattern(QStringLiteral("^(?:[0-9a-fA-F]{2}){0,8}$"));
    if (!sidPattern.match(sid).hasMatch()) {
        if (error) *error = QStringLiteral("Reality short ID must be even-length hexadecimal, max 16.");
        return std::nullopt;
    }
    QJsonObject settings{{QStringLiteral("address"), server},
                         {QStringLiteral("port"), port},
                         {QStringLiteral("id"), uuid},
                         {QStringLiteral("encryption"), QStringLiteral("none")}};
    const QString flow = queryValue(query, {"flow"});
    if (!flow.isEmpty() && flow != QLatin1String("none")) {
        if (flow != QLatin1String("xtls-rprx-vision")) {
            if (error) *error = QStringLiteral("Unsupported VLESS flow.");
            return std::nullopt;
        }
        settings.insert(QStringLiteral("flow"), flow);
    }
    QJsonObject xhttp{{QStringLiteral("path"), queryValue(query, {"path"}).isEmpty()
                         ? QStringLiteral("/") : queryValue(query, {"path"})}};
    if (!mode.isEmpty()) xhttp.insert(QStringLiteral("mode"), mode);
    const QString host = queryValue(query, {"host"});
    if (!host.isEmpty()) xhttp.insert(QStringLiteral("host"), host);

    // XHTTP share links may embed a JSON `extra` document. Xray accepts this
    // object in xhttpSettings.extra, where it supplies padding and obfuscation
    // parameters. Dropping it can make an otherwise valid node fail at handshake.
    const QString extraString = queryValue(query, {"extra"});
    QJsonObject extra;
    if (!extraString.isEmpty()) {
        if (extraString.toUtf8().size() > 4096) {
            if (error) *error = QStringLiteral("XHTTP extra exceeds 4096 bytes.");
            return std::nullopt;
        }
        QJsonParseError jsonError;
        const QJsonDocument document = QJsonDocument::fromJson(extraString.toUtf8(), &jsonError);
        if (jsonError.error != QJsonParseError::NoError || !document.isObject()) {
            if (error) *error = QStringLiteral("Invalid XHTTP extra JSON object.");
            return std::nullopt;
        }
        extra = document.object();
        // The root daemon accepts only transport tuning here. In particular,
        // downloadSettings can embed TLS file paths, key logs and socket options;
        // do not pass an untrusted subscription's arbitrary stream config to root.
        static const QSet<QString> allowed{
            "host", "path", "mode", "headers", "xPaddingBytes", "xPaddingObfsMode",
            "xPaddingKey", "xPaddingHeader", "xPaddingPlacement", "xPaddingMethod",
            "uplinkHTTPMethod", "sessionIDPlacement", "sessionIDKey", "sessionIDTable",
            "sessionIDLength", "seqPlacement", "seqKey", "uplinkDataPlacement",
            "uplinkDataKey", "uplinkChunkSize", "noGRPCHeader", "noSSEHeader",
            "scMaxEachPostBytes", "scMinPostsIntervalMs", "scMaxBufferedPosts",
            "scStreamUpServerSecs", "serverMaxHeaderBytes", "xmux", "h2Params"
        };
        for (auto it = extra.begin(); it != extra.end(); ++it) {
            if (!allowed.contains(it.key())) {
                if (error) *error = QStringLiteral("Неподдерживаемый параметр XHTTP extra; вложенные настройки потоков и файлов запрещены.");
                return std::nullopt;
            }
        }
    }
    // Alternate share-link encodings place these two parameters directly into
    // the URI query. Preserve them with the same Xray configuration semantics.
    const QString padding = queryValue(query, {"x_padding_bytes", "xPaddingBytes"});
    if (!padding.isEmpty() && !extra.contains(QStringLiteral("xPaddingBytes")))
        extra.insert(QStringLiteral("xPaddingBytes"), padding);
    const QString obfs = queryValue(query, {"x_padding_obfs_mode", "xPaddingObfsMode"});
    if (!obfs.isEmpty() && !extra.contains(QStringLiteral("xPaddingObfsMode")))
        extra.insert(QStringLiteral("xPaddingObfsMode"), truthy(obfs));
    if (!extra.isEmpty()) xhttp.insert(QStringLiteral("extra"), extra);

    QJsonObject stream{{QStringLiteral("method"), QStringLiteral("xhttp")},
                       {QStringLiteral("security"), security},
                       {QStringLiteral("xhttpSettings"), xhttp}};
    const QString sni = queryValue(query, {"sni", "peer", "serverName"});
    const QString fingerprint = queryValue(query, {"fp", "fingerprint"});
    if (security == QLatin1String("reality")) {
        const QString publicKey = queryValue(query, {"pbk", "publicKey"});
        if (publicKey.isEmpty()) {
            if (error) *error = QStringLiteral("Reality requires pbk/publicKey.");
            return std::nullopt;
        }
        QJsonObject reality{{QStringLiteral("serverName"), sni.isEmpty() ? server : sni},
                            {QStringLiteral("fingerprint"), fingerprint.isEmpty() ? QStringLiteral("chrome") : fingerprint},
                            {QStringLiteral("password"), publicKey},
                            {QStringLiteral("shortId"), sid}};
        const QString spider = queryValue(query, {"spx", "spiderX"});
        if (!spider.isEmpty()) reality.insert(QStringLiteral("spiderX"), spider);
        // pqv is the ML-DSA-65 public verification key used by REALITY.
        // It is separate from the X25519 public key (pbk/password).
        // Never truncate this string: it is normally over 2.5 KB long.
        const QString pqv = queryValue(query, {"pqv", "mldsa65Verify"});
        if (!pqv.isEmpty()) {
            if (pqv.toUtf8().size() > 4096) {
                if (error) *error = QStringLiteral("REALITY pqv exceeds 4096 bytes.");
                return std::nullopt;
            }
            reality.insert(QStringLiteral("mldsa65Verify"), pqv);
        }
        // support-x25519mlkem768 is a URI interoperability hint, not a
        // current Xray realitySettings field. The Xray TLS fingerprint and
        // server capability determine hybrid key-exchange negotiation.
        stream.insert(QStringLiteral("realitySettings"), reality);
    } else {
        QJsonObject tls{{QStringLiteral("serverName"), sni.isEmpty() ? server : sni}};
        if (!fingerprint.isEmpty()) tls.insert(QStringLiteral("fingerprint"), fingerprint);
        if (truthy(queryValue(query, {"allowInsecure", "insecure", "skip-cert-verify"})))
            tls.insert(QStringLiteral("allowInsecure"), true);
        const QString alpnText = queryValue(query, {"alpn"});
        if (!alpnText.isEmpty()) {
            QJsonArray alpn;
            for (const QString &item : alpnText.split(QLatin1Char(','), Qt::SkipEmptyParts))
                alpn.append(item.trimmed());
            if (!alpn.isEmpty()) tls.insert(QStringLiteral("alpn"), alpn);
        }
        stream.insert(QStringLiteral("tlsSettings"), tls);
    }
    return QJsonObject{{QStringLiteral("tag"), QStringLiteral("proxy")},
                       {QStringLiteral("protocol"), QStringLiteral("vless")},
                       {QStringLiteral("settings"), settings},
                       {QStringLiteral("streamSettings"), stream}};
}

}

QJsonObject Profile::stored() const
{
    return QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("name"), name},
                       {QStringLiteral("type"), type}, {QStringLiteral("engine"), engine}, {QStringLiteral("server"), server},
                       {QStringLiteral("port"), port}, {QStringLiteral("outbound"), outbound},
                       {QStringLiteral("sourceId"), sourceId}, {QStringLiteral("sourceName"), sourceName},
                       {QStringLiteral("warnings"), QJsonArray::fromStringList(warnings)}};
}

QJsonObject Profile::publicInfo() const
{
    const bool insecure = engine == QLatin1String("xray")
        ? outbound.value(QStringLiteral("streamSettings")).toObject()
            .value(QStringLiteral("tlsSettings")).toObject().value(QStringLiteral("allowInsecure")).toBool()
        : outbound.value(QStringLiteral("tls")).toObject().value(QStringLiteral("insecure")).toBool();
    const QString transport = engine == QLatin1String("xray") ? QStringLiteral("XHTTP") :
        (type == QLatin1String("tuic") || type == QLatin1String("hysteria2")) ? QStringLiteral("QUIC") :
        outbound.value(QStringLiteral("transport")).toObject().value(QStringLiteral("type"))
          .toString(QStringLiteral("TCP")).toUpper();
    return QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("name"), name},
                       {QStringLiteral("type"), type.toUpper()}, {QStringLiteral("engine"), engine},
                       {QStringLiteral("transport"), transport}, {QStringLiteral("server"), server},
                       {QStringLiteral("port"), port}, {QStringLiteral("insecure"), insecure},
                       {QStringLiteral("sourceName"), sourceName},
                       {QStringLiteral("warnings"), QJsonArray::fromStringList(warnings)}};
}

std::optional<Profile> Profile::fromStored(const QJsonObject &object)
{
    Profile result;
    result.id = object.value(QStringLiteral("id")).toString();
    result.name = object.value(QStringLiteral("name")).toString();
    result.type = object.value(QStringLiteral("type")).toString();
    result.engine = object.value(QStringLiteral("engine")).toString(QStringLiteral("singbox"));
    result.sourceId = object.value(QStringLiteral("sourceId")).toString();
    result.sourceName = object.value(QStringLiteral("sourceName")).toString();
    for (const auto &warning : object.value(QStringLiteral("warnings")).toArray())
        if (warning.isString()) result.warnings.append(warning.toString());
    result.server = object.value(QStringLiteral("server")).toString();
    result.port = object.value(QStringLiteral("port")).toInt();
    result.outbound = object.value(QStringLiteral("outbound")).toObject();
    if (result.id.isEmpty() || result.name.isEmpty() || result.server.isEmpty() ||
        result.port < 1 || result.port > 65535 ||
        (result.type != QLatin1String("vless") && result.type != QLatin1String("trojan") &&
         result.type != QLatin1String("tuic") && result.type != QLatin1String("hysteria2")) ||
        (result.engine != QLatin1String("singbox") && result.engine != QLatin1String("xray")))
        return std::nullopt;
    if (result.engine == QLatin1String("singbox") &&
        result.outbound.value(QStringLiteral("type")).toString() != result.type)
        return std::nullopt;
    if (result.engine == QLatin1String("xray") &&
        (result.type != QLatin1String("vless") ||
         result.outbound.value(QStringLiteral("protocol")).toString() != QLatin1String("vless") ||
         result.outbound.value(QStringLiteral("streamSettings")).toObject()
            .value(QStringLiteral("method")).toString() != QLatin1String("xhttp")))
        return std::nullopt;
    return result;
}

std::optional<Profile> parseShareLink(const QString &link, QString *error)
{
    if (error) error->clear();
    const QString text = link.trimmed();
    if (text.toUtf8().size() > 8192 || text.contains(QLatin1Char('\n')) ||
        text.contains(QLatin1Char('\r')) || text.isEmpty()) {
        if (error) *error = QStringLiteral("Invalid or oversized link.");
        return std::nullopt;
    }
    const QUrl url = QUrl::fromEncoded(text.toUtf8(), QUrl::StrictMode);
    QString type = url.scheme().toLower();
    if (type == QLatin1String("hy2")) type = QStringLiteral("hysteria2");
    const QString server = url.host();
    const int port = url.port();
    if (!url.isValid() || (type != QLatin1String("vless") && type != QLatin1String("trojan") &&
                          type != QLatin1String("tuic") && type != QLatin1String("hysteria2")) || server.isEmpty() || port < 1 || port > 65535) {
        if (error) *error = QStringLiteral("Expected vless://, trojan://, tuic:// or hysteria2:// with host and port.");
        return std::nullopt;
    }

    const QUrlQuery query(url);
    Profile profile;
    profile.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    profile.name = url.fragment(QUrl::FullyDecoded).trimmed().left(96);
    profile.type = type;
    profile.server = server;
    profile.port = port;
    if (profile.name.isEmpty()) profile.name = type.toUpper() + QStringLiteral(" · ") + server;

    const QString transportName = queryValue(query, {"type"}).toLower();
    if (type == QLatin1String("vless") &&
        (transportName == QLatin1String("xhttp") || transportName == QLatin1String("splithttp"))) {
        const QString uuid = url.userName(QUrl::FullyDecoded);
        if (!uuidValid(uuid)) {
            if (error) *error = QStringLiteral("Invalid UUID in XHTTP link.");
            return std::nullopt;
        }
        const QString encryption = queryValue(query, {"encryption"});
        if (!encryption.isEmpty() && encryption != QLatin1String("none")) {
            if (error) *error = QStringLiteral("XHTTP MVP supports VLESS encryption=none only.");
            return std::nullopt;
        }
        const auto outbound = makeXrayOutbound(query, server, port, uuid, error);
        if (!outbound) return std::nullopt;
        profile.engine = QStringLiteral("xray");
        profile.outbound = *outbound;
        return profile;
    }

    QJsonObject out{{QStringLiteral("type"), type}, {QStringLiteral("tag"), QStringLiteral("proxy")},
                    {QStringLiteral("server"), server}, {QStringLiteral("server_port"), port}};

    if (type == QLatin1String("vless") || type == QLatin1String("tuic")) {
        const QString uuid = url.userName(QUrl::FullyDecoded);
        if (!uuidValid(uuid)) {
            if (error) *error = QStringLiteral("Invalid UUID in link.");
            return std::nullopt;
        }
        out.insert(QStringLiteral("uuid"), uuid);
    }

    if (type == QLatin1String("trojan") || type == QLatin1String("tuic") ||
        type == QLatin1String("hysteria2")) {
        const QString password = type == QLatin1String("tuic")
            ? url.password(QUrl::FullyDecoded) : url.userName(QUrl::FullyDecoded) +
              (url.userInfo().contains(QLatin1Char(':'))
                ? QLatin1Char(':') + url.password(QUrl::FullyDecoded) : QString());
        if (password.isEmpty()) {
            if (error) *error = QStringLiteral("Missing protocol password.");
            return std::nullopt;
        }
        out.insert(QStringLiteral("password"), password);
    }

    if (type == QLatin1String("hysteria2")) {
        out.insert(QStringLiteral("tls"), makeTls(query, server, false, true));
        const QString obfs = queryValue(query, {"obfs"});
        if (!obfs.isEmpty()) {
            if (obfs != QLatin1String("salamander") ||
                queryValue(query, {"obfs-password", "obfsPassword"}).isEmpty()) {
                if (error) *error = QStringLiteral("Unsupported Hysteria2 obfuscation parameters.");
                return std::nullopt;
            }
            out.insert(QStringLiteral("obfs"), QJsonObject{
                {QStringLiteral("type"), QStringLiteral("salamander")},
                {QStringLiteral("password"), queryValue(query, {"obfs-password", "obfsPassword"})}});
        }
    } else if (type == QLatin1String("tuic")) {
        const QString congestion = queryValue(query, {"congestion_control", "congestionControl"}).toLower();
        if (!congestion.isEmpty()) {
            if (congestion != QLatin1String("bbr") && congestion != QLatin1String("cubic") &&
                congestion != QLatin1String("new_reno")) {
                if (error) *error = QStringLiteral("Unknown TUIC congestion control.");
                return std::nullopt;
            }
            out.insert(QStringLiteral("congestion_control"), congestion);
        }
        const QString udpMode = queryValue(query, {"udp_relay_mode", "udpRelayMode"}).toLower();
        if (!udpMode.isEmpty()) {
            if (udpMode != QLatin1String("native") && udpMode != QLatin1String("quic")) {
                if (error) *error = QStringLiteral("Unknown TUIC UDP relay mode.");
                return std::nullopt;
            }
            out.insert(QStringLiteral("udp_relay_mode"), udpMode);
        }
        out.insert(QStringLiteral("tls"), makeTls(query, server, false, true));
    } else {
        const QString security = queryValue(query, {"security"}).toLower();
        if (!security.isEmpty() && security != QLatin1String("none") && security != QLatin1String("tls") &&
            security != QLatin1String("reality")) {
            if (error) *error = QStringLiteral("Unsupported TLS security mode.");
            return std::nullopt;
        }
        if (type == QLatin1String("trojan") || security == QLatin1String("tls") ||
            security == QLatin1String("reality")) {
            const bool reality = security == QLatin1String("reality");
            if (reality && queryValue(query, {"pbk", "publicKey"}).isEmpty()) {
                if (error) *error = QStringLiteral("Reality link is missing pbk/publicKey.");
                return std::nullopt;
            }
            out.insert(QStringLiteral("tls"), makeTls(query, server, reality));
        }
        if (type == QLatin1String("vless")) {
            const QString encryption = queryValue(query, {"encryption"});
            if (!encryption.isEmpty() && encryption != QLatin1String("none")) {
                if (error) *error = QStringLiteral("Unsupported VLESS encryption mode.");
                return std::nullopt;
            }
            const QString flow = queryValue(query, {"flow"});
            if (!flow.isEmpty() && flow != QLatin1String("none")) {
                if (flow != QLatin1String("xtls-rprx-vision")) {
                    if (error) *error = QStringLiteral("Unsupported VLESS flow.");
                    return std::nullopt;
                }
                out.insert(QStringLiteral("flow"), flow);
            }
        }
        const auto transport = makeTransport(query, error);
        if (!transport) return std::nullopt;
        if (!transport->isEmpty()) out.insert(QStringLiteral("transport"), *transport);
    }
    if ((type == QLatin1String("tuic") || type == QLatin1String("hysteria2")) &&
        !queryValue(query, {"fp", "fingerprint"}).isEmpty())
        profile.warnings.append(QStringLiteral("QUIC использует штатный TLS sing-box; параметр fp/uTLS не применяется."));
    profile.outbound = out;
    return profile;
}

QJsonObject buildSingBoxConfig(const Profile &profile, bool useTun, const QString &clashApiSecret, bool ipv4OnlyDns, const RoutingPolicy &routing)
{
    // Only the daemon's private /run/cachyvpn/ file may contain this full JSON.
    // Default resolver is used only to look up the proxy server's hostname;
    // all ordinary DNS requests go to DoH through the selected outbound.
    const QJsonObject bootstrap{{QStringLiteral("type"), QStringLiteral("local")},
                                {QStringLiteral("tag"), QStringLiteral("bootstrap")}};
    const QJsonObject remote{{QStringLiteral("type"), QStringLiteral("https")},
                             {QStringLiteral("tag"), QStringLiteral("remote")},
                             {QStringLiteral("server"), QStringLiteral("1.1.1.1")},
                             {QStringLiteral("server_port"), 443},
                             {QStringLiteral("tls"), QJsonObject{{QStringLiteral("enabled"), true},
                                                                  {QStringLiteral("server_name"), QStringLiteral("cloudflare-dns.com")}}},
                             {QStringLiteral("detour"), QStringLiteral("proxy")}};
    const QJsonObject tun{{QStringLiteral("type"), QStringLiteral("tun")},
                          {QStringLiteral("tag"), QStringLiteral("tun-in")},
                          {QStringLiteral("interface_name"), QStringLiteral("cachyvpn0")},
                          {QStringLiteral("address"), QJsonArray{QStringLiteral("172.19.37.1/30"), QStringLiteral("fd7a:115c:a1e0::1/126")}},
                          {QStringLiteral("mtu"), 1500},
                          {QStringLiteral("auto_route"), true},
                          {QStringLiteral("auto_redirect"), true},
                          {QStringLiteral("iproute2_table_index"), 2037},
                          {QStringLiteral("iproute2_rule_index"), 11000},
                          {QStringLiteral("auto_redirect_input_mark"), QStringLiteral("0x2037")},
                          {QStringLiteral("auto_redirect_output_mark"), QStringLiteral("0x2038")},
                          {QStringLiteral("strict_route"), true},
                          {QStringLiteral("dns_mode"), QStringLiteral("hijack")}};
    const QJsonObject httpProxy{{QStringLiteral("type"), QStringLiteral("http")},
                                {QStringLiteral("tag"), QStringLiteral("http-in")},
                                {QStringLiteral("listen"), QStringLiteral("127.0.0.1")},
                                {QStringLiteral("listen_port"), 2080},
                                {QStringLiteral("set_system_proxy"), false}};
    QJsonArray inbounds;
    inbounds.append(useTun ? tun : httpProxy);
    // In TUN mode keep an isolated loopback-only HTTP proxy for direct
    // end-to-end testing, independent of Clash API and OS routing.
    if (useTun || routing.selectedOnly) {
        inbounds.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("http")},
                                    {QStringLiteral("tag"), QStringLiteral("health-in")},
                                    {QStringLiteral("listen"), QStringLiteral("127.0.0.1")},
                                    {QStringLiteral("listen_port"), 19083}});
    }
    QJsonObject config{
        {QStringLiteral("log"), QJsonObject{{QStringLiteral("level"), QStringLiteral("warn")},
                                          {QStringLiteral("timestamp"), true}}},
        {QStringLiteral("dns"), QJsonObject{{QStringLiteral("servers"), QJsonArray{bootstrap, remote}},
                                           {QStringLiteral("final"), QStringLiteral("remote")}}},
        {QStringLiteral("inbounds"), inbounds},
        {QStringLiteral("outbounds"), QJsonArray{profile.outbound,
                                                QJsonObject{{QStringLiteral("type"), QStringLiteral("direct")},
                                                            {QStringLiteral("tag"), QStringLiteral("direct")}}}},
        {QStringLiteral("route"), QJsonObject{{QStringLiteral("auto_detect_interface"), true},
                                             {QStringLiteral("default_domain_resolver"), QStringLiteral("bootstrap")},
                                             {QStringLiteral("final"), QStringLiteral("proxy")}}}};
    // Keep the IPv6 TUN route: suppressing unusable AAAA answers must never
    // send IPv6 literals outside the VPN. This policy affects DNS answers only.
    if (ipv4OnlyDns) {
        auto dns = config.value(QStringLiteral("dns")).toObject();
        dns.insert(QStringLiteral("strategy"), QStringLiteral("ipv4_only"));
        config.insert(QStringLiteral("dns"), dns);
        // HTTP CONNECT supplies a hostname, so the remote proxy might otherwise
        // choose IPv6 independently of our DNS-answer policy. Resolve first,
        // through the selected VPN, and dispatch the resulting IPv4 address.
        auto route = config.value(QStringLiteral("route")).toObject();
        route.insert(QStringLiteral("rules"), QJsonArray{QJsonObject{
            {QStringLiteral("action"), QStringLiteral("resolve")},
            {QStringLiteral("server"), QStringLiteral("remote")},
            {QStringLiteral("strategy"), QStringLiteral("ipv4_only")}}});
        config.insert(QStringLiteral("route"), route);
    }
    if (!clashApiSecret.isEmpty()) {
        config.insert(QStringLiteral("experimental"), QJsonObject{
            {QStringLiteral("clash_api"), QJsonObject{
                {QStringLiteral("external_controller"), QStringLiteral("127.0.0.1:19082")},
                {QStringLiteral("secret"), clashApiSecret},
                {QStringLiteral("access_control_allow_origin"), QJsonArray{QStringLiteral("http://127.0.0.1")}},
                {QStringLiteral("access_control_allow_private_network"), false}
            }}
        });
    }
    applyResourceRouting(config, routing, useTun, ipv4OnlyDns, false);
    return config;
}

// The Xray implementation is deliberately separate from sing-box; no fake
// conversion of XHTTP to HTTPUpgrade or other incompatible transports.
QJsonObject buildXrayConfig(const Profile &profile, bool useTun, const QString &healthToken, const RoutingPolicy &routing)
{
    QJsonArray inbounds;
    // The local HTTP ingress allows a real HTTPS connectivity probe through Xray
    // without depending on Clash API, which Xray does not expose.
    QJsonObject healthSettings;
    if (!healthToken.isEmpty()) {
        healthSettings.insert(QStringLiteral("accounts"), QJsonArray{
            QJsonObject{{QStringLiteral("user"), QStringLiteral("cachyvpn")},
                        {QStringLiteral("pass"), healthToken}}});
    }
    inbounds.append(QJsonObject{{QStringLiteral("tag"), QStringLiteral("health-in")},
                                {QStringLiteral("listen"), QStringLiteral("127.0.0.1")},
                                {QStringLiteral("port"), 19084},
                                {QStringLiteral("protocol"), QStringLiteral("http")},
                                {QStringLiteral("settings"), healthSettings}});
    if (useTun) {
        inbounds.append(QJsonObject{{QStringLiteral("tag"), QStringLiteral("tun-in")},
                                    {QStringLiteral("protocol"), QStringLiteral("tun")},
                                    {QStringLiteral("settings"), QJsonObject{
                                        {QStringLiteral("name"), QStringLiteral("cachyvpnx0")},
                                        {QStringLiteral("mtu"), 1500},
                                        {QStringLiteral("gateway"), QJsonArray{
                                            QStringLiteral("172.19.38.1/30"),
                                            QStringLiteral("fd7a:115c:a1e0:1::1/126")}},
                                        {QStringLiteral("autoSystemRoutingTable"), QJsonArray{
                                            QStringLiteral("0.0.0.0/0"), QStringLiteral("::/0")}},
                                        {QStringLiteral("autoOutboundsInterface"), QStringLiteral("auto")}}}});
    } else {
        // Unlike sing-box's set_system_proxy, this only opens a local endpoint.
        // KDE system proxy settings must be configured by the user, never claimed otherwise.
        inbounds.append(QJsonObject{{QStringLiteral("tag"), QStringLiteral("http-in")},
                                    {QStringLiteral("listen"), QStringLiteral("127.0.0.1")},
                                    {QStringLiteral("port"), 2080},
                                    {QStringLiteral("protocol"), QStringLiteral("http")},
                                    {QStringLiteral("settings"), QJsonObject{}}});
    }
    QJsonObject config{
        {QStringLiteral("log"), QJsonObject{{QStringLiteral("loglevel"), QStringLiteral("warning")}}},
        {QStringLiteral("inbounds"), inbounds},
        {QStringLiteral("outbounds"), QJsonArray{
            profile.outbound,
            QJsonObject{{QStringLiteral("tag"), QStringLiteral("direct")},
                        {QStringLiteral("protocol"), QStringLiteral("freedom")}}}}
    };
    applyResourceRouting(config, routing, useTun, false, true);
    return config;
}
