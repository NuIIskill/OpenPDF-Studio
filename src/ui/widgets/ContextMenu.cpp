#include "ui/widgets/ContextMenu.hpp"

#include "ui/theme/Theme.hpp"

#include <QAction>
#include <QStyleOptionMenuItem>

ContextMenu::ContextMenu(QWidget *parent)
    : QMenu(parent)
{
    setObjectName(QStringLiteral("ImageMenu"));
#ifdef OPENPDF_MOBILE
    setAttribute(Qt::WA_TranslucentBackground);  // no system here cuts the corners off
#endif
}

QAction *ContextMenu::addAction(const char *icon, const QString &text)
{
    return QMenu::addAction(Theme::makeIcon(QString::fromLatin1(icon)), text);
}

QAction *ContextMenu::addDangerAction(const char *icon, const QString &text)
{
    m_danger = QMenu::addAction(
        Theme::makeIcon(QString::fromLatin1(icon), Theme::dangerColor(), Theme::dangerColor()), text);
    return m_danger;
}

#ifdef OPENPDF_MOBILE
QAction *ContextMenu::exec(const QPoint &global)
{
    bool any = false;
    for (QAction *action : actions()) {
        if (action->isSeparator()) continue;
        action->setVisible(action->isEnabled());
        any = any || action->isEnabled();
    }
    return any ? QMenu::exec(global) : nullptr;
}
#endif

void ContextMenu::initStyleOption(QStyleOptionMenuItem *option, const QAction *action) const
{
    QMenu::initStyleOption(option, action);
#ifdef OPENPDF_MOBILE
    option->text = option->text.section(u'\t', 0, 0);  // fingers have no use for the keys
#endif
    if (!action->isEnabled()) return;
    const QColor text = action == m_danger ? Theme::dangerColor()
                                           : option->palette.color(QPalette::ButtonText);
    for (const QPalette::ColorRole role : { QPalette::Text, QPalette::ButtonText,
                                            QPalette::WindowText, QPalette::HighlightedText })
        option->palette.setColor(role, text);
}
