#include "ui/widgets/PickList.hpp"

#include "ui/widgets/Finger.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QMouseEvent>
#include <QScroller>

#include <utility>

namespace {

constexpr int kRow   = 40;
constexpr int kShown = 12;

}

PickList::PickList(QComboBox *list)
    : QAbstractItemDelegate(list)
    , m_list(list)
{
    list->installEventFilter(this);
}

void PickList::fit(QComboBox *list)
{
    if (!list->findChild<PickList *>(Qt::FindDirectChildrenOnly)) new PickList(list);
}

void PickList::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    if (m_rows) m_rows->paint(painter, option, index);
}

QSize PickList::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    return m_rows ? m_rows->sizeHint(option, index).expandedTo(QSize(0, kRow)) : QSize(0, kRow);
}

void PickList::open()
{
    QAbstractItemView *view = m_list->view();
    if (!m_rows) {
        m_rows  = view->itemDelegate();
        m_shown = m_list->maxVisibleItems();
        m_mode  = view->verticalScrollMode();
        view->setItemDelegate(this);
        view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        view->viewport()->installEventFilter(this);
        m_list->setMaxVisibleItems(qMin(m_shown, kShown));
    }
    m_down = false;
    m_list->showPopup();
}

void PickList::close()
{
    if (!m_rows) return;
    QAbstractItemView *view = m_list->view();
    view->viewport()->removeEventFilter(this);
    view->setItemDelegate(std::exchange(m_rows, nullptr));
    view->setVerticalScrollMode(QAbstractItemView::ScrollMode(m_mode));
    m_list->setMaxVisibleItems(m_shown);
}

// Qt opens a list at the press already, so a swipe across the page would stop at each one.
bool PickList::tap(const QMouseEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress) {
        m_from = event->position();
        m_down = true;
    } else if (event->type() == QEvent::MouseButtonRelease && std::exchange(m_down, false)
               && m_list->isEnabled() && m_list->rect().contains(event->position().toPoint())
               && (event->position() - m_from).manhattanLength() <= QApplication::startDragDistance()) {
        open();
    }
    return true;
}

bool PickList::slide(QObject *viewport, const QMouseEvent *event)
{
    QScroller *scroller = QScroller::scroller(viewport);
    const auto input = [&](QScroller::Input what) {
        scroller->handleInput(what, event->position(), qint64(event->timestamp()));
    };
    if (event->type() == QEvent::MouseButtonPress) {
        m_from   = event->position();
        m_down   = true;
        m_slides = scroller->state() == QScroller::Scrolling;
        input(QScroller::InputPress);
        return m_slides;
    }
    if (event->type() == QEvent::MouseMove) {
        // A list that has just opened would take the row under the finger.
        if (!event->buttons()) return true;
        input(QScroller::InputMove);
        m_slides |= (event->position() - m_from).manhattanLength() > QApplication::startDragDistance();
        return true;
    }
    input(QScroller::InputRelease);
    // Letting go of what opened the list would pick the row under the finger and close it.
    return !std::exchange(m_down, false) || m_slides;
}

bool PickList::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Hide:
        // Its rows are given back once the list is done with this closing.
        if (watched != m_list) QMetaObject::invokeMethod(this, &PickList::close, Qt::QueuedConnection);
        return false;
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease:
        break;
    default:
        return false;
    }
    const auto *mouse = static_cast<QMouseEvent *>(event);
    if (!Finger::is(mouse)) return false;
    return watched == m_list ? tap(mouse) : slide(watched, mouse);
}
