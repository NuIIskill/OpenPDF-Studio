#include "ui/edit/TextBoxFrame.hpp"

#include <cmath>
#include <utility>
#include "ui/edit/InlineEditor.hpp"
#include "ui/widgets/Finger.hpp"

#include <QDebug>
#include <QApplication>
#include <QPainter>
#include <QPen>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QtMath>
#include <QFontMetricsF>

TextBoxFrame::TextBoxFrame(QWidget *parent) : QWidget(parent)
{
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAutoFillBackground(false);
    setMouseTracking(true);
    hide();

    m_editor = new InlineEditor(this);

    m_editor->viewport()->installEventFilter(this);
    m_editor->setAutoFillBackground(false);
    m_editor->viewport()->setAutoFillBackground(false);
    m_editor->viewport()->setStyleSheet("background: transparent;");
    connect(m_editor, &InlineEditor::committed, this, [this](const QString &text) {
        Q_EMIT committed(text.isNull() ? text : currentText());
    });
    connect(m_editor, &InlineEditor::cancelled,  this, &TextBoxFrame::cancelled);
    connect(m_editor, &InlineEditor::lookChanged, this, &TextBoxFrame::lookChanged);

    connect(m_editor, &InlineEditor::changed, this, [this]() {
        if (isVisible()) {
            growToFitText();
            layoutEditor();
        }
        Q_EMIT changed(currentText());
    });
}

QRect TextBoxFrame::innerRect() const
{
    return m_decorations ? rect().adjusted(kPad, kPad, -kPad, -kPad) : rect();
}

QRectF TextBoxFrame::innerCanvasRect() const
{
    const QRectF inner = QRectF(innerRect()).translated(pos());
    if (m_boxPt.isEmpty()) return inner;
    return QRectF(m_hasInnerTopLeft ? m_innerTopLeft : inner.topLeft(), m_boxPt * m_scale);
}

void TextBoxFrame::setDecorations(bool on) { m_decorations = on; }
void TextBoxFrame::setGlyphsVisible(bool on) { m_editor->setGlyphsVisible(on); }
void TextBoxFrame::setStandardFace(bool on)
{
    m_editor->setStandardFace(on);
    if (isVisible()) { growToFitText(); layoutEditor(); }
}
void TextBoxFrame::setMetricsSource(std::function<TextLayout::Metrics(const QString &)> source)
{
    m_editor->setMetricsSource(std::move(source));
    if (isVisible()) { growToFitText(); layoutEditor(); }
}

void TextBoxFrame::invalidateMetrics()
{
    m_editor->invalidateMetrics();
    if (isVisible()) { growToFitText(); layoutEditor(); }
}

void TextBoxFrame::syncLayoutBox()
{
    m_editor->setLayoutBox(m_boxPt, !m_growHorizontal);
}

void TextBoxFrame::setLineSpacingPt(qreal pt)
{
    m_editor->setLineSpacingPt(pt);
    if (isVisible()) { growToFitText(); layoutEditor(); }
}
void TextBoxFrame::setTextColor(const QColor &c) { m_editor->setColor(c); }
void TextBoxFrame::setTextFont(const QString &family, bool bold, bool italic,
                               bool underline)
{
    m_editor->setTextFont(family, bold, italic, underline);

    growToFitText();
    layoutEditor();
}

void TextBoxFrame::setFontSize(qreal px)
{
    m_editor->setFontSizeF(px);
    growToFitText();
}

void TextBoxFrame::setBoxProperties(const TextBoxProperties &properties, qreal scale)
{
    m_box = properties;
    m_scale = qMax<qreal>(0.01, scale);
    m_autoHeight = properties.autoHeight;
    m_editor->setBoxProperties(properties, m_scale);
    layoutEditor();
    if (m_autoHeight) growToFitText();
    update();
}

void TextBoxFrame::setGrowHorizontal(bool on)
{
    m_growHorizontal = on;
    m_growClamped = false;
    syncLayoutBox();
}

