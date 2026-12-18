#pragma once

#include <QObject>
#include <QPoint>
#include <QRect>

#include <functional>

QT_BEGIN_NAMESPACE
class QLabel;
class QScrollArea;
class QTimer;
QT_END_NAMESPACE

class PageCard;

/// Carries a page of the organizer under the finger to another place. The line between
/// the pages shows where it lands; held at an edge, the pages run on underneath.
class PageDrag : public QObject
{
public:
    struct Grid
    {
        std::function<int(const QPoint &)> indexAt;  // the place for a point of the grid
        std::function<QRect(int)>          cardAt;
        std::function<void(int)>           drop;
    };

    PageDrag(PageCard *card, QScrollArea *area, Grid grid);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void follow();
    void runOn();
    void finish(bool drop);

    QScrollArea *m_area;
    Grid         m_grid;
    int          m_from;
    int          m_to;
    QPoint       m_finger;  // on the screen
    QLabel      *m_ghost;
    QWidget     *m_line;
    QTimer      *m_edge;
};
