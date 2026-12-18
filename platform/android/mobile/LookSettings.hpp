#pragma once

#include <QtGlobal>

QT_BEGIN_NAMESPACE
class QDialog;
class QVBoxLayout;
QT_END_NAMESPACE

namespace LookSettings {

/// Adds the choice of the arrangement and the vibration to the page. They take
/// effect once the dialog is saved.
void add(QDialog *dialog, QVBoxLayout *page);

}
