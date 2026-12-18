#pragma once

#include <QString>

QT_BEGIN_NAMESPACE
class QUrl;
class QVBoxLayout;
QT_END_NAMESPACE

/// Whether Android opens PDFs with this app, and the way there: it lets only the user decide.
namespace DefaultApp {

enum class State { Ours, Other, Unknown };

State state();

/// What the user has to choose in Android's window.
QString how();

/// Has Android ask.
bool choose();

/// Whether this is our own PDF Android was made to ask with, which is not for reading.
bool tookBack(const QUrl &url);

/// The row in the settings, kept up to date.
void addRow(QVBoxLayout *card);

}