void TextBoxFrame::growToFitText()
{

    if (!isVisible() || m_boxPt.isEmpty() || m_drag != Handle::None) return;
    syncLayoutBox();

    const qreal fontPt = m_editor->fontPixelSizeF() / m_scale;
    const bool engine = m_editor->usesEngineLayout();
    qreal neededW = m_boxPt.width();
    qreal neededH = m_boxPt.height();

    if (m_growHorizontal)
        neededW = qMax(m_editor->contentWidthPt() + (engine ? 0.1 : 0.0),
                        m_minInnerWPt);

    if (m_growClamped && engine && !m_userSized
            && m_editor->plainText().size() * fontPt * 0.15 <= freeWidthPt()) {
        // Growth stopped at the page edge while the text was still being
        // measured; once the unbroken text fits again it grows as before.
        m_editor->setLayoutBox(QSizeF(1e6, m_boxPt.height()), false);
        const qreal unbroken = m_editor->contentWidthPt() + 0.1;
        if (const qreal room = freeWidthPt(); room > 0.0 && unbroken <= room) {
            m_growHorizontal = true;
            m_growClamped = false;
            neededW = qMax(unbroken, m_minInnerWPt);
        }
        syncLayoutBox();
    }

    if (const qreal room = freeWidthPt(); m_growHorizontal && room > 0.0 && neededW > room) {
        neededW = room;
        if (m_growHorizontal) {
            m_growHorizontal = false;
            m_growClamped = true;
            if (!engine) {
                m_editor->setLineWrapMode(QTextEdit::WidgetWidth);
                m_editor->document()->setTextWidth(neededW * m_scale);
            }
        }
    }

    if (m_autoHeight) {
        if (engine) {
            m_editor->setLayoutBox(QSizeF(neededW, m_boxPt.height()), !m_growHorizontal);
            neededH = m_editor->contentHeightPt();
        } else {
            const int lines = qMax(1, m_editor->document()->blockCount());
            const qreal stepPt = m_editor->lineSpacingPt() > 0.0 ? m_editor->lineSpacingPt()
                                                                 : fontPt * 1.2;
            neededH = (lines - 1) * stepPt + fontPt * 1.25;
        }
        const qreal floor = minInnerHeight(m_editor->fontPixelSizeF()) / m_scale;
        neededH = qMax(neededH, floor);
        if (!m_pageRect.isNull()) {
            const qreal room = qMax(freeHeightPt(), floor);
            setOverflow(neededH > room + 0.5);
            neededH = qMin(neededH, room);
        }
    }

    if (m_userSized) {
        neededW = qMax(neededW, m_boxPt.width());
        neededH = qMax(neededH, m_boxPt.height());
    }

    if (qFuzzyCompare(neededW + 1.0, m_boxPt.width() + 1.0)
            && qFuzzyCompare(neededH + 1.0, m_boxPt.height() + 1.0)) {
        syncLayoutBox();
        return;
    }
    m_boxPt = QSizeF(neededW, neededH);
    syncLayoutBox();
    const QSize before = size();
    applyBoxSize();
    if (size() == before && !m_presenting)
        Q_EMIT boundsChanged(innerCanvasRect());
}

void TextBoxFrame::setOverflow(bool overflow)
{
    if (overflow == m_overflow) return;
    m_overflow = overflow;
    update();
}

qreal TextBoxFrame::freeWidthPt() const
{
    if (m_pageRect.isNull()) return 0.0;
    // In points, so the room to the page edge does not change with the zoom.
    if (!m_pageSizePt.isEmpty() && m_hasInnerTopLeft) {
        const qreal left = (m_innerTopLeft.x() - m_pageRect.left()) / m_scale;
        qreal edge = m_pageSizePt.width();
        if (m_roomRightPt > 0.0) {
            // The room goes with the text: wherever its box is taken, its lines have the room they had where
            // the box was opened, told by where the text starts and not by steps of the drag.
            const qreal start = left + (m_hasAnchor ? m_anchorPt.x() : 0.0);
            if (std::isnan(m_roomStartPt)) m_roomStartPt = start;
            edge = qMin(m_roomRightPt + start - m_roomStartPt, edge);
        }
        return qMax(0.0, edge - left);
    }
    const int inside = m_pageRect.right() - x() + 1
                    - (m_decorations ? 2 * kPad : 0);
    return inside > 0 ? (inside + 1) / m_scale : 0.0;
}

