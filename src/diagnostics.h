#pragma once
#include <QByteArray>
#include <QString>

// Returns only fixed, credential-free messages. Never return raw core output.
inline QString classifyCoreDiagnostic(const QByteArray &output)
{
    const auto text = output.toLower();
    if (text.contains("address already in use"))
        return QStringLiteral("Локальный порт или интерфейс уже занят другим процессом.");
    if (text.contains("operation not permitted") || text.contains("permission denied"))
        return QStringLiteral("Недостаточно прав для TUN, маршрутов или firewall.");
    if (text.contains("x509: certificate is valid for"))
        return QStringLiteral("SNI из профиля не совпадает с сертификатом сервера. Проверь ссылку у поставщика; проверка TLS не отключена.");
    if (text.contains("unsupported usage for utls"))
        return QStringLiteral("QUIC несовместим с uTLS. Повторно импортируй профиль исправленным парсером.");
    if (text.contains("unknown field") || text.contains("unknown protocol") || text.contains("unsupported"))
        return QStringLiteral("Установленная версия ядра не поддерживает параметр конфигурации.");
    if (text.contains("ech"))
        return QStringLiteral("Ошибка ECH. Проверь ECHConfigList и поддержку ECH ядром.");
    if (text.contains("reality") || text.contains("mldsa"))
        return QStringLiteral("Ошибка REALITY. Проверь SNI, pbk, sid и pqv.");
    if (text.contains("certificate") || text.contains("x509"))
        return QStringLiteral("Ошибка проверки TLS-сертификата. Проверь SNI и системное время.");
    if (text.contains("quic") && (text.contains("timeout") || text.contains("timed out")))
        return QStringLiteral("Тайм-аут QUIC. Проверь доступность UDP и параметры сервера.");
    if (text.contains("no such host") || text.contains("dns"))
        return QStringLiteral("Ошибка DNS-разрешения. Проверь bootstrap DNS и маршруты.");
    if (text.contains("connection refused"))
        return QStringLiteral("Сервер отклонил соединение. Проверь адрес и порт узла.");
    if (text.contains("handshake"))
        return QStringLiteral("Ошибка согласования TLS/QUIC. Проверь параметры узла.");
    return {};
}
