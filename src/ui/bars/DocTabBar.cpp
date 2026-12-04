#include "ui/bars/DocTabBar.hpp"
#include "ui/theme/Theme.hpp"

#include <QApplication>
#include <QCursor>
#include <QDrag>
#include <QDragEnterEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QTimer>
#include <QWheelEvent>
#include <QtMath>

namespace {

constexpr int   kBarHeight  = 42;
constexpr int   kTabHeight  = 34;
constexpr int   kGap        = 2;
constexpr int   kShortest   = 100;
constexpr int   kPadLeft    = 11;
constexpr int   kCloseBox   = 20;
constexpr int   kCloseIcon  = 12;
constexpr int   kPadRight   = 5;
constexpr int   kChrome     = 46;
constexpr int   kNewBox     = 28;
constexpr int   kNewIcon    = 16;
constexpr int   kPullAway   = 24;
constexpr int   kEdgeScroll = 24;
constexpr int   kPreviewWidth  = 220;
constexpr int   kPreviewHeight = 140;
constexpr int   kPixmapMargin  = 6;
constexpr qreal kRadius     = 6.0;

const QString kMime = QStringLiteral("application/x-openpdfstudio-tab");

}

DocTabBar::DocTabBar(QWidget *parent)
    : QWidget(parent)
{
    setFixedHeight(kBarHeight);
    setMinimumWidth(kShortest + kNewBox + 2 * kGap);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFocusPolicy(Qt::NoFocus);
    setMouseTracking(true);
    setAcceptDrops(true);

    m_slide = new QTimer(this);
    m_slide->setInterval(12);
    connect(m_slide, &QTimer::timeout, this, &DocTabBar::slide);
}

void DocTabBar::insertTab(int index, const QString &text, bool placeholder)
{
    index = qBound(0, index, count());
    m_pressed  = -1;
    m_dragging = false;
    if (m_outIndex >= 0) m_outIndex = -2;

    Tab tab;
    tab.text        = text;
    tab.placeholder = placeholder;
    m_tabs.insert(index, tab);
    if (m_current >= index) ++m_current;

    relayout(false);
    m_tabs[index].shownX = m_tabs[index].x;
    setCurrentIndex(index);
}

void DocTabBar::removeTab(int index)
{
    if (index < 0 || index >= count()) return;
    m_pressed  = -1;
    m_dragging = false;
    if (m_outIndex >= 0) m_outIndex = -2;

    m_tabs.removeAt(index);
    if (m_current > index || m_current >= count()) --m_current;
    if (m_current < 0 && !m_tabs.isEmpty()) m_current = 0;

    relayout(false);
    ensureVisible(m_current);
    m_hovered = -1;
    if (underMouse()) updateHover(mapFromGlobal(QCursor::pos()));
}

void DocTabBar::setTabText(int index, const QString &text, bool placeholder)
{
    if (index < 0 || index >= count()) return;
    m_tabs[index].text        = text;
    m_tabs[index].placeholder = placeholder;
    relayout(false);
}

void DocTabBar::setCurrentIndex(int index)
{
    if (index < 0 || index >= count()) return;
    m_current = index;
    ensureVisible(index);
    update();
}

bool DocTabBar::isPlaceholder(int index) const
{
    return index >= 0 && index < count() && m_tabs.at(index).placeholder;
}

void DocTabBar::setPreviewSource(std::function<QPixmap(int)> source)
{
    m_preview = std::move(source);
}

void DocTabBar::refreshTheme()
{
    m_icons.clear();
    update();
}

int DocTabBar::room() const
{
    return qMax(0, width() - kNewBox - 2 * kGap);
}

int DocTabBar::maxScroll() const
{
    return qMax(0, m_extent - room());
}

QFont DocTabBar::tabFont() const
{
    QFont f = font();
    f.setPixelSize(13);
    f.setWeight(QFont::Medium);
    return f;
}

void DocTabBar::relayout(bool snap)
{
    const QFontMetricsF metrics(tabFont());
    int x = 0;
    for (Tab &tab : m_tabs) {
        tab.width = qMax(kShortest, qCeil(metrics.horizontalAdvance(tab.text)) + kChrome);
        tab.x     = x;
        x += tab.width + kGap;
        if (snap) tab.shownX = tab.x;
    }
    m_extent = qMax(0, x - kGap);
    m_scroll = qBound(0, m_scroll, maxScroll());

    if (!snap) m_slide->start();
    update();
}

