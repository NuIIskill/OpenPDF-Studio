#pragma once

#include <QBasicTimer>
#include <QFrame>
#include <QPixmap>

#include <functional>
#include <optional>

QT_BEGIN_NAMESPACE
class QPushButton;
QT_END_NAMESPACE

class ImageAnnotation : public QFrame
{
    Q_OBJECT

public:
    explicit ImageAnnotation(const QString &imagePath, QWidget *parent = nullptr);

    void setEditActive(bool on);
#ifdef OPENPDF_MOBILE
    bool isEditActive() const { return m_editActive; }
#endif
    void setOriginalPixmap(const QPixmap &px);

    void setDragArea(const QRect &allPages) { m_dragArea = allPages; }
    void settle();
    void unmark();
    bool isPointedAt() const { return m_hovered; }
    void showLook(const QPixmap &look);
    void pickUp(const QPoint &globalPointer);
    std::optional<QPoint> gripNear(const QPoint &pos, int reach) const;
    void setPluck(std::function<bool(const QPoint &globalPos)> pluck) { m_pluck = std::move(pluck); }

Q_SIGNALS:
    void deleteRequested();
    void copyRequested();
    void cutRequested();
    void pasteRequested();
    void geometryChanged(const QRect &newGeometry);
    void taken();
    void pointedAt();
    void lookWanted();
    void contextMenuRequested(const QPoint &globalPos);

protected:
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void enterEvent(QEnterEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void focusInEvent(QFocusEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void moveEvent(QMoveEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void timerEvent(QTimerEvent *e) override;

private:
    void hover(bool on);
    void updateScaledPixmap();
    void followPointer();
    void take();
#ifdef OPENPDF_MOBILE
    static constexpr int RESIZE_SZ = 18;  // for a finger
#else
    static constexpr int RESIZE_SZ = 12;
#endif
    static constexpr int GRIP_SZ   = 9;
    static constexpr int DELETE_SZ = 22;
    static constexpr int MIN_W = 40;
    static constexpr int MIN_H = 30;

#ifdef OPENPDF_MOBILE
public:
#endif
    bool isInResizeHandle(const QPoint &p) const;
#ifdef OPENPDF_MOBILE
private:
#endif

    QPixmap      m_shown;
    bool         m_showing   { false };
    QPushButton *m_deleteBtn { nullptr };
    QPixmap      m_origPixmap;

    bool   m_editActive  { true };
    bool   m_hovered     { false };
    bool   m_dragging    { false };
    bool   m_resizing    { false };
    bool   m_taken       { false };
    bool   m_look        { false };
    bool   m_dragShift   { false };
    bool   m_pulled      { false };
    QPoint m_dragOff;
    QPoint m_dragPointer;
    QPoint m_posBeforeDrag;
    QPoint m_resizeOrigin;
    QSize  m_sizeAtResize;
    QRect  m_dragArea;
    std::function<bool(const QPoint &)> m_pluck;
    QBasicTimer m_edgeScroll;
    QBasicTimer m_rest;
};
