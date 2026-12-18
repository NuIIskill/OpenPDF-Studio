#pragma once

#include "Words.hpp"

#include <QPointF>

#include <optional>

class DocumentView;

/// A finger that rests before it acts stands in for the Shift key.
namespace HeldShift {

/// What Shift does with the tool in hand at this place of the viewport, if anything.
std::optional<Words::Key> at(DocumentView *view, const QPointF &place);

/// Whether the place is the page itself, not something that lies on it.
bool onPage(DocumentView *view, const QPointF &place);

/// Tells the view about the key, which shows the desktop's hint in the status bar.
void press(DocumentView *view, bool down);

}
