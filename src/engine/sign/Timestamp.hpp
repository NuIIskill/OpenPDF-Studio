#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <optional>

/// Trusted timestamps (RFC 3161): fetched from a server, carried in the signature they confirm.
namespace Timestamp {

struct Token {
    QByteArray der;
    QByteArray content;
    QDateTime  time;
    bool       matches { false };
};

QByteArray fetch(const QString &server, const QByteArray &cms);
QByteArray embedded(const QByteArray &cms, const QByteArray &token);
std::optional<Token> of(const QByteArray &cms);

}
