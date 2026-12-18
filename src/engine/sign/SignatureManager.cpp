#include "engine/sign/SignatureManager.hpp"
#include "app/SafeWrite.hpp"
#include "engine/sign/PdfSignatureWriter.hpp"
#include "engine/sign/Timestamp.hpp"

#include <QFile>

namespace {

constexpr int kContentsBytes = 16384;

}

SignatureManager::SignatureManager()
    : m_provider(CertificateProvider::create())
{
}

SignatureManager::~SignatureManager() = default;

bool SignatureManager::available()
{
#if defined(HAVE_DIGITAL_SIGNATURE) && defined(HAVE_QPDF)
    return true;
#else
    return false;
#endif
}

QList<Certificate> SignatureManager::certificates()
{
    return m_provider ? m_provider->certificates() : QList<Certificate>();
}

QString SignatureManager::createCertificate(const NewCertificate &request, SignError *error)
{
    if (!m_provider || request.name.trimmed().isEmpty()) {
        if (error) *error = m_provider ? SignError::SigningFailed : SignError::NotAvailable;
        return {};
    }
    return m_provider->create(request, error);
}

CertificateFacts SignatureManager::readCertificate(const QByteArray &file)
{
    return m_provider ? m_provider->read(file) : CertificateFacts();
}

bool SignatureManager::removeCertificate(const QString &certificateId)
{
    return m_provider && m_provider->remove(certificateId);
}

SignError SignatureManager::sign(const QString &source, const WriteGrant &targetGrant,
                                 const SignRequest &request, const std::string &password)
{
    const QString target = targetGrant.path();
    if (!available() || !m_provider) return SignError::NotAvailable;

    PdfSignatureWriter::Field field;
    field.page       = request.page;
    field.bounds     = request.bounds;
    field.appearance = request.appearance;
    field.name       = request.name;
    field.reason     = request.reason;
    field.location   = request.location;
    field.time       = QDateTime::currentDateTime();
    field.lock       = request.lock;
    const bool stamped = !request.timestampServer.isEmpty();

    PdfSignatureWriter writer;
    int capacity = kContentsBytes;
    for (int attempt = 0;; ++attempt) {
        const SignError prepared = writer.prepare(source, field, capacity, password);
        if (prepared != SignError::None) return prepared;

        SignError error = SignError::SigningFailed;
        QByteArray cms = m_provider->sign(request.certificateId, writer.signedRanges(), &error);
        if (cms.isEmpty()) return error == SignError::None ? SignError::SigningFailed : error;
        if (stamped) {
            const QByteArray token = Timestamp::fetch(request.timestampServer, cms);
            if (token.isEmpty()) return SignError::TimestampFailed;
            cms = Timestamp::embedded(cms, token);
            if (cms.isEmpty()) return SignError::SigningFailed;
        }
        if (writer.embed(cms)) break;
        if (attempt > 0) return SignError::SigningFailed;
        capacity = int(cms.size()) + 2048;
    }

    const QString staging = SafeWrite::stagingPath(target);
    if (staging.isEmpty()) return SignError::WriteFailed;
    QFile out(staging);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)
            || out.write(writer.data()) != writer.data().size()) {
        out.close();
        SafeWrite::discard(staging);
        return SignError::WriteFailed;
    }
    out.close();

    const QList<SignatureStatus> signatures = verify(staging, password);
    if (signatures.isEmpty() || signatures.last().state == SignatureStatus::State::Invalid
            || !signatures.last().coversWholeFile) {
        SafeWrite::discard(staging);
        return SignError::SigningFailed;
    }
    using Stamp = SignatureTimestamp::State;
    const Stamp stamp = signatures.last().timestamp.state;
    if (stamped && (stamp == Stamp::None || stamp == Stamp::Invalid)) {
        SafeWrite::discard(staging);
        return SignError::TimestampFailed;
    }
    return SafeWrite::commit(staging, target) ? SignError::None : SignError::WriteFailed;
}

QList<SignatureStatus> SignatureManager::verify(const QString &path, const std::string &password,
                                                bool trustOwn)
{
    return m_provider ? SignatureVerifier::verify(path, *m_provider, password, trustOwn)
                      : QList<SignatureStatus>();
}