void TextBoxFrame::applyBoxSize()
{
    int w = qCeil(m_boxPt.width() * m_scale) + (m_decorations ? 2 * kPad : 0);
    int h = qCeil(m_boxPt.height() * m_scale) + (m_decorations ? 2 * kPad : 0);
    if (!m_pageRect.isNull()) {
        w = qMin(w, m_pageRect.right() - x() + 1);
        h = qMin(h, m_pageRect.bottom() - y() + 1);
#ifdef OPENPDF_MOBILE
        // The ring around the text may reach past the page, as where it is placed.
        const int past = m_decorations ? kPad : 0;
        w = qMin(qCeil(m_boxPt.width() * m_scale) + 2 * past, m_pageRect.right() - x() + 1 + past);
        h = qMin(qCeil(m_boxPt.height() * m_scale) + 2 * past, m_pageRect.bottom() - y() + 1 + past);
#endif
    }
    const int minimum = m_decorations ? 2 * kPad + 1 : 1;
    w = qMax(w, minimum);
    h = qMax(h, minimum);
    if (w != width() || h != height()) resize(w, h);
}

qreal TextBoxFrame::freeHeightPt() const
{
    if (m_pageRect.isNull()) return 0.0;
    if (!m_pageSizePt.isEmpty() && m_hasInnerTopLeft)
        return qMax(0.0, m_pageSizePt.height() - (m_innerTopLeft.y() - m_pageRect.top()) / m_scale);
    const int inside = m_pageRect.bottom() - y() + 1
                    - (m_decorations ? 2 * kPad : 0);
    return inside > 0 ? (inside + 1) / m_scale : 0.0;
}

int TextBoxFrame::minInnerHeight(qreal fontPixelSize)
{
    return qMax(4, qCeil(fontPixelSize) + 2);
}

void TextBoxFrame::repositionForZoom(const QRectF &canvasBounds, qreal px,
                                     const TextBoxProperties &box, qreal scale)
{
    m_presenting = true;
    m_box        = box;
    m_scale      = qMax<qreal>(0.01, scale);
    m_autoHeight = box.autoHeight;
    m_editor->setBoxProperties(box, m_scale);

    m_boxPt = canvasBounds.size() / m_scale;
    m_innerTopLeft = canvasBounds.topLeft();
    m_hasInnerTopLeft = true;
    syncLayoutBox();
    QRect outer = canvasBounds.toAlignedRect();
    if (m_decorations)
        outer = outer.adjusted(-kPad, -kPad, kPad, kPad);

    setGeometry(outer);
    layoutEditor();
    m_editor->setFontSizeF(px);
    growToFitText();
    layoutEditor();
    m_presenting = false;
    // A box being moved stays held at the same spot under the cursor, and
    // any drag carries on from here in the pixels of the new zoom.
    if (m_drag == Handle::Move && m_zoomPending) keepHeldUnderCursor();
    if (m_drag != Handle::None) {
        m_dragStartGeo = geometry();
        m_dragOrigin   = m_dragAt;
    }
    m_zoomPending = false;
    if (isVisible() && !m_editor->hasFocus() && !InlineEditor::focusInFormatting()) {
        m_editor->suppressNextFocusOut();
        m_editor->setFocus();
    }
    update();
}
void TextBoxFrame::holdDragForZoom()
{
    if (m_drag != Handle::None) m_zoomPending = true;
}

void TextBoxFrame::keepHeldUnderCursor()
{
    const QPointF held = QPointF(parentWidget()->mapFromGlobal(m_dragAt)) - m_heldPt * m_scale;
    move(pos() + (held - innerCanvasRect().topLeft()).toPoint());
}

void TextBoxFrame::setTextAnchor(bool valid, const QPointF &penOffsetPt)
{
    m_hasAnchor = valid;
    m_anchorPt  = penOffsetPt;
    m_editor->setTextAnchor(valid, penOffsetPt);
}

