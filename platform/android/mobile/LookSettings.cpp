#include "LookSettings.hpp"

#include "Feel.hpp"
#include "Look.hpp"
#include "Words.hpp"
#include "ui/settings/OptionCard.hpp"
#include "ui/settings/ToggleSwitch.hpp"

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QTimer>

void LookSettings::add(QDialog *dialog, QVBoxLayout *page)
{
    QWidget *parent = page->parentWidget();
    const auto text = [&](Words::Key key, const char *style) {
        auto *label = new QLabel(Words::get(key), parent);
        label->setObjectName(QLatin1String(style));
        page->addWidget(label);
    };
    page->addSpacing(28);
    text(Words::Layout, "SettingsSectionTitle");
    page->addSpacing(6);
    text(Words::LayoutHelp, "SettingsSectionDesc");
    page->addSpacing(24);

    struct Kind { Look::Choice choice; const char *icon; Words::Key title, help; };
    const Kind kinds[] = {
        { Look::Automatic, "sliders",    Words::Automatic, Words::AutomaticHelp },
        { Look::Phone,     "smartphone", Words::Phone,     Words::PhoneHelp },
        { Look::Desktop,   "monitor",    Words::Desktop,   Words::DesktopHelp },
    };
    auto *row = new QHBoxLayout;
    row->setSpacing(14);
    row->setAlignment(Qt::AlignLeft);
    QList<OptionCard *> cards;
    for (const Kind &kind : kinds) {
        auto *card = new OptionCard(QLatin1String(kind.icon), Words::get(kind.title),
                                    Words::get(kind.help), parent);
        card->setProperty("choice", int(kind.choice));
        card->setSelected(kind.choice == Look::instance()->choice());
        row->addWidget(card);
        cards << card;
    }
    for (OptionCard *card : std::as_const(cards))
        QObject::connect(card, &OptionCard::clicked, dialog, [cards, card]() {
            for (OptionCard *each : cards) each->setSelected(each == card);
        });
    row->addStretch(1);
    page->addLayout(row);
    page->addSpacing(20);

    auto *box = new QFrame(parent);
    box->setObjectName(QStringLiteral("ZoomCard"));
    box->setAttribute(Qt::WA_StyledBackground, true);
    auto *line = new QHBoxLayout(box);
    line->setContentsMargins(16, 14, 16, 14);
    line->setSpacing(12);
    auto *label = new QLabel(Words::get(Words::Vibration), box);
    label->setObjectName(QStringLiteral("ZoomRowLabel"));
    line->addWidget(label, 1);
    auto *toggle = new ToggleSwitch(box);
    toggle->setChecked(Feel::isOn());
    line->addWidget(toggle);
    page->addWidget(box);

    QObject::connect(dialog, &QDialog::accepted, Look::instance(), [cards, toggle]() {
        Feel::setOn(toggle->isChecked());
        for (const OptionCard *card : cards)
            if (card->isSelected()) {
                const auto choice = Look::Choice(card->property("choice").toInt());
                // The dialog goes first, its size belongs to the old arrangement.
                QTimer::singleShot(0, Look::instance(), [choice]() { Look::instance()->choose(choice); });
            }
    });
}
