#include "PickList.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QMouseEvent>
#include <QScroller>

namespace {

constexpr int kRow   = 40;
constexpr int kShown = 7;

}

PickList::PickList(QComboBox *list)
    : QAbstractItemDelegate(list)
    , m_rows(list->itemDelegate())
{
}

void PickList::fit(QComboBox *list)
{
    if (list->findChild<PickList *>(Qt::FindDirectChildrenOnly)) return;
    auto *fitted = new PickList(list);
    QAbstractItemDelegate *rows = fitted->m_rows;
    list->setItemDelegate(fitted);
    rows->setParent(list);
    list->setMaxVisibleItems(kShown);
    list->view()->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->view()->viewport()->installEventFilter(fitted);
}

void PickList::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    m_rows->paint(painter, option, index);
}

QSize PickList::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    return m_rows->sizeHint(option, index).expandedTo(QSize(0, kRow));
}

bool PickList::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove
            && event->type() != QEvent::MouseButtonRelease)
        return false;
    const auto *mouse = static_cast<QMouseEvent *>(event);
    QScroller *scroller = QScroller::scroller(watched);
    const auto slide = [&](QScroller::Input input) {
        scroller->handleInput(input, mouse->position(), qint64(mouse->timestamp()));
    };
    if (event->type() == QEvent::MouseButtonPress) {
        m_from   = mouse->position();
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
    return m_slides;
}