void TextBoxFrame::layoutEditor()
{
    QRect r = innerRect();
    if (m_editor->usesEngineLayout()) {
        m_editor->setGeometry(r);
        m_editor->setPixelOffset(innerCanvasRect().topLeft() - QPointF(pos() + r.topLeft()));
        return;
    }
    if (m_hasAnchor && qFuzzyIsNull(m_box.paddingPt)
            && m_box.verticalAlign == TextBoxProperties::VerticalAlign::Top) {
        const int dx = qRound(m_anchorPt.x() * m_scale);
        r.translate(dx, qRound(m_anchorPt.y() * m_scale
                               - m_editor->firstBaselineOffset()));

        r.setWidth(qMax(1, r.width() - dx));
    }
    m_editor->setGeometry(r);
}

void TextBoxFrame::keepInsidePage()
{
    // Measured on the exact box and page edge, so a box put back inside still
    // has room for its whole width and keeps its line breaks.
    const QRectF inner = innerCanvasRect();
    const QRectF page = m_pageSizePt.isEmpty()
        ? QRectF(m_pageRect) : QRectF(QPointF(m_pageRect.topLeft()), m_pageSizePt * m_scale);
    int dx = 0;
    int dy = 0;
    if (inner.right() > page.right())    dx = qFloor(page.right() - inner.right());
    if (inner.left() + dx < page.left()) dx = qCeil(page.left() - inner.left());
    if (inner.bottom() > page.bottom())  dy = qFloor(page.bottom() - inner.bottom());
    if (inner.top() + dy < page.top())   dy = qCeil(page.top() - inner.top());
    if (dx || dy) move(pos() + QPoint(dx, dy));
}

void TextBoxFrame::setForbiddenZones(const QList<QRect> &z) { m_forbidden = z; }
void TextBoxFrame::setPageRect(const QRect &r, const QSizeF &pageSizePt)
{
    m_pageRect   = r;
    m_pageSizePt = pageSizePt;
}
void TextBoxFrame::resetCommitGuard()      { m_editor->resetCommitGuard(); }
QString TextBoxFrame::currentText() const  { return m_editor->laidOutText(); }
QString TextBoxFrame::plainText() const    { return m_editor->toPlainText(); }

QList<TextLayout::Source> TextBoxFrame::charSources() const { return m_editor->charSources(); }
QList<QList<double>> TextBoxFrame::paragraphCharXPt() const { return m_editor->paragraphCharXPt(); }
void TextBoxFrame::setCharSources(const QList<TextLayout::Source> &sources)
{
    m_editor->setCharSources(sources);
    growToFitText();
    layoutEditor();
}
QList<TextLayout::Mark> TextBoxFrame::charMarks() const { return m_editor->charMarks(); }
void TextBoxFrame::setCharMarks(const QList<TextLayout::Mark> &marks)
{
    m_editor->setCharMarks(marks);
    growToFitText();
    layoutEditor();
}
void TextBoxFrame::forgetUndo() { m_editor->document()->clearUndoRedoStacks(); }
bool TextBoxFrame::hasSelection() const { return m_editor->textCursor().hasSelection(); }
bool TextBoxFrame::markSelection(const TextLayout::Mark &mark) { return m_editor->markSelection(mark); }
void TextBoxFrame::unmark(const TextLayout::Mark &fields) { m_editor->unmark(fields); }
TextLayout::Mark TextBoxFrame::lookMark() const { return m_editor->lookMark(); }
void TextBoxFrame::setDocumentKey(const QString &key) { m_editor->setDocumentKey(key); }

void TextBoxFrame::copyAll() { m_editor->copyAll(); }
void TextBoxFrame::paste() { m_editor->paste(); }

void TextBoxFrame::placeCaretAt(const QPoint &canvasPos)
{
    m_editor->placeCaretAt(m_editor->viewport()->mapFrom(parentWidget(), canvasPos));
}

void TextBoxFrame::showLookAt(const QPoint &canvasPos)
{
    m_editor->setLookAt(m_editor->charAt(m_editor->viewport()->mapFrom(parentWidget(), canvasPos)));
}

TextLayout::Appearance TextBoxFrame::look() const { return m_editor->look(); }
QList<TextLayout::Appearance> TextBoxFrame::appearances() const { return m_editor->appearances(); }

