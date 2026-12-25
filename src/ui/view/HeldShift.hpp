#pragma once

#include <QPointF>

class DocumentView;

/// A finger that rests before it acts stands in for the Shift key. Places are in the viewport.
namespace HeldShift {

bool means(DocumentView *view, const QPointF &place);

bool onPage(DocumentView *view, const QPointF &place);

void press(DocumentView *view, bool down);

}
