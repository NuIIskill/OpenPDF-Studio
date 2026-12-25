#pragma once

#include <QList>
#include <QObject>
#include <QPoint>

#include <optional>

QT_BEGIN_NAMESPACE
class QPointerEvent;
class QWidget;
QT_END_NAMESPACE

/// Tells a finger on the screen from a mouse, a touchpad and a pen, event by event.
class Finger : public QObject
{
    Q_OBJECT
public:
    static Finger *instance();

    static bool is(const QPointerEvent *event);
    static bool lately() { return instance()->m_lately; }
    static int  keyboardOver(const QWidget *widget);
    static std::optional<QPoint> nearest(const QPoint &pos, const QList<QPoint> &grips, int reach);

Q_SIGNALS:
    void changed(bool finger);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    Finger();

    bool   m_lately { false };
    QPoint m_pointer { -1, -1 };
};
