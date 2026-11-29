#pragma once

#include <QBasicTimer>
#include <QFrame>
#include <QPixmap>

QT_BEGIN_NAMESPACE
class QLabel;
class QPushButton;
QT_END_NAMESPACE

class ImageAnnotation : public QFrame
{
    Q_OBJECT

public:
    explicit ImageAnnotation(const QString &imagePath, QWidget *parent = nullptr);

    void setEditActive(bool on);
    void setOriginalPixmap(const QPixmap &px);

    void setDragArea(const QRect &allPages) { m_dragArea = allPages; }

Q_SIGNALS:
    void deleteRequested();
    void copyRequested();
    void cutRequested();
    void pasteRequested();
    void geometryChanged(const QRect &newGeometry);
    void contextMenuRequested(const QPoint &globalPos);

protected:
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void enterEvent(QEnterEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void timerEvent(QTimerEvent *e) override;

private:
    void updateScaledPixmap();
    void followPointer();
    static constexpr int RESIZE_SZ = 12;
    static constexpr int MIN_W = 40;
    static constexpr int MIN_H = 30;

    bool isInResizeHandle(const QPoint &p) const;

    QLabel      *m_imgLabel  { nullptr };
    QPushButton *m_deleteBtn { nullptr };
    QPixmap      m_origPixmap;

    bool   m_editActive  { true };
    bool   m_hovered     { false };
    bool   m_dragging    { false };
    bool   m_resizing    { false };
    bool   m_dragShift   { false };
    QPoint m_dragOff;
    QPoint m_dragPointer;
    QPoint m_posBeforeDrag;
    QPoint m_resizeOrigin;
    QSize  m_sizeAtResize;
    QRect  m_dragArea;
    QBasicTimer m_edgeScroll;
};
