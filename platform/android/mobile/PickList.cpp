#include "PickList.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QMouseEvent>
#include <QScroller>

#include <utility>

namespace {

constexpr int kRow   = 40;
constexpr int kShown = 50;  // as many as the screen has room for

}

PickList::PickList(QComboBox *list)
    : QAbstractItemDelegate(list)
{
}

void PickList::fit(QComboBox *list)
{
    auto *fitted = list->findChild<PickList *>(Qt::FindDirectChildrenOnly);
    QAbstractItemDelegate *rows = list->itemDelegate();
    if (rows == fitted) return;
    if (!fitted) {
        fitted = new PickList(list);
        list->setMaxVisibleItems(kShown);
        list->view()->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        list->view()->viewport()->installEventFilter(fitted);
        list->installEventFilter(fitted);
    }
    fitted->m_rows = rows;
    list->setItemDelegate(fitted);
    rows->setParent(list);
}

void PickList::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    m_rows->paint(painter, option, index);
}

QSize PickList::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    return m_rows->sizeHint(option, index).expandedTo(QSize(0, kRow));
}

// Qt opens a list at the press already, so a swipe across the page would stop at each one.
bool PickList::open(QComboBox *list, const QMouseEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress) {
        m_from = event->position();
        m_down = true;
    } else if (event->type() == QEvent::MouseButtonRelease && std::exchange(m_down, false)
               && list->isEnabled() && list->rect().contains(event->position().toPoint())
               && (event->position() - m_from).manhattanLength() <= QApplication::startDragDistance()) {
        list->showPopup();
    }
    return true;
}

bool PickList::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove
            && event->type() != QEvent::MouseButtonRelease)
        return false;
    const auto *mouse = static_cast<QMouseEvent *>(event);
    if (auto *list = qobject_cast<QComboBox *>(watched)) return open(list, mouse);
    QScroller *scroller = QScroller::scroller(watched);
    const auto slide = [&](QScroller::Input input) {
        scroller->handleInput(input, mouse->position(), qint64(mouse->timestamp()));
    };
    if (event->type() == QEvent::MouseButtonPress) {
        m_from   = mouse->position();
        m_down   = true;
        m_slides = scroller->state() == QScroller::Scrolling;
        slide(QScroller::InputPress);
        return m_slides;
    }
    if (event->type() == QEvent::MouseMove) {
        // A list that has just opened would take the row under the finger.
        if (!mouse->buttons()) return true;
        slide(QScroller::InputMove);
        m_slides |= (mouse->position() - m_from).manhattanLength() > QApplication::startDragDistance();
        return true;
    }
    slide(QScroller::InputRelease);
    // Letting go of what opened the list would pick the row under the finger and close it.
    return !std::exchange(m_down, false) || m_slides;
}