void TextBoxFrame::selectRange(int start, int end)
{
    const int length = m_editor->document()->characterCount() - 1;
    QTextCursor cursor = m_editor->textCursor();
    cursor.setPosition(qBound(0, start, length));
    cursor.setPosition(qBound(0, end, length), QTextCursor::KeepAnchor);
    m_editor->setTextCursor(cursor);
}

void TextBoxFrame::present(const QString &text, const QRectF &canvasBounds, qreal fontSize,
                           const QColor &color, const QString &fontFamily,
                           bool bold, bool italic, bool underline)
{

    m_minInnerW   = text.isEmpty() ? 120 : 24;
    m_minInnerWPt = m_minInnerW / m_scale;

    m_boxPt = canvasBounds.size() / m_scale;
    m_userSized = false;
    m_innerTopLeft = canvasBounds.topLeft();
    m_hasInnerTopLeft = true;
    syncLayoutBox();
    QRect outer = canvasBounds.toAlignedRect();
    if (m_decorations)
        outer = outer.adjusted(-kPad, -kPad, kPad, kPad);

    m_presenting = true;
    setGeometry(outer);
    layoutEditor();
    m_editor->present(text, fontSize, color, fontFamily, bold, italic, underline);

    raise();
    show();
    update();
    m_presenting = false;

    growToFitText();
    layoutEditor();

    m_editor->suppressNextFocusOut();
    m_editor->setFocus();
    QTimer::singleShot(0, this, [this]() {
        if (isVisible() && !m_editor->hasFocus())
            m_editor->setFocus();
    });
}

void TextBoxFrame::resizeEvent(QResizeEvent *)
{
    if (!m_presenting && m_drag != Handle::None && m_drag != Handle::Move
            && m_scale > 0.0) {
        const QRect in = innerRect();
        m_boxPt = QSizeF(in.width() / m_scale, in.height() / m_scale);
        syncLayoutBox();
    }
    layoutEditor();
    if (isVisible() && !m_presenting)
        Q_EMIT boundsChanged(innerCanvasRect());
}

void TextBoxFrame::moveEvent(QMoveEvent *e)
{
    if (!m_presenting && m_hasInnerTopLeft) m_innerTopLeft += QPointF(e->pos() - e->oldPos());
    if (isVisible() && !m_presenting)
        Q_EMIT boundsChanged(innerCanvasRect());
}

int TextBoxFrame::handleSize() const
{
#ifdef OPENPDF_MOBILE
    return kH;
#endif
    const QRect in = innerRect();
    return qBound(3, qMin(in.width(), in.height()) / 3, kH);
}

#ifdef OPENPDF_MOBILE
bool TextBoxFrame::sizesAt(const QPoint &pos) const
{
    const Handle h = hitTest(pos);
    return m_decorations && h != Handle::None && h != Handle::Move;
}

bool TextBoxFrame::placedAt(const QRectF &canvasBounds, const QRect &pageRect, qreal px,
                            const TextBoxProperties &box, qreal scale) const
{
    const QRectF inner = innerCanvasRect();
    const auto near = [](qreal a, qreal b) { return qAbs(a - b) < 0.01; };
    return m_drag == Handle::None && !m_zoomPending && m_editor->hasFocus() && m_pageRect == pageRect
        && m_box == box && qFuzzyCompare(m_scale, scale) && near(m_editor->fontPixelSizeF(), px)
        && near(inner.x(), canvasBounds.x()) && near(inner.y(), canvasBounds.y())
        && near(inner.width(), canvasBounds.width()) && near(inner.height(), canvasBounds.height());
}
#endif

