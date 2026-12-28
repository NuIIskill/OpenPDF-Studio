#include "Der.hpp"

#include "engine/sign/CertificateProvider.hpp"

#include <QHash>
#include <QStringDecoder>
#include <QStringList>
#include <QTimeZone>

#include <algorithm>

namespace {

using namespace Der;

constexpr char kUtf8     = 0x0C;
constexpr char kIa5      = 0x16;
constexpr char kUtcTime  = 0x17;
constexpr char kTime     = 0x18;
constexpr char kBmp      = 0x1E;
constexpr int  kMaxDepth = 24;

const QByteArray kCommonName   = QByteArray::fromHex("550403");
const QByteArray kOrganization = QByteArray::fromHex("55040a");
const QByteArray kEmail        = QByteArray::fromHex("2a864886f70d010901");
const QByteArray kSubjectKeyId = QByteArray::fromHex("551d0e");
const QByteArray kExtendedUse  = QByteArray::fromHex("551d25");

QString attributeName(QByteArrayView oid)
{
    static const QHash<QByteArray, QString> names {
        { kCommonName, QStringLiteral("CN") },
        { kOrganization, QStringLiteral("O") },
        { kEmail, QStringLiteral("EMAIL") },
        { QByteArray::fromHex("550404"), QStringLiteral("SN") },
        { QByteArray::fromHex("550405"), QStringLiteral("serialNumber") },
        { QByteArray::fromHex("550406"), QStringLiteral("C") },
        { QByteArray::fromHex("550407"), QStringLiteral("L") },
        { QByteArray::fromHex("550408"), QStringLiteral("ST") },
        { QByteArray::fromHex("55040b"), QStringLiteral("OU") },
        { QByteArray::fromHex("55040c"), QStringLiteral("title") },
        { QByteArray::fromHex("55042a"), QStringLiteral("givenName") },
    };
    return names.value(oid.toByteArray());
}

QString text(const Item &item)
{
    if (item.tag == kUtf8) return QString::fromUtf8(item.content);
    if (item.tag == kBmp)  return QStringDecoder(QStringDecoder::Utf16BE)(item.content);
    return QString::fromLatin1(item.content);
}

// The common name, else all of it, and all of it as "EMAIL=...,O=...,CN=...", the last part first.
void readName(QByteArrayView rdns, QString *common, QString *all)
{
    QStringList parts;
    Reader sets(rdns);
    while (const auto set = sets.next(kSet)) {
        Reader pairs(set->content);
        while (const auto pair = pairs.next(kSequence)) {
            Reader fields(pair->content);
            const auto oid = fields.next(kOid);
            const auto value = oid ? fields.next() : std::nullopt;
            if (!value) continue;
            if (common && common->isEmpty() && oid->content == kCommonName) *common = text(*value);
            const QString name = attributeName(oid->content);
            if (!name.isEmpty()) parts.prepend(name + u'=' + text(*value));
        }
    }
    const QString joined = parts.join(u',');
    if (common && common->isEmpty()) *common = joined;
    if (all) *all = joined;
}

QDateTime time(const std::optional<Item> &item)
{
    if (!item || (item->tag != kUtcTime && item->tag != kTime)) return {};
    QString digits = QString::fromLatin1(item->content);
    if (!digits.endsWith(u'Z')) return {};
    if (item->tag == kUtcTime) digits.prepend(digits.left(2).toInt() < 50 ? u"20" : u"19");
    QDateTime at = QDateTime::fromString(digits.left(14), QStringLiteral("yyyyMMddHHmmss"));
    at.setTimeZone(QTimeZone::UTC);
    return at;
}

bool hasOpenLength(QByteArrayView data, int depth = 0)
{
    // An open length is written as 80; Reader stops there.
    Reader items(data);
    qsizetype read = 0;
    while (const auto item = items.next()) {
        read += item->whole.size();
        if ((item->tag & 0x20) && depth < kMaxDepth && hasOpenLength(item->content, depth + 1)) return true;
    }
    return data.size() >= read + 2 && uchar(data[read + 1]) == 0x80;
}

// Rewrites the item at the front of data, takes it off, and gives nothing if it is broken.
QByteArray rewritten(QByteArrayView &data, int depth)
{
    if (data.size() < 2 || depth > kMaxDepth) return {};
    char tag = data[0];
    QByteArrayView content;
    const bool open = uchar(data[1]) == 0x80;
    if (open) {
        data = data.sliced(2);
    } else {
        const auto item = Reader(data).next();
        if (!item) return {};
        data = data.sliced(item->whole.size());
        if (!(tag & 0x20)) return item->whole.toByteArray();
        content = item->content;
    }

    // Octets sent in pieces are one value.
    const bool pieces = tag == char(kOctets | 0x20);
    QByteArray out;
    QByteArrayView &rest = open ? data : content;
    while (!rest.isEmpty()) {
        if (open && rest.startsWith(QByteArrayView("\0\0", 2))) break;
        const QByteArray child = rewritten(rest, depth + 1);
        if (child.isEmpty()) return {};
        const auto octets = pieces ? Reader(child).next(kOctets) : std::nullopt;
        if (pieces && !octets) return {};
        out += pieces ? octets->content.toByteArray() : child;
    }
    if (open) {
        if (rest.size() < 2) return {};
        rest = rest.sliced(2);
    }
    if (pieces) tag = kOctets;
    return Cms::item(tag, out);
}

}

