#pragma once

#include "profile.h"

#include <QByteArray>
#include <QString>
#include <QVector>
#include <optional>

struct SubscriptionResult {
    QVector<Profile> profiles;
    int skipped = 0;
    QJsonObject skippedReasons;
    int duplicates = 0;
    int xhttpImported = 0; // VLESS XHTTP profiles use the optional Xray core.
    int xhttpSkipped = 0; // Malformed or unsupported XHTTP links.
};

// Parses standard SUB-style plain URI lists or whole-list Base64 subscriptions.
// This function NEVER fetches a network URL and never prints credentials.
// Unsupported and malformed individual nodes are skipped, not executed.
std::optional<SubscriptionResult> parseSubscriptionPayload(const QByteArray &payload, QString *error);
