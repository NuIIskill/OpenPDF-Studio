#include "SignFit.hpp"

#include "IconOver.hpp"
#include "ui/sign/SignDialog.hpp"

#include <QBoxLayout>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>

namespace {

constexpr int kNarrowBelow = 600;
constexpr int kLowBelow    = 500;
constexpr int kSlider      = 28;

}

void SignFit::arrange(QDialog *dialog, const QSize &room)
{
    if (!qobject_cast<SignDialog *>(dialog)) return;
    const bool narrow = room.width() < kNarrowBelow;
    const bool low = room.height() < kLowBelow;

    auto *modes = dialog->findChild<QFrame *>(QStringLiteral("SModeBar"));
    QWidget *page = modes->parentWidget();
    const int side = narrow ? 14 : 20;
    page->layout()->setContentsMargins(side, low ? 10 : 14, side, low ? 10 : 14);
    page->layout()->setSpacing(low ? 8 : 12);
    for (QPushButton *mode : modes->findChildren<QPushButton *>()) IconOver::set(mode, narrow);

    // The line above the kinds says the same as the one below the pad.
    const int at = page->layout()->indexOf(modes);
    for (int i = 0; i < at; ++i)
        if (QWidget *prompt = page->layout()->itemAt(i)->widget()) prompt->hide();
    auto *tabs = dialog->findChild<QFrame *>(QStringLiteral("SCard"))
                     ->findChild<QTabBar *>(QString(), Qt::FindDirectChildrenOnly);
    tabs->setVisible(!low || tabs->isTabVisible(1));
    // The page nobody can open must not keep the dialog tall.
    if (auto *pages = qobject_cast<QStackedWidget *>(page->parentWidget()); pages && !tabs->isTabVisible(1))
        for (int i = 0; i < pages->count(); ++i)
            if (pages->widget(i) != page) pages->widget(i)->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);

    // On its side a phone has just room for the pad itself.
    dialog->findChild<QFrame *>(QStringLiteral("SPadFrame"))->setMinimumHeight(low ? 110 : 170);
    if (low)
        for (int i = 0; i < dialog->layout()->count(); ++i)
            if (QLayout *around = dialog->layout()->itemAt(i)->layout()) around->setContentsMargins(12, 8, 12, 8);

    auto *slider = dialog->findChild<QSlider *>(QStringLiteral("SWidth"));
    slider->setMinimumSize(narrow ? 40 : 60, kSlider);
    slider->setMaximumWidth(QWIDGETSIZE_MAX);
    auto *pen = static_cast<QHBoxLayout *>(slider->parentWidget()->layout());
    pen->setStretchFactor(slider, 1);
    for (int i = pen->count() - 1; i >= 0; --i)
        if (pen->itemAt(i)->spacerItem()) delete pen->takeAt(i);
    // The colour shows itself, a long name for the line takes two rows.
    if (auto *color = qobject_cast<QLabel *>(pen->itemAt(0)->widget())) color->setVisible(!narrow);
    if (auto *line = qobject_cast<QLabel *>(pen->itemAt(pen->indexOf(slider) - 1)->widget()))
        line->setWordWrap(narrow);
    if (auto *width = qobject_cast<QLabel *>(pen->itemAt(pen->indexOf(slider) + 1)->widget()))
        width->setMaximumWidth(QWIDGETSIZE_MAX);
}
