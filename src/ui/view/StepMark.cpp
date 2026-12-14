#include "ui/view/StepMark.hpp"

#include "ui/theme/Theme.hpp"
#include "ui/view/PageCanvas.hpp"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVariantAnimation>

#include <cmath>

namespace {

constexpr int kLookMs    = 70;
constexpr int kMostLooks = 30;
constexpr int kMargin    = 5;
constexpr int kRoom      = 22;
constexpr int kStrip     = 512;
// A page drawn in tiles sharpens where the view goes; compared small, that is no change.
constexpr qint64 kWholePixels   = 4'000'000;
constexpr qreal  kReducedPixels = 220'000.0;
constexpr int    kReducedStep   = 64;
// A page rendered anew differs from its patched picture by a few levels here and there; that is no change.
constexpr int    kFaintStep     = 8;
// Changes this many cells apart are marked apart.
constexpr int    kCell  = 24;
constexpr int    kReach = 2;

int apart(QRgb a, QRgb b)
{
    return qMax(qAbs(qRed(a) - qRed(b)), qMax(qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b))));
}

// The parts of two pictures of one size that differ by more than the given step, in their pixels.
QList<QRect> changed(const QImage &a, const QImage &b, int step)
{
    const int cols = (a.width() + kCell - 1) / kCell;
    const int rows = (a.height() + kCell - 1) / kCell;
    QList<QRect> cells(cols * rows);
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *p = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *q = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x)
            if (apart(p[x], q[x]) > step) cells[(y / kCell) * cols + x / kCell] |= QRect(x, y, 1, 1);
    }
    QList<QRect> parts;
    QList<int> todo;
    for (int start = 0; start < cells.size(); ++start) {
        if (cells[start].isNull()) continue;
        QRect part;
        todo = { start };
        while (!todo.isEmpty()) {
            const int at = todo.takeLast();
            if (cells[at].isNull()) continue;
            part |= cells[at];
            cells[at] = QRect();
            const int cx = at % cols, cy = at / cols;
            for (int y = qMax(0, cy - kReach); y <= qMin(rows - 1, cy + kReach); ++y)
                for (int x = qMax(0, cx - kReach); x <= qMin(cols - 1, cx + kReach); ++x)
                    if (!cells[y * cols + x].isNull()) todo.append(y * cols + x);
        }
        parts.append(part);
    }
    return parts;
}

}

/// The frame around what changed: it closes in on the spot while a ring runs out and fades.
class StepMarkFrame : public QWidget
{
public:
    explicit StepMarkFrame(QWidget *parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        m_in.setDuration(520);
        m_in.setStartValue(0.0);
        m_in.setEndValue(1.0);
        connect(&m_in, &QVariantAnimation::valueChanged, this, qOverload<>(&QWidget::update));
        m_out.setDuration(140);
        m_out.setStartValue(1.0);
        m_out.setEndValue(0.0);
        connect(&m_out, &QVariantAnimation::valueChanged, this, qOverload<>(&QWidget::update));
        connect(&m_out, &QVariantAnimation::finished, this, &QWidget::hide);
        hide();
    }

    void showAround(const QRect &rect, bool wholePage)
    {
        m_out.stop();
        m_whole = wholePage;
        setGeometry(rect.adjusted(-kRoom, -kRoom, kRoom, kRoom));
        raise();
        show();
        m_in.start();
    }

    void leave()
    {
        if (isHidden() || m_out.state() == QAbstractAnimation::Running) return;
        m_in.stop();
        m_out.start();
    }

