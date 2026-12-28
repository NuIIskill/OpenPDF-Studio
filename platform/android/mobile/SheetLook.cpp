#include "SheetLook.hpp"

#include "ui/theme/Theme.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QWidget>

namespace SheetLook {

void prepare(QWidget *sheet)
{
    sheet->setObjectName(QStringLiteral("ToolSheet"));
    sheet->setAttribute(Qt::WA_StyledBackground);
    sheet->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
}

void paint(QWidget *sheet)
{
    const bool dark = Theme::DarkMode;
    sheet->setStyleSheet(QStringLiteral(
        "#ToolSheet { background:%1; border-top:1px solid %2; }"
        "#SheetHint { color:%3; font-size:12px; }"
        "#SheetAction { background:transparent; border:none; border-radius:6px; color:%4; font-size:13px; }"
        "#SheetAction:pressed, #SheetAction:checked { background:%5; }"
        "#SheetKind { background:transparent; border:none; border-radius:6px; color:%4; }"
        "#SheetKind:checked { background:%5; color:%6; }"
        "#SheetKind:disabled { color:%3; }"
        "#SheetName { color:%4; font-size:14px; font-weight:600; }"
        "QLineEdit#NoteTitleEdit, QTextEdit#NoteTextEdit { font-size:15px; }")
        .arg(dark ? "#353535" : "#FFFFFF", dark ? "#484848" : "#E5E7EB", dark ? "#9CA3AF" : "#6B7280",
             dark ? "#E5E7EB" : "#374151", dark ? "#323E52" : "#EFF6FF",
             dark ? "#60A5FA" : "#1D4ED8"));
}

QLabel *hint(QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setObjectName(QStringLiteral("SheetHint"));
    label->setWordWrap(true);
    label->setMinimumHeight(kButton);
    return label;
}

QWidget *strip(QWidget *parent)
{
    auto *sheet = new QWidget(parent);
    prepare(sheet);
    auto *row = new QHBoxLayout(sheet);
    row->setContentsMargins(kStrip);
    row->addWidget(hint(sheet));
    paint(sheet);
    sheet->hide();
    return sheet;
}

QToolButton *action(QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setObjectName(QStringLiteral("SheetAction"));
    button->setFixedSize(kButton, kButton);
    button->setIconSize(QSize(18, 18));
    button->setFocusPolicy(Qt::NoFocus);
    return button;
}

QToolButton *listButton(QWidget *parent)
{
    QToolButton *button = action(parent);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setMinimumWidth(kButton + 16);
    button->setMaximumWidth(QWIDGETSIZE_MAX);
    return button;
}

}
