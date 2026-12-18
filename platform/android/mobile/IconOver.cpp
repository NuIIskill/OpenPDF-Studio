#include "IconOver.hpp"

#include "ui/theme/Theme.hpp"

#include <QEvent>
#include <QPainter>
#include <QPushButton>
#include <QStyleOptionButton>

namespace {

constexpr int kTop  = 7;
constexpr int kIcon = 20;
constexpr int kFont = 11;
constexpr int kLeastFont = 8;

}

IconOver::IconOver(QPushButton *button)
    : QObject(button)
    , m_height(button->maximumHeight())
{
    setObjectName(QStringLiteral("IconOver"));
    button->installEventFilter(this);
}

void IconOver::set(QPushButton *button, bool on)
{
    auto *over = static_cast<IconOver *>(
        button->findChild<QObject *>(QStringLiteral("IconOver"), Qt::FindDirectChildrenOnly));
    if (on == (over != nullptr)) return;
    if (on) {
        new IconOver(button);
        button->setFixedHeight(kHeight);
        button->setMinimumWidth(1);
        button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    } else {
        button->setFixedHeight(over->m_height);
        button->setMinimumWidth(0);
        button->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        delete over;
    }
    button->update();
}

bool IconOver::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() != QEvent::Paint) return false;
    auto *button = static_cast<QPushButton *>(watched);
    QPainter p(button);
    QStyleOptionButton panel;
    panel.initFrom(button);
    panel.state |= button->isChecked() ? QStyle::State_On : QStyle::State_Off;
    if (button->isDown()) panel.state |= QStyle::State_Sunken;
    button->style()->drawControl(QStyle::CE_PushButton, &panel, &p, button);

    const QRect icon((button->width() - kIcon) / 2, kTop, kIcon, kIcon);
    button->icon().paint(&p, icon, Qt::AlignCenter,
                         button->isEnabled() ? QIcon::Normal : QIcon::Disabled,
                         button->isChecked() ? QIcon::On : QIcon::Off);
    QFont font = button->font();
    for (int size = kFont; size >= kLeastFont; --size) {
        font.setPixelSize(size);
        int widest = 0;
        for (const QString &word : button->text().split(u' '))
            widest = qMax(widest, QFontMetrics(font).horizontalAdvance(word));
        if (widest <= button->width() - 6) break;
    }
    p.setFont(font);
    p.setPen(button->isChecked() ? Theme::Primary : button->palette().color(QPalette::Text));
    p.drawText(button->rect().adjusted(2, icon.bottom() + 3, -2, 0),
               Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, button->text());
    return true;
}
