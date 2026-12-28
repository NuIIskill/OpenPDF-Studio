#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QDateTime>
#include <QList>
#include <QString>

#include <optional>

/// Reads the DER of certificates and signatures.
namespace Der {

constexpr char kInteger  = 0x02;
constexpr char kBits     = 0x03;
constexpr char kOctets   = 0x04;
constexpr char kOid      = 0x06;
constexpr char kSequence = 0x30;
constexpr char kSet      = 0x31;
constexpr char kContext0 = char(0xA0);
constexpr char kContext1 = char(0xA1);
constexpr char kContext2 = char(0xA2);

struct Item {
    char           tag { 0 };
    QByteArrayView content;
    QByteArrayView whole;
};

/// Takes the items of a value one after the other; an unreadable one ends it.
class Reader
{
public:
    explicit Reader(QByteArrayView data) : m_rest(data) {}

    std::optional<Item> next();
    std::optional<Item> next(char tag);
    std::optional<Item> skipTo(char tag);

private:
    QByteArrayView m_rest;
};

/// BER as some programs write it, with lengths left open, as DER.
QByteArray definite(const QByteArray &ber);

struct X509 {
    QByteArray der;
    QByteArray serial;
    QByteArray issuerDer;
    QByteArray keyAlgorithm;
    QByteArray keyId;
    QString    name;
    QString    distinguishedName;
    QString    issuer;
    QDateTime  validFrom;
    QDateTime  validTo;
    QList<QByteArray> purposes;
};

std::optional<X509> certificate(QByteArrayView der);
std::optional<X509> certificateFile(const QByteArray &file);
QByteArray name(const QString &common, const QString &organization, const QString &email);

}
