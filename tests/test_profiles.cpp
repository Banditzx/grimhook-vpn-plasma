#include "profile.h"
#include "diagnostics.h"
#include "subscription.h"
#include <QCoreApplication>
#include <QDebug>
#include <QJsonArray>
#include <QByteArray>
#include <QJsonDocument>
#include <QUrl>
#include <cstdio>

namespace {
int errors = 0;
void check(bool condition, const char *description)
{
    if (!condition) {
        std::fprintf(stderr, "FAILED: %s\n", description);
        ++errors;
    }
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QString error;
    for (const QString &argument : app.arguments()) {
        if (!argument.startsWith(QStringLiteral("--emit-config"))) continue;
        // Offline syntax smoke-check: FAKE node credentials; no VPN is started.
        QString exampleUrl;
        if (argument == QStringLiteral("--emit-config=tuic"))
            exampleUrl = QStringLiteral("tuic://11111111-2222-4333-8444-555555555555:fakepass@"
                                        "vpn.example.org:443?sni=vpn.example.org&alpn=h3#TUIC");
        else if (argument == QStringLiteral("--emit-config=hysteria2"))
            exampleUrl = QStringLiteral("hysteria2://FAKE_TEST_PASSWORD@vpn.example.org:443"
                                        "?sni=vpn.example.org&fp=chrome#Hysteria2");
        else if (argument == QStringLiteral("--emit-config=vless"))
            exampleUrl = QStringLiteral("vless://11111111-2222-4333-8444-555555555555@"
                                        "vpn.example.org:443?security=tls&sni=vpn.example.org#VLESS");
        else if (argument == QStringLiteral("--emit-config=xray-reality"))
            exampleUrl = QStringLiteral("vless://11111111-2222-4333-8444-555555555555@vpn.example.org:443"
                "?security=reality&sni=front.example.org&pbk=") +
                QString::fromLatin1(QByteArray(32, 'Z').toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)) +
                QStringLiteral("&sid=7b&fp=chrome&type=xhttp&path=%2Fedge&mode=auto&spx=%2F&pqv=") +
                QString::fromLatin1(QByteArray(1952, 'Z').toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)) +
                QStringLiteral("&support-x25519mlkem768=true&extra=%7B%22xPaddingBytes%22%3A%22100-1000%22%7D");
        else if (argument == QStringLiteral("--emit-config=xray-tun") ||
                 argument == QStringLiteral("--emit-config=xray-proxy"))
            exampleUrl = QStringLiteral("vless://11111111-2222-4333-8444-555555555555@"
                                        "vpn.example.org:443?security=tls&sni=vpn.example.org"
                                        "&type=xhttp&path=%2Fxhttp&mode=packet-up#XHTTP");
        else if (argument == QStringLiteral("--emit-config=trojan-tcp"))
            exampleUrl = QStringLiteral("trojan://FAKE_TEST_PASSWORD@vpn.example.org:443"
                "?security=tls&sni=vpn.example.org&alpn=h2%2Chttp%2F1.1&fp=chrome&type=tcp");
        else if (argument == QStringLiteral("--emit-config"))
            exampleUrl = QStringLiteral("trojan://FAKE_TEST_PASSWORD@vpn.example.org:443"
                                        "?security=tls&sni=vpn.example.org&type=ws&path=%2Fedge#Trojan");
        else return 4;
        const auto example = parseShareLink(exampleUrl, &error);
        if (!example) return 2;
        const bool xray = argument.startsWith(QStringLiteral("--emit-config=xray"));
        const bool tun = argument != QStringLiteral("--emit-config=xray-proxy") && !app.arguments().contains(QStringLiteral("--proxy"));
        RoutingPolicy routing;
        if (app.arguments().contains(QStringLiteral("--routing-selected"))) {
            routing.selectedOnly = true;
            routing.rules = {{"selected.example.test", "Synthetic domain", true},
                {"disabled.example.test", "Disabled", false}, {"127.0.0.2", "Synthetic IPv4", true},
                {"::1", "Synthetic IPv6", true}};
        }
        const QByteArray output = QJsonDocument(
            xray ? buildXrayConfig(*example, tun, QStringLiteral("TEST_API_TOKEN_DO_NOT_USE"), routing)
                 : buildSingBoxConfig(*example, tun, QStringLiteral("TEST_API_TOKEN_DO_NOT_USE"), app.arguments().contains(QStringLiteral("--ipv4-only")), routing))
            .toJson(QJsonDocument::Indented);
        return std::fwrite(output.constData(), 1, size_t(output.size()), stdout)
                   == size_t(output.size()) ? 0 : 3;
    }

    auto routingJson = [](const QString &address, bool enabled = true) {
        return QJsonObject{{"mode", "selected"}, {"rules", QJsonArray{QJsonObject{
            {"address", address}, {"comment", "Synthetic"}, {"enabled", enabled}}}}};
    };
    for (const QString &address : {QStringLiteral("Example.COM."), QStringLiteral("*.example.com"),
            QStringLiteral("пример.бел"), QStringLiteral("192.0.2.9/24"), QStringLiteral("2001:db8::5/64"),
            QStringLiteral("0.0.0.0"), QStringLiteral("::1")})
        check(RoutingPolicy::parse(routingJson(address), &error).has_value(), "valid resource address accepted");
    for (const QString &address : {QStringLiteral("https://example.com/path"), QStringLiteral("example.com:443"),
            QStringLiteral("256.1.1.1"), QStringLiteral("x.*.com"), QStringLiteral("192.0.2.1/99"),
            QStringLiteral("::1%lo"), QStringLiteral("example..com"), QStringLiteral("-bad.example"),
            QStringLiteral("я.").repeated(80) + QStringLiteral("бел")})
        check(!RoutingPolicy::parse(routingJson(address), &error), "malformed or URL resource rejected");
    auto duplicate = routingJson("EXAMPLE.com");
    auto duplicateRows = duplicate.value("rules").toArray();
    duplicateRows.append(routingJson("example.com.").value("rules").toArray().first()); duplicate.insert("rules", duplicateRows);
    check(!RoutingPolicy::parse(duplicate, &error), "canonical duplicate domains rejected");
    auto oversized = routingJson("example.com");
    QJsonArray tooMany;
    for (int i = 0; i < 257; ++i) tooMany.append(routingJson(QStringLiteral("n%1.example").arg(i)).value("rules").toArray().first());
    oversized.insert("rules", tooMany);
    check(!RoutingPolicy::parse(oversized, &error), "oversized rule table rejected");
    const auto parsedPolicy = RoutingPolicy::parse(routingJson("*.EXAMPLE.com"), &error);
    check(RoutingPolicy::parse(routingJson("192.0.2.7"), &error)->networks() == QStringList{"192.0.2.7/32"}, "literal IPv4 maps to host route");
    check(RoutingPolicy::parse(routingJson("::1"), &error)->networks() == QStringList{"::1/128"}, "literal IPv6 maps to host route");
    check(parsedPolicy && parsedPolicy->domains() == QStringList{"example.com"}, "domain canonicalization");
    check(RoutingPolicy::parse(routingJson("192.0.2.9/24"), &error)->networks() == QStringList{"192.0.2.0/24"}, "CIDR canonicalization");
    check(RoutingPolicy::parse(routingJson("disabled.example", false), &error)->domains().isEmpty(), "disabled rule excluded");
    check(RoutingPolicy::parse(QJsonObject{{"mode", "selected"}, {"rules", QJsonArray{}}}, &error).has_value(), "empty selected list explicitly allowed");
    auto wrongMode = routingJson("example.com"); wrongMode.insert("mode", "typo");
    check(!RoutingPolicy::parse(wrongMode, &error), "unknown mode rejected");
    Profile synthetic; synthetic.outbound = {{"type", "direct"}, {"tag", "proxy"}};
    auto cfg = buildSingBoxConfig(synthetic, true, {}, true, *parsedPolicy);
    check(cfg.value("route").toObject().value("final") == "direct", "unmatched split traffic defaults direct");
    check(cfg.value("dns").toObject().value("final") == "direct-dns", "unmatched DNS defaults direct");
    check(!cfg.value("dns").toObject().contains("strategy"), "split IPv4 policy does not suppress IPv6 for direct sites");
    check(cfg.value("inbounds").toArray().first().toObject().value("address").toArray().size() == 2, "split retains IPv4 and IPv6 TUN interception");
    const auto full = buildSingBoxConfig(synthetic);
    check(full.value("route").toObject().value("final") == "proxy", "full mode still defaults VPN");
    const auto xsplit = buildXrayConfig(synthetic, true, {}, *parsedPolicy);
    check(xsplit.value("routing").toObject().value("rules").toArray().last().toObject().value("outboundTag") == "direct", "Xray split has explicit direct catch-all");
    check(xsplit.value("outbounds").toArray()[1].toObject() == synthetic.outbound, "routing leaves VLESS outbound untouched");

    const auto vless = parseShareLink(
        QStringLiteral("vless://11111111-2222-4333-8444-555555555555@vpn.example.org:443"
                       "?security=reality&sni=www.example.org&pbk=TestPublicKey123&sid=0123"
                       "&fp=chrome&flow=xtls-rprx-vision&type=tcp#Poland%20Warsaw"), &error);
    check(vless.has_value(), "valid VLESS Reality link");
    if (vless) {
        check(vless->name == QStringLiteral("Poland Warsaw"), "VLESS fragment label");
        check(vless->outbound.value(QStringLiteral("flow")).toString() == QStringLiteral("xtls-rprx-vision"),
              "VLESS flow");
        const auto reality = vless->outbound.value(QStringLiteral("tls")).toObject()
                                 .value(QStringLiteral("reality")).toObject();
        check(reality.value(QStringLiteral("enabled")).toBool(), "Reality enabled");
        check(reality.value(QStringLiteral("public_key")).toString() == QStringLiteral("TestPublicKey123"),
              "Reality public key");
        const auto cfg = buildSingBoxConfig(*vless);
        const auto tun = cfg.value(QStringLiteral("inbounds")).toArray().at(0).toObject();
        check(tun.value(QStringLiteral("auto_route")).toBool(), "full TUN routing");
        check(tun.value(QStringLiteral("auto_redirect")).toBool(), "nftables auto redirect");
        check(tun.value(QStringLiteral("address")).toArray().size() == 2, "IPv4 and IPv6 TUN");
        const auto proxyCfg = buildSingBoxConfig(*vless, false);
        check(proxyCfg.value(QStringLiteral("inbounds")).toArray().at(0).toObject()
              .value(QStringLiteral("type")).toString() == QStringLiteral("http"),
              "System Proxy disables TUN inbound");
        const auto dns = cfg.value(QStringLiteral("dns")).toObject();
        check(dns.value(QStringLiteral("final")).toString() == QStringLiteral("remote"), "remote DNS default");
        check(dns.value(QStringLiteral("servers")).toArray().at(1).toObject()
                  .value(QStringLiteral("detour")).toString() == QStringLiteral("proxy"),
              "DoH travels through proxy");
        check(!vless->publicInfo().contains(QStringLiteral("uuid")), "no UUID in public API");
        const auto secureConfig = buildSingBoxConfig(*vless, true, QStringLiteral("dummy-API-token"));
        const auto api = secureConfig.value(QStringLiteral("experimental")).toObject()
                         .value(QStringLiteral("clash_api")).toObject();
        check(api.value(QStringLiteral("secret")).toString() == QStringLiteral("dummy-API-token"),
              "Clash API requires a bearer secret");
        check(api.value(QStringLiteral("external_controller")).toString()
                  == QStringLiteral("127.0.0.1:19082"), "Clash API listens on loopback");
        check(!secureConfig.value(QStringLiteral("experimental")).toObject().isEmpty(),
              "Health API is present when requested");
        check(cfg.value(QStringLiteral("experimental")).isUndefined(),
              "Health API disabled without secret");
    }

    const auto trojan = parseShareLink(QStringLiteral(
        "trojan://supersecret@vpn.example.org:443?security=tls&sni=cdn.example.org"
        "&type=ws&path=%2Fedge&host=front.example.org#Swiss"), &error);
    check(trojan.has_value(), "valid Trojan WebSocket link");
    if (trojan) {
        check(trojan->outbound.value(QStringLiteral("password")).toString() == QStringLiteral("supersecret"),
              "Trojan password");
        check(trojan->outbound.value(QStringLiteral("transport")).toObject()
                  .value(QStringLiteral("path")).toString() == QStringLiteral("/edge"), "WebSocket path");
        check(!trojan->publicInfo().contains(QStringLiteral("password")), "no password in public API");
    }

    // A real-world-shaped Trojan URI, with entirely fictitious credentials,
    // must preserve SNI, ALPN and the Chrome TLS fingerprint.
    const auto tlsTrojan = parseShareLink(QStringLiteral(
        "trojan://DUMMY_ONLY_000000@vpn.example.org:44849"
        "?alpn=h2%2Chttp%2F1.1&fp=chrome&security=tls"
        "&sni=front.example.org&type=tcp#TLS-Trojan"), &error);
    check(tlsTrojan.has_value(), "Trojan TCP + TLS import");
    if (tlsTrojan) {
        const auto tls = tlsTrojan->outbound.value(QStringLiteral("tls")).toObject();
        check(tls.value(QStringLiteral("server_name")).toString() ==
                  QStringLiteral("front.example.org"), "Trojan SNI preserved");
        check(tls.value(QStringLiteral("alpn")).toArray().size() == 2,
              "Trojan h2 and http/1.1 ALPN preserved");
        check(tls.value(QStringLiteral("utls")).toObject().value(QStringLiteral("fingerprint"))
                  .toString() == QStringLiteral("chrome"), "Trojan fingerprint preserved");
        const auto tunCfg = buildSingBoxConfig(*tlsTrojan, true,
                                                QStringLiteral("DUMMY_CLASH_SECRET"));
        const auto ports = tunCfg.value(QStringLiteral("inbounds")).toArray();
        check(ports.size() == 2, "TUN + independent local proxy for health check");
        check(ports.at(1).toObject().value(QStringLiteral("listen_port")).toInt() == 19083,
              "sing-box TUN exposes health proxy only on loopback");
        check(ports.at(1).toObject().value(QStringLiteral("listen")).toString() ==
              QStringLiteral("127.0.0.1"), "health proxy cannot bind public network");
        const auto proxyCfg = buildSingBoxConfig(*tlsTrojan, false);
        const auto proxy = proxyCfg.value(QStringLiteral("inbounds")).toArray().at(0).toObject();
        check(proxy.value(QStringLiteral("listen_port")).toInt() == 2080,
              "HTTP proxy mode binds port 2080");
        check(!proxy.value(QStringLiteral("set_system_proxy")).toBool(true),
              "root service must not silently set a user's KDE proxy");
    }

    const auto tuic = parseShareLink(QStringLiteral(
        "tuic://11111111-2222-4333-8444-555555555555:pass123@vpn.example.org:443"
        "?sni=host.example.org&alpn=h3&congestion_control=bbr&udp_relay_mode=native#TUIC"), &error);
    check(tuic.has_value(), "valid TUIC link");
    if (tuic) {
        check(tuic->outbound.value(QStringLiteral("password")).toString() == QStringLiteral("pass123"),
              "TUIC password");
        check(tuic->outbound.value(QStringLiteral("congestion_control")).toString() == QStringLiteral("bbr"),
              "TUIC BBR");
        check(tuic->outbound.value(QStringLiteral("tls")).toObject()
                  .value(QStringLiteral("alpn")).toArray().at(0).toString() == QStringLiteral("h3"),
              "TUIC ALPN");
    }

    const auto hysteria = parseShareLink(QStringLiteral(
        "hy2://password-example@hy.example.org:9443?sni=hy.example.org&alpn=h3"
        "&obfs=salamander&obfs-password=shared-secret#Hysteria%202"), &error);
    check(hysteria.has_value(), "valid Hysteria2 URI alias");
    if (hysteria) {
        check(hysteria->type == QStringLiteral("hysteria2"), "canonical Hysteria2 type");
        check(hysteria->outbound.value(QStringLiteral("password")).toString() ==
                  QStringLiteral("password-example"), "Hysteria2 password");
        check(hysteria->outbound.value(QStringLiteral("obfs")).toObject()
                  .value(QStringLiteral("type")).toString() == QStringLiteral("salamander"),
              "Hysteria2 obfuscation");
        check(Profile::fromStored(hysteria->stored()).has_value(), "Hysteria2 persisted roundtrip");
    }
    const auto xhttp = parseShareLink(QStringLiteral(
        "vless://11111111-2222-4333-8444-555555555555@xhttp.example.org:443"
        "?security=reality&sni=front.example.org&pbk=FAKE_PUBLIC_KEY&sid=aabbccdd"
        "&fp=chrome&type=xhttp&path=%2Fedge&mode=stream-one#XHTTP"), &error);
    check(xhttp.has_value(), "valid VLESS XHTTP Reality link");
    if (xhttp) {
        check(xhttp->engine == QStringLiteral("xray"), "XHTTP is routed to Xray core");
        check(xhttp->publicInfo().value(QStringLiteral("transport")).toString() == QStringLiteral("XHTTP"),
              "XHTTP visible in public profile metadata");
        check(!xhttp->publicInfo().contains(QStringLiteral("password")),
              "Xray credentials hidden from read-only profile API");
        const auto stream = xhttp->outbound.value(QStringLiteral("streamSettings")).toObject();
        check(stream.value(QStringLiteral("method")).toString() == QStringLiteral("xhttp"),
              "Xray uses current xhttp method");
        const auto reality = stream.value(QStringLiteral("realitySettings")).toObject();
        check(reality.value(QStringLiteral("password")).toString() == QStringLiteral("FAKE_PUBLIC_KEY"),
              "Xray Reality password field generated");
        const auto xrayConfig = buildXrayConfig(*xhttp, true, QStringLiteral("FAKE_PROBE_SECRET"));
        const auto xinbounds = xrayConfig.value(QStringLiteral("inbounds")).toArray();
        check(xinbounds.size() == 2, "Xray has authenticated health proxy plus tun");
        check(xinbounds.at(1).toObject().value(QStringLiteral("protocol")).toString() == QStringLiteral("tun"),
              "Xray own TUN inbound");
        check(xinbounds.at(1).toObject().value(QStringLiteral("settings")).toObject()
              .value(QStringLiteral("autoOutboundsInterface")).toString() == QStringLiteral("auto"),
              "Xray TUN loop avoidance");
        const auto xrayProxyConfig = buildXrayConfig(*xhttp, false);
        check(xrayProxyConfig.value(QStringLiteral("inbounds")).toArray().at(1).toObject()
              .value(QStringLiteral("protocol")).toString() == QStringLiteral("http"),
              "Xray HTTP-only mode without TUN route");
        check(Profile::fromStored(xhttp->stored()).has_value(), "XHTTP profile persistence roundtrip");
    }
    // Real providers may include a large ML-DSA-65 verification key and
    // percent-encoded XHTTP padding JSON. Test the shape with synthetic data.
    const QString fakePqv = QString::fromLatin1(QByteArray(1952, 'Z')
        .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    const QByteArray fakeExtra = QUrl::toPercentEncoding(QStringLiteral(
        R"({"mode":"auto","xPaddingBytes":"100-1000","xPaddingObfsMode":true})"));
    const QString longUrl = QStringLiteral(
        "vless://11111111-2222-4333-8444-555555555555@xhttp.example.org:443"
        "?encryption=none&security=reality&sni=front.example.org&pbk=FAKE_PUBLIC_KEY"
        "&sid=7b&fp=chrome&type=xhttp&path=%2Fsecure-api%2F&mode=auto"
        "&support-x25519mlkem768=true&pqv=") + fakePqv +
        QStringLiteral("&extra=") + QString::fromLatin1(fakeExtra) +
        QStringLiteral("#Synthetic-PQ-XHTTP");
    check(longUrl.toUtf8().size() > 2800, "long post-quantum link is covered by test");
    const auto pqNode = parseShareLink(longUrl, &error);
    check(pqNode.has_value(), "long PQV XHTTP share URL imported");
    if (pqNode) {
        const QJsonObject stream = pqNode->outbound.value(QStringLiteral("streamSettings")).toObject();
        const QJsonObject reality = stream.value(QStringLiteral("realitySettings")).toObject();
        const QJsonObject xhttp = stream.value(QStringLiteral("xhttpSettings")).toObject();
        const QJsonObject extra = xhttp.value(QStringLiteral("extra")).toObject();
        check(reality.value(QStringLiteral("mldsa65Verify")).toString() == fakePqv,
              "full ML-DSA-65 public verification key preserved (no truncation)");
        check(xhttp.value(QStringLiteral("path")).toString() == QStringLiteral("/secure-api/"),
              "percent-encoded XHTTP path decoded");
        check(xhttp.value(QStringLiteral("mode")).toString() == QStringLiteral("auto"),
              "XHTTP auto mode retained");
        check(extra.value(QStringLiteral("xPaddingBytes")).toString() == QStringLiteral("100-1000"),
              "XHTTP padding range passed through extra");
        check(extra.value(QStringLiteral("xPaddingObfsMode")).toBool(),
              "XHTTP padding obfuscation passed through extra");
        check(!pqNode->publicInfo().contains(QStringLiteral("mldsa65Verify")),
              "sensitive profile detail not exposed via D-Bus read API");
        const QJsonObject staged = buildXrayConfig(*pqNode, false);
        const QJsonObject outbound = staged.value(QStringLiteral("outbounds")).toArray()
            .at(0).toObject();
        const QJsonObject stagedReality = outbound.value(QStringLiteral("streamSettings")).toObject()
            .value(QStringLiteral("realitySettings")).toObject();
        check(stagedReality.value(QStringLiteral("mldsa65Verify")).toString() == fakePqv,
              "verification key survives final Xray configuration generation");
        check(Profile::fromStored(pqNode->stored()).has_value(),
              "synthetic post-quantum XHTTP profile survives persistence roundtrip");
    }
    const auto unsafeExtra = parseShareLink(QStringLiteral(
        "vless://11111111-2222-4333-8444-555555555555@vpn.example.org:443"
        "?security=tls&type=xhttp&extra=%7B%22downloadSettings%22%3A%7B%7D%7D"), &error);
    check(!unsafeExtra, "untrusted XHTTP extra cannot inject privileged stream/file settings");
    const auto invalidExtra = parseShareLink(QStringLiteral(
        "vless://11111111-2222-4333-8444-555555555555@xhttp.example.org:443"
        "?security=reality&pbk=FAKE_PUBLIC_KEY&type=xhttp&extra=%7Bbad-json%7D"), &error);
    check(!invalidExtra, "malformed XHTTP extra rejected, not silently discarded");

    check(!parseShareLink(QStringLiteral("vless://11111111-2222-4333-8444-555555555555@xhttp.example.org:443"
                                         "?security=reality&pbk=test&sid=abc&type=xhttp"), &error),
          "odd-length XHTTP short ID is rejected");

    const QByteArray subscription =
        "vless://11111111-2222-4333-8444-555555555555@vpn.example.org:443"
        "?security=tls#VLESS-one\n"
        "trojan://faketoken@vpn.example.org:443?security=tls#Trojan-one\n"
        "tuic://11111111-2222-4333-8444-555555555555:pass@tu.example.org:443"
        "?sni=tu.example.org#TUIC-one\n"
        "hysteria2://pass@hy.example.org:443?sni=hy.example.org#HY-one\n"
        "mtproto://unsupported@mt.example.org:443#MTProto\n"
        "vless://11111111-2222-4333-8444-555555555555@xhttp.example.org:443"
        "?security=reality&pbk=fake&type=xhttp#XHTTP-node\n"
        "trojan://faketoken@vpn.example.org:443?security=tls#Trojan-one\n";
    const auto subPlain = parseSubscriptionPayload(subscription, &error);
    check(subPlain.has_value(), "SUB plaintext list parsed");
    if (subPlain) {
        check(subPlain->profiles.size() == 5, "SUB accepted four types including XHTTP");
        check(subPlain->skipped == 1, "only unsupported MTProto counted as skipped");
        check(subPlain->xhttpImported == 1, "XHTTP imported via Xray");
        check(subPlain->duplicates == 1, "duplicate nodes not added");
    }
    const auto subB64 = parseSubscriptionPayload(subscription.toBase64(), &error);
    check(subB64.has_value() && subB64->profiles.size() == 5,
          "whole-subscription Base64 decoded correctly");
    check(!parseSubscriptionPayload("<html>not a SUB feed</html>", &error),
          "HTML response rejected rather than executing external content");
    check(!parseSubscriptionPayload(QByteArray(600000, 'a'), &error),
          "oversize subscription rejected");

    check(!parseShareLink(QStringLiteral("vless://bad-uuid@example.org:443"), &error), "bad UUID denied");
    check(!parseShareLink(QStringLiteral("trojan://abc@example.org:443?type=splithttp"), &error),
          "unsupported transport not silently ignored");
    check(!parseShareLink(QStringLiteral("tuic://abc@host:443"), &error), "incomplete TUIC denied");
    check(!parseShareLink(QStringLiteral("vless://11111111-2222-4333-8444-555555555555@a:443\nsecret"), &error),
          "links with newlines rejected");
    check(!parseShareLink(QStringLiteral("trojan://password@server:443?type=httpupgrade"), &error),
          "unknown transport rejected");

    const auto sniDiagnostic = classifyCoreDiagnostic("x509: certificate is valid for synthetic-cert.example, not synthetic-sni.example");
    check(sniDiagnostic.contains("SNI") && !sniDiagnostic.contains("synthetic"), "SNI mismatch has an actionable credential-free diagnostic");
    if (trojan) {
        const auto ipv4Only = buildSingBoxConfig(*trojan, true, {}, true);
        check(ipv4Only.value("dns").toObject().value("strategy") == "ipv4_only", "IPv4 compatibility policy suppresses unusable AAAA answers");
        check(ipv4Only.value("route").toObject().value("rules").toArray()[0].toObject().value("action") == "resolve",
              "HTTP proxy and health requests resolve IPv4 before remote dispatch");
        check(ipv4Only.value("inbounds").toArray()[0].toObject().value("address").toArray().size() == 2,
              "IPv4 DNS policy preserves IPv6 interception in TUN");
        check(buildSingBoxConfig(*trojan, true, {}, false).value("dns").toObject().value("strategy").isUndefined(),
              "dual-stack DNS remains explicitly selectable");
    }
    const auto diagnostic = classifyCoreDiagnostic("x509: certificate invalid at synthetic-private-host:443 password=synthetic-secret");
    check(!diagnostic.isEmpty() && !diagnostic.contains("synthetic"), "core diagnostics never echo input secrets");
    check(classifyCoreDiagnostic("unrecognized private diagnostic").isEmpty(), "unknown core output is discarded");
    const auto echNode = parseShareLink(QStringLiteral(
        "hy2://user:pass@vpn.example.org:443?sni=front.example.org&fp=chrome&ech=AAH%2BAA%3D%3D"), &error);
    check(echNode.has_value(), "Hysteria2 user:pass auth and ECH import");
    if (echNode) {
        check(echNode->outbound.value("password") == "user:pass", "colon in Hysteria2 auth preserved");
        const auto ech = echNode->outbound.value("tls").toObject().value("ech").toObject();
        check(ech.value("enabled").toBool(), "ECH enabled");
        check(!echNode->outbound.value("tls").toObject().contains("utls"), "QUIC is never configured with TCP uTLS");
        check(!echNode->warnings.isEmpty(), "unsupported QUIC fp is explained, not silently mapped");
        check(ech.value("config").toArray().at(0).toString().contains("AAH+AA=="), "ECH plus and padding preserved in PEM");
    }
    const auto insecureAlias = parseShareLink(QStringLiteral(
        "tuic://11111111-2222-4333-8444-555555555555:pass@vpn.example.org:443?allow_insecure=1"), &error);
    check(insecureAlias && insecureAlias->outbound.value("tls").toObject().value("insecure").toBool(),
          "TUIC allow_insecure alias parsed");
    const auto encodedPassword = parseShareLink(QStringLiteral(
        "trojan://synthetic%3Apass%40word@vpn.example.org:443"), &error);
    check(encodedPassword && encodedPassword->outbound.value("password") == "synthetic:pass@word",
          "percent-encoded Trojan credentials decoded exactly once");
    const auto semanticDuplicates = parseSubscriptionPayload(
        "trojan://fake@vpn.example.org:443?sni=front.example.org&type=tcp#First\n"
        "trojan://fake@vpn.example.org:443?type=tcp&sni=front.example.org#Second\n"
        "tg://proxy?server=synthetic.example&port=443&secret=synthetic", &error);
    check(semanticDuplicates && semanticDuplicates->profiles.size() == 1 && semanticDuplicates->duplicates == 1,
          "semantic duplicates ignore label and query order");
    check(semanticDuplicates && semanticDuplicates->skipped == 1 && !semanticDuplicates->skippedReasons.isEmpty(),
          "unsupported Telegram proxy has an explanation");
    if (trojan) {
        const auto tun = buildSingBoxConfig(*trojan).value("inbounds").toArray()[0].toObject();
        check(tun.value("iproute2_table_index").toInt() == 2037, "dedicated CachyVPN route table");
        check(tun.value("iproute2_rule_index").toInt() == 11000, "dedicated CachyVPN policy priority");
    }
    std::printf("CachyVPN profile tests: %s (%d errors)\n", errors ? "FAIL" : "PASS", errors);
    qInfo() << "CachyVPN profile tests:" << (errors == 0 ? "PASS" : "FAIL") << "errors:" << errors;
    return errors == 0 ? 0 : 1;
}
