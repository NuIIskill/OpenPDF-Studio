#include "ReadingNote.hpp"

#include "PageHandle.hpp"
#include "Words.hpp"
#include "engine/document/DocumentWorker.hpp"
#include "ui/DocumentView.hpp"

#include <QTimer>

namespace {

// Short waits pass unsaid; the words would fade while a step takes long.
constexpr int kAgainMs = 200;

}

ReadingNote::ReadingNote(DocumentView *view, PageHandle *says, int page)
    : m_view(view)
    , m_says(says)
    , m_again(new QTimer(this))
    , m_tool(view->activeToolId())
{
    if (DocumentWorker *worker = view->worker()) {
        connect(worker, &DocumentWorker::scanProgress, this, [this, page](int of, int percent) {
            if (of == page) m_percent = percent;
        });
        connect(worker, &DocumentWorker::scanTextRead, this, [this, page](int of) {
            if (of == page) Q_EMIT read();
        });
        connect(worker, &DocumentWorker::stopped, this, &ReadingNote::leave);
    }
    connect(m_again, &QTimer::timeout, this, &ReadingNote::say);
    m_again->start(kAgainMs);
}

ReadingNote::~ReadingNote()
{
    if (m_said && m_says) m_says->hide();
}

void ReadingNote::leave()
{
    m_again->stop();
    if (m_said && m_says) m_says->hide();
    disconnect(this, &ReadingNote::read, nullptr, nullptr);
}

void ReadingNote::say()
{
    if (m_view->activeToolId() != m_tool) return leave();
    m_said = true;
    m_says->showHint(QStringLiteral("%1 %2 %").arg(Words::get(Words::Reading)).arg(m_percent));
}
