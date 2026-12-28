#pragma once
#include <limits>
#include <QColor>
#include <QList>
#include <QRect>
#include <QWidget>

#include <functional>
#include <optional>

QT_BEGIN_NAMESPACE
class QTimer;
QT_END_NAMESPACE

#include "engine/edit/TextBoxProperties.hpp"
#include "engine/edit/TextLayout.hpp"

class InlineEditor;

/// Provides the movable and resizable frame around an InlineEditor.
class TextBoxFrame : public QWidget
{
    Q_OBJECT
public:
    explicit TextBoxFrame(QWidget *parent = nullptr);

    void setDecorations(bool on);
    void setGlyphsVisible(bool on);
    void setStandardFace(bool on);
    void setLineSpacingPt(qreal pt);
    void setMetricsSource(std::function<TextLayout::Metrics(const QString &)> source);
    void invalidateMetrics();
    void present(const QString &text, const QRectF &canvasBounds, qreal fontSize,
                 const QColor &color = QColor(0x11, 0x11, 0x11),
                 const QString &fontFamily = QString(),
                 bool bold = false, bool italic = false,
                 bool underline = false);
    void setFontSize(qreal pixelFontSize);
    void setTextColor(const QColor &color);

    void setTextFont(const QString &family, bool bold, bool italic,
                     bool underline);

    void repositionForZoom(const QRectF &canvasBounds, qreal pixelFontSize,
                           const TextBoxProperties &box, qreal scale);
    void setTextAnchor(bool valid, const QPointF &penOffsetPt);
    void setForbiddenZones(const QList<QRect> &zones);

    void setPageRect(const QRect &pageRect, const QSizeF &pageSizePt);
    void resetCommitGuard();
    QString currentText() const;
    QString plainText() const;
    void selectRange(int start, int end);
    QList<TextLayout::Source> charSources() const;
    QList<QList<double>> paragraphCharXPt() const;
    void setCharSources(const QList<TextLayout::Source> &sources);
    QList<TextLayout::Mark> charMarks() const;
    void setCharMarks(const QList<TextLayout::Mark> &marks);
    void forgetUndo();
    bool hasSelection() const;
    bool markSelection(const TextLayout::Mark &mark);
    void unmark(const TextLayout::Mark &fields);
    TextLayout::Mark lookMark() const;
    void setDocumentKey(const QString &key);
    InlineEditor *editor() const { return m_editor; }
    void copyAll();
    void paste();
    void placeCaretAt(const QPoint &canvasPos);
    void showLookAt(const QPoint &canvasPos);
    TextLayout::Appearance look() const;
    QList<TextLayout::Appearance> appearances() const;

    QRectF innerCanvasRect() const;
    bool   dragging() const { return m_drag != Handle::None; }
    bool   movingBox() const { return m_drag == Handle::Move; }
    void   holdDragForZoom();
    void   pickUp(const QPoint &globalPos);
#ifdef OPENPDF_MOBILE
    bool   sizesAt(const QPoint &pos) const;
    bool   placedAt(const QRectF &canvasBounds, const QRect &pageRect, qreal pixelFontSize,
                    const TextBoxProperties &box, qreal scale) const;
    void   moveNext() { m_moveNext = true; }
    // Closed only to open over other text, it stays the one that is typed into.
    void   keepFocusHidden(bool on) { m_keepsFocus = on; }
#endif
    std::optional<QPoint> gripNear(const QPoint &pos, int reach) const;
    QPoint movePoint() const;
    void   setPaintHidden(bool on);
    bool   paintHidden() const { return m_paintHidden; }
    bool   renderingTurned() const { return m_renderingTurned; }
    void   renderTurned(QPaintDevice *to);

    void growToFitText();
    void setGrowHorizontal(bool on);
    void setRoomRightPt(qreal pt) { m_roomRightPt = pt; m_roomStartPt = std::numeric_limits<qreal>::quiet_NaN(); }
    void setBoxProperties(const TextBoxProperties &properties, qreal scale);

Q_SIGNALS:
    void committed(const QString &text);
    void cancelled();
    void changed(const QString &text);
    void moveStarted();
    void dragEnded();
    void boundsChanged(QRectF inner);
    void lookChanged();

protected:

#ifdef OPENPDF_MOBILE
    bool focusNextPrevChild(bool next) override { return m_keepsFocus || QWidget::focusNextPrevChild(next); }
#endif
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void moveEvent(QMoveEvent *e) override;

private:
#ifdef OPENPDF_MOBILE
    static constexpr int kH   = 10;
    static constexpr int kPad = 22;
#else
    static constexpr int kH   = 8;
    static constexpr int kPad = 14;
#endif

    enum class Handle { None, Move, NE, E, SE, S, SW, W, NW, N };

    Handle hitTest(const QPoint &pos) const;
    void   applyCursor(Handle h);
    void   startDrag(Handle h, const QPoint &globalPos);
    QRect  innerRect() const;
    int    handleSize() const;
    void   layoutEditor();
    void   applyBoxSize();
    void   keepInsidePage();
    void   keepHeldUnderCursor();

    qreal  freeWidthPt() const;
    qreal  freeHeightPt() const;
    void   setOverflow(bool overflow);

    void   syncLayoutBox();

    static int minInnerHeight(qreal fontPixelSize);

    InlineEditor *m_editor      { nullptr };
    Handle        m_drag        { Handle::None };
    QPoint        m_dragOrigin;
    QRect         m_dragStartGeo;
    QPoint        m_dragAt;
    QPointF       m_heldPt;
    bool          m_zoomPending { false };
    bool          m_decorations { true };
    bool          m_presenting  { false };

    int           m_minInnerW   { 120 };
    qreal         m_minInnerWPt { 120.0 };
    bool          m_growHorizontal { false };
    bool          m_growClamped { false };
    qreal         m_roomRightPt { 0.0 };
    mutable qreal m_roomStartPt { std::numeric_limits<qreal>::quiet_NaN() };
    bool          m_overflow { false };
    bool          m_autoHeight { true };
    TextBoxProperties m_box;
    qreal         m_scale { 1.0 };
    QSizeF        m_boxPt;
    QPointF       m_innerTopLeft;
    bool          m_hasInnerTopLeft { false };

#ifdef OPENPDF_MOBILE
    bool          m_moveNext { false };
    bool          m_keepsFocus { false };
#endif
    bool          m_userSized { false };
    bool          m_dragSized { false };
    bool          m_paintHidden { false };
    bool          m_renderingTurned { false };
    QPointF       m_anchorPt;
    bool          m_hasAnchor { false };

    QList<QRect>  m_forbidden;
    QRect         m_pageRect;
    QSizeF        m_pageSizePt;
};
