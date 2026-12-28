#include "engine/sign/Timestamp.hpp"
#include "engine/sign/CertificateProvider.hpp"

#include <QCryptographicHash>
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QTimeZone>
#include <QUrl>

#include <memory>

#ifdef OPENPDF_MOBILE
#include "HttpsNetwork.hpp"
#endif

namespace {

constexpr int    kTimeoutMs     = 15000;
constexpr qint64 kMaxReplyBytes = 1024 * 1024;

constexpr char kInteger     = 0x02;
constexpr char kOctets      = 0x04;
constexpr char kOid         = 0x06;
constexpr char kTime        = 0x18;
constexpr char kSequence    = 0x30;
constexpr char kSet         = 0x31;
constexpr char kContext0    = char(0xA0);
constexpr char kContext1    = char(0xA1);

const QByteArray kTokenAttribute = QByteArray::fromHex("2a864886f70d010910020e");
const QByteArray kTstInfo        = QByteArray::fromHex("2a864886f70d0109100104");
const QByteArray kSha256         = QByteArray::fromHex("608648016503040201");

struct Item {
    char           tag { 0 };
    QByteArrayView content;
    QByteArrayView whole;
};

// Takes the DER items of a value one after the other; an unreadable one ends it.
class Reader
{
public:
    explicit Reader(QByteArrayView data) : m_rest(data) {}

    std::optional<Item> next()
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

    std::optional<Item> next(char tag)
    {
        const std::optional<Item> item = next();
        return item && item->tag == tag ? item : std::nullopt;
    }

    std::optional<Item> find(char tag)
    {
        while (const std::optional<Item> item = next())
            if (item->tag == tag) return item;
        return std::nullopt;
    }

private:
    QByteArrayView m_rest;
};

struct SignedMessage {
    Item                contentInfo;
    Item                wrapper;
    Item                signedData;
    Item                encapsulated;
    Item                signers;
    Item                signer;
    Item                signature;
    std::optional<Item> unsignedAttributes;
};

std::optional<SignedMessage> read(QByteArrayView der)
{
    SignedMessage m;
    const auto contentInfo = Reader(der).next(kSequence);
    if (!contentInfo) return std::nullopt;
    const auto wrapper = Reader(contentInfo->content).find(kContext0);
    const auto signedData = wrapper ? Reader(wrapper->content).next(kSequence) : std::nullopt;
    if (!signedData) return std::nullopt;

    Reader parts(signedData->content);
    if (!parts.next(kInteger) || !parts.next(kSet)) return std::nullopt;
    const auto encapsulated = parts.next(kSequence);
    const auto signers = encapsulated ? parts.find(kSet) : std::nullopt;
    const auto signer = signers ? Reader(signers->content).next(kSequence) : std::nullopt;
    if (!signer) return std::nullopt;

    Reader fields(signer->content);
    const auto signature = fields.find(kOctets);
    if (!signature) return std::nullopt;
    return SignedMessage { *contentInfo, *wrapper, *signedData, *encapsulated, *signers, *signer,
                           *signature, fields.next(kContext1) };
}

QByteArray replaced(const Item &outer, const Item &inner, const QByteArray &with)
{
    const qsizetype at = inner.whole.data() - outer.content.data();
    return Cms::item(outer.tag, outer.content.first(at).toByteArray() + with
                                    + outer.content.sliced(at + inner.whole.size()).toByteArray());
}

QDateTime parsedTime(QByteArrayView value)
{
    const QString text = QString::fromLatin1(value);
    if (!text.endsWith(QLatin1Char('Z'))) return {};
    QDateTime time = QDateTime::fromString(text.left(14), QStringLiteral("yyyyMMddHHmmss"));
    time.setTimeZone(QTimeZone::UTC);
    return time;
}

struct Stamped {
    QByteArray content;
    QByteArray algorithm;
    QByteArray hash;
    QByteArray nonce;
    QDateTime  time;
};

std::optional<Stamped> readToken(const QByteArray &token)
{
    const auto message = read(token);
    if (!message) return std::nullopt;
    Reader encapsulated(message->encapsulated.content);
    const auto type = encapsulated.next(kOid);
    const auto wrapper = type && type->content == kTstInfo ? encapsulated.next(kContext0) : std::nullopt;
    const auto content = wrapper ? Reader(wrapper->content).next(kOctets) : std::nullopt;
    const auto info = content ? Reader(content->content).next(kSequence) : std::nullopt;
    if (!info) return std::nullopt;

    Reader fields(info->content);
    if (!fields.next(kInteger) || !fields.next(kOid)) return std::nullopt;
    const auto imprint = fields.next(kSequence);
    if (!imprint || !fields.next(kInteger)) return std::nullopt;
    const auto time = fields.next(kTime);
    Reader imprintFields(imprint->content);
    const auto algorithm = imprintFields.next(kSequence);
    const auto oid = algorithm ? Reader(algorithm->content).next(kOid) : std::nullopt;
    const auto hash = oid ? imprintFields.next(kOctets) : std::nullopt;
    if (!time || !hash) return std::nullopt;

    Stamped out { content->content.toByteArray(), oid->content.toByteArray(),
                  hash->content.toByteArray(), {}, parsedTime(time->content) };
    if (const auto nonce = fields.find(kInteger)) out.nonce = nonce->content.toByteArray();
    return out;
}

std::optional<QCryptographicHash::Algorithm> algorithmOf(const QByteArray &oid)
{
    if (oid == kSha256)                                   return QCryptographicHash::Sha256;
    if (oid == QByteArray::fromHex("608648016503040202")) return QCryptographicHash::Sha384;
    if (oid == QByteArray::fromHex("608648016503040203")) return QCryptographicHash::Sha512;
    if (oid == QByteArray::fromHex("2b0e03021a"))         return QCryptographicHash::Sha1;
    return std::nullopt;
}

QByteArray queryFor(const QByteArray &hash, const QByteArray &nonce)
{
    const QByteArray algorithm = Cms::item(kSequence, Cms::item(kOid, kSha256) + QByteArray("\x05\x00", 2));
    const QByteArray imprint = Cms::item(kSequence, algorithm + Cms::item(kOctets, hash));
    return Cms::item(kSequence, QByteArray("\x02\x01\x01", 3) + imprint
                                    + Cms::item(kInteger, nonce) + QByteArray("\x01\x01\xFF", 3));
}

QByteArray post(const QUrl &server, const QByteArray &query)
{
#ifdef OPENPDF_MOBILE
    HttpsNetwork network;
#else
    QNetworkAccessManager network;
#endif
    QNetworkRequest request(server);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/timestamp-query"));
    request.setRawHeader("Accept", "application/timestamp-reply");
    request.setTransferTimeout(kTimeoutMs);

    QEventLoop loop;
    const std::unique_ptr<QNetworkReply> reply(network.post(request, query));
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    return reply->error() == QNetworkReply::NoError && reply->size() <= kMaxReplyBytes
        ? reply->readAll() : QByteArray();
}

}

