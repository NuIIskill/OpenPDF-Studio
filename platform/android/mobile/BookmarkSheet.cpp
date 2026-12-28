#include "BookmarkSheet.hpp"

#include "ui/bookmarks/BookmarkPanel.hpp"

#include <QEvent>
#include <QSplitter>
#include <QTreeWidget>

namespace {

constexpr int kHoldMs = 450;
constexpr int kIndent = 26;  // room for a finger at the arrows

}

BookmarkSheet::BookmarkSheet(BookmarkPanel *panel, QSplitter *splitter, QWidget *central)
    : QObject(panel)
    , m_panel(panel)
    , m_splitter(splitter)
    , m_central(central)
    , m_index(splitter->indexOf(panel))
{
    auto *tree = panel->findChild<QTreeWidget *>();
    m_indent = tree->indentation();
    tree->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree->setStyleSheet(QStringLiteral("QTreeWidget::item { min-height: 40px; }"));
    tree->viewport()->installEventFilter(this);
    central->installEventFilter(this);
    panel->installEventFilter(this);
    connect(panel, &BookmarkPanel::pageRequested, this, [this]() {
        if (m_on && m_pressed.elapsed() < kHoldMs) Q_EMIT m_panel->closeRequested();
    }, Qt::QueuedConnection);
}

void BookmarkSheet::setOn(bool on)
{
    if (on == m_on) return;
    m_on = on;
    const bool open = !m_panel->isHidden();
    m_panel->setMinimumWidth(on ? 0 : BookmarkPanel::kMinWidth);
    m_panel->setMaximumWidth(on ? QWIDGETSIZE_MAX : BookmarkPanel::kMaxWidth);
    m_panel->findChild<QTreeWidget *>()->setIndentation(on ? kIndent : m_indent);
    if (on) m_panel->setParent(m_central);
    else    m_splitter->insertWidget(m_index, m_panel);
    m_panel->setVisible(open);
    place();
}

void BookmarkSheet::setCovered(int bottom)
{
    m_covered = bottom;
    place();
}

void BookmarkSheet::place()
{
    if (!m_on) return;
    m_panel->setGeometry(m_central->rect().adjusted(0, 0, 0, -m_covered));
    m_panel->raise();
}

bool BookmarkSheet::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress)                            m_pressed.start();
    else if (watched == m_central && event->type() == QEvent::Resize)         place();
    else if (watched == m_panel && event->type() == QEvent::ShowToParent)     place();
    return false;
}
