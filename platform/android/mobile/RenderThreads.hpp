#pragma once

#include <QObject>
#include <QString>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <vector>

class DocumentWorker;
class QThread;

/// The phone's RenderPool: threads instead of processes render a worker's unedited pages, each with a PdfiumCopy.
class RenderPool : public QObject
{
public:
    explicit RenderPool(DocumentWorker *worker);
    ~RenderPool() override;

    static bool available();

    void requestDispatch();
    void requestCancel(int helper);
    void requestOpen(const QString &path, const QString &password);
    void closeDocument();

    int liveHelpers() const { return m_live.load(); }

private:
    struct Helper {
        QThread          *thread { nullptr };
        std::atomic<bool> cancelled { false };
        quint64           round { 0 };
        bool              ended { false };
    };

    void run(int index);
    void setDocument(const QString &path, const QString &password, bool wait);

    DocumentWorker         *m_worker { nullptr };
    std::vector<std::unique_ptr<Helper>> m_helpers;
    std::mutex              m_mutex;
    std::condition_variable m_wake;
    std::condition_variable m_followed;
    QString                 m_path;
    QString                 m_password;
    quint64                 m_round { 0 };
    quint64                 m_work  { 0 };
    bool                    m_trim  { false };
    bool                    m_quit  { false };
    std::atomic<quint64>    m_current { 0 };
    std::atomic<int>        m_live    { 0 };
};
