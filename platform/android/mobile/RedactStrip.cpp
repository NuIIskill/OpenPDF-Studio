#include "RedactStrip.hpp"

#include "SheetLook.hpp"
#include "Words.hpp"
#include "ui/redact/RedactionPanel.hpp"
#include "ui/theme/Theme.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

RedactStrip::RedactStrip(RedactionPanel *list, QWidget *parent)
    : QWidget(parent)
    , m_list(list)
{
    SheetLook::prepare(this);
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(SheetLook::kStrip);
    row->setSpacing(4);
    m_says = SheetLook::hint(this);
    row->addWidget(m_says, 1);
    m_remove = SheetLook::action(this);
    connect(m_remove, &QToolButton::clicked, this, [this]() { Q_EMIT m_list->removeRequested(m_picked); });
    row->addWidget(m_remove);
    m_all = SheetLook::listButton(this);
    connect(m_all, &QToolButton::clicked, this, &RedactStrip::listRequested);
    row->addWidget(m_all);
    connect(list, &RedactionPanel::regionsShown, this, &RedactStrip::take);
    refreshTheme();
    hide();
}

void RedactStrip::refreshTheme()
{
    SheetLook::paint(this);
    m_all->setIcon(Theme::makeIcon(QStringLiteral("list"), Theme::IconMuted));
    m_remove->setIcon(Theme::makeIcon(QStringLiteral("trash-2"), Theme::IconMuted));
    m_all->setAccessibleName(RedactionPanel::tr("Redact"));
    m_remove->setAccessibleName(RedactionPanel::tr("Remove region"));
    take(m_pages, m_picked);
}

void RedactStrip::take(const QList<int> &pages, int selected)
{
    m_pages  = pages;
    m_picked = selected >= 0 && selected < pages.size() ? selected : -1;
    m_says->setText(m_picked < 0 ? Words::get(Words::RedactHow)
                                 : RedactionPanel::tr("Region %1").arg(m_picked + 1) + QStringLiteral(" · ")
                                       + RedactionPanel::tr("Page %1").arg(pages.at(m_picked) + 1));
    m_remove->setVisible(m_picked >= 0);
    m_all->setText(QString::number(pages.size()));
    m_all->setVisible(!pages.isEmpty());
}
