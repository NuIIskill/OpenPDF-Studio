#pragma once

#include <QObject>

#include <functional>

QT_BEGIN_NAMESPACE
class QAbstractButton;
class QTimer;
QT_END_NAMESPACE

/// A button under a resting finger does what its key with Shift does.
class HeldClick : public QObject
{
    Q_OBJECT
public:
    HeldClick(QAbstractButton *button, std::function<void()> act);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QAbstractButton *m_button;
    QTimer          *m_rest;
};
