#pragma once

#include <QObject>

QT_BEGIN_NAMESPACE
class QDialog;
QT_END_NAMESPACE

/// Makes dialogs fit the screen and every list in them slide under the finger.
class DialogFitter : public QObject
{
public:
    explicit DialogFitter(QObject *parent);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void fit(QDialog *dialog);
    void refit(QDialog *dialog);
};
