#pragma once

#include <QObject>

QT_BEGIN_NAMESPACE
class QBoxLayout;
class QWidget;
QT_END_NAMESPACE

/// On a phone a tool's panel waits as a list over the whole screen until it is asked for.
class ListSheet : public QObject
{
    Q_OBJECT
public:
    ListSheet(QWidget *panel, QBoxLayout *row, QWidget *central);

    void setOn(bool on, bool inHand);
    void open();
    bool close();
    void setCovered(int bottom);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void place();

    QWidget    *m_panel;
    QBoxLayout *m_row;
    QWidget    *m_central;
    int  m_index;
    int  m_covered { 0 };
    int  m_width   { 0 };  // beside the page
    bool m_on      { false };
    bool m_open    { false };
};
