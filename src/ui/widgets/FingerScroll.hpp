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

/// Slides scroll areas under a finger, which drags only what it rested on first or what is there to be dragged.
class FingerScroll : public QObject
{
public:
    enum class Drags { Never, Rested, AtOnce };

    static void start();
    static void setDrags(QWidget *widget, Drags drags);
    static void leaveOut(QWidget *scrollArea);
    static bool rested() { return s_self && s_self->m_rested; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    FingerScroll();
    void grab(QWidget *viewport);
    void press(QWidget *widget, const QPoint &global);
    void rest();
    void letGo();
    bool move(QWidget *widget, const QPoint &global);
    bool release(QWidget *widget, const QMouseEvent *event);
    void clearKeyboard();

    static Drags drags(const QWidget *widget);
    static bool slides(const QWidget *widget);
    static void stopSliding(QWidget *widget);
    static bool pull(QSlider *slider, const QMouseEvent *event);

    static inline FingerScroll *s_self { nullptr };

    QTimer           *m_wait;
    QPointer<QWidget> m_first;  // what lies directly under the finger
    QPointer<QWidget> m_menu;   // holding it opens its menu
    QPointer<QWidget> m_letGo;
    QPointer<QWidget> m_lifted; // what a panel scrolls, with room below for the keyboard
    QPoint            m_from;
    bool              m_waits  { false };  // a drag begins only after the finger rested
    bool              m_rested { false };
};
