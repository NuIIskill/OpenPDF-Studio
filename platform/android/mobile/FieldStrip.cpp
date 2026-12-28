#include "FieldStrip.hpp"

#include "IconOver.hpp"
#include "SheetLook.hpp"
#include "Words.hpp"
#include "ui/forms/FormFieldPanel.hpp"
#include "ui/theme/Theme.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>

#include <algorithm>

namespace {

constexpr int kWords   = 11;  // as large as IconOver writes them
constexpr int kOneLine = 50;

}

FieldStrip::FieldStrip(FormFieldPanel *panel, QWidget *parent)
    : QWidget(parent)
    , m_panel(panel)
    , m_kinds(new QWidget(this))
    , m_field(new QWidget(this))
{
    SheetLook::prepare(this);
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);

    auto *kinds = new QVBoxLayout(m_kinds);
    kinds->setContentsMargins(6, 6, 6, 4);
    kinds->setSpacing(0);
    auto *row = new QHBoxLayout;
    row->setSpacing(2);
    for (int i = 0; i <= int(FormSpec::Kind::ListBox); ++i) {
        auto *button = new QPushButton(m_kinds);
        button->setObjectName(QStringLiteral("SheetKind"));
        button->setCheckable(true);
        button->setFocusPolicy(Qt::NoFocus);
        IconOver::set(button, true);
        connect(button, &QPushButton::clicked, this, [this, i]() {
            Q_EMIT m_panel->kindChosen(FormSpec::Kind(i));
            take();
        });
        row->addWidget(button, 1);
        m_kind.append(button);
    }
    kinds->addLayout(row);
    m_hint = SheetLook::hint(m_kinds);
    m_hint->setContentsMargins(10, 0, 2, 0);
    kinds->addWidget(m_hint);
    all->addWidget(m_kinds);

    auto *field = new QHBoxLayout(m_field);
    field->setContentsMargins(SheetLook::kStrip);
    field->setSpacing(4);
    m_icon = new QLabel(m_field);
    field->addWidget(m_icon);
    field->addSpacing(6);
    m_name = new QLabel(m_field);
    m_name->setObjectName(QStringLiteral("SheetName"));
    m_name->setTextFormat(Qt::PlainText);
    m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    field->addWidget(m_name, 1);
    for (QToolButton **button : { &m_detail, &m_remove, &m_done })
        field->addWidget(*button = SheetLook::action(m_field));
    connect(m_detail, &QToolButton::clicked, this, &FieldStrip::detailsRequested);
    connect(m_remove, &QToolButton::clicked, m_panel, &FormFieldPanel::removeRequested);
    connect(m_done, &QToolButton::clicked, this, &FieldStrip::doneRequested);
    all->addWidget(m_field);

    connect(panel, &FormFieldPanel::changed, this, &FieldStrip::take);
    refreshTheme();
    hide();
}

void FieldStrip::refreshTheme()
{
    SheetLook::paint(this);
    m_detail->setIcon(Theme::makeIcon(QStringLiteral("sliders"), Theme::IconMuted));
    m_remove->setIcon(Theme::makeIcon(QStringLiteral("trash-2"), Theme::IconMuted));
    m_done->setIcon(Theme::makeIcon(QStringLiteral("check"), Theme::Primary));
    m_detail->setAccessibleName(FormFieldPanel::tr("More settings"));
    m_remove->setAccessibleName(FormFieldPanel::tr("Remove field"));
    m_done->setAccessibleName(QStringLiteral("OK"));
    for (int i = 0; i < m_kind.size(); ++i) {
        m_kind.at(i)->setText(m_panel->kindName(FormSpec::Kind(i)));
        m_kind.at(i)->setIcon(m_panel->kindIcon(FormSpec::Kind(i)));
    }
    take();
}

// One line of words is enough where they fit beside each other.
void FieldStrip::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    QFont font = m_kinds->font();
    font.setPixelSize(kWords);
    const int room = width() / int(m_kind.size()) - 10;
    const bool fit = std::all_of(m_kind.cbegin(), m_kind.cend(), [&](const QPushButton *button) {
        return QFontMetrics(font).horizontalAdvance(button->text()) <= room;
    });
    for (QPushButton *button : std::as_const(m_kind)) button->setFixedHeight(fit ? kOneLine : IconOver::kHeight);
}

bool FieldStrip::leaves() const
{
    return isVisible() && (m_panel->spec() || m_panel->placement());
}

void FieldStrip::take()
{
    const auto placing = m_panel->placement();
    const auto &spec = m_panel->spec();
    const bool picked = spec && !placing;
    for (int i = 0; i < m_kind.size(); ++i) m_kind.at(i)->setChecked(placing == FormSpec::Kind(i));
    m_hint->setText(Words::get(placing ? Words::FieldPlace : Words::FieldHow));
    if (picked) {
        m_icon->setPixmap(m_panel->kindIcon(spec->kind).pixmap(QSize(18, 18), devicePixelRatioF()));
        m_name->setText(spec->name);
    }
    m_kinds->setVisible(!picked);
    m_field->setVisible(picked);
}
