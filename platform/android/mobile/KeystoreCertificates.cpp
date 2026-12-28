#include "KeystoreCertificates.hpp"

#include "CmsMessage.hpp"
#include "engine/sign/CertificateProvider.hpp"

#include <QCryptographicHash>
#include <QRandomGenerator>

#ifdef Q_OS_ANDROID

#include <QJniEnvironment>
#include <QJniObject>

namespace {

constexpr const char *kClass = "com/openpdfstudio/android/Certificates";

const QString    kPrefix      = QStringLiteral("keystore:");
const QByteArray kEcKey       = QByteArray::fromHex("2a8648ce3d0201");
const QByteArray kTimestamping = QByteArray::fromHex("2b06010505070308");

QJniObject javaBytes(QByteArrayView bytes)
{
    QJniEnvironment env;
    jbyteArray array = env->NewByteArray(jsize(bytes.size()));
    env->SetByteArrayRegion(array, 0, jsize(bytes.size()), reinterpret_cast<const jbyte *>(bytes.data()));
    return QJniObject::fromLocalRef(array);
}

QJniObject javaList(const QList<QByteArray> &list)
{
    QJniEnvironment env;
    jclass bytes = env->FindClass("[B");
    jobjectArray array = env->NewObjectArray(jsize(list.size()), bytes, nullptr);
    env->DeleteLocalRef(bytes);
    for (int i = 0; i < list.size(); ++i) env->SetObjectArrayElement(array, i, javaBytes(list.at(i)).object());
    return QJniObject::fromLocalRef(array);
}

QByteArray fromJava(const QJniObject &object)
{
    if (!object.isValid()) return {};
    QJniEnvironment env;
    const auto array = object.object<jbyteArray>();
    QByteArray out(env->GetArrayLength(array), Qt::Uninitialized);
    env->GetByteArrayRegion(array, 0, jsize(out.size()), reinterpret_cast<jbyte *>(out.data()));
    return out;
}

QList<QJniObject> elements(const QJniObject &object)
{
    QList<QJniObject> out;
    if (!object.isValid()) return out;
    QJniEnvironment env;
    const auto array = object.object<jobjectArray>();
    for (jsize i = 0, n = env->GetArrayLength(array); i < n; ++i)
        out << QJniObject::fromLocalRef(env->GetObjectArrayElement(array, i));
    return out;
}

QJniObject javaText(const QString &text) { return QJniObject::fromString(text); }

QList<QByteArray> chainOf(const QString &id)
{
    QList<QByteArray> out;
    if (!id.startsWith(kPrefix)) return out;
    for (const QJniObject &der : elements(QJniObject::callStaticObjectMethod(
             kClass, "chain", "(Ljava/lang/String;)[[B", javaText(id.mid(kPrefix.size())).object<jstring>())))
        out << fromJava(der);
    return out;
}

QString hashName(QCryptographicHash::Algorithm hash)
{
    switch (hash) {
    case QCryptographicHash::Sha1:   return QStringLiteral("SHA-1");
    case QCryptographicHash::Sha224: return QStringLiteral("SHA-224");
    case QCryptographicHash::Sha384: return QStringLiteral("SHA-384");
    case QCryptographicHash::Sha512: return QStringLiteral("SHA-512");
    default:                         return QStringLiteral("SHA-256");
    }
}

bool verified(const Der::X509 &certificate, const CmsMessage::Signature &signature)
{
    using Key = CmsMessage::Key;
    if (signature.key == Key::Unknown) return false;
    const bool pss = signature.key == Key::RsaPss;
    const QString hash = hashName(signature.hash);
    QString algorithm = hash;
    algorithm.remove(u'-').append(signature.key == Key::Ec ? u"withECDSA" : pss ? u"withRSA/PSS" : u"withRSA");
    return QJniObject::callStaticMethod<jboolean>(
        kClass, "verify", "([BLjava/lang/String;Ljava/lang/String;Ljava/lang/String;I[B[B)Z",
        javaBytes(certificate.der).object<jbyteArray>(), javaText(algorithm).object<jstring>(),
        javaText(hash).object<jstring>(), javaText(pss ? hashName(signature.mask) : QString()).object<jstring>(),
        jint(signature.salt), javaBytes(signature.over).object<jbyteArray>(),
        javaBytes(signature.value).object<jbyteArray>());
}

/// Signs with keys in Android's keystore and checks signatures with Android's crypto and authorities.
class AndroidCertificateProvider : public CertificateProvider
{
public:
    QList<Certificate> certificates() override;
    QByteArray sign(const QString &certificateId, const QList<QByteArrayView> &data,
                    SignError *error) override;
    CmsCheck check(const QByteArray &cms, const QList<QByteArrayView> &data,
                   const QDateTime &signedAt) override;
    CmsCheck checkTimestamp(const QByteArray &token, const QByteArray &content) override;
    CertificateFacts read(const QByteArray &file) override;
    QString create(const NewCertificate &request, SignError *error) override;
    bool remove(const QString &certificateId) override;
};

QByteArray fingerprintOf(const Der::X509 &certificate)
{
    return QCryptographicHash::hash(certificate.der, QCryptographicHash::Sha256);
}

CmsCheck checked(const QByteArray &cms, const QList<QByteArrayView> &data, const QByteArray &purpose,
                 const QDateTime &signedAt)
{
    const CmsMessage message = CmsMessage::read(cms, data);
    CmsCheck result;
    if (!message.matches) return result;
    int signer = -1;
    for (int i = 0; i < message.certificates.size() && signer < 0; ++i)
        if ((message.signer < 0 || message.signer == i) && verified(message.certificates.at(i), message.signature))
            signer = i;
    if (signer < 0) return result;

    const Der::X509 &certificate = message.certificates.at(signer);
    result.intact      = true;
    result.signer      = certificate.name;
    result.issuer      = certificate.issuer;
    result.validTo     = certificate.validTo;
    result.fingerprint = fingerprintOf(certificate);
    if (!purpose.isEmpty() && !certificate.purposes.contains(purpose)) return result;

    QList<QByteArray> chain { certificate.der };
    for (int i = 0; i < message.certificates.size(); ++i)
        if (i != signer) chain << message.certificates.at(i).der;
    const QDateTime at = signedAt.isValid() ? signedAt : QDateTime::currentDateTimeUtc();
    result.trusted = QJniObject::callStaticMethod<jboolean>(
        kClass, "trusted", "([[BJ)Z", javaList(chain).object<jobjectArray>(), jlong(at.toMSecsSinceEpoch()));
    return result;
}

QList<Certificate> AndroidCertificateProvider::certificates()
{
    QList<Certificate> out;
    for (const QJniObject &alias : elements(QJniObject::callStaticObjectMethod(kClass, "list", "()[Ljava/lang/String;"))) {
        const QString id = kPrefix + alias.toString();
        const auto certificate = Der::certificate(chainOf(id).value(0));
        if (certificate)
            out << Certificate { id, certificate->name, certificate->distinguishedName, certificate->issuer,
                                 certificate->validTo, fingerprintOf(*certificate), true };
    }
    return out;
}

QByteArray AndroidCertificateProvider::sign(const QString &certificateId, const QList<QByteArrayView> &data,
                                            SignError *error)
{
    const QList<QByteArray> chain = chainOf(certificateId);
    const auto certificate = Der::certificate(chain.value(0));
    if (!certificate) {
        if (error) *error = SignError::CertificateNotFound;
        return {};
    }
    const QByteArray attributes = CmsMessage::attributes(certificate->der, data);
    const QByteArray signature = fromJava(QJniObject::callStaticObjectMethod(
        kClass, "sign", "(Ljava/lang/String;[B)[B",
        javaText(certificateId.mid(kPrefix.size())).object<jstring>(), javaBytes(attributes).object<jbyteArray>()));
    const QByteArray cms = CmsMessage::write(
        chain, attributes, certificate->keyAlgorithm == kEcKey ? CmsMessage::Key::Ec : CmsMessage::Key::Rsa, signature);
    if (error) *error = cms.isEmpty() ? SignError::SigningFailed : SignError::None;
    return cms;
}

CmsCheck AndroidCertificateProvider::check(const QByteArray &cms, const QList<QByteArrayView> &data,
                                           const QDateTime &signedAt)
{
    return checked(cms, data, {}, signedAt);
}

CmsCheck AndroidCertificateProvider::checkTimestamp(const QByteArray &token, const QByteArray &content)
{
    return checked(token, { content }, kTimestamping, {});
}

CertificateFacts AndroidCertificateProvider::read(const QByteArray &file)
{
    const auto certificate = Der::certificateFile(file);
    if (!certificate) return {};
    return { certificate->name, certificate->issuer, certificate->validTo, fingerprintOf(*certificate) };
}

QString AndroidCertificateProvider::create(const NewCertificate &request, SignError *error)
{
    QByteArray serial(16, Qt::Uninitialized);
    for (char &byte : serial) byte = char(QRandomGenerator::system()->bounded(256));
    serial[0] = char(serial[0] & 0x7F);
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QString alias = QJniObject::callStaticObjectMethod(
        kClass, "create", "([B[BJJ)Ljava/lang/String;",
        javaBytes(Der::name(request.name, request.organization, request.email)).object<jbyteArray>(),
        javaBytes(serial).object<jbyteArray>(), jlong(now.addSecs(-3600).toMSecsSinceEpoch()),
        jlong(now.addDays(qMax(1, request.years) * 365).toMSecsSinceEpoch())).toString();
    if (error) *error = alias.isEmpty() ? SignError::SigningFailed : SignError::None;
    return alias.isEmpty() ? QString() : kPrefix + alias;
}

bool AndroidCertificateProvider::remove(const QString &certificateId)
{
    return certificateId.startsWith(kPrefix)
        && QJniObject::callStaticMethod<jboolean>(kClass, "remove", "(Ljava/lang/String;)Z",
                                                  javaText(certificateId.mid(kPrefix.size())).object<jstring>());
}

}

std::unique_ptr<CertificateProvider> createPlatformProvider()
{
    return std::make_unique<AndroidCertificateProvider>();
}

KeystoreCertificates::Import KeystoreCertificates::importFile(const QByteArray &p12, const QString &password,
                                                              QString *id)
{
    const QJniObject alias = QJniObject::callStaticObjectMethod(
        kClass, "load", "([BLjava/lang/String;)Ljava/lang/String;", javaBytes(p12).object<jbyteArray>(),
        javaText(password).object<jstring>());
    if (!alias.isValid()) return Import::Unreadable;
    if (alias.toString().isEmpty()) return Import::WrongPassword;
    *id = kPrefix + alias.toString();
    return Import::Done;
}

#else

KeystoreCertificates::Import KeystoreCertificates::importFile(const QByteArray &, const QString &, QString *)
{
    return Import::Unreadable;
}

#endif