TextBoxFrame::Handle TextBoxFrame::hitTest(const QPoint &p) const
{
    const QRect in = innerRect();

    constexpr int grip = 3;
    if (in.adjusted(grip, grip, -grip, -grip).contains(p))
        return Handle::None;

#ifdef OPENPDF_MOBILE
    // A finger takes the handle closest to it.
    constexpr int reach = 18;
    const struct { Handle handle; QPoint at; } handles[] = {
        { Handle::NW, in.topLeft() },     { Handle::NE, in.topRight() },
        { Handle::SW, in.bottomLeft() },  { Handle::SE, in.bottomRight() },
        { Handle::N, { in.center().x(), in.top() } }, { Handle::S, { in.center().x(), in.bottom() } },
        { Handle::W, { in.left(), in.center().y() } }, { Handle::E, { in.right(), in.center().y() } },
    };
    // The middle of an edge without a handle of its own moves the box.
    const bool midHandles = qMin(in.width(), in.height()) >= 40;
    Handle nearest = Handle::Move;
    int least = reach + 1;
    for (const auto &h : handles) {
        if (!midHandles && (h.handle == Handle::N || h.handle == Handle::S
                            || h.handle == Handle::W || h.handle == Handle::E)) continue;
        const int away = (h.at - p).manhattanLength();
        if (away < least) {
            least = away;
            nearest = h.handle;
        }
    }
    return nearest;
#endif
    const int zone = handleSize() + 2;
    const auto nearTo = [zone](int a, int b) { return qAbs(a - b) <= zone; };
    const bool hL  = nearTo(p.x(), in.left()),     hR = nearTo(p.x(), in.right());
    const bool hT  = nearTo(p.y(), in.top()),      hB = nearTo(p.y(), in.bottom());
    const bool hMX = nearTo(p.x(), in.center().x());
    const bool hMY = nearTo(p.y(), in.center().y());

    if (hT && hL)  return Handle::NW;
    if (hT && hR)  return Handle::NE;
    if (hB && hL)  return Handle::SW;
    if (hB && hR)  return Handle::SE;
    if (hT && hMX) return Handle::N;
    if (hB && hMX) return Handle::S;
    if (hL && hMY) return Handle::W;
    if (hR && hMY) return Handle::E;

    return Handle::Move;
}

std::optional<QPoint> TextBoxFrame::gripNear(const QPoint &pos, int reach) const
{
    if (!m_decorations) return {};
    const QRect in = innerRect();
    const int depth = qMin(10, qMin(in.width(), in.height()) / 4);
    if (in.adjusted(depth, depth, -depth, -depth).contains(pos)) return {};
    QList<QPoint> grips { in.topLeft(), in.topRight(), in.bottomLeft(), in.bottomRight() };
    if (qMin(in.width(), in.height()) >= 40)
        grips << QPoint(in.center().x(), in.top()) << QPoint(in.center().x(), in.bottom())
              << QPoint(in.left(), in.center().y()) << QPoint(in.right(), in.center().y());
    return Finger::nearest(pos, grips, reach);
}

QPoint TextBoxFrame::movePoint() const
{
    return { innerRect().center().x(), innerRect().top() - kPad + 1 };
}

void TextBoxFrame::applyCursor(Handle h)
{
    switch (h) {
    case Handle::NW: case Handle::SE: setCursor(Qt::SizeFDiagCursor); return;
    case Handle::NE: case Handle::SW: setCursor(Qt::SizeBDiagCursor); return;
    case Handle::N:  case Handle::S:  setCursor(Qt::SizeVerCursor);   return;
    case Handle::W:  case Handle::E:  setCursor(Qt::SizeHorCursor);   return;
    case Handle::Move:                setCursor(Qt::SizeAllCursor);   return;
    default:                           unsetCursor();                   return;
    }
}

void TextBoxFrame::mousePressEvent(QMouseEvent *e)
{
    if (!m_decorations) { e->ignore(); return; }
    if (e->button() == Qt::LeftButton) {
#ifdef OPENPDF_MOBILE
        const Handle h = std::exchange(m_moveNext, false) ? Handle::Move : hitTest(e->pos());
#else
        const Handle h = hitTest(e->pos());
#endif
        if (h != Handle::None) {
            e->accept();
            startDrag(h, e->globalPosition().toPoint());
            return;
        }
    }
    e->ignore();
}

void TextBoxFrame::startDrag(Handle h, const QPoint &globalPos)
{
    m_drag           = h;
    m_dragOrigin     = globalPos;
    m_dragAt         = m_dragOrigin;
    m_dragStartGeo   = geometry();
    m_dragSized      = false;
    m_zoomPending    = false;
    // The spot of the box under the cursor, in points: a moved box
    // stays held there, also when the zoom changes on the way.
    m_heldPt = (QPointF(parentWidget()->mapFromGlobal(m_dragAt))
                - innerCanvasRect().topLeft()) / m_scale;
    applyCursor(h);
    m_editor->setDragMode(true);
    m_editor->suppressNextFocusOut();
    if (h == Handle::Move) Q_EMIT moveStarted();
}

