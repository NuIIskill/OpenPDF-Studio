#pragma once

#include <QByteArray>
#include <QString>

/// The certificates Android keeps for the app; the CertificateProvider for them is in the .cpp.
namespace KeystoreCertificates {

enum class Import { Done, WrongPassword, Unreadable };

Import importFile(const QByteArray &p12, const QString &password, QString *id);

}
