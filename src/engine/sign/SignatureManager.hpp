#pragma once

#include "engine/document/WriteGrant.hpp"
#include "engine/sign/CertificateProvider.hpp"
#include "engine/sign/SignatureVerifier.hpp"

#include <QImage>
#include <QRectF>

struct SignRequest {
    QString certificateId;
    int     page { 0 };
    QRectF  bounds;
    QImage  appearance;
    QString name;
    QString reason;
    QString location;
    QString timestampServer;
    bool    lock { false };
};

/// Signs PDFs with a certificate from the platform and checks existing signatures.
class SignatureManager
{
public:
    SignatureManager();
    ~SignatureManager();

    static bool available();

    QList<Certificate>     certificates();
    QString                createCertificate(const NewCertificate &request, SignError *error);
    bool                   removeCertificate(const QString &certificateId);
    SignError              sign(const QString &source, const WriteGrant &target, const SignRequest &request,
                                const std::string &password = {});
    QList<SignatureStatus> verify(const QString &path, const std::string &password = {},
                                  bool trustOwn = true);
    CertificateFacts       readCertificate(const QByteArray &file);

private:
    std::unique_ptr<CertificateProvider> m_provider;
};
