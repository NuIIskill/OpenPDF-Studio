#pragma once

#include "engine/sign/CertificateProvider.hpp"

#include <QRectF>

#include <string>

struct SignatureTimestamp {
    enum class State { None, Trusted, Untrusted, Invalid };

    State     state { State::None };
    QDateTime time;
    QString   authority;
};

struct SignatureStatus {
    enum class State { Valid, Untrusted, Invalid };

    QString    field;
    QString    signer;
    QString    reason;
    QString    location;
    QDateTime  time;
    QString    issuer;
    QDateTime  validTo;
    QByteArray fingerprint;
    State      state { State::Invalid };
    bool       coversWholeFile { false };
    bool       locks { false };
    SignatureTimestamp timestamp;
    int        page { -1 };
    QRectF     bounds;
};

/// Finds the signatures in a PDF and checks that each still matches the bytes it signed.
namespace SignatureVerifier {

QList<SignatureStatus> verify(const QString &path, CertificateProvider &provider,
                              const std::string &password = {}, bool trustOwn = true);

}