    void drop()
    {
        m_in.stop();
        m_out.stop();
        hide();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const qreal t      = m_in.state() == QAbstractAnimation::Running ? m_in.currentValue().toReal() : 1.0;
        const qreal fading = m_out.state() == QAbstractAnimation::Running ? m_out.currentValue().toReal() : 1.0;
        const qreal settle = 1.0 - std::pow(1.0 - qMin(1.0, t / 0.45), 3.0);
        const QColor tint  = Theme::DarkMode ? QColor(0x60, 0xA5, 0xFA) : QColor(0x3B, 0x82, 0xF6);
        const auto shade   = [&](qreal alpha) {
            QColor c = tint;
            c.setAlphaF(qBound(0.0, alpha * fading * qMin(1.0, t / 0.12), 1.0));
            return c;
        };

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF spot = QRectF(rect()).adjusted(kRoom, kRoom, -kRoom, -kRoom);
        const qreal wide  = (1.0 - settle) * 9.0;
        const QRectF box  = spot.adjusted(-wide, -wide, wide, wide);
        const qreal round = 5.0;

        // The ring that runs out from the spot once.
        if (t < 1.0) {
            const qreal out = t * (kRoom - 4);
            painter.setPen(QPen(shade(0.55 * (1.0 - t)), 2.0));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(spot.adjusted(-out, -out, out, out), round + out, round + out);
        }
        // A soft edge under the line, a wash inside that clears as the frame settles.
        painter.setBrush(Qt::NoBrush);
        for (const auto &[width, alpha] : { std::pair(9.0, 0.07), std::pair(6.0, 0.12), std::pair(4.0, 0.18) }) {
            painter.setPen(QPen(shade(alpha * settle), width));
            painter.drawRoundedRect(box, round, round);
        }
        painter.setPen(QPen(shade(0.95), 2.0));
        painter.setBrush(m_whole ? QBrush(Qt::NoBrush) : QBrush(shade(0.05 + 0.20 * (1.0 - settle))));
        painter.drawRoundedRect(box, round, round);
    }

private:
    QVariantAnimation m_in;
    QVariantAnimation m_out;
    bool m_whole { false };
};

StepMark::StepMark(PageCanvas *canvas, QScrollArea *area, std::function<bool(int page)> rendering)
    : QObject(area)
    , m_canvas(canvas)
    , m_area(area)
    , m_rendering(std::move(rendering))
{
    m_timer = new QTimer(this);
    m_timer->setInterval(kLookMs);
    connect(m_timer, &QTimer::timeout, this, &StepMark::look);

    m_scroll = new QVariantAnimation(this);
    m_scroll->setDuration(260);
    m_scroll->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_scroll, &QVariantAnimation::valueChanged, this, [this](const QVariant &at) {
        m_area->horizontalScrollBar()->setValue(at.toPoint().x());
        m_area->verticalScrollBar()->setValue(at.toPoint().y());
    });
}

void StepMark::watch(int page, int other)
{
    stop();
    for (StepMarkFrame *frame : std::as_const(m_frames)) frame->drop();
    if (!m_canvas->pageLabel(page)) return;

    m_page     = page;
    m_other    = other != page ? other : -1;
    m_pageRect = {};
    for (const QRect &rect : pageRects()) m_pageRect |= rect;
    const qreal ratio  = m_canvas->canvasWidget()->devicePixelRatioF();
    const qreal pixels = qreal(m_pageRect.width()) * m_pageRect.height() * ratio * ratio;
    m_reduced  = pixels > kWholePixels ? std::sqrt(kReducedPixels / pixels) : 1.0;
    m_before   = picture();
    m_watching = true;
    qApp->installEventFilter(this);
    m_timer->start();
}

QList<QRect> StepMark::pageRects() const
{
    // A picture moved to another page changes both.
    QList<QRect> rects;
    for (int page : { m_page, m_other })
        if (const QLabel *label = page >= 0 ? m_canvas->pageLabel(page) : nullptr) rects << label->geometry();
    return rects;
}

