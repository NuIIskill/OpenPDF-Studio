#include "ListSheet.hpp"

#include <QBoxLayout>
#include <QEvent>
#include <QWidget>

ListSheet::ListSheet(QWidget *panel, QBoxLayout *row, QWidget *central)
    : QObject(panel)
    , m_panel(panel)
    , m_row(row)
    , m_central(central)
    , m_index(row->indexOf(panel))
{
    central->installEventFilter(this);
    panel->installEventFilter(this);
}

void ListSheet::setOn(bool on, bool inHand)
{
    if (on == m_on) return;
    m_on   = on;
    m_open = false;
    if (on) {
        m_index = m_row->indexOf(m_panel);
        if (inHand) m_width = m_panel->maximumWidth();
        m_row->removeWidget(m_panel);
        m_panel->setParent(m_central);
        m_panel->hide();
    } else {
        m_row->insertWidget(m_index, m_panel);
        m_panel->setMinimumHeight(0);
        m_panel->setMaximumHeight(QWIDGETSIZE_MAX);
        m_panel->setFixedWidth(inHand ? m_width : 0);
        m_panel->setVisible(inHand);
    }
}

void ListSheet::open()
{
    if (!m_on) return;
    m_open = true;
    m_panel->setMinimumWidth(0);
    m_panel->setMaximumWidth(QWIDGETSIZE_MAX);
    place();
    m_panel->show();
    m_panel->raise();
}

bool ListSheet::close()
{
    if (!m_open) return false;
    m_open = false;
    m_panel->hide();
    return true;
}

void ListSheet::setCovered(int bottom)
{
    m_covered = bottom;
    place();
}

void ListSheet::place()
{
    if (m_on) m_panel->setGeometry(m_central->rect().adjusted(0, 0, 0, -m_covered));
}

bool ListSheet::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_central && event->type() == QEvent::Resize) place();
    if (watched != m_panel || !m_on) return false;
    // The window shows it with its tool; here only the list button does.
    if (event->type() == QEvent::ShowToParent && !m_open) {
        m_width = m_panel->maximumWidth();
        m_panel->hide();
    }
    if (event->type() == QEvent::HideToParent) m_open = false;
    return false;
}
