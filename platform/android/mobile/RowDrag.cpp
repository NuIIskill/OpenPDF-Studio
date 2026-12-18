#include "RowDrag.hpp"

#include "Feel.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QMouseEvent>

namespace {

constexpr auto kSorted = "sortedByFinger";

}

void RowDrag::adopt(QAbstractItemView *view)
{
    if (view->dragDropMode() != QAbstractItemView::InternalMove) return;
    view->setDragEnabled(false);
    view->setProperty(kSorted, true);
}

QAbstractItemView *RowDrag::listAt(const QWidget *widget)
{
    auto *view = qobject_cast<QAbstractItemView *>(widget->parentWidget());
    return view && view->viewport() == widget && view->property(kSorted).toBool() ? view : nullptr;
}

RowDrag::RowDrag(QAbstractItemView *view, const QPoint &global)
    : QObject(view)
    , m_view(view)
    , m_row(view->indexAt(view->viewport()->mapFromGlobal(global)))
{
    qApp->installEventFilter(this);
}

bool RowDrag::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::TouchBegin || event->type() == QEvent::TouchCancel
            || (event->type() == QEvent::MouseButtonRelease && watched == m_view->viewport())) {
        qApp->removeEventFilter(this);
        deleteLater();
        return false;
    }
    if (event->type() != QEvent::MouseMove || watched != m_view->viewport()) return false;
    const QPoint at = static_cast<QMouseEvent *>(event)->position().toPoint();
    const QModelIndex over = m_view->indexAt({ m_view->viewport()->width() / 2, at.y() });
    if (!m_row.isValid() || !over.isValid() || over.row() == m_row.row()) return true;
    const int from = m_row.row(), to = over.row();
    if (m_view->model()->moveRow({}, from, {}, to > from ? to + 1 : to)) Feel::pulse(Feel::Step);
    return true;
}
