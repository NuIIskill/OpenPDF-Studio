#include "ui/view/ImageAnnotation.hpp"

#include "ui/theme/Theme.hpp"
#include "ui/widgets/Finger.hpp"

#include <QAbstractScrollArea>
#include <QPushButton>
#include <QScrollBar>
#include <QTimerEvent>
#include <QMouseEvent>
#include <QEnterEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QPixmap>
#include <QMoveEvent>
#include <QResizeEvent>
#include <QContextMenuEvent>

namespace {

constexpr int kEdge       = 36;
constexpr int kEdgeStepMs = 16;
constexpr int kEdgeMost   = 20;

}

ImageAnnotation::ImageAnnotation(const QString &imagePath, QWidget *parent)
    : QFrame(parent)
{
    setObjectName(QStringLiteral("ImageAnnotation"));
    setAttribute(Qt::WA_StyledBackground, false);
    setMinimumSize(MIN_W, MIN_H);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);

    m_deleteBtn = new QPushButton(this);
    m_deleteBtn->setObjectName(QStringLiteral("ImageDeleteBtn"));
    m_deleteBtn->setFixedSize(DELETE_SZ, DELETE_SZ);
    m_deleteBtn->setIconSize(QSize(14, 14));
    m_deleteBtn->setCursor(Qt::PointingHandCursor);
    m_deleteBtn->setToolTip(tr("Delete image"));
    m_deleteBtn->hide();
    connect(m_deleteBtn, &QPushButton::clicked, this, &ImageAnnotation::deleteRequested);

    if (!imagePath.isEmpty()) {
        const QPixmap px(imagePath);
        if (!px.isNull()) setOriginalPixmap(px);
    }
}

void ImageAnnotation::setOriginalPixmap(const QPixmap &px)
{
    m_origPixmap = px;
    updateScaledPixmap();
}

void ImageAnnotation::updateScaledPixmap()
{
    if (m_origPixmap.isNull() || size().isEmpty()) return;
    // As the page will show it: filling the whole box, stretched with it.
    const qreal dpr = devicePixelRatioF();
    QPixmap shown = m_origPixmap.scaled(size() * dpr, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    shown.setDevicePixelRatio(dpr);
    m_shown = shown;
    m_look = false;
    if (m_showing) update();
}

void ImageAnnotation::showLook(const QPixmap &look)
{
    // The page's own render of the picture, as it will show once dropped; until the next one
    // comes it moves and stretches with the box.
    m_shown = look;
    m_look = true;
    if (m_showing) update();
}

void ImageAnnotation::pickUp(const QPoint &globalPointer)
{
    // Pulled out of a stack, it follows the pointer from where it lies, anywhere: Shift only held the list open.
    m_dragging      = true;
    m_pulled        = true;
    m_dragShift     = false;
    m_posBeforeDrag = pos();
    m_dragOff       = mapFromGlobal(globalPointer);
    m_dragPointer   = globalPointer;
    setCursor(Qt::SizeAllCursor);
    grabMouse(Qt::SizeAllCursor);
    update();
}

void ImageAnnotation::settle()
{
    // The page shows the image where it was dropped; until then this does.
    if (m_dragging || m_resizing || !m_showing) return;
    m_showing = false;
    update();
}

void ImageAnnotation::unmark()
{
    hover(false);
    clearFocus();
}

void ImageAnnotation::hover(bool on)
{
    const bool came = on && !m_hovered;
    m_hovered = on;
    if (on) {
        if (came) m_deleteBtn->setIcon(Theme::makeIcon(QStringLiteral("trash-2"), Theme::dangerColor()));
        m_deleteBtn->move(width() - DELETE_SZ - 4, 4);
        m_deleteBtn->raise();
    }
    m_deleteBtn->setVisible(on);
    update();
    if (came) Q_EMIT pointedAt();
}

void ImageAnnotation::resizeEvent(QResizeEvent *e)
{
    QFrame::resizeEvent(e);
    if (!m_look) updateScaledPixmap();
    if (m_hovered) m_deleteBtn->move(width() - DELETE_SZ - 4, 4);
    if (m_taken) m_rest.start(0, this);
}

void ImageAnnotation::moveEvent(QMoveEvent *e)
{
    QFrame::moveEvent(e);
    if (m_taken) m_rest.start(0, this);
}

void ImageAnnotation::setEditActive(bool on)
{
    m_editActive = on;
    if (!on) { m_deleteBtn->hide(); m_hovered = false; }
    update();
}

void ImageAnnotation::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    // The page render already shows the image; this only follows a drag or resize.
    if (m_showing && !m_shown.isNull()) {
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawPixmap(QRectF(rect()), m_shown, QRectF(m_shown.rect()));
    }
    p.setRenderHint(QPainter::Antialiasing);

    // Framed only while it is selected, under the pointer or moved.
    if (m_editActive && (m_hovered || hasFocus() || m_dragging || m_resizing)) {
        const QColor accent(0x3B, 0x82, 0xF6);
        p.setPen(QPen(accent, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75));
        p.setBrush(Qt::white);
        p.drawRect(QRectF(width() - GRIP_SZ, height() - GRIP_SZ, GRIP_SZ, GRIP_SZ)
                       .adjusted(0.75, 0.75, -0.75, -0.75));
    }
}

