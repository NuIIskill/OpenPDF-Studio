#include "ui/view/PinchView.hpp"

#include "ui/DocumentView.hpp"
#include "ui/view/PageLayoutEngine.hpp"
#include "ui/view/PageView.hpp"

#include <QLayout>
#include <QPainter>
#include <QPaintEvent>
#include <QScrollBar>
#include <QTimer>

namespace {

constexpr int kLongestMs = 500;  // for pages that take long to become sharp

}

PinchView::PinchView(DocumentView *view)
    : QWidget(view->viewport())
    , m_view(view)
    , m_longest(new QTimer(this))
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    hide();

    m_longest->setSingleShot(true);
    m_longest->setInterval(kLongestMs);
    const auto leave = [this]() { if (m_placed) drop(); };
    connect(m_longest, &QTimer::timeout, this, leave);
    connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, leave);
    connect(view->horizontalScrollBar(), &QScrollBar::valueChanged, this, leave);
    if (const auto *engine = view->findChild<PageLayoutEngine *>())
        connect(engine, &PageLayoutEngine::busyChanged, this, [leave](bool busy) { if (!busy) leave(); });
}

void PinchView::start(const QPointF &at)
{
    m_placed = false;
    const QWidget *viewport = m_view->viewport();
    const QLayout *layout = m_view->canvasWidget()->layout();
    m_shot    = m_view->viewport()->grab();
    m_margins = layout->contentsMargins();
    m_gap     = layout->spacing();
    m_before  = m_percent = m_view->zoomPercent();
    m_at      = at;
    m_widest  = 0.0;
    m_sheets.clear();

    double above = 0.0, nearest = -1.0;
    for (int i = 0; i < m_view->pageLabelCount(); ++i) {
        const QLabel *label = m_view->pageLabel(i);
        const QRectF rect(label->mapTo(viewport, QPoint()), label->size());
        Sheet sheet { rect, above, {} };
        if (const auto *page = dynamic_cast<const PageView *>(label)) sheet.picture = page->picture();
        m_sheets.append(sheet);
        above   += rect.height();
        m_widest = qMax(m_widest, rect.width());
        const double away = qMax(0.0, qMax(rect.top() - at.y(), at.y() - rect.bottom()));
        if (nearest >= 0.0 && away >= nearest) continue;
        nearest  = away;
        m_anchor = i;
        m_held   = at - rect.topLeft();
    }
    m_active = !m_sheets.isEmpty();
    if (!m_active) return;
    setGeometry(viewport->rect());
    show();
    raise();
}

void PinchView::stretch(double percent, const QPointF &at)
{
    m_percent = percent;
    m_at      = at;
    update();
}

void PinchView::finish(int percent)
{
    if (!m_active) return;
    m_active = false;
    m_percent = percent;
    update();
    if (m_anchor >= m_view->pageLabelCount()) return drop();
    m_view->zoomAt(percent, m_at.toPoint());
    putUnderFingers(percent / m_before);
    // Where its scroll bars ended too early, the zoom sets them once more in the next round.
    QTimer::singleShot(0, this, [this]() {
        if (m_active) return;
        putUnderFingers(m_percent / m_before);
        m_placed = true;
        m_longest->start();
    });
}

void PinchView::drop()
{
    hide();
    m_placed = false;
    m_sheets.clear();
    m_shot = {};
}

void PinchView::putUnderFingers(double factor)
{
    const QLabel *label = m_view->pageLabel(m_anchor);
    if (!label) return;
    const QPoint to = (QPointF(label->pos()) + m_held * factor - m_at).toPoint();
    m_view->horizontalScrollBar()->setValue(to.x());
    m_view->verticalScrollBar()->setValue(to.y());
}

// The same arrangement as that of the canvas: margins and gaps stay as they are.
QSizeF PinchView::canvasSize(double factor) const
{
    const Sheet &last = m_sheets.last();
    return { qMax<double>(width(), m_widest * factor + m_margins.left() + m_margins.right()),
             qMax<double>(height(), (last.above + last.rect.height()) * factor + m_gap * (m_sheets.size() - 1)
                                        + m_margins.top() + m_margins.bottom()) };
}

QRectF PinchView::place(int sheet, double factor) const
{
    const Sheet &page = m_sheets.at(sheet);
    const double room = canvasSize(factor).width() - m_margins.left() - m_margins.right();
    return { QPointF(m_margins.left() + (room - page.rect.width() * factor) / 2,
                     m_margins.top() + page.above * factor + m_gap * sheet),
             page.rect.size() * factor };
}

void PinchView::paintEvent(QPaintEvent *event)
{
    QPainter p(this);
    p.fillRect(event->rect(), m_view->canvasWidget()->palette().window());
    if (m_sheets.isEmpty()) return;
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    const double factor = m_percent / m_before;
    const QSizeF canvas = canvasSize(factor);
    const QPointF held = m_at - place(m_anchor, factor).topLeft() - m_held * factor;
    const QPointF origin(qBound(width() - canvas.width(), held.x(), 0.0),
                         qBound(height() - canvas.height(), held.y(), 0.0));
    const double dots = m_shot.devicePixelRatio();

    for (int i = 0; i < m_sheets.size(); ++i) {
        const Sheet &sheet = m_sheets.at(i);
        const QRectF to = place(i, factor).translated(origin);
        if (to.top() > height()) break;
        if (to.bottom() < 0) continue;
        // Sharp where the screen showed it, and as good as there is around that.
        const QRectF shown = sheet.rect & QRectF(rect());
        const QRectF seen(to.topLeft() + (shown.topLeft() - sheet.rect.topLeft()) * factor, shown.size() * factor);
        if (shown.isEmpty() || !seen.contains(to & QRectF(rect()))) {
            p.fillRect(to, Qt::white);
            if (!sheet.picture.isNull()) p.drawPixmap(to, sheet.picture, sheet.picture.rect());
        }
        if (!shown.isEmpty())
            p.drawPixmap(seen, m_shot, QRectF(shown.topLeft() * dots, shown.size() * dots));
    }
}
