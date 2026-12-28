#include "Squeeze.hpp"

#include "BarScroller.hpp"
#include "SignFit.hpp"
#include "ui/settings/OptionCard.hpp"

#include <QAbstractButton>
#include <QBoxLayout>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScroller>
#include <QSet>
#include <QSize>

namespace {

constexpr int kIconRail = 56;
constexpr int kMargin   = 16;
constexpr int kRailBelow = 600;  // with more room the list of pages keeps its words
constexpr int kCardWords = 150;
constexpr int kStackedGap = 12;
constexpr int kBarText    = 12;
constexpr int kStrut = 200;  // an invisible item as wide keeps a size only the desktop has

void squeeze(QWidget *widget, int room);

bool isBar(const QWidget *widget)
{
    const auto *line = qobject_cast<const QBoxLayout *>(widget->layout());
    return line && line->direction() == QBoxLayout::LeftToRight
        && widget->minimumHeight() == widget->maximumHeight()
        && !qobject_cast<const QAbstractButton *>(widget);
}

int neededWidth(QWidget *widget)
{
    return widget->minimumSizeHint().expandedTo(widget->minimumSize()).width();
}

/// The texts of a bar stay in one row, its buttons get the next one and share it.
void splitBar(QWidget *bar)
{
    auto *line = static_cast<QBoxLayout *>(bar->layout());
    auto *texts = new QHBoxLayout;
    auto *buttons = new QHBoxLayout;
    while (QLayoutItem *item = line->takeAt(0)) {
        QWidget *widget = item->widget();
        if (qobject_cast<QPushButton *>(widget)) {
            widget->setMinimumWidth(0);
            widget->setMaximumWidth(QWIDGETSIZE_MAX);
            widget->setStyleSheet(QStringLiteral("padding-left: 4px; padding-right: 4px;"));
            buttons->addWidget(widget, 1);
        } else if (widget) {
            auto *label = qobject_cast<QLabel *>(widget);
            if (label && !label->text().isEmpty()) {
                label->setWordWrap(true);
                QFont font = label->font();
                font.setPixelSize(kBarText);
                label->setFont(font);
            }
            texts->addWidget(widget, label && !label->text().isEmpty() ? 1 : 0);
        }
        delete item;
    }
    line->setDirection(QBoxLayout::TopToBottom);
    line->setContentsMargins(16, 10, 16, 10);
    if (texts->count() > 0) line->addLayout(texts);
    else                    delete texts;
    line->addLayout(buttons);
    bar->setMinimumHeight(0);
    bar->setMaximumHeight(QWIDGETSIZE_MAX);
}

/// Keeps a scroll area as tall as what it holds.
class Unfolded : public QObject
{
public:
    explicit Unfolded(QScrollArea *area) : QObject(area), m_area(area)
    {
        area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        QScroller::ungrabGesture(area->viewport());
        area->widget()->installEventFilter(this);
        update();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::Resize) update();
        return QObject::eventFilter(watched, event);
    }

private:
    void update()
    {
        const QWidget *widget = m_area->widget();
        const QLayout *layout = widget->layout();
        const int height = layout && layout->hasHeightForWidth()
            ? layout->totalHeightForWidth(widget->width()) : widget->sizeHint().height();
        if (m_area->minimumHeight() != height) m_area->setFixedHeight(height);
    }

    QScrollArea *m_area;
};

/// Columns that slid by themselves show all they hold once stacked.
void unfold(QLayoutItem *item)
{
    if (auto *area = qobject_cast<QScrollArea *>(item->widget())) {
        if (area->widget()) new Unfolded(area);
        return;
    }
    QLayout *layout = item->widget() ? item->widget()->layout() : item->layout();
    for (int i = 0; layout && i < layout->count(); ++i) unfold(layout->itemAt(i));
}

/// A column of fixed width leaves too little beside it on a phone.
bool hasColumn(const QBoxLayout *row, int room)
{
    for (int i = 0; i < row->count(); ++i)
        if (const auto *area = qobject_cast<const QScrollArea *>(row->itemAt(i)->widget()))
            if (area->minimumWidth() * 2 > room) return true;
    return false;
}

/// Pages about what a phone does not have would only crowd the list.
void hideComputerPages(QWidget *sidebar)
{
    for (QPushButton *entry : sidebar->findChildren<QPushButton *>())
        if (entry->property("computerOnly").toBool()) entry->hide();
}

void iconRail(QWidget *sidebar)
{
    // The settings keep their pages beside the list, which shows its icons only.
    for (QLineEdit *field : sidebar->findChildren<QLineEdit *>()) field->hide();
    for (QPushButton *entry : sidebar->findChildren<QPushButton *>())
        for (QLabel *label : entry->findChildren<QLabel *>())
            if (!label->text().isEmpty()) label->hide();
    sidebar->setFixedWidth(kIconRail);
}

