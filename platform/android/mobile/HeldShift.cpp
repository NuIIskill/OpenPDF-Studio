#include "HeldShift.hpp"

#include "ui/DocumentView.hpp"
#include "ui/draw/DrawingLayer.hpp"
#include "ui/view/ImageAnnotation.hpp"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QLabel>

namespace {

template <class T>
T *under(DocumentView *view, const QPointF &place)
{
    for (QWidget *w = view->viewport()->childAt(place.toPoint()); w && w != view->viewport(); w = w->parentWidget())
        if (auto *found = qobject_cast<T *>(w)) return found;
    return nullptr;
}

}

std::optional<Words::Key> HeldShift::at(DocumentView *view, const QPointF &place)
{
    if (view->pageCount() == 0 || view->viewMode() != DocumentView::ViewMode::Single) return {};
    const QString tool = view->activeToolId();
    if (tool == QLatin1String("draw")) {
        const auto *drawing = view->findChild<DrawingLayer *>();
        if (!drawing || drawing->tool() == DrawTool::Eraser) return {};
        return Words::StraightLine;
    }
    if (tool == QLatin1String("image")) {
        auto *image = under<ImageAnnotation>(view, place);
        if (!image) return Words::DrawFrame;
        const QPoint in = image->mapFrom(view->viewport(), place.toPoint());
        return image->isInResizeHandle(in) ? Words::KeepShape : Words::OneWay;
    }
    if (under<ImageAnnotation>(view, place)) return {};
    if (tool == QLatin1String("text") && onPage(view, place)) return Words::FrameText;
    return {};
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
