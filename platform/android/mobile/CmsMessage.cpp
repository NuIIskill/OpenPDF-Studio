#include "CmsMessage.hpp"

#include "engine/sign/CertificateProvider.hpp"

#include <algorithm>
#include <optional>

namespace {

using namespace Der;
using Hash = QCryptographicHash::Algorithm;

const QByteArray kData          = QByteArray::fromHex("2a864886f70d010701");
const QByteArray kSignedData    = QByteArray::fromHex("2a864886f70d010702");
const QByteArray kContentType   = QByteArray::fromHex("2a864886f70d010903");
const QByteArray kMessageDigest = QByteArray::fromHex("2a864886f70d010904");
const QByteArray kCertificateV2 = QByteArray::fromHex("2a864886f70d010910022f");
const QByteArray kSha256        = QByteArray::fromHex("608648016503040201");
const QByteArray kRsa           = QByteArray::fromHex("2a864886f70d010101");
const QByteArray kMgf1          = QByteArray::fromHex("2a864886f70d010108");
const QByteArray kEcSha256      = QByteArray::fromHex("2a8648ce3d040302");
const QByteArray kNull          = QByteArray("\x05\x00", 2);

std::optional<Hash> hashOf(QByteArrayView oid)
{
    static const QHash<QByteArray, Hash> known {
        { QByteArray::fromHex("2b0e03021a"), Hash::Sha1 },
        { QByteArray::fromHex("608648016503040204"), Hash::Sha224 },
        { kSha256, Hash::Sha256 },
        { QByteArray::fromHex("608648016503040202"), Hash::Sha384 },
        { QByteArray::fromHex("608648016503040203"), Hash::Sha512 },
    };
    const auto it = known.constFind(oid.toByteArray());
    return it == known.cend() ? std::nullopt : std::optional(*it);
}

std::optional<Hash> hashIn(QByteArrayView algorithm)
{
    const auto oid = Reader(algorithm).next(kOid);
    return oid ? hashOf(oid->content) : std::nullopt;
}

// The parameters of RSASSA-PSS; what they leave out is SHA-1 and 20 bytes of salt.
bool readPss(QByteArrayView parameters, CmsMessage::Signature *out)
{
    out->hash = out->mask = Hash::Sha1;
    out->salt = 20;
    Reader fields(parameters);
    if (const auto part = fields.next(kContext0)) {
        const auto algorithm = Reader(part->content).next(kSequence);
        const auto hash = algorithm ? hashIn(algorithm->content) : std::nullopt;
        if (!hash) return false;
        out->hash = *hash;
    }
    if (const auto part = fields.next(kContext1)) {
        const auto algorithm = Reader(part->content).next(kSequence);
        Reader mask(algorithm ? algorithm->content : QByteArrayView());
        const auto oid = mask.next(kOid);
        const auto inner = oid && oid->content == kMgf1 ? mask.next(kSequence) : std::nullopt;
        const auto hash = inner ? hashIn(inner->content) : std::nullopt;
        if (!hash) return false;
        out->mask = *hash;
    }
    if (const auto part = fields.next(kContext2)) {
        const auto length = Reader(part->content).next(kInteger);
        if (!length || length->content.isEmpty() || length->content.size() > 2) return false;
        out->salt = 0;
        for (const char byte : length->content) out->salt = (out->salt << 8) | uchar(byte);
    }
    return true;
}

// Which key signs, and the hash where the algorithm names one itself.
bool readAlgorithm(QByteArrayView algorithm, CmsMessage::Signature *out)
{
    struct Known { CmsMessage::Key key; std::optional<Hash> hash; };
    using Key = CmsMessage::Key;
    static const QHash<QByteArray, Known> known {
        { kRsa, { Key::Rsa, {} } },
        { QByteArray::fromHex("2a864886f70d010105"), { Key::Rsa, Hash::Sha1 } },
        { QByteArray::fromHex("2a864886f70d01010e"), { Key::Rsa, Hash::Sha224 } },
        { QByteArray::fromHex("2a864886f70d01010b"), { Key::Rsa, Hash::Sha256 } },
        { QByteArray::fromHex("2a864886f70d01010c"), { Key::Rsa, Hash::Sha384 } },
        { QByteArray::fromHex("2a864886f70d01010d"), { Key::Rsa, Hash::Sha512 } },
        { QByteArray::fromHex("2a864886f70d01010a"), { Key::RsaPss, {} } },
        { QByteArray::fromHex("2a8648ce3d0201"), { Key::Ec, {} } },
        { QByteArray::fromHex("2a8648ce3d0401"), { Key::Ec, Hash::Sha1 } },
        { QByteArray::fromHex("2a8648ce3d040301"), { Key::Ec, Hash::Sha224 } },
        { kEcSha256, { Key::Ec, Hash::Sha256 } },
        { QByteArray::fromHex("2a8648ce3d040303"), { Key::Ec, Hash::Sha384 } },
        { QByteArray::fromHex("2a8648ce3d040304"), { Key::Ec, Hash::Sha512 } },
    };
    Reader fields(algorithm);
    const auto oid = fields.next(kOid);
    const auto it = oid ? known.constFind(oid->content.toByteArray()) : known.cend();
    if (it == known.cend()) return false;
    out->key = it->key;
    if (it->hash) out->hash = *it->hash;
    if (it->key != Key::RsaPss) return true;
    const auto parameters = fields.next(kSequence);
    return readPss(parameters ? parameters->content : QByteArrayView(), out);
}

QByteArray hashed(const QList<QByteArrayView> &data, Hash algorithm)
{
    QCryptographicHash hash(algorithm);
    for (QByteArrayView part : data) hash.addData(part);
    return hash.result();
}

// The digest among the signed attributes is the data's own.
bool digestMatches(QByteArrayView attributes, const QByteArray &digest)
{
    Reader list(attributes);
    while (const auto attribute = list.next(kSequence)) {
        Reader parts(attribute->content);
        const auto oid = parts.next(kOid);
        if (!oid || oid->content != kMessageDigest) continue;
        const auto values = parts.next(kSet);
        const auto value = values ? Reader(values->content).next(kOctets) : std::nullopt;
        return value && value->content == digest;
    }
    return false;
}

int find(const QList<X509> &certificates, const Item &id)
{
    for (int i = 0; i < certificates.size(); ++i) {
        const X509 &c = certificates.at(i);
        if (id.tag == kSequence ? id.content == c.issuerDer + c.serial
                                : !c.keyId.isEmpty() && id.content == c.keyId)
            return i;
    }
    return -1;
}

QByteArray attribute(const QByteArray &oid, const QByteArray &value)
{
    return Cms::item(kSequence, Cms::item(kOid, oid) + Cms::item(kSet, value));
}

}

