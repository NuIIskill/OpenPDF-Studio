#pragma once

#include <QScrollArea>

/// Holds a bar that may be longer than the screen and lets the finger slide it.
class BarScroller : public QScrollArea
{
public:
    BarScroller(QWidget *bar, Qt::Orientation along, QWidget *parent);

    QWidget *bar() const { return m_bar; }
    void setAlong(Qt::Orientation along, int thickness);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QWidget *m_bar { nullptr };
};