/// Cards to choose from stay beside each other and share the width.
bool shareAmongCards(QBoxLayout *row, int room)
{
    QList<OptionCard *> cards;
    for (int i = 0; i < row->count(); ++i)
        if (QWidget *widget = row->itemAt(i)->widget()) {
            auto *card = qobject_cast<OptionCard *>(widget);
            if (!card) return false;
            cards << card;
        }
    if (cards.size() < 2 || cards.size() > 3) return false;
    row->setSpacing(8);
    row->setAlignment({});
    for (int i = row->count() - 1; i >= 0; --i)
        if (row->itemAt(i)->spacerItem()) delete row->takeAt(i);
    const bool narrow = room / cards.size() < kCardWords;
    int tall = 20;
    for (OptionCard *card : std::as_const(cards)) {
        card->setMinimumWidth(1);
        card->setMaximumWidth(QWIDGETSIZE_MAX);
        card->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        if (!narrow) continue;
        // No room for the line that explains the title.
        card->layout()->setContentsMargins(4, 12, 4, 8);
        if (QLayoutItem *help = card->layout()->itemAt(2); help && help->widget()) help->widget()->hide();
        auto *title = qobject_cast<QLabel *>(card->layout()->itemAt(1)->widget());
        if (!title) continue;
        title->setWordWrap(true);
        const int wide = (room - 8 * (int(cards.size()) - 1)) / int(cards.size()) - 14;
        QFont font = title->font();
        font.setWeight(QFont::DemiBold);
        for (int size = 12; size >= 9; --size) {
            font.setPixelSize(size);
            const QFontMetrics metrics(font);
            int widest = 0;
            for (const QString &word : title->text().split(u' ')) widest = qMax(widest, metrics.horizontalAdvance(word));
            if (widest > wide && size > 9) continue;
            card->setTitleSize(size);
            tall = qMax(tall, metrics.boundingRect(QRect(0, 0, wide, 1000), Qt::TextWordWrap, title->text()).height());
            break;
        }
    }
    if (narrow)
        for (OptionCard *card : std::as_const(cards)) card->setFixedHeight(66 + tall);
    return true;
}

/// Where names and fields do not fit beside each other the name goes above, only buttons stay in their row.
void fieldsBelowNames(QGridLayout *grid, int room)
{
    if (grid->minimumSize().width() <= room) return;
    struct Cell { QLayoutItem *item; int row, column, rows, columns; };
    QList<Cell> cells;
    QSet<int> buttonRows;
    const int columns = grid->columnCount();
    while (grid->count() > 0) {
        Cell cell {};
        grid->getItemPosition(0, &cell.row, &cell.column, &cell.rows, &cell.columns);
        cell.item = grid->takeAt(0);
        if (qobject_cast<QAbstractButton *>(cell.item->widget())) buttonRows.insert(cell.row);
        cells << cell;
    }
    for (const Cell &cell : std::as_const(cells)) {
        if (buttonRows.contains(cell.row)) {
            grid->addItem(cell.item, cell.row * 2, cell.column, 1, cell.columns, cell.item->alignment());
            continue;
        }
        if (auto *label = qobject_cast<QLabel *>(cell.item->widget())) label->setAlignment(Qt::AlignLeft);
        grid->addItem(cell.item, cell.row * 2 + (cell.column > 0 ? 1 : 0), 0, 1, columns);
    }
}

/// Boxes to tick in two columns go below each other rather than lose the end of their words.
void listBoxes(QGridLayout *grid, int room)
{
    QList<QWidget *> boxes;
    for (int i = 0; i < grid->count(); ++i) {
        auto *box = qobject_cast<QCheckBox *>(grid->itemAt(i)->widget());
        if (!box) return;
        boxes.append(box);
    }
    if (grid->sizeHint().width() <= room) return;
    for (QWidget *box : std::as_const(boxes)) grid->removeWidget(box);
    for (int i = 0; i < boxes.size(); ++i) grid->addWidget(boxes.at(i), i, 0);
}

