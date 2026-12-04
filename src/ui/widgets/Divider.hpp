#pragma once

#include <QString>

class QFrame;

/// A one-pixel line between the sections of a dialog, styled through its object name.
namespace Divider {

QFrame *line(const QString &objectName);

}
