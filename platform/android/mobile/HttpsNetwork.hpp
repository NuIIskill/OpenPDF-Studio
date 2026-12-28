#pragma once

#include <QNetworkAccessManager>

/// Qt's network access with HTTPS handed to Android, as Qt has no encryption there.
class HttpsNetwork : public QNetworkAccessManager
{
public:
    using QNetworkAccessManager::QNetworkAccessManager;

#ifdef Q_OS_ANDROID
protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request,
                                 QIODevice *body) override;
#endif
};