std::optional<Item> Reader::next()
{
    if (m_rest.size() < 2) return std::nullopt;
    qsizetype header = 2, length = uchar(m_rest[1]);
    if (length & 0x80) {
        const qsizetype count = length & 0x7F;
        if (count == 0 || count > 4 || m_rest.size() < 2 + count) return std::nullopt;
        length = 0;
        for (qsizetype i = 0; i < count; ++i) length = (length << 8) | uchar(m_rest[2 + i]);
        header += count;
    }
    if (length > m_rest.size() - header) return std::nullopt;
    const Item item { m_rest[0], m_rest.sliced(header, length), m_rest.first(header + length) };
    m_rest = m_rest.sliced(header + length);
    return item;
}

std::optional<Item> Reader::next(char tag)
{
    const QByteArrayView before = m_rest;
    const auto item = next();
    if (item && item->tag == tag) return item;
    m_rest = before;
    return std::nullopt;
}

std::optional<Item> Reader::skipTo(char tag)
{
    while (const auto item = next())
        if (item->tag == tag) return item;
    return std::nullopt;
}

QByteArray Der::definite(const QByteArray &ber)
{
    if (!hasOpenLength(ber)) return ber;
    QByteArrayView data(ber);
    return rewritten(data, 0);
}

std::optional<X509> Der::certificate(QByteArrayView der)
{
    const auto whole = Reader(der).next(kSequence);
    const auto body = whole ? Reader(whole->content).next(kSequence) : std::nullopt;
    if (!body) return std::nullopt;

    X509 out;
    out.der = whole->whole.toByteArray();
    Reader fields(body->content);
    fields.next(kContext0);
    const auto serial = fields.next(kInteger);
    const auto algorithm = serial ? fields.next(kSequence) : std::nullopt;
    const auto issuer = algorithm ? fields.next(kSequence) : std::nullopt;
    const auto validity = issuer ? fields.next(kSequence) : std::nullopt;
    const auto subject = validity ? fields.next(kSequence) : std::nullopt;
    if (!subject) return std::nullopt;

    out.serial    = serial->whole.toByteArray();
    out.issuerDer = issuer->whole.toByteArray();
    readName(issuer->content, &out.issuer, nullptr);
    readName(subject->content, &out.name, &out.distinguishedName);
    Reader times(validity->content);
    out.validFrom = time(times.next());
    out.validTo   = time(times.next());

    if (const auto key = fields.next(kSequence)) {
        const auto kind = Reader(key->content).next(kSequence);
        const auto oid = kind ? Reader(kind->content).next(kOid) : std::nullopt;
        if (oid) out.keyAlgorithm = oid->content.toByteArray();
    }
    const auto wrapper = fields.skipTo(char(0xA3));
    const auto extensions = wrapper ? Reader(wrapper->content).next(kSequence) : std::nullopt;
    if (!extensions) return out;
    Reader list(extensions->content);
    while (const auto extension = list.next(kSequence)) {
        Reader parts(extension->content);
        const auto oid = parts.next(kOid);
        const auto value = oid ? parts.skipTo(kOctets) : std::nullopt;
        if (!value) continue;
        if (oid->content == kSubjectKeyId) {
            if (const auto id = Reader(value->content).next(kOctets)) out.keyId = id->content.toByteArray();
        } else if (oid->content == kExtendedUse) {
            const auto uses = Reader(value->content).next(kSequence);
            Reader use(uses ? uses->content : QByteArrayView());
            while (const auto purpose = use.next(kOid)) out.purposes << purpose->content.toByteArray();
        }
    }
    return out;
}

std::optional<X509> Der::certificateFile(const QByteArray &file)
{
    const QByteArray begin = "-----BEGIN CERTIFICATE-----";
    const qsizetype from = file.indexOf(begin);
    if (from < 0) return certificate(file);
    const qsizetype to = file.indexOf("-----END", from);
    return certificate(QByteArray::fromBase64(file.mid(from + begin.size(), to - from - begin.size())));
}

QByteArray Der::name(const QString &common, const QString &organization, const QString &email)
{
    const auto part = [](const QByteArray &oid, char tag, const QString &value) {
        return value.isEmpty() ? QByteArray()
                               : Cms::item(kSet, Cms::item(kSequence, Cms::item(kOid, oid)
                                                                          + Cms::item(tag, value.toUtf8())));
    };
    const bool plain = std::all_of(email.cbegin(), email.cend(), [](QChar c) { return c.unicode() < 0x80; });
    return Cms::item(kSequence, part(kCommonName, kUtf8, common) + part(kOrganization, kUtf8, organization)
                                    + part(kEmail, plain ? kIa5 : kUtf8, email));
}
