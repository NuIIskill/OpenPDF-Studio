#include "RenderThreads.hpp"

#include "PdfiumCopy.hpp"
#include "app/SystemMemory.hpp"
#include "engine/document/DocumentWorker.hpp"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QThread>

#include <chrono>

#ifdef Q_OS_LINUX
#  include <sys/resource.h>
#  include <sys/syscall.h>
#  include <unistd.h>
#endif

namespace {

constexpr auto kIdle = std::chrono::seconds(8);

int helperCount()
{
    if (qEnvironmentVariableIsSet("OPENPDF_RENDER_PROCESSES"))
        return qMax(0, qEnvironmentVariableIntValue("OPENPDF_RENDER_PROCESSES"));
    // At most half the cores, with room to decode a large picture in each.
    int count = qMin(QThread::idealThreadCount() / 2, 3);
    const qint64 freeMb = SystemMemory::availableMb();
    if (freeMb >= 0) count = int(qMin<qint64>(count, freeMb / 400));
    // One alone is no faster than the worker itself.
    return count < 2 ? 0 : count;
}

}

bool RenderPool::available()
{
    return helperCount() > 0;
}

RenderPool::RenderPool(DocumentWorker *worker)
    : m_worker(worker)
{
    for (int i = 0, n = helperCount(); i < n; ++i) m_helpers.push_back(std::make_unique<Helper>());
    for (int i = 0; i < int(m_helpers.size()); ++i) {
        QThread *thread = QThread::create([this, i] { run(i); });
        m_helpers[size_t(i)]->thread = thread;
        thread->start(QThread::LowPriority);
    }
    // In the background the pages kept loaded only make Android end the app sooner.
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state != Qt::ApplicationSuspended && state != Qt::ApplicationHidden) return;
        {
            std::lock_guard lock(m_mutex);
            m_trim = true;
            ++m_work;
        }
        m_wake.notify_all();
    });
}

RenderPool::~RenderPool()
{
    {
        std::lock_guard lock(m_mutex);
        m_quit = true;
        ++m_current;
    }
    m_wake.notify_all();
    for (const auto &helper : m_helpers) {
        helper->thread->wait();
        delete helper->thread;
    }
}

void RenderPool::requestDispatch()
{
    {
        std::lock_guard lock(m_mutex);
        m_trim = false;
        ++m_work;
    }
    m_wake.notify_all();
}

void RenderPool::requestCancel(int helper)
{
    if (helper >= 0 && helper < int(m_helpers.size())) m_helpers[size_t(helper)]->cancelled = true;
}

void RenderPool::requestOpen(const QString &path, const QString &password)
{
    setDocument(path, password, false);
}

void RenderPool::closeDocument()
{
    // The threads let go of the file before anything may replace it.
    setDocument({}, {}, true);
}

void RenderPool::setDocument(const QString &path, const QString &password, bool wait)
{
    std::unique_lock lock(m_mutex);
    m_path     = path;
    m_password = password;
    m_current  = ++m_round;
    m_wake.notify_all();
    if (!wait) return;
    m_followed.wait(lock, [this] {
        for (const auto &helper : m_helpers)
            if (!helper->ended && helper->round != m_round) return false;
        return true;
    });
}

void RenderPool::run(int index)
{
#ifdef Q_OS_LINUX
    // As the worker's own thread: the window always gets the processor first.
    setpriority(PRIO_PROCESS, pid_t(syscall(SYS_gettid)), 10);
#endif
    Helper &self = *m_helpers[size_t(index)];
    PdfiumCopy pdfium;
    quint64 round = 0, work = 0;
    for (;;) {
        QString path, password;
        bool turned = false, trim = false;
        {
            std::unique_lock lock(m_mutex);
            const auto news = [&] { return m_quit || m_round != round || m_work != work; };
            if (!m_wake.wait_for(lock, kIdle, news)) {
                lock.unlock();
                pdfium.dropPages();
                lock.lock();
                m_wake.wait(lock, news);
            }
            if (m_quit) break;
            turned   = m_round != round;
            round    = m_round;
            work     = m_work;
            path     = m_path;
            password = m_password;
            trim     = m_trim;
        }
        if (turned) {
            if (pdfium.isOpen()) {
                --m_live;
                pdfium.close();
            }
            {
                std::lock_guard lock(m_mutex);
                self.round = round;
            }
            m_followed.notify_all();
            if (!path.isEmpty() && pdfium.open(path, password)) ++m_live;
            m_worker->helpersChanged();
        }
        if (trim) pdfium.dropPages();
        while (pdfium.isOpen() && m_current == round) {
            self.cancelled = false;
            const std::optional<DocumentWorker::Render> render = m_worker->takeForHelper(index);
            if (!render) break;
            QElapsedTimer clock;
            clock.start();
            const QImage image = pdfium.render(render->page, render->scale, render->area,
                                               [&] { return self.cancelled || m_current != round; });
            m_worker->helperDone(index, image, int(clock.elapsed()));
        }
    }
    if (pdfium.isOpen()) --m_live;
    std::lock_guard lock(m_mutex);
    self.ended = true;
    m_followed.notify_all();
}
