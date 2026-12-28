#include "ui/view/PageFit.hpp"

#include "ui/DocumentView.hpp"

#include <QLabel>
#include <QLayout>
#include <QScrollBar>

int PageFit::zoom(const DocumentView *view)
{
    const QLabel *page = view->pageCount() > 0 ? view->pageLabel(view->currentPage()) : nullptr;
    if (!page || page->width() <= 0) return view->zoomPercent();
    const QMargins margins = view->canvasWidget()->layout()->contentsMargins();
    // The page rounds up to whole points and has a frame.
    const QScrollBar *bar = view->verticalScrollBar();
    const bool bars = view->verticalScrollBarPolicy() != Qt::ScrollBarAlwaysOff;
    const int room = view->viewport()->width() - margins.left() - margins.right() - 4
                   - (bars && !bar->isVisible() ? bar->sizeHint().width() : 0);
    const double full = page->width() * 100.0 / view->zoomPercent();
    // Down to pages three times as wide as a sheet of paper, such as two side by side.
    return qBound(10, int(room * 100.0 / full), 100);
}