void DocTabBar::slide()
{
    bool moving = false;
    for (int i = 0; i < count(); ++i) {
        if (m_dragging && i == m_pressed) continue;
        Tab &tab = m_tabs[i];
        const qreal rest = tab.x - tab.shownX;
        if (qAbs(rest) < 0.5) {
            tab.shownX = tab.x;
        } else {
            tab.shownX += rest * 0.3;
            moving = true;
        }
    }
    if (!moving) m_slide->stop();
    update();
}

void DocTabBar::moveTab(int from, int to)
{
    m_tabs.move(from, to);
    if (m_current == from)                        m_current = to;
    else if (from < m_current && to >= m_current) --m_current;
    else if (from > m_current && to <= m_current) ++m_current;
}

void DocTabBar::ensureVisible(int index)
{
    if (index < 0 || index >= count()) return;
    const Tab &tab = m_tabs.at(index);
    if (tab.x < m_scroll)
        m_scroll = tab.x;
    else if (tab.x + tab.width > m_scroll + room())
        m_scroll = tab.x + tab.width - room();
    m_scroll = qBound(0, m_scroll, maxScroll());
}

QRectF DocTabBar::tabRect(int index) const
{
    const Tab &tab = m_tabs.at(index);
    return QRectF(tab.shownX - m_scroll, (height() - kTabHeight) / 2.0, tab.width, kTabHeight);
}

QRectF DocTabBar::closeRect(const QRectF &tab) const
{
    return QRectF(tab.right() - kPadRight - kCloseBox, tab.center().y() - kCloseBox / 2.0,
                  kCloseBox, kCloseBox);
}

QRect DocTabBar::newRect() const
{
    qreal end = 0.0;
    for (const Tab &tab : m_tabs)
        end = qMax(end, tab.shownX + tab.width);
    const int x = m_tabs.isEmpty() ? 0 : int(end) - m_scroll + kGap;
    return QRect(qMin(x, width() - kNewBox), (height() - kNewBox) / 2, kNewBox, kNewBox);
}

int DocTabBar::tabAt(const QPoint &pos) const
{
    if (pos.x() < 0 || pos.x() > room() + kGap) return -1;
    for (int i = 0; i < count(); ++i)
        if (tabRect(i).contains(pos)) return i;
    return -1;
}

int DocTabBar::insertIndexAt(int x) const
{
    int index = 0;
    for (const Tab &tab : m_tabs)
        if (tab.x + tab.width / 2 - m_scroll < x) ++index;
    return index;
}

QPixmap DocTabBar::icon(const QString &name, const QColor &color, int size) const
{
    const qreal dpr = devicePixelRatioF();
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(name, color.name(QColor::HexArgb))
                            .arg(size).arg(dpr);
    auto it = m_icons.constFind(key);
    if (it == m_icons.constEnd())
        it = m_icons.insert(key, Theme::renderSvg(name, color, size, dpr));
    return *it;
}

void DocTabBar::paintTab(QPainter &p, int index, const QRectF &rect, bool lifted) const
{
    const Tab &tab = m_tabs.at(index);
    const bool dark    = Theme::DarkMode;
    const QPalette pal = palette();
    const QRectF box   = rect.adjusted(0.5, 0.5, -0.5, -0.5);

    p.save();
    if (index == m_outIndex) p.setOpacity(0.35);

    if (lifted) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, dark ? 26 : 12));
        for (int spread = 3; spread >= 1; --spread)
            p.drawRoundedRect(box.adjusted(-spread, -spread + 2, spread, spread + 2),
                              kRadius + spread, kRadius + spread);
    }

    if (index == m_current) {
        QColor fill = Theme::Primary;
        QColor edge = Theme::Primary;
        fill.setAlphaF(dark ? 0.26f : 0.09f);
        edge.setAlphaF(dark ? 0.70f : 0.32f);
        p.setPen(Qt::NoPen);
        p.setBrush(pal.color(dark ? QPalette::Window : QPalette::Base));
        p.drawRoundedRect(box, kRadius, kRadius);
        p.setPen(QPen(edge, 1));
        p.setBrush(fill);
    } else {
        p.setPen(QPen(dark ? QColor(0x50, 0x50, 0x50) : pal.color(QPalette::Mid), 1));
        p.setBrush(dark ? QColor(0x40, 0x40, 0x40) : pal.color(QPalette::Window));
    }
    p.drawRoundedRect(box, kRadius, kRadius);

    const QRectF close = closeRect(rect);
    const bool hot = index == m_hovered && m_hoverClose && !lifted;
    if (hot) {
        p.setPen(Qt::NoPen);
        p.setBrush(pal.color(dark ? QPalette::Dark : QPalette::Mid));
        p.drawRoundedRect(close, 5, 5);
    }
    p.drawPixmap(close.center() - QPointF(kCloseIcon / 2.0, kCloseIcon / 2.0),
                 icon(QStringLiteral("x"),
                      hot ? pal.color(QPalette::WindowText) : QColor(0x9C, 0xA3, 0xAF), kCloseIcon));

    const qreal textLeft = rect.left() + kPadLeft;
    p.setFont(tabFont());
    p.setPen(dark ? QColor(0xC8, 0xC8, 0xC8) : QColor(0x37, 0x41, 0x51));
    p.drawText(QRectF(textLeft, rect.top(), close.left() - textLeft, rect.height()),
               Qt::AlignLeft | Qt::AlignVCenter, tab.text);
    p.restore();
}

void DocTabBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    const int lifted = m_dragging ? m_pressed : -1;

    p.save();
    p.setClipRect(QRect(0, 0, room() + kGap, height()));
    for (int i = 0; i < count(); ++i)
        if (i != lifted) paintTab(p, i, tabRect(i), false);

    if (m_insertMark >= 0) {
        qreal x = 1.5;
        if (m_insertMark < count())  x = qMax(1.5, tabRect(m_insertMark).left() - kGap / 2.0);
        else if (!m_tabs.isEmpty())  x = tabRect(count() - 1).right() + kGap / 2.0;
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::Primary);
        p.drawRoundedRect(QRectF(x - 1.5, (height() - kTabHeight) / 2.0 + 3, 3, kTabHeight - 6),
                          1.5, 1.5);
    }

    if (lifted >= 0) paintTab(p, lifted, tabRect(lifted), true);
    p.restore();

    const QRect add = newRect();
    if (m_hoverNew) {
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::DarkMode ? QColor(0x40, 0x40, 0x40) : palette().color(QPalette::Window));
        p.drawRoundedRect(add, kRadius, kRadius);
    }
    p.drawPixmap(QPointF(add.center().x() - kNewIcon / 2.0 + 0.5,
                         add.center().y() - kNewIcon / 2.0 + 0.5),
                 icon(QStringLiteral("plus"), QColor(0x9C, 0xA3, 0xAF), kNewIcon));
}

