#include "PageHandle.hpp"

#include "Feel.hpp"
#include "ui/DocumentView.hpp"
#include "ui/theme/Theme.hpp"

#include <QPainter>
#include <QScrollBar>
#include <QTimer>
#include <QTouchEvent>

namespace {

constexpr int kGripWidth   = 30;
constexpr int kGripHeight  = 52;
constexpr int kBubble      = 92;
constexpr int kBubbleHigh  = 34;
constexpr int kGap         = 10;
constexpr int kRestMs      = 1100;
constexpr int kHintMs      = 2000;
constexpr int kFadeMs      = 220;
constexpr int kFrameMs     = 16;

}

PageHandle::PageHandle(DocumentView *view)
    : QWidget(view)
    , m_view(view)
    , m_fade(new QTimer(this))
{
    setAttribute(Qt::WA_AcceptTouchEvents);
    hide();
    m_fade->setInterval(kFrameMs);
    connect(m_fade, &QTimer::timeout, this, &PageHandle::fade);
    view->installEventFilter(this);
}

QFont PageHandle::bubbleFont() const
{
    QFont f = font();
    f.setPixelSize(13);
    f.setWeight(QFont::DemiBold);
    return f;
}

bool PageHandle::longEnough() const
{
    return m_view->pageCount() > 2
        && m_view->verticalScrollBar()->maximum() > 2 * m_view->viewport()->height();
}

void PageHandle::showPlace()
{
    if (longEnough()) appear(Says::Place);
}

void PageHandle::showZoom(int percent)
{
    m_words = QStringLiteral("%1 %").arg(percent);
    appear(Says::Zoom);
}

void PageHandle::showHint(const QString &text)
{
    m_words = text;
    appear(Says::Hint);
}

void PageHandle::appear(Says what)
{
    m_says  = what;
    m_alpha = 1.0;
    m_still.start();
    // Words only tell, they must not catch a finger.
    setAttribute(Qt::WA_TransparentForMouseEvents, what != Says::Place);
    place();
    if (isHidden()) { show(); raise(); }
    if (!m_fade->isActive()) m_fade->start();
    update();
}

void PageHandle::place()
{
    const QRect area = m_view->viewport()->geometry();
    if (m_says != Says::Place) {
        const int width = m_says == Says::Zoom ? kBubble
            : qMin(area.width() - 16, QFontMetrics(bubbleFont()).horizontalAdvance(m_words) + 32);
        setGeometry(area.center().x() - width / 2, area.top() + 16, width, kBubbleHigh);
        return;
    }
    const QScrollBar *bar = m_view->verticalScrollBar();
    const int way = qMax(0, area.height() - kGripHeight - 16);
    const int y = area.top() + 8 + int(qint64(way) * bar->value() / qMax(1, bar->maximum()));
    const int width = kGripWidth + (m_held ? kGap + kBubble : 0);
    setGeometry(area.right() + 1 - width, y, width, kGripHeight);
}

void PageHandle::fade()
{
    if (m_held || m_still.elapsed() < (m_says == Says::Hint ? kHintMs : kRestMs)) return;
    m_alpha -= double(kFrameMs) / kFadeMs;
    if (m_alpha <= 0.0) {
        m_fade->stop();
        hide();
    }
    update();
}

void PageHandle::dragTo(int globalY)
{
    const QRect area = m_view->viewport()->geometry();
    const int way = qMax(1, area.height() - kGripHeight - 16);
    const int y = m_view->mapFromGlobal(QPoint(0, globalY)).y() - m_grab - area.top() - 8;
    QScrollBar *bar = m_view->verticalScrollBar();
    bar->setValue(int(qint64(bar->maximum()) * qBound(0, y, way) / way));
    if (m_view->currentPage() != m_page) {
        m_page = m_view->currentPage();
        Feel::pulse(Feel::Step);
    }
    place();
    update();
}

bool PageHandle::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::TouchBegin: {
        if (m_says != Says::Place) return false;
        const QPointF at = static_cast<QTouchEvent *>(event)->points().first().globalPosition();
        m_grab = mapFromGlobal(at).toPoint().y();
        m_page = m_view->currentPage();
        m_held = true;
        Feel::pulse(Feel::Press);
        appear(Says::Place);
        event->accept();
        return true;
    }
    case QEvent::TouchUpdate:
        if (m_held) dragTo(qRound(static_cast<QTouchEvent *>(event)->points().first().globalPosition().y()));
        event->accept();
        return true;
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
        m_held = false;
        appear(Says::Place);
        event->accept();
        return true;
    default:
        return QWidget::event(event);
    }
}

bool PageHandle::eventFilter(QObject *, QEvent *event)
{
    if (event->type() == QEvent::Resize && isVisible()) place();
    return false;
}

void PageHandle::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(qBound(0.0, m_alpha, 1.0));

    const auto bubble = [&](const QRectF &box, const QString &text) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(17, 24, 39, 215));
        p.drawRoundedRect(box, box.height() / 2, box.height() / 2);
        p.setFont(bubbleFont());
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, text);
    };
    if (m_says != Says::Place) {
        bubble(rect(), m_words);
        return;
    }

    // Half a pill that leans on the edge of the screen.
    const QRectF grip(width() - kGripWidth + 0.5, 0.5, kGripWidth + 12, kGripHeight - 1);
    p.setPen(Theme::DarkMode ? QColor(0x55, 0x55, 0x55) : QColor(0xD1, 0xD5, 0xDB));
    p.setBrush(m_held ? Theme::Primary : Theme::DarkMode ? QColor(0x40, 0x40, 0x40) : QColor(Qt::white));
    p.drawRoundedRect(grip, 14, 14);
    const QColor ink = m_held ? QColor(Qt::white) : Theme::IconMuted;
    p.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const double x = width() - kGripWidth / 2.0 + 1, mid = kGripHeight / 2.0;
    for (const int way : { -1, 1 })
        p.drawPolyline(QPolygonF({ { x - 5, mid + way * 7 }, { x, mid + way * 12 }, { x + 5, mid + way * 7 } }));

    if (m_held)
        bubble(QRectF(0, (kGripHeight - kBubbleHigh) / 2.0, kBubble, kBubbleHigh),
               QStringLiteral("%1 / %2").arg(m_view->currentPage() + 1).arg(m_view->pageCount()));
}
