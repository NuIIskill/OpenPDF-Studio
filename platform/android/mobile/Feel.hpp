#pragma once

#include <QElapsedTimer>
#include <QObject>

QT_BEGIN_NAMESPACE
class QMouseEvent;
class QWidget;
QT_END_NAMESPACE

/// Answers the finger: a short pulse for what it sets off, and no button that
/// stays lit as if a mouse were still over it.
class Feel : public QObject
{
    Q_OBJECT
public:
    enum Pulse { Press, Step, Hold, Done, Fail };  // the order of Touch.java

    explicit Feel(QObject *parent);

    static void pulse(Pulse kind);
    static bool isOn();
    static void setOn(bool on);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    static bool setsOff(QWidget *widget, const QMouseEvent *event);
    static void coolDown(QWidget *widget);
};