QPixmap DocTabBar::dragPixmap(int index) const
{
    const qreal dpr = devicePixelRatioF();
    const Tab &tab = m_tabs.at(index);
    const int cardWidth = qMax(tab.width, kPreviewWidth);

    QPixmap preview = m_preview ? m_preview(index) : QPixmap();
    if (!preview.isNull()) {
        preview = preview.scaledToWidth(qRound(cardWidth * dpr), Qt::SmoothTransformation);
        preview = preview.copy(0, 0, preview.width(),
                               qMin(preview.height(), qRound(kPreviewHeight * dpr)));
        preview.setDevicePixelRatio(dpr);
    }
    const qreal previewHeight = preview.isNull() ? 0.0 : preview.height() / dpr;

    const QSizeF size(cardWidth + 2 * kPixmapMargin,
                      kTabHeight + 2 * kPixmapMargin
                          + (preview.isNull() ? 0.0 : previewHeight + kGap));
    QPixmap pixmap((size * dpr).toSize());
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);

    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setOpacity(0.94);
    paintTab(p, index, QRectF(kPixmapMargin, kPixmapMargin, tab.width, kTabHeight), true);

    if (!preview.isNull()) {
        const QRectF card(kPixmapMargin, kPixmapMargin + kTabHeight + kGap,
                          cardWidth, previewHeight);
        QPainterPath clip;
        clip.addRoundedRect(card, kRadius, kRadius);
        p.save();
        p.setClipPath(clip);
        p.drawPixmap(card.topLeft(), preview);
        p.restore();
        p.setPen(QPen(palette().color(QPalette::Dark), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(card.adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
    }
    return pixmap;
}

void DocTabBar::resizeEvent(QResizeEvent *)
{
    relayout(true);
    ensureVisible(m_current);
}

void DocTabBar::updateHover(const QPoint &pos)
{
    const int  index   = tabAt(pos);
    const bool onClose = index >= 0 && closeRect(tabRect(index)).contains(pos);
    const bool onNew   = index < 0 && newRect().contains(pos);
    if (index == m_hovered && onClose == m_hoverClose && onNew == m_hoverNew) return;

    m_hovered    = index;
    m_hoverClose = onClose;
    m_hoverNew   = onNew;
    setCursor(index >= 0 || onNew ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}

void DocTabBar::leaveEvent(QEvent *)
{
    if (m_dragging) return;
    m_hovered    = -1;
    m_hoverClose = false;
    m_hoverNew   = false;
    update();
}

void DocTabBar::wheelEvent(QWheelEvent *event)
{
    if (maxScroll() <= 0) {
        event->ignore();
        return;
    }
    const QPoint delta = event->angleDelta();
    const int step = qAbs(delta.x()) > qAbs(delta.y()) ? delta.x() : delta.y();
    m_scroll = qBound(0, m_scroll - step / 2, maxScroll());
    updateHover(event->position().toPoint());
    update();
}

void DocTabBar::mousePressEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    const int index = tabAt(pos);

    if (event->button() == Qt::MiddleButton) {
        m_pressedMiddle = index;
        return;
    }
    if (event->button() != Qt::LeftButton) return;

    m_pressed       = index;
    m_pressPos      = pos;
    m_dragging      = false;
    m_openOnRelease = false;
    m_pressNew      = index < 0 && newRect().contains(pos);
    m_pressClose    = index >= 0 && closeRect(tabRect(index)).contains(pos);
    if (index < 0 || m_pressClose) return;

    m_grabOffset = pos.x() - int(tabRect(index).left());
    if (index == m_current) {
        m_openOnRelease = m_tabs.at(index).placeholder;
    } else {
        setCurrentIndex(index);
        Q_EMIT tabActivated(index);
    }
}

void DocTabBar::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    if (!(event->buttons() & Qt::LeftButton) || m_pressed < 0 || m_pressed >= count()
            || m_pressClose) {
        if (!(event->buttons() & Qt::LeftButton)) updateHover(pos);
        return;
    }

    if (!m_dragging) {
        if ((pos - m_pressPos).manhattanLength() < QApplication::startDragDistance()) return;
        m_dragging = true;
        m_hovered  = m_pressed;
        setCursor(Qt::ClosedHandCursor);
    }

    const int inWindow = mapTo(window(), pos).x();
    if (pos.y() < -kPullAway || pos.y() > height() + kPullAway
            || inWindow < 0 || inWindow >= window()->width())
        dragOut();
    else
        dragWithin(pos);
}

void DocTabBar::dragWithin(const QPoint &pos)
{
    if (maxScroll() > 0) {
        if (pos.x() < kEdgeScroll)               m_scroll -= 8;
        else if (pos.x() > room() - kEdgeScroll) m_scroll += 8;
        m_scroll = qBound(0, m_scroll, maxScroll());
    }

    const qreal left = qBound(0.0, qreal(pos.x() + m_scroll - m_grabOffset),
                              qreal(qMax(0, m_extent - m_tabs.at(m_pressed).width)));
    m_tabs[m_pressed].shownX = left;

    // A neighbour gives way once the dragged tab's edge has passed its middle.
    const auto step = [this](int to) {
        const int from = m_pressed;
        moveTab(from, to);
        m_pressed = to;
        m_hovered = to;
        relayout(false);
        Q_EMIT tabMoved(from, to);
    };
    while (m_pressed + 1 < count()
           && left + m_tabs.at(m_pressed).width
                  > m_tabs.at(m_pressed + 1).x + m_tabs.at(m_pressed + 1).width / 2.0)
        step(m_pressed + 1);
    while (m_pressed > 0
           && left < m_tabs.at(m_pressed - 1).x + m_tabs.at(m_pressed - 1).width / 2.0)
        step(m_pressed - 1);
    update();
}

void DocTabBar::dragOut()
{
    const int index = m_pressed;
    const QPoint hot(kPixmapMargin + qBound(8, m_grabOffset, m_tabs.at(index).width - 8),
                     kPixmapMargin + kTabHeight / 2);
    const QPixmap pixmap = dragPixmap(index);

    m_pressed      = -1;
    m_dragging     = false;
    m_hovered      = -1;
    m_outIndex     = index;
    m_outCancelled = false;
    m_dropTarget   = nullptr;
    m_dropIndex    = -1;
    unsetCursor();
    relayout(false);

    auto *mime = new QMimeData;
    mime->setData(kMime, QByteArray::number(QCoreApplication::applicationPid()));
    auto *drag = new QDrag(this);
    drag->setMimeData(mime);
    drag->setPixmap(pixmap);
    drag->setHotSpot(hot);

    const QPointer<DocTabBar> self(this);
    // From inside the drag's own loop, so this filter sees Escape before the drag swallows it.
    QTimer::singleShot(0, this, [this]() {
        if (m_outIndex >= 0) qApp->installEventFilter(this);
    });
    drag->exec(Qt::MoveAction);
    if (!self) return;
    qApp->removeEventFilter(this);

    DocTabBar *target  = m_dropTarget;
    const int  at      = m_dropIndex;
    const bool stillIt = m_outIndex == index;
    m_outIndex   = -1;
    m_dropTarget = nullptr;
    m_insertMark = -1;
    update();
    if (!stillIt || index >= count()) return;

    if (target == this) {
        const int to = at > index ? at - 1 : at;
        if (to == index) return;
        moveTab(index, to);
        relayout(false);
        Q_EMIT tabMoved(index, to);
    } else if (target) {
        Q_EMIT tabSent(index, target, at);
    } else if (!m_outCancelled && count() > 1) {
        const QPoint firstTab = mapTo(window(), QPoint(0, (height() - kTabHeight) / 2));
        Q_EMIT tabPulledOut(index, QCursor::pos() - (hot - QPoint(kPixmapMargin, kPixmapMargin))
                                       - firstTab);
    }
}

void DocTabBar::mouseReleaseEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();

    if (event->button() == Qt::MiddleButton) {
        const int index = m_pressedMiddle;
        m_pressedMiddle = -1;
        if (index >= 0 && index == tabAt(pos)) Q_EMIT closeRequested(index);
        return;
    }
    if (event->button() != Qt::LeftButton) return;

    const int  index   = m_pressed;
    const bool dragged = m_dragging;
    m_pressed  = -1;
    m_dragging = false;

    if (dragged) {
        m_slide->start();
        m_hovered = -1;
        updateHover(pos);
        return;
    }
    if (m_pressNew) {
        if (newRect().contains(pos)) Q_EMIT newTabRequested();
    } else if (index < 0 || index >= count() || tabAt(pos) != index) {
        return;
    } else if (m_pressClose) {
        if (closeRect(tabRect(index)).contains(pos)) Q_EMIT closeRequested(index);
    } else if (m_openOnRelease) {
        Q_EMIT placeholderClicked(index);
    }
}

