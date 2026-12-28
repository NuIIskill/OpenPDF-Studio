#pragma once

#include "Der.hpp"

#include <QCryptographicHash>
#include <QList>

/// The signature inside a PDF: a CMS message with one signer, beside the data it signs.
struct CmsMessage
{
    enum class Key { Unknown, Rsa, RsaPss, Ec };

    struct Signature {
        Key        key { Key::Unknown };
        QCryptographicHash::Algorithm hash { QCryptographicHash::Sha256 };
        QCryptographicHash::Algorithm mask { QCryptographicHash::Sha256 };
        int        salt { 0 };
        QByteArray value;
        QByteArray over;
    };

    QList<Der::X509> certificates;
    int                     signer { -1 };
    Signature               signature;
    bool                    matches { false };

    static CmsMessage read(const QByteArray &cms, const QList<QByteArrayView> &data);

    static QByteArray attributes(const QByteArray &certificate, const QList<QByteArrayView> &data);
    static QByteArray write(const QList<QByteArray> &chain, const QByteArray &attributes,
                            Key key, const QByteArray &signature);
};
