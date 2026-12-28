#pragma once

#include <QColor>

class MainWindow;

/// What the touch version adds around the desktop program.
namespace Mobile {

void prepare();
void setUp();
void attach(MainWindow *window);
/// Gives the strips beside the app, such as the status bar's, the theme's colour,
/// with the shade a dialog lays over the app.
void paintSurroundings(const QColor &shade = Qt::transparent);
/// Leaves the screen on while nobody touches it, as during a presentation.
void keepAwake(bool on);

}
