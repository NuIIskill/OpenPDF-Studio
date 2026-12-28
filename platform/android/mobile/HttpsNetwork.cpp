#include "HttpsNetwork.hpp"

#ifdef Q_OS_ANDROID

#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QThread>
#include <QTimer>

#include <optional>

namespace {

constexpr int kTimeoutMs  = 30000;
constexpr int kProgressMs = 150;

struct Answer {
    std::optional<QByteArray> data;
    QString                   error;
};

Answer ask(const QJniObject &fetch, const QString &url, const QStringList &headers,
           const std::optional<QByteArray> &body, int timeoutMs)
{
    QJniEnvironment env;
    jclass text = env->FindClass("java/lang/String");
    const auto list = QJniObject::fromLocalRef(env->NewObjectArray(jsize(headers.size()), text, nullptr));
    env->DeleteLocalRef(text);
    for (int i = 0; i < headers.size(); ++i)
        env->SetObjectArrayElement(list.object<jobjectArray>(), i, QJniObject::fromString(headers.at(i)).object());

    QJniObject bytes;
    if (body) {
        bytes = QJniObject::fromLocalRef(env->NewByteArray(jsize(body->size())));
        env->SetByteArrayRegion(bytes.object<jbyteArray>(), 0, jsize(body->size()),
                                reinterpret_cast<const jbyte *>(body->constData()));
    }
    const QJniObject loaded = fetch.callObjectMethod(
        "load", "(Ljava/lang/String;[Ljava/lang/String;[BI)[B", QJniObject::fromString(url).object<jstring>(),
        list.object<jobjectArray>(), bytes.object<jbyteArray>(), jint(timeoutMs));
    if (!loaded.isValid()) return { std::nullopt, fetch.getObjectField<jstring>("error").toString() };

    const auto array = loaded.object<jbyteArray>();
    QByteArray data(env->GetArrayLength(array), Qt::Uninitialized);
    env->GetByteArrayRegion(array, 0, jsize(data.size()), reinterpret_cast<jbyte *>(data.data()));
    return { data, {} };
}

/// The reply to one request that Android carries out on a thread of its own.
class AndroidReply : public QNetworkReply
{
public:
    AndroidReply(QNetworkAccessManager::Operation operation, const QNetworkRequest &request,
                 const std::optional<QByteArray> &body, QObject *parent)
        : QNetworkReply(parent), m_fetch("com/openpdfstudio/android/Fetch")
    {
        setOperation(operation);
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);

        QStringList headers;
        for (const QByteArray &name : request.rawHeaderList())
            headers << QString::fromLatin1(name) << QString::fromUtf8(request.rawHeader(name));
        const int timeout = request.transferTimeout() > 0 ? request.transferTimeout() : kTimeoutMs;

        QThread *thread = QThread::create([self = QPointer<AndroidReply>(this), fetch = m_fetch, headers, body, timeout,
                                           url = request.url().toString(QUrl::FullyEncoded)]() {
            const Answer answer = ask(fetch, url, headers, body, timeout);
            // Whether the reply is still there is only certain on the thread it lives on.
            QMetaObject::invokeMethod(qApp, [self, answer]() { if (self) self->arrived(answer); });
        });
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        thread->start();

        auto *watch = new QTimer(this);
        connect(watch, &QTimer::timeout, this, [this]() {
            if (const qint64 total = m_fetch.getField<jint>("total"); total > 0 && !isFinished())
                Q_EMIT downloadProgress(m_fetch.getField<jint>("got"), total);
        });
        watch->start(kProgressMs);
    }

    ~AndroidReply() override { m_fetch.callMethod<void>("stop"); }

    void abort() override
    {
        if (isFinished()) return;
        m_fetch.callMethod<void>("stop");
        fail(OperationCanceledError, QStringLiteral("Stopped"));
    }

    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return m_data.size() - m_read + QNetworkReply::bytesAvailable(); }

protected:
    qint64 readData(char *to, qint64 most) override
    {
        const qint64 n = std::min<qint64>(most, m_data.size() - m_read);
        if (n <= 0) return isFinished() ? -1 : 0;
        memcpy(to, m_data.constData() + m_read, size_t(n));
        m_read += n;
        return n;
    }

private:
    void arrived(const Answer &answer)
    {
        if (isFinished()) return;
        if (!answer.data) return fail(UnknownNetworkError, answer.error);
        m_data = *answer.data;
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200);
        setFinished(true);
        Q_EMIT downloadProgress(m_data.size(), m_data.size());
        Q_EMIT readyRead();
        Q_EMIT finished();
    }

    void fail(NetworkError code, const QString &why)
    {
        setError(code, why);
        setFinished(true);
        Q_EMIT errorOccurred(code);
        Q_EMIT finished();
    }

    QJniObject m_fetch;
    QByteArray m_data;
    qint64     m_read { 0 };
};

}

QNetworkReply *HttpsNetwork::createRequest(Operation operation, const QNetworkRequest &request, QIODevice *body)
{
    const bool sends = operation == PostOperation;
    if (request.url().scheme() != QLatin1String("https") || (!sends && operation != GetOperation))
        return QNetworkAccessManager::createRequest(operation, request, body);
    return new AndroidReply(operation, request,
                            sends ? std::optional(body ? body->readAll() : QByteArray()) : std::nullopt, this);
}

#endif
