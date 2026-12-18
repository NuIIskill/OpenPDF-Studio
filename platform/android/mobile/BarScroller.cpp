#include "BarScroller.hpp"

#include "EdgeFade.hpp"
#include "FingerScroll.hpp"

#include <QEvent>


BarScroller::BarScroller(QWidget *bar, Qt::Orientation along, QWidget *parent)
    : QScrollArea(parent)
    , m_bar(bar)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFocusPolicy(Qt::NoFocus);
    setWidgetResizable(true);

    const bool shown = !bar->isHidden();
    const int thickness = along == Qt::Horizontal ? bar->maximumHeight() : bar->maximumWidth();
    setWidget(bar);
    bar->setVisible(shown);
    setVisible(shown);
    bar->installEventFilter(this);
    setAlong(along, thickness);
    FingerScroll::grab(viewport());
    new EdgeFade(this);
}

void BarScroller::setAlong(Qt::Orientation along, int thickness)
{
    setMinimumSize(0, 0);
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    m_bar->setMinimumSize(0, 0);
    m_bar->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    if (along == Qt::Horizontal) {
        setFixedHeight(thickness);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    } else {
        setFixedWidth(thickness);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    }
    m_bar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

bool BarScroller::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_bar
            && (event->type() == QEvent::ShowToParent || event->type() == QEvent::HideToParent))
        setVisible(!m_bar->isHidden());
    return QScrollArea::eventFilter(watched, event);
}