bool ImageAnnotation::isInResizeHandle(const QPoint &pt) const
{
#ifdef OPENPDF_MOBILE
    // Up to 36 points for a finger, but never more than a quarter of the picture.
    const int reach = qMin(36, qMin(width(), height()) / 2);
    return QRect(width() - reach, height() - reach, reach, reach).contains(pt);
#endif
    return QRect(width() - RESIZE_SZ - 6, height() - RESIZE_SZ - 6,
                 RESIZE_SZ + 6, RESIZE_SZ + 6).contains(pt);
}

std::optional<QPoint> ImageAnnotation::gripNear(const QPoint &pos, int reach) const
{
    if (!m_editActive || !hasFocus()) return {};
    return Finger::nearest(pos, { QPoint(width() - GRIP_SZ / 2, height() - GRIP_SZ / 2) },
                           qMin(reach, qMin(width(), height()) / 2));
}

void ImageAnnotation::focusInEvent(QFocusEvent *e)
{
    QFrame::focusInEvent(e);
#ifdef OPENPDF_MOBILE
    // No pointer rests on it, so the selected one shows its button.
    if (m_editActive) hover(true);
#else
    // Taken by a click, it is under the pointer before its enter event arrives.
    if (e->reason() == Qt::MouseFocusReason && m_editActive) hover(true);
#endif
    update();
}

void ImageAnnotation::focusOutEvent(QFocusEvent *e)
{
    QFrame::focusOutEvent(e);
#ifdef OPENPDF_MOBILE
    if (!m_dragging && !m_resizing) hover(false);
#else
    // A finger never leaves it as a pointer does.
    if (m_hovered && !underMouse() && Finger::lately()) hover(false);
#endif
    update();
}

void ImageAnnotation::enterEvent(QEnterEvent *e)
{
    QFrame::enterEvent(e);
    if (m_editActive) hover(true);
}

void ImageAnnotation::leaveEvent(QEvent *e)
{
    QFrame::leaveEvent(e);
    hover(false);
}

void ImageAnnotation::mousePressEvent(QMouseEvent *e)
{
    if (!m_editActive) { QFrame::mousePressEvent(e); return; }
    if (e->button() == Qt::LeftButton) {
        if (isInResizeHandle(e->pos())) {
            m_resizing     = true;
            m_resizeOrigin = e->globalPosition().toPoint();
            m_sizeAtResize = size();
            setCursor(Qt::SizeFDiagCursor);
            grabMouse(Qt::SizeFDiagCursor);
            e->accept();
            return;
        }
        if ((e->modifiers() & Qt::ShiftModifier) && m_pluck && m_pluck(e->globalPosition().toPoint())) {
            e->accept();
            return;
        }
        m_dragging      = true;
        m_posBeforeDrag = pos();
        m_dragOff       = e->pos();
        setCursor(Qt::SizeAllCursor);
        grabMouse(Qt::SizeAllCursor);
        e->accept();
        return;
    }
    QFrame::mousePressEvent(e);
}

void ImageAnnotation::mouseMoveEvent(QMouseEvent *e)
{
    if (m_resizing) {
        const QPoint delta = e->globalPosition().toPoint() - m_resizeOrigin;
        int newW = qMax(MIN_W, m_sizeAtResize.width()  + delta.x());
        int newH = qMax(MIN_H, m_sizeAtResize.height() + delta.y());
        if ((e->modifiers() & Qt::ShiftModifier) && !m_sizeAtResize.isEmpty()) {
            const qreal w0 = m_sizeAtResize.width();
            const qreal h0 = m_sizeAtResize.height();
            qreal f = qMax((w0 + delta.x()) / w0, (h0 + delta.y()) / h0);
            f = qMax(f, qMax(MIN_W / w0, MIN_H / h0));
            newW = qRound(w0 * f);
            newH = qRound(h0 * f);
        }
        if (QSize(newW, newH) != size()) take();
        resize(newW, newH);
        e->accept();
        return;
    }
    if (m_dragging) {
        m_dragPointer = e->globalPosition().toPoint();
        m_dragShift   = !m_pulled && (e->modifiers() & Qt::ShiftModifier);
        followPointer();
        if (!m_edgeScroll.isActive()) m_edgeScroll.start(kEdgeStepMs, this);
        e->accept();
        return;
    }
    if (m_editActive)
        setCursor(isInResizeHandle(e->pos()) ? Qt::SizeFDiagCursor : Qt::SizeAllCursor);
    QFrame::mouseMoveEvent(e);
}