void squeeze(QLayout *layout, int room)
{
    QMargins margins = layout->contentsMargins();
    if (margins.left() > kMargin && margins.right() > kMargin) {
        margins.setLeft(kMargin);
        margins.setRight(kMargin);
        layout->setContentsMargins(margins);
    }
    int inner = room - margins.left() - margins.right();
    if (auto *grid = qobject_cast<QGridLayout *>(layout)) {
        listBoxes(grid, inner);
        fieldsBelowNames(grid, inner);
    }
    auto *box = qobject_cast<QBoxLayout *>(layout);
    bool stacked = false;
    bool rail = false;
    if (box && box->direction() == QBoxLayout::LeftToRight && shareAmongCards(box, inner)) return;

    for (int i = box ? box->count() - 1 : -1; i >= 0; --i)
        if (const QSpacerItem *strut = box->itemAt(i)->spacerItem()) {
            const QSize keeps = strut->sizeHint();
            if ((box->direction() == QBoxLayout::LeftToRight ? keeps.height() : keeps.width()) > kStrut)
                delete box->takeAt(i);
        }
    const bool beside = box && box->direction() == QBoxLayout::LeftToRight && !hasColumn(box, room);
    for (int i = 0; i < layout->count(); ++i) {
        QLayoutItem *item = layout->itemAt(i);
        if (QWidget *widget = item->widget()) {
            if (beside && qobject_cast<QScrollArea *>(widget)
                    && widget->minimumWidth() > 0 && widget->minimumWidth() == widget->maximumWidth())
                inner -= widget->minimumWidth() + box->spacing();
            if (widget->objectName() == QLatin1String("SettingsSidebar")) {
                if (room < kRailBelow) iconRail(widget);
                if (qMin(room, widget->screen()->availableGeometry().height()) < kRailBelow)
                    hideComputerPages(widget);
                inner -= widget->minimumWidth();
                rail = true;
                continue;
            }
            if (isBar(widget) && neededWidth(widget) > inner) {
                if (i == layout->count() - 1) {
                    splitBar(widget);
                } else if (box) {
                    const int height = widget->maximumHeight();
                    box->removeWidget(widget);
                    auto *slider = new BarScroller(widget, Qt::Horizontal, widget->parentWidget());
                    slider->setAlong(Qt::Horizontal, height);
                    box->insertWidget(i, slider);
                }
                continue;
            }
            squeeze(widget, inner);
            if (rail) widget->setMinimumWidth(1);
        } else if (item->layout()) {
            squeeze(item->layout(), inner);
        }
    }

    layout->invalidate();
    if (!rail && box && box->direction() == QBoxLayout::LeftToRight
            && (box->minimumSize().width() > room || hasColumn(box, room))) {
        box->setDirection(QBoxLayout::TopToBottom);
        box->setSpacing(qMin(box->spacing(), kStackedGap));
        stacked = true;
    }
    if (!stacked) return;
    if (margins.left() == 0 && margins.right() > 0) {
        // Room kept beside the last column only: below each other all get the same.
        margins.setRight(0);
        layout->setContentsMargins(margins);
        for (int i = 0; i < layout->count(); ++i)
            if (QLayout *inside = layout->itemAt(i)->layout(); inside && inside->contentsMargins().left() == 0)
                inside->setContentsMargins(kStackedGap, inside->contentsMargins().top(), kStackedGap, 0);
    }
    for (int i = 0; i < layout->count(); ++i) {
        unfold(layout->itemAt(i));
        QWidget *widget = layout->itemAt(i)->widget();
        if (!widget) continue;
        if (widget->minimumWidth() == widget->maximumWidth() && widget->minimumWidth() > 1
                && !qobject_cast<QAbstractButton *>(widget) && !qobject_cast<QLabel *>(widget)) {
            widget->setMinimumWidth(0);
            widget->setMaximumWidth(QWIDGETSIZE_MAX);
        }
    }
}

void squeeze(QWidget *widget, int room)
{
    if (widget->minimumWidth() > room) {
        const bool fixed = widget->minimumWidth() == widget->maximumWidth();
        widget->setMinimumWidth(0);
        if (fixed) widget->setMaximumWidth(QWIDGETSIZE_MAX);
    }
    if (auto *label = qobject_cast<QLabel *>(widget)) {
        if (label->minimumSizeHint().width() > room) label->setWordWrap(true);
        return;
    }
    if (auto *button = qobject_cast<QPushButton *>(widget);
            button && !button->text().isEmpty() && button->minimumSizeHint().width() > room)
        button->setStyleSheet(QStringLiteral("padding-left: 4px; padding-right: 4px; font-size: 12px;"));
    if (dynamic_cast<BarScroller *>(widget)) return;
    if (auto *area = qobject_cast<QScrollArea *>(widget)) {
        if (area->widget()) {
            squeeze(area->widget(), room);
            area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        }
        return;
    }
    if (widget->layout()) squeeze(widget->layout(), room);
}

}

namespace Squeeze {

void dialog(QDialog *dialog, const QSize &room)
{
    dialog->setMinimumSize(0, 0);
    dialog->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    auto *root = qobject_cast<QBoxLayout *>(dialog->layout());
    if (!root) return;
    SignFit::arrange(dialog, room);
    const QMargins around = root->contentsMargins();
    root->setContentsMargins(qMin(around.left(), 12), around.top(),
                             qMin(around.right(), 12), around.bottom());
    root->setSizeConstraint(QLayout::SetNoConstraint);
    squeeze(static_cast<QLayout *>(root), room.width());

    // Cards inside cards report their new height through posted requests.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    root->invalidate();
    root->activate();
    if (root->minimumSize().height() <= room.height() || root->count() < 2) return;

    // Too tall as well: all but the closing row slides.
    QLayoutItem *closing = root->takeAt(root->count() - 1);
    auto *content = new QWidget;
    content->setObjectName(dialog->objectName());
    content->setLayout(root);
    content->setMinimumWidth(1);  // the width some dialogs keep free would push it off the screen
    auto *area = new QScrollArea(dialog);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setWidgetResizable(true);
    area->setWidget(content);
    auto *outer = new QVBoxLayout(dialog);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(area, 1);
    if (closing->widget()) {
        outer->addWidget(closing->widget());
        delete closing;
    } else if (closing->layout()) {
        outer->addLayout(closing->layout());
    }
}

}
