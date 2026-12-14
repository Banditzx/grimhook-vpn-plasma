#include "subscription.h"

#include <QSet>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QStringList>

namespace {
constexpr qsizetype kMaxSubscriptionBytes = 512 * 1024;
constexpr qsizetype kMaxLineBytes = 8192;
constexpr qsizetype kMaxLines = 2000;

bool hasUriLine(const QByteArray &text)
{
    const QByteArray lower = text.toLower();
    return lower.contains("vless://") || lower.contains("trojan://") ||
           lower.contains("tuic://") || lower.contains("hysteria2://") ||
           lower.contains("hy2://") || lower.contains("vmess://") ||
           lower.contains("ss://") || lower.contains("mtproto://") || lower.contains("tg://");
}
}

std::optional<SubscriptionResult> parseSubscriptionPayload(const QByteArray &payload, QString *error)
{
    if (error) error->clear();
    if (payload.isEmpty() || payload.size() > kMaxSubscriptionBytes) {
        if (error) *error = QStringLiteral("Подписка пуста или превышает 512 КиБ.");
        return std::nullopt;
    }

    QByteArray text = payload.trimmed();
    if (!hasUriLine(text)) {
        // Classical v2rayN subscription: the entire newline-separated URI list is Base64.
        QByteArray encoded;
        encoded.reserve(text.size());
        for (const char character : text) {
            if (character != '\r' && character != '\n' && character != ' ' && character != '\t')
                encoded.append(character);
        }
        const auto decoded = QByteArray::fromBase64Encoding(encoded, QByteArray::AbortOnBase64DecodingErrors);
        if (decoded && decoded.decoded.size() <= kMaxSubscriptionBytes && hasUriLine(decoded.decoded))
            text = decoded.decoded;
    }
    if (!hasUriLine(text)) {
        if (error) *error = QStringLiteral(
            "Не удалось найти ссылки узлов. Используй ссылку SUB (обычный/base64 список), а не CLASH/YAML или HTML.");
        return std::nullopt;
    }

    SubscriptionResult result;
    QSet<QByteArray> seen;
    const auto lines = text.split('\n');
    if (lines.size() > kMaxLines) {
        if (error) *error = QStringLiteral("Подписка содержит слишком много строк.");
        return std::nullopt;
    }
    for (QByteArray line : lines) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#')) continue;
        if (line.size() > kMaxLineBytes) {
            ++result.skipped;
            const QString reason = QStringLiteral("Ссылка превышает 8192 байта");
            result.skippedReasons.insert(reason, result.skippedReasons.value(reason).toInt() + 1);
            continue;
        }
        if (seen.contains(line)) { ++result.duplicates; continue; }
        seen.insert(line);

        QString parseError;
        auto profile = parseShareLink(QString::fromUtf8(line), &parseError);
        if (!profile) {
            ++result.skipped;
            // Parser errors are fixed strings; never put the original URI in this map.
            const QString reason = line.toLower().startsWith("tg://") || line.toLower().startsWith("mtproto://")
                ? QStringLiteral("Telegram MTProxy не является VPN-протоколом CachyVPN") : parseError;
            result.skippedReasons.insert(reason, result.skippedReasons.value(reason).toInt() + 1);
            const QByteArray lower = line.toLower();
            if ((lower.startsWith("vless://") || lower.startsWith("trojan://")) &&
                (lower.contains("type=xhttp") || lower.contains("type=splithttp")))
                ++result.xhttpSkipped;
            continue;
        }
        const QByteArray identity = QCryptographicHash::hash(
            QJsonDocument(profile->outbound).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256);
        if (seen.contains(identity)) { ++result.duplicates; continue; }
        seen.insert(identity);
        if (result.profiles.size() >= 250) {
            if (error) *error = QStringLiteral("Подписка содержит более 250 поддерживаемых узлов.");
            return std::nullopt;
        }
        if (profile->engine == QLatin1String("xray")) ++result.xhttpImported;
        result.profiles.push_back(std::move(*profile));
    }
    if (result.profiles.isEmpty()) {
        if (error) *error = QStringLiteral(
            "Нет совместимых узлов VLESS, Trojan, TUIC или Hysteria2. Остальные протоколы пропущены.");
        return std::nullopt;
    }
    return result;
}