// Moved by the button already held elsewhere.
void TextBoxFrame::pickUp(const QPoint &globalPos)
{
    startDrag(Handle::Move, globalPos);
    grabMouse(Qt::SizeAllCursor);
}

void TextBoxFrame::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_decorations || m_drag == Handle::None) {
        if (m_decorations) applyCursor(hitTest(e->pos()));
        e->ignore();
        return;
    }

    // Between a zoom and the frame placed for it, its pixels are those of the
    // zoom before; the drag goes on once it is placed.
    m_dragAt = e->globalPosition().toPoint();
    if (m_zoomPending) {
        e->accept();
        return;
    }
    if (m_drag == Handle::Move) {
        keepHeldUnderCursor();
        e->accept();
        return;
    }
    const QPoint d  = m_dragAt - m_dragOrigin;
    QRect geo       = m_dragStartGeo;
    // A box smaller than the least it can be dragged to keeps the edges the drag does not move.
    const int minW  = qMin(m_minInnerW + 2 * kPad, m_dragStartGeo.width());
    const int minH  = qMin(minInnerHeight(m_editor->fontPixelSizeF()) + 2 * kPad, m_dragStartGeo.height());

    if (m_drag == Handle::W || m_drag == Handle::NW || m_drag == Handle::SW)
        geo.setLeft(qMin(geo.left() + d.x(), geo.right() - minW + 1));
    if (m_drag == Handle::E || m_drag == Handle::NE || m_drag == Handle::SE)
        geo.setRight(qMax(geo.right() + d.x(), geo.left() + minW - 1));

    if (m_drag == Handle::N || m_drag == Handle::NW || m_drag == Handle::NE)
        geo.setTop(qMin(geo.top() + d.y(), geo.bottom() - minH + 1));
    if (m_drag == Handle::S || m_drag == Handle::SW || m_drag == Handle::SE)
        geo.setBottom(qMax(geo.bottom() + d.y(), geo.top() + minH - 1));

    if (!m_pageRect.isNull()) {
        geo = geo.intersected(m_pageRect).normalized();
        if (geo.width() < minW || geo.height() < minH)
            geo = m_dragStartGeo;
    }

    // Told here and not by where the drag started: the frame may be placed anew while it is held.
    if (geo != geometry()) m_dragSized = true;
    setGeometry(geo);
    e->accept();
}

void TextBoxFrame::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && m_drag != Handle::None) {

        if (m_zoomPending) {
            // The frame is placed for the new zoom right after.
        } else if (m_drag == Handle::Move
                && (geometry().topLeft() - m_dragStartGeo.topLeft())
                       .manhattanLength() <= 2)
            setGeometry(m_dragStartGeo);
        else if (m_drag == Handle::Move && !m_pageRect.isNull())
            keepInsidePage();

        else if (m_drag != Handle::Move && (m_dragSized || geometry() != m_dragStartGeo)) {
            m_userSized = true;
            if (m_growHorizontal) setGrowHorizontal(false);
        }
        m_drag = Handle::None;
        releaseMouse();
        unsetCursor();
        e->accept();
        growToFitText();
        layoutEditor();
        Q_EMIT dragEnded();
        m_editor->suppressNextFocusOut();
        m_editor->setFocus();
        QTimer::singleShot(0, this, [this]() {
            m_editor->setDragMode(false);
            if (isVisible() && !m_editor->hasFocus())
                m_editor->setFocus();
        });
        return;
    }
    e->ignore();
}

bool TextBoxFrame::eventFilter(QObject *watched, QEvent *event)
{
    if (!m_decorations || watched != m_editor->viewport())
        return QWidget::eventFilter(watched, event);

    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease:
        break;
    default:
        return QWidget::eventFilter(watched, event);
    }

    auto *me = static_cast<QMouseEvent *>(event);
    const QPoint inFrame = m_editor->viewport()->mapTo(this, me->pos());

#ifdef OPENPDF_MOBILE
    // A finger on the text means the text, also at its edge.
    if (m_drag == Handle::None) return QWidget::eventFilter(watched, event);
