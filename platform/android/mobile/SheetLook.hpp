#pragma once

#include <QMargins>

QT_BEGIN_NAMESPACE
class QLabel;
class QToolButton;
class QWidget;
QT_END_NAMESPACE

/// The look shared by what a tool shows below the page on a phone.
namespace SheetLook {

inline constexpr int      kButton = 40;
inline constexpr QMargins kStrip { 16, 6, 8, 6 };

void prepare(QWidget *sheet);
void paint(QWidget *sheet);
QLabel *hint(QWidget *parent);
QWidget *strip(QWidget *parent);  // nothing but a hint
QToolButton *action(QWidget *parent);
QToolButton *listButton(QWidget *parent);

}
