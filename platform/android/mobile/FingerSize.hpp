#pragma once

#include <QObject>

QT_BEGIN_NAMESPACE
class QWidget;
QT_END_NAMESPACE

/// Gives the small buttons made for a pointer the size of a fingertip.
class FingerSize : public QObject
{
public:
    explicit FingerSize(QWidget *window);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    static void fit(QWidget *widget);
};
