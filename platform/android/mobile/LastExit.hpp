#pragma once

#include <QString>

QT_BEGIN_NAMESPACE
class QVBoxLayout;
QT_END_NAMESPACE

/// What a crash on the user's phone leaves behind, short enough to copy and send.
namespace LastExit {

/// Empty when the app never ended by itself.
QString report();

/// A button for the report, when there is one.
void addRow(QVBoxLayout *card);

}