namespace Timestamp {

QByteArray fetch(const QString &server, const QByteArray &cms)
{
    const auto message = read(cms);
    if (!message) return {};
    const QByteArray hash = QCryptographicHash::hash(message->signature.content,
                                                     QCryptographicHash::Sha256);
    QByteArray nonce(8, Qt::Uninitialized);
    for (char &byte : nonce) byte = char(QRandomGenerator::system()->bounded(256));
    nonce[0] = char((nonce[0] & 0x3F) | 0x40);

    const QByteArray answer = post(QUrl(server), queryFor(hash, nonce));
    const auto response = Reader(answer).next(kSequence);
    if (!response) return {};
    Reader parts(response->content);
    const auto status = parts.next(kSequence);
    const auto code = status ? Reader(status->content).next(kInteger) : std::nullopt;
    const bool granted = code && code->content.size() == 1 && uchar(code->content[0]) <= 1;
    const auto token = granted ? parts.next(kSequence) : std::nullopt;
    if (!token) return {};

    const QByteArray der = token->whole.toByteArray();
    const auto stamped = readToken(der);
    return stamped && stamped->algorithm == kSha256 && stamped->hash == hash
               && stamped->nonce == nonce && stamped->time.isValid()
        ? der : QByteArray();
}

QByteArray embedded(const QByteArray &cms, const QByteArray &token)
{
    const auto m = read(cms);
    if (!m) return {};
    const QByteArray attribute = Cms::item(kSequence, Cms::item(kOid, kTokenAttribute)
                                                          + Cms::item(kSet, token));
    QByteArray signer;
    if (m->unsignedAttributes) {
        signer = replaced(m->signer, *m->unsignedAttributes,
                          Cms::item(kContext1, m->unsignedAttributes->content.toByteArray() + attribute));
    } else {
        signer = Cms::item(kSequence, m->signer.content.toByteArray() + Cms::item(kContext1, attribute));
    }
    const QByteArray signers = replaced(m->signers, m->signer, signer);
    const QByteArray signedData = replaced(m->signedData, m->signers, signers);
    return replaced(m->contentInfo, m->wrapper, replaced(m->wrapper, m->signedData, signedData));
}

std::optional<Token> of(const QByteArray &cms)
{
    const auto message = read(cms);
    if (!message || !message->unsignedAttributes) return std::nullopt;
    Reader attributes(message->unsignedAttributes->content);
    while (const auto attribute = attributes.next(kSequence)) {
        Reader parts(attribute->content);
        const auto oid = parts.next(kOid);
        if (!oid || oid->content != kTokenAttribute) continue;
        const auto values = parts.next(kSet);
        const auto value = values ? Reader(values->content).next(kSequence) : std::nullopt;
        Token token;
        if (!value) return token;
        token.der = value->whole.toByteArray();
        if (const auto stamped = readToken(token.der)) {
            const auto algorithm = algorithmOf(stamped->algorithm);
            token.content = stamped->content;
            token.time    = stamped->time;
            token.matches = algorithm && token.time.isValid()
                         && stamped->hash == QCryptographicHash::hash(message->signature.content, *algorithm);
        }
        return token;
    }
    return std::nullopt;
}

}