CmsMessage CmsMessage::read(const QByteArray &cms, const QList<QByteArrayView> &data)
{
    CmsMessage out;
    const QByteArray der = definite(cms);
    const auto info = Reader(der).next(kSequence);
    const auto wrapper = info ? Reader(info->content).skipTo(kContext0) : std::nullopt;
    const auto body = wrapper ? Reader(wrapper->content).next(kSequence) : std::nullopt;
    if (!body) return out;

    Reader parts(body->content);
    if (!parts.next(kInteger) || !parts.next(kSet) || !parts.next(kSequence)) return out;
    if (const auto list = parts.next(kContext0)) {
        Reader items(list->content);
        while (const auto item = items.next())
            if (const auto read = item->tag == kSequence ? certificate(item->whole) : std::nullopt)
                out.certificates << *read;
    }
    const auto signers = parts.skipTo(kSet);
    const auto signerInfo = signers ? Reader(signers->content).next(kSequence) : std::nullopt;
    if (!signerInfo) return out;

    Reader fields(signerInfo->content);
    fields.next(kInteger);
    const auto id = fields.next();
    const auto digest = id ? fields.next(kSequence) : std::nullopt;
    const auto digestHash = digest ? hashIn(digest->content) : std::nullopt;
    const auto attributes = digestHash ? fields.next(kContext0) : std::nullopt;
    const auto algorithm = digestHash ? fields.next(kSequence) : std::nullopt;
    const auto value = algorithm ? fields.next(kOctets) : std::nullopt;
    if (!value) return out;

    out.signer = find(out.certificates, *id);
    out.signature.hash  = *digestHash;
    out.signature.value = value->content.toByteArray();
    if (!readAlgorithm(algorithm->content, &out.signature)) {
        out.signature.key = Key::Unknown;
        return out;
    }
    if (attributes) {
        out.matches = digestMatches(attributes->content, hashed(data, *digestHash));
        out.signature.over = Cms::item(kSet, attributes->content.toByteArray());
    } else {
        out.matches = true;
        for (QByteArrayView part : data) out.signature.over += part;
    }
    return out;
}

QByteArray CmsMessage::attributes(const QByteArray &certificate, const QList<QByteArrayView> &data)
{
    QByteArrayList list {
        attribute(kContentType, Cms::item(kOid, kData)),
        attribute(kMessageDigest, Cms::item(kOctets, hashed(data, Hash::Sha256))),
        attribute(kCertificateV2, Cms::signingCertificateV2(certificate)),
    };
    // A set is signed in the order of its bytes.
    std::sort(list.begin(), list.end());
    return Cms::item(kSet, list.join());
}

QByteArray CmsMessage::write(const QList<QByteArray> &chain, const QByteArray &attributes, Key key,
                             const QByteArray &signature)
{
    const auto own = certificate(chain.value(0));
    const auto signedAttributes = Reader(attributes).next(kSet);
    if (!own || !signedAttributes || signature.isEmpty()) return {};

    const QByteArray version = Cms::item(kInteger, QByteArray(1, '\1'));
    const QByteArray sha256 = Cms::item(kSequence, Cms::item(kOid, kSha256) + kNull);
    const QByteArray algorithm = Cms::item(kSequence, key == Key::Ec ? Cms::item(kOid, kEcSha256)
                                                                     : Cms::item(kOid, kRsa) + kNull);
    const QByteArray signer = Cms::item(kSequence, version
        + Cms::item(kSequence, own->issuerDer + own->serial) + sha256
        + Cms::item(kContext0, signedAttributes->content.toByteArray()) + algorithm
        + Cms::item(kOctets, signature));
    const QByteArray body = Cms::item(kSequence, version + Cms::item(kSet, sha256)
        + Cms::item(kSequence, Cms::item(kOid, kData)) + Cms::item(kContext0, chain.join())
        + Cms::item(kSet, signer));
    return Cms::item(kSequence, Cms::item(kOid, kSignedData) + Cms::item(kContext0, body));
}
