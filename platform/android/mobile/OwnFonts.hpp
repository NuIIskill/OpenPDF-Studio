#pragma once

#include <QStringList>

QT_BEGIN_NAMESPACE
class QVBoxLayout;
QT_END_NAMESPACE

/// Fonts the user added to the app, as Android has no place for fonts of one's own.
namespace OwnFonts {

/// Makes the fonts added earlier available, at the start.
void load();
/// Their names, in order.
QStringList families();
/// The list with its buttons for the settings.
void fill(QVBoxLayout *card);

}
