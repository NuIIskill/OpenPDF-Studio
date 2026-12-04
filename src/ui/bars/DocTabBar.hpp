#pragma once

#include <QHash>
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QWidget>

#include <functional>

QT_BEGIN_NAMESPACE
class QTimer;
QT_END_NAMESPACE

/// Strip of document tabs that can be reordered, dropped into another window's strip or pulled out of the window.
class DocTabBar : public QWidget
{
    Q_OBJECT

public:
    explicit DocTabBar(QWidget *parent = nullptr);

    void insertTab(int index, const QString &text, bool placeholder);
    void removeTab(int index);
    void setTabText(int index, const QString &text, bool placeholder);
    void setCurrentIndex(int index);
    int  currentIndex() const { return m_current; }
    int  count() const { return int(m_tabs.size()); }
    bool isPlaceholder(int index) const;
    void setPreviewSource(std::function<QPixmap(int)> source);
    bool takeFromWindow(QDropEvent *event, bool dropped);
    void clearInsertMark();
    void refreshTheme();

Q_SIGNALS:
    void tabActivated(int index);
    void placeholderClicked(int index);
    void closeRequested(int index);
    void newTabRequested();
    void tabMoved(int from, int to);
    void tabSent(int index, DocTabBar *target, int targetIndex);
    void tabPulledOut(int index, const QPoint &windowPos);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    struct Tab {
        QString text;
        bool    placeholder { false };
        int     x      { 0 };
        int     width  { 0 };
        qreal   shownX { 0.0 };
    };

    void   relayout(bool snap);
    void   slide();
    void   moveTab(int from, int to);
    void   ensureVisible(int index);
    void   updateHover(const QPoint &pos);
    void   dragWithin(const QPoint &pos);
    void   dragOut();
    int    room() const;
    int    maxScroll() const;
    int    tabAt(const QPoint &pos) const;
    int    insertIndexAt(int x) const;
    QRectF tabRect(int index) const;
    QRectF closeRect(const QRectF &tab) const;
    QRect  newRect() const;
    QFont  tabFont() const;
    QPixmap icon(const QString &name, const QColor &color, int size) const;
    QPixmap dragPixmap(int index) const;
    void   paintTab(QPainter &p, int index, const QRectF &rect, bool lifted) const;
    static DocTabBar *draggedFrom(const QDropEvent *event);

    QList<Tab> m_tabs;
    int  m_current { -1 };
    int  m_extent  { 0 };
    int  m_scroll  { 0 };

    int  m_hovered    { -1 };
    bool m_hoverClose { false };
    bool m_hoverNew   { false };

    int    m_pressed      { -1 };
    int    m_pressedMiddle { -1 };
    bool   m_pressClose   { false };
    bool   m_pressNew     { false };
    bool   m_openOnRelease { false };
    bool   m_dragging     { false };
    QPoint m_pressPos;
    int    m_grabOffset   { 0 };

    int        m_outIndex     { -1 };
    bool       m_outCancelled { false };
    QPointer<DocTabBar> m_dropTarget;
    int        m_dropIndex    { -1 };
    int        m_insertMark   { -1 };

    QTimer *m_slide { nullptr };
    std::function<QPixmap(int)> m_preview;
    mutable QHash<QString, QPixmap> m_icons;
};
