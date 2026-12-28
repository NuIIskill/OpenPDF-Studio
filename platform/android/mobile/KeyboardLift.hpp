#pragma once

#include <QObject>
#include <QPointer>

QT_BEGIN_NAMESPACE
class QDialog;
class QTimer;
QT_END_NAMESPACE

/// Lifts a dialog while the keyboard would cover the field being typed into.
class KeyboardLift : public QObject
{
    Q_OBJECT
public:
    explicit KeyboardLift(QObject *parent);

private:
    void follow();
    void lift(int by);

    QTimer           *m_settled { nullptr };
    QPointer<QDialog> m_dialog;
    int               m_lift { 0 };
    int               m_top  { 0 };
};
