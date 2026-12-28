#include "FingerSize.hpp"

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QEvent>

namespace {

struct Size
{
    const char *name;
    int width;   // 0 leaves it to the words
    int height;
    int icon;
};

constexpr Size kSizes[] = {
    { "InfoCenterClose",    40, 32, 18 },
    { "BookmarkPanelClose", 40, 40, 20 },
    { "BookmarkAction",     44, 40, 20 },
    { "NotesClose",         40, 40, 18 },
    { "RedactionClose",     40, 40, 18 },
    { "FormFieldClose",     40, 40, 18 },
    { "ToolCustomizeClose", 40, 40, 18 },
    { "ToolCustomizeReset",  0, 40, 0 },
    { "HistoryMenuBtn",     40, 40, 0 },
    { "DocumentFindButton", 36, 40, 20 },
    { "OrgAddBtn",           0, 38, 0 },
    { "OrgBtn",              0, 38, 0 },
    { "OrgDeleteBtn",        0, 38, 0 },
    { "OrgSaveBtn",          0, 38, 0 },
    { "FormatBarCombo",      0, 34, 0 },
    { "SettingsActionBtn",   0, 38, 0 },
    { "SettingsCancelBtn",   0, 38, 0 },
    { "SettingsSaveBtn",     0, 38, 0 },
};

}

FingerSize::FingerSize(QWidget *window)
    : QObject(window)
{
    for (QWidget *widget : window->findChildren<QWidget *>()) fit(widget);
    qApp->installEventFilter(this);
}

bool FingerSize::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Polish && watched->isWidgetType()) fit(static_cast<QWidget *>(watched));
    return false;
}

void FingerSize::fit(QWidget *widget)
{
    auto *button = qobject_cast<QAbstractButton *>(widget);
    if (!button && !qobject_cast<QComboBox *>(widget)) return;
    for (const Size &size : kSizes) {
        if (widget->objectName() != QLatin1String(size.name)) continue;
        widget->setFixedHeight(size.height);
        if (size.width) widget->setFixedWidth(size.width);
        if (button && size.icon) button->setIconSize(QSize(size.icon, size.icon));
        return;
    }
    // The bar above a text: letters, alignment, lists.
    const bool one = widget->property("formatButton").toBool() || widget->property("alignButton").toBool();
    if (!one && !widget->property("menuButton").toBool()) return;
    widget->setFixedHeight(34);
    if (widget->maximumWidth() < 44) widget->setFixedWidth(one ? 38 : 44);
}
