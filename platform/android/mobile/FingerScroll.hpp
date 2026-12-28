#pragma once

#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QWidget>

QT_BEGIN_NAMESPACE
class QMouseEvent;
class QSlider;
class QTimer;
QT_END_NAMESPACE

/// Slides scroll areas under the finger. What the finger first touched is let go
/// as soon as it slides, so no button fires at the end of it. A grip, and a thing
/// the finger rested on first, is dragged instead.
class FingerScroll : public QObject
{
public:
    static void grab(QWidget *viewport);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class Drags { Never, Rested, AtOnce };

    FingerScroll();
    void press(QWidget *widget, const QPoint &global);
    void rest();
    void letGo();
    static Drags drags(const QWidget *widget);
    static bool slides(const QWidget *widget);
    static void stopSliding(QWidget *widget);
    static bool pull(QSlider *slider, const QMouseEvent *event);
    bool move(QWidget *widget, const QPoint &global);

    QTimer           *m_wait;
    QPointer<QWidget> m_first;  // what lies directly under the finger
    QPointer<QWidget> m_menu;   // holding it opens its menu
    QPointer<QWidget> m_letGo;
    QPoint            m_from;
    bool              m_waits  { false };  // a drag begins only after the finger rested
    bool              m_rested { false };
    bool              m_sorts  { false };  // the next move takes a row along
};
