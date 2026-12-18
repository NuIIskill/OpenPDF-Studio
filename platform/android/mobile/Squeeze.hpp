#pragma once

#include <QtGlobal>

QT_BEGIN_NAMESPACE
class QDialog;
class QSize;
QT_END_NAMESPACE

/// Rearranges a dialog made for the desktop so it fits a screen narrower than it:
/// columns go below each other, long texts wrap, buttons share a row of their own.
namespace Squeeze {

void dialog(QDialog *dialog, const QSize &room);

}
