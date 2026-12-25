#include "ui/view/HeldShift.hpp"

#include "ui/DocumentView.hpp"
#include "ui/draw/DrawingLayer.hpp"
#include "ui/view/ImageAnnotation.hpp"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QLabel>

namespace {

ImageAnnotation *pictureAt(DocumentView *view, const QPointF &place)
{
    for (QWidget *w = view->viewport()->childAt(place.toPoint()); w && w != view->viewport(); w = w->parentWidget())
        if (auto *picture = qobject_cast<ImageAnnotation *>(w)) return picture;
    return nullptr;
}

}

bool HeldShift::means(DocumentView *view, const QPointF &place)
{
    if (view->pageCount() == 0 || view->viewMode() != DocumentView::ViewMode::Single) return false;
    const QString tool = view->activeToolId();
    if (tool == QLatin1String("image")) return true;
    if (tool == QLatin1String("draw")) {
        const auto *drawing = view->findChild<DrawingLayer *>();
        return drawing && drawing->tool() != DrawTool::Eraser;
    }
    return tool == QLatin1String("text") && !pictureAt(view, place) && onPage(view, place);
}

bool HeldShift::onPage(DocumentView *view, const QPointF &place)
{
    const QWidget *child = view->viewport()->childAt(place.toPoint());
    return !child || child == view->canvasWidget() || qobject_cast<const QLabel *>(child);
}

void HeldShift::press(DocumentView *view, bool down)
{
    QKeyEvent key(down ? QEvent::KeyPress : QEvent::KeyRelease, Qt::Key_Shift,
                  down ? Qt::ShiftModifier : Qt::NoModifier);
    QCoreApplication::sendEvent(view, &key);
}