#endif
    if (m_drag == Handle::None && hitTest(inFrame) == Handle::None)
        return QWidget::eventFilter(watched, event);

    QMouseEvent forwarded(me->type(), QPointF(inFrame), me->scenePosition(),
                       me->globalPosition(), me->button(), me->buttons(),
                       me->modifiers(), me->source());
    QApplication::sendEvent(this, &forwarded);
    return true;
}

void TextBoxFrame::setPaintHidden(bool on)
{
    m_paintHidden = on;
    m_editor->setPaintsOnScreen(!on);
    update();
    m_editor->viewport()->update();
}

void TextBoxFrame::renderTurned(QPaintDevice *to)
{
    // The box and its handles only: the caret and selection stay in the window.
    m_renderingTurned = true;
    render(to, QPoint(), QRegion(), {});
    m_renderingTurned = false;
}

void TextBoxFrame::paintEvent(QPaintEvent *)
{
    if (m_paintHidden && !m_renderingTurned) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF box = innerRect();
    p.save();
    p.setOpacity(qBound(0.0, m_box.opacity, 1.0));
    if (m_box.backgroundEnabled) {
        p.setPen(Qt::NoPen);
        p.setBrush(m_box.backgroundColor);
        const qreal radius = qMax(0.0, m_box.cornerRadiusPt * m_scale);
        p.drawRoundedRect(box, radius, radius);
    }
    if (m_box.borderEnabled) {
        Qt::PenStyle style = Qt::SolidLine;
        if (m_box.borderStyle == TextBoxProperties::BorderStyle::Dashed)
            style = Qt::DashLine;
        else if (m_box.borderStyle == TextBoxProperties::BorderStyle::Dotted)
            style = Qt::DotLine;
        QPen boxPen(m_box.borderColor,
                    qMax(0.5, m_box.borderWidthPt * m_scale), style);
        p.setPen(boxPen);
        p.setBrush(Qt::NoBrush);
        const qreal radius = qMax(0.0, m_box.cornerRadiusPt * m_scale);
        p.drawRoundedRect(box.adjusted(boxPen.widthF() / 2.0,
                                      boxPen.widthF() / 2.0,
                                      -boxPen.widthF() / 2.0,
                                      -boxPen.widthF() / 2.0), radius, radius);
    }
    p.restore();

    if (!m_decorations) return;

    p.setRenderHint(QPainter::Antialiasing, false);

    const QRect in = innerRect();

    const int hw = handleSize();
    const bool midHandles = qMin(in.width(), in.height()) >= 40;
    const QRect ring = in;

    QPen pen(QColor(0x3B, 0x82, 0xF6), 1.0, Qt::CustomDashLine);
    pen.setDashPattern({4.0, 3.0});
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawRect(ring);

    const int l = ring.left() - hw,   r  = ring.right() + 1;
    const int t = ring.top()  - hw,   b  = ring.bottom() + 1;
    const int mx = ring.center().x() - hw / 2, my = ring.center().y() - hw / 2;
    p.setPen(QPen(QColor(0x3B, 0x82, 0xF6), 1));
    p.setBrush(QColor(0x3B, 0x82, 0xF6));
    QList<QPoint> corners { QPoint(l, t), QPoint(r, t), QPoint(l, b), QPoint(r, b) };
    if (midHandles)
        corners << QPoint(mx, t) << QPoint(mx, b) << QPoint(l, my) << QPoint(r, my);
    for (const QPoint &at : std::as_const(corners))
        p.drawRect(QRect(at, QSize(hw, hw)));

    if (m_overflow) {
        // The text runs past the page: the part below it is not visible.
        const int s = qMax(9, hw + 4);
        const QRect mark(ring.right() - s - 2, ring.bottom() - s - 2, s, s);
        p.setPen(QPen(QColor(0xDC, 0x26, 0x26), 1));
        p.setBrush(Qt::white);
        p.drawRect(mark);
        p.drawLine(mark.center().x(), mark.top() + 2, mark.center().x(), mark.bottom() - 2);
        p.drawLine(mark.left() + 2, mark.center().y(), mark.right() - 2, mark.center().y());
    }
}
