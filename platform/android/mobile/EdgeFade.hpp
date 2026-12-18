#pragma once

#include <QWidget>

class BarScroller;

/// Lets a bar longer than the screen fade out where it goes on, instead of cutting a button in two.
class EdgeFade : public QWidget
{
public:
    explicit EdgeFade(BarScroller *bar);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    BarScroller *m_bar;
};