QImage StepMark::picture() const
{
    QWidget *canvas = m_canvas->canvasWidget();
    if (m_reduced >= 1.0) return canvas->grab(m_pageRect).toImage().convertToFormat(QImage::Format_RGB32);

    // Strip by strip, so a page at a high zoom is never held whole.
    const qreal ratio = canvas->devicePixelRatioF();
    QImage small(qCeil(m_pageRect.width() * ratio * m_reduced), qCeil(m_pageRect.height() * ratio * m_reduced),
                 QImage::Format_RGB32);
    small.fill(Qt::white);
    QPainter painter(&small);
    for (int y = 0; y < m_pageRect.height(); y += kStrip) {
        const QRect strip(m_pageRect.left(), m_pageRect.top() + y, m_pageRect.width(),
                          qMin(kStrip, m_pageRect.height() - y));
        const QImage part = canvas->grab(strip).toImage();
        const QRectF to(0.0, y * ratio * m_reduced, small.width(), strip.height() * ratio * m_reduced);
        painter.drawImage(to.topLeft(), part.scaled(to.size().toSize().expandedTo(QSize(1, 1)),
                                                    Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    }
    return small;
}

QList<QRect> StepMark::changedParts(const QImage &now) const
{
    const bool reduced = m_reduced < 1.0;
    const qreal scale = (reduced ? m_reduced : 1.0) * m_canvas->canvasWidget()->devicePixelRatioF();
    QList<QRect> parts;
    for (QRect part : changed(m_before, now, reduced ? kReducedStep : kFaintStep)) {
        if (reduced) part.adjust(-1, -1, 1, 1);
        parts.append(QRectF(part.x() / scale, part.y() / scale, part.width() / scale, part.height() / scale)
                         .toAlignedRect().translated(m_pageRect.topLeft()));
    }
    return parts;
}

void StepMark::look()
{
    if (!m_canvas->pageLabel(m_page)) {
        stop();
        return;
    }
    // A page that moved or changed its size was changed as a whole.
    QRect pages;
    for (const QRect &rect : pageRects()) pages |= rect;
    if (pages != m_pageRect) {
        show(pageRects(), true);
        return;
    }

    const QImage now = picture();
    m_same = now == m_last ? m_same + 1 : 0;
    m_last = now;
    if (m_same >= 2 && !m_rendering(m_page) && (m_other < 0 || !m_rendering(m_other))) {
        const QList<QRect> parts = changedParts(now);
        if (!parts.isEmpty()) {
            show(parts, false);
            return;
        }
    }
    // Nothing to tell apart, as on a page not rendered yet: the page is what changed.
    if (++m_looks >= kMostLooks) show(pageRects(), true);
}

void StepMark::show(const QList<QRect> &canvasRects, bool wholePage)
{
    m_timer->stop();
    m_before = m_last = {};

    // Each spot that changed is framed on its own.
    QWidget *canvas = m_canvas->canvasWidget();
    QRect all;
    for (int i = 0; i < canvasRects.size(); ++i) {
        if (i == m_frames.size()) m_frames.append(new StepMarkFrame(canvas));
        const QRect mark = wholePage ? canvasRects[i].adjusted(1, 1, -1, -1)
                                     : canvasRects[i].adjusted(-kMargin, -kMargin, kMargin, kMargin) & canvas->rect();
        m_frames[i]->showAround(mark, wholePage);
        all |= mark;
    }
    bringIntoView(all);
}

void StepMark::bringIntoView(const QRect &canvasRect)
{
    QScrollBar *across = m_area->horizontalScrollBar();
    QScrollBar *down   = m_area->verticalScrollBar();
    const QSize view   = m_area->viewport()->size();
    const QRect seen(QPoint(across->value(), down->value()), view);
    if (seen.adjusted(kRoom, kRoom, -kRoom, -kRoom).contains(canvasRect)) return;

    // In the middle where it fits, from its top left corner where it does not.
    QPoint to = seen.topLeft();
    to.setX(canvasRect.width() + 2 * kRoom <= view.width() ? canvasRect.center().x() - view.width() / 2
                                                          : canvasRect.left() - kRoom);
    to.setY(canvasRect.height() + 2 * kRoom <= view.height() ? canvasRect.center().y() - view.height() / 2
                                                            : canvasRect.top() - kRoom);
    to.setX(qBound(across->minimum(), to.x(), across->maximum()));
    to.setY(qBound(down->minimum(), to.y(), down->maximum()));
    m_scroll->stop();
    m_scroll->setStartValue(seen.topLeft());
    m_scroll->setEndValue(to);
    m_scroll->start();
}

void StepMark::stop()
{
    m_timer->stop();
    m_before = m_last = {};
    m_same = m_looks = 0;
    for (StepMarkFrame *frame : std::as_const(m_frames)) frame->leave();
    if (!m_watching) return;
    m_watching = false;
    qApp->removeEventFilter(this);
}

bool StepMark::eventFilter(QObject *watched, QEvent *event)
{
    const bool released = event->type() == QEvent::KeyRelease
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Shift;
    if (released || event->type() == QEvent::WindowDeactivate) stop();
    // Nothing on the page follows the pointer while the step shows.
    const QEvent::Type type = event->type();
    const bool hover = type == QEvent::Enter || type == QEvent::HoverEnter || type == QEvent::HoverMove
            || (type == QEvent::MouseMove && static_cast<QMouseEvent *>(event)->buttons() == Qt::NoButton);
    return m_watching && hover && watched->isWidgetType()
            && m_area->isAncestorOf(static_cast<QWidget *>(watched));
}