bool DocTabBar::eventFilter(QObject *watched, QEvent *event)
{
    if (m_outIndex >= 0 && event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape)
        m_outCancelled = true;
    return QWidget::eventFilter(watched, event);
}

DocTabBar *DocTabBar::draggedFrom(const QDropEvent *event)
{
    auto *source = qobject_cast<DocTabBar *>(event->source());
    return source && source->m_outIndex >= 0 && event->mimeData()->hasFormat(kMime) ? source
                                                                                   : nullptr;
}

bool DocTabBar::takeFromWindow(QDropEvent *event, bool dropped)
{
    DocTabBar *source = draggedFrom(event);
    if (!source || source == this) return false;
    m_insertMark = dropped ? -1 : count();
    if (dropped) {
        source->m_dropTarget = this;
        source->m_dropIndex  = count();
    }
    update();
    event->setDropAction(Qt::MoveAction);
    event->accept();
    return true;
}

void DocTabBar::clearInsertMark()
{
    m_insertMark = -1;
    update();
}

void DocTabBar::dragEnterEvent(QDragEnterEvent *event)
{
    dragMoveEvent(event);
}

void DocTabBar::dragMoveEvent(QDragMoveEvent *event)
{
    if (!draggedFrom(event)) {
        event->ignore();
        return;
    }
    const int mark = insertIndexAt(event->position().toPoint().x());
    if (mark != m_insertMark) {
        m_insertMark = mark;
        update();
    }
    event->setDropAction(Qt::MoveAction);
    event->accept();
}

void DocTabBar::dragLeaveEvent(QDragLeaveEvent *)
{
    clearInsertMark();
}

void DocTabBar::dropEvent(QDropEvent *event)
{
    DocTabBar *source = draggedFrom(event);
    if (!source) {
        event->ignore();
        return;
    }
    // The source moves the tab once its drag has returned, so no window changes under a running drag.
    source->m_dropTarget = this;
    source->m_dropIndex  = insertIndexAt(event->position().toPoint().x());
    m_insertMark = -1;
    update();
    event->setDropAction(Qt::MoveAction);
    event->accept();
}
