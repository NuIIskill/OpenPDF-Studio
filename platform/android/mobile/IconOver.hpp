#pragma once

#include <QObject>

QT_BEGIN_NAMESPACE
class QPushButton;
QT_END_NAMESPACE

/// Draws a button's icon above its words, as the tasks below the page do, so that
/// several buttons fit beside each other on a phone.
class IconOver : public QObject
{
public:
    static constexpr int kHeight = 66;

    static void set(QPushButton *button, bool on);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    explicit IconOver(QPushButton *button);

    int m_height;
};