void ImageAnnotation::followPointer()
{
    QPoint newPos = parentWidget()->mapFromGlobal(m_dragPointer) - m_dragOff;
    if (m_dragShift) {
        const QPoint d = newPos - m_posBeforeDrag;
        if (qAbs(d.x()) >= qAbs(d.y())) newPos.setY(m_posBeforeDrag.y());
        else                             newPos.setX(m_posBeforeDrag.x());
    }
    if (!m_dragArea.isEmpty()) {
        // Its middle stays over the pages.
        const QPoint half(width() / 2, height() / 2);
        newPos.setX(qBound(m_dragArea.left(), newPos.x() + half.x(), m_dragArea.right())  - half.x());
        newPos.setY(qBound(m_dragArea.top(),  newPos.y() + half.y(), m_dragArea.bottom()) - half.y());
    }
    if (newPos != pos()) take();
    move(newPos);
}

void ImageAnnotation::take()
{
    if (m_taken) return;
    m_taken = true;
    if (m_look) updateScaledPixmap();
    m_showing = true;
    update();
    Q_EMIT taken();
}

void ImageAnnotation::timerEvent(QTimerEvent *e)
{
    if (e->timerId() == m_rest.timerId()) {
        m_rest.stop();
        if (m_taken) Q_EMIT lookWanted();
        return;
    }
    if (e->timerId() != m_edgeScroll.timerId()) { QFrame::timerEvent(e); return; }

    QAbstractScrollArea *area = nullptr;
    for (QWidget *w = parentWidget(); w && !area; w = w->parentWidget())
        area = qobject_cast<QAbstractScrollArea *>(w);
    if (!m_dragging || !area) { m_edgeScroll.stop(); return; }

    // Held at an edge of the view, the page runs on under the image.
    const QPoint at   = area->viewport()->mapFromGlobal(m_dragPointer);
    const QSize  view = area->viewport()->size();
    const auto step = [](int pos, int length) {
        const int into = pos < kEdge ? pos - kEdge : pos > length - kEdge ? pos - (length - kEdge) : 0;
        return qBound(-kEdgeMost, into * kEdgeMost / kEdge, kEdgeMost);
    };
    QScrollBar *across = area->horizontalScrollBar();
    QScrollBar *down   = area->verticalScrollBar();
    const QPoint before(across->value(), down->value());
    if (!m_dragShift || pos().y() == m_posBeforeDrag.y()) across->setValue(before.x() + step(at.x(), view.width()));
    if (!m_dragShift || pos().x() == m_posBeforeDrag.x()) down->setValue(before.y() + step(at.y(), view.height()));
    if (QPoint(across->value(), down->value()) != before) followPointer();
}

void ImageAnnotation::contextMenuEvent(QContextMenuEvent *e)
{
    if (m_editActive)
        Q_EMIT contextMenuRequested(e->globalPos());
    e->accept();
}

void ImageAnnotation::keyPressEvent(QKeyEvent *e)
{
    if (!m_editActive || m_dragging || m_resizing) { QFrame::keyPressEvent(e); return; }
    if (e->matches(QKeySequence::Copy))     Q_EMIT copyRequested();
    else if (e->matches(QKeySequence::Cut)) Q_EMIT cutRequested();
    else if (e->matches(QKeySequence::Paste)) Q_EMIT pasteRequested();
    else if (e->key() == Qt::Key_Delete)    Q_EMIT deleteRequested();
    else { QFrame::keyPressEvent(e); return; }
    e->accept();
}

void ImageAnnotation::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && (m_resizing || m_dragging)) {
        m_resizing = m_dragging = m_taken = m_pulled = false;
        m_rest.stop();
        m_edgeScroll.stop();
        releaseMouse();
        setCursor(Qt::SizeAllCursor);
        Q_EMIT geometryChanged(geometry());
        e->accept();
        return;
    }
    QFrame::mouseReleaseEvent(e);
}
