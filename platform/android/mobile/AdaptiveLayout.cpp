#include "AdaptiveLayout.hpp"

#include "BarScroller.hpp"
#include "DocumentTouch.hpp"
#include "FingerSize.hpp"
#include "BookmarkSheet.hpp"
#include "HeldClick.hpp"
#include "HeldStep.hpp"
#include "Look.hpp"
#include "Mobile.hpp"
#include "PageFit.hpp"
#include "Shelf.hpp"
#include "ToolSheets.hpp"
#include "ui/DocumentView.hpp"
#include "ui/MainWindow.hpp"
#include "ui/bars/DocTabBar.hpp"
#include "ui/bars/FormatBar.hpp"
#include "ui/bars/StatusBar.hpp"
#include "ui/bars/TopToolbar.hpp"
#include "ui/bookmarks/BookmarkPanel.hpp"
#include "ui/draw/DrawBar.hpp"
#include "ui/open/StartPage.hpp"
#include "ui/organizer/PageCard.hpp"
#include "ui/panels/LeftSidebar.hpp"
#include "ui/panels/RightSidebar.hpp"
#include "ui/theme/Theme.hpp"
#include "ui/widgets/IconButton.hpp"

#include <QEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QFrame>
#include <QAbstractButton>
#include <QComboBox>
#include <QFontComboBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputMethod>
#include <QLabel>
#include <QLineEdit>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QPushButton>
#include <QToolButton>

namespace {

constexpr int kToolsWidth   = 60;
constexpr int kToolsHeight  = 52;
constexpr int kModesHeight  = 60;
constexpr int kLowMode      = 64;
constexpr int kLeastMode    = 44;
constexpr int kWordRoom     = 6;   // beside the words of a task
constexpr int kButton       = 36;  // the desktop's
constexpr int kLeastButton  = 28;
constexpr int kBadge        = 24;
constexpr int kMostButton   = 44;
constexpr int kToolPitch    = 46;
constexpr int kLeastPitch   = 34;
constexpr int kMostPitch    = 64;
constexpr int kHideAfter    = 70;  // points read on before the bars below give way
constexpr int kShowAfter    = 30;
constexpr int kStartWidth   = 540;
constexpr int kStatusSide   = 160;
constexpr int kTabsHeight   = 48;
constexpr int kTopHeight    = 48;
constexpr int kLowBelow     = 500;
constexpr int kCrowdedBelow = 420;
constexpr int kNameFrom     = 800;

}

AdaptiveLayout::AdaptiveLayout(MainWindow *window)
    : QObject(window)
    , m_window(window)
{
    // The screen decides the size, not the widest bar.
    window->setMinimumSize(1, 1);
    QWidget *central = window->centralWidget();
    m_root = qobject_cast<QBoxLayout *>(central->layout());
    m_splitter = central->findChild<QSplitter *>();
    for (int i = 0; i < m_root->count(); ++i)
        if (auto *row = qobject_cast<QBoxLayout *>(m_root->itemAt(i)->layout())) m_row = row;

    // Bars longer than the screen slide instead of forcing a minimum width.
    for (QWidget *bar : { static_cast<QWidget *>(central->findChild<FormatBar *>()),
                          static_cast<QWidget *>(central->findChild<DrawBar *>()) }) {
        const int index = m_root->indexOf(bar);
        m_root->removeWidget(bar);
        m_root->insertWidget(index, new BarScroller(bar, Qt::Horizontal, central));
    }

    // What is set for the text leaves the keyboard with the text. A font is picked, not typed.
    auto *format = central->findChild<FormatBar *>();
    for (QAbstractButton *button : format->findChildren<QAbstractButton *>()) button->setFocusPolicy(Qt::NoFocus);
    for (QComboBox *list : format->findChildren<QComboBox *>()) {
        list->setFocusPolicy(Qt::NoFocus);
        if (list->lineEdit()) list->lineEdit()->setInputMethodHints(Qt::ImhPreferNumbers);
        list->installEventFilter(this);
    }
    QLineEdit *font = format->findChild<QFontComboBox *>()->lineEdit();
    font->setReadOnly(true);
    font->setFocusPolicy(Qt::NoFocus);
    font->installEventFilter(this);

    m_bookmarks = new BookmarkSheet(m_splitter->findChild<BookmarkPanel *>(), m_splitter, central);
    m_row->removeWidget(window->rightSidebar());
    m_sheets = new ToolSheets(window, m_row, central->findChild<QStackedWidget *>());
    for (int i = 0; i < m_row->count(); ++i)
        if (QWidget *panel = m_row->itemAt(i)->widget(); panel && panel != m_splitter && !m_sheets->holds(panel)) {
            m_panels << panel;
            panel->installEventFilter(this);
        }
    m_tools = new BarScroller(window->leftSidebar(), Qt::Vertical, central);
    m_modes = new BarScroller(window->rightSidebar(), Qt::Vertical, central);

    m_tabsRow = new QWidget(central);
    m_tabsRow->setObjectName(QStringLiteral("TopToolbar"));
    m_tabsRow->setAttribute(Qt::WA_StyledBackground);
    m_tabsRow->setFixedHeight(kTabsHeight);
    auto *tabsLine = new QHBoxLayout(m_tabsRow);
    tabsLine->setContentsMargins(8, 0, 8, 0);
    tabsLine->setSpacing(8);
    m_tabs = window->topToolbar()->findChild<DocTabBar *>();
    m_logo = window->topToolbar()->findChild<QLabel *>(QStringLiteral("AppLogo"));
    for (IconButton *button : window->leftSidebar()->findChildren<IconButton *>())
        if (button->iconName() == QLatin1String("settings")) m_gear = button;
    m_search = new IconButton(central);
    connect(m_search, &QPushButton::clicked, this, [this, window]() {
        for (DocumentView *view : window->findChildren<DocumentView *>())
            if (view->isVisible() && view->pageCount() > 0) view->openFind();
        // Qt opens the keyboard only for a tap into the field itself.
        QTimer::singleShot(0, this, []() { QGuiApplication::inputMethod()->show(); });
    });
    // The third way to look at the pages, beside one and all of them.
    m_present = new IconButton(window->topToolbar());
    window->topToolbar()->layout()->addWidget(m_present);
    connect(m_present, &QPushButton::clicked, window, &MainWindow::startPresentation);
    // The information shows with a document only.
    for (IconButton *button : window->statusBar()->findChildren<IconButton *>())
        if (button->iconName() == QLatin1String("info")) m_info = button;
    m_info->installEventFilter(this);
    m_badges = window->statusBar()->findChildren<QPushButton *>(QStringLiteral("StatusBadge"));
    for (QPushButton *badge : std::as_const(m_badges)) badge->installEventFilter(this);
    m_present->setEnabled(!m_info->isHidden());
    // Digits to type, the old number gives way, and the keyboard leaves with the jump.
    auto *page = window->statusBar()->findChild<QLineEdit *>(QStringLiteral("PageInput"));
    page->setInputMethodHints(Qt::ImhDigitsOnly);
    page->installEventFilter(this);
    connect(page, &QLineEdit::returnPressed, QGuiApplication::inputMethod(), &QInputMethod::hide);
    m_shelf = new Shelf(central);
    m_shelf->hide();

    auto *stack = central->findChild<QStackedWidget *>();
    for (int i = 0; i < stack->count(); ++i)
        if (auto *view = qobject_cast<DocumentView *>(stack->widget(i))) takeView(view);
    connect(stack, &QStackedWidget::widgetAdded, this, [this, stack](int index) {
        if (auto *view = qobject_cast<DocumentView *>(stack->widget(index))) takeView(view);
    });

    for (IconButton *button : barButtons())
        if (const bool redo = button->iconName() == QLatin1String("redo-2");
            redo || button->iconName() == QLatin1String("undo-2"))
            new HeldStep(button, redo, [stack]() { return qobject_cast<DocumentView *>(stack->currentWidget()); });
        else if (button->iconName() == QLatin1String("save"))
            new HeldClick(button, [window]() { window->saveAs(); });

    connect(QGuiApplication::inputMethod(), &QInputMethod::visibleChanged,
            this, &AdaptiveLayout::followKeyboard);
    connect(QGuiApplication::inputMethod(), &QInputMethod::keyboardRectangleChanged,
            this, &AdaptiveLayout::followKeyboard);
    // The keyboard may close with the window, which is no whole one any more by then.
    connect(qApp, &QCoreApplication::aboutToQuit, this,
            [this]() { disconnect(QGuiApplication::inputMethod(), nullptr, this, nullptr); });
    connect(Look::instance(), &Look::changed, this, [this]() {
        m_width = 0;
        for (DocumentView *view : m_window->findChildren<DocumentView *>())
            m_fitted.insert(view, view->zoomPercent());
        update();
    });
    window->installEventFilter(this);
    new FingerSize(window);
    update();
}

bool AdaptiveLayout::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window) {
        if (event->type() == QEvent::Resize) update();
        else if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange)
            styleBars();
    } else if (watched == m_info) {
        if (event->type() == QEvent::ShowToParent || event->type() == QEvent::HideToParent)
            m_present->setEnabled(!m_info->isHidden());
    } else if (watched->objectName() == QLatin1String("StatusBadge")) {
        if (event->type() == QEvent::ShowToParent || event->type() == QEvent::HideToParent) sizeButtons();
    } else if (watched->property("opens").toBool()) {
        if (event->type() == QEvent::MouseButtonRelease)
            Q_EMIT m_window->topToolbar()->openFileRequested();
    } else if (auto *list = qobject_cast<QComboBox *>(watched)) {
        // Open since the press, it would close again as the finger leaves.
        if (event->type() == QEvent::MouseButtonPress) return true;
        if (event->type() != QEvent::MouseButtonRelease) return false;
        list->showPopup();
        return true;
    } else if (auto *font = qobject_cast<QFontComboBox *>(watched->parent())) {
        if (event->type() == QEvent::MouseButtonRelease) font->showPopup();
    } else if (auto *number = qobject_cast<QLineEdit *>(watched)) {
        if (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonRelease)
            QTimer::singleShot(0, number, &QLineEdit::selectAll);
    } else if (event->type() == QEvent::ShowToParent) {
        sizePanel(static_cast<QWidget *>(watched));
    }
    return QObject::eventFilter(watched, event);
}

void AdaptiveLayout::update()
{
    const bool compact = Look::instance()->stacked(m_window->size());
    const bool low = !compact && m_window->height() < kLowBelow;
    if (!m_arranged || compact != m_compact || low != m_low) {
        m_arranged = true;
        m_compact  = compact;
        m_low      = low;
        arrange(compact);
    }
    // With little room the document's name matters more than the program's.
    m_window->topToolbar()->findChild<QLabel *>(QStringLiteral("AppNameLabel"))
        ->setVisible(!compact && !low && m_window->width() >= kNameFrom);
    OrgConst::fit(m_window->width());
    sizeButtons();
    sizeModes();
    if (!compact && !low) sizeStatusBar();
    for (StartPage *start : m_window->findChildren<StartPage *>()) sizeStart(start);
    for (QWidget *panel : std::as_const(m_panels))
        if (!panel->isHidden()) sizePanel(panel);

    // After turning the screen a page still at the size it opened with fits again.
    if (m_window->width() == m_width) return;
    m_width = m_window->width();
    QTimer::singleShot(0, this, [this]() {
        for (DocumentView *view : m_window->findChildren<DocumentView *>())
            if (m_fitted.value(view, -1) == view->zoomPercent()) fitPage(view);
    });
}

void AdaptiveLayout::arrange(bool compact)
{
    arrangeTabs(compact);
    arrangePages(compact || m_low);
    arrangeTools(compact);
    arrangeModes(compact);
    if (compact) {
        m_shelf->put({ m_tools, m_modes });
        m_root->addWidget(m_shelf);
    } else {
        m_root->removeWidget(m_shelf);
    }
    m_shelf->setVisible(compact);
    m_row->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    m_splitter->setOrientation(compact ? Qt::Vertical : Qt::Horizontal);
    m_bookmarks->setOn(compact);
    m_sheets->setOn(compact, m_low);
    styleBars();
    for (DocumentView *view : m_window->findChildren<DocumentView *>()) setUpView(view);
}

void AdaptiveLayout::setUpView(DocumentView *view)
{
    view->canvasWidget()->layout()->setContentsMargins(
        m_compact ? QMargins(8, 12, 8, 12) : QMargins(40, 40, 40, 40));
    // The handle beside a moving page takes the bars' part on a phone.
    const auto bars = m_compact ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded;
    view->setVerticalScrollBarPolicy(bars);
    view->setHorizontalScrollBarPolicy(bars);
}

QList<IconButton *> AdaptiveLayout::barButtons() const
{
    return m_window->topToolbar()->findChildren<IconButton *>();
}

void AdaptiveLayout::arrangeTabs(bool compact)
{
    QWidget *bar = m_window->topToolbar();
    auto *line = qobject_cast<QHBoxLayout *>(bar->layout());
    auto *tabsLine = static_cast<QHBoxLayout *>(m_tabsRow->layout());
    for (QFrame *separator : bar->findChildren<QFrame *>(QStringLiteral("ToolbarSeparator")))
        separator->setVisible(!compact);
    // Two fingers or a double tap zoom, that leaves the buttons' room to the page number.
    for (IconButton *button : barButtons())
        if (button->iconName().startsWith(QLatin1String("zoom-"))) button->setVisible(!compact && !m_low);
    bar->findChild<QLabel *>(QStringLiteral("ZoomLabel"))->setVisible(!compact && !m_low);
    if (m_gaps.isEmpty())
        for (int i = 0; i < line->count(); ++i)
            if (QSpacerItem *gap = line->itemAt(i)->spacerItem()) m_gaps.append({ gap, gap->sizeHint().width() });
    for (const auto &[gap, width] : std::as_const(m_gaps))
        gap->changeSize(compact ? 0 : width, 0, QSizePolicy::Fixed, QSizePolicy::Minimum);
    line->setContentsMargins(compact ? 4 : 12, 0, compact ? 4 : 12, 0);
    line->setSpacing(compact ? 0 : 2);
    bar->setFixedHeight(compact || m_low ? kTopHeight : 56);
    auto *tools = qobject_cast<QBoxLayout *>(m_window->leftSidebar()->layout());

    if (compact) {
        m_tabsIndex = line->indexOf(m_tabs);
        line->removeWidget(m_tabs);
        line->removeWidget(m_logo);
        tabsLine->addWidget(m_logo);
        tabsLine->addWidget(m_tabs, 1);
        tools->removeWidget(m_gear);
        tools->removeWidget(m_search);
        tabsLine->addWidget(m_search);
        tabsLine->addWidget(m_gear);
        m_root->insertWidget(0, m_tabsRow);
        m_tabsRow->show();
    } else {
        m_tabsRow->hide();
        if (m_tabsIndex < 0) {
            if (tools->indexOf(m_search) < 0) tools->insertWidget(tools->indexOf(m_gear), m_search);
            return;
        }
        m_root->removeWidget(m_tabsRow);
        tabsLine->removeWidget(m_tabs);
        tabsLine->removeWidget(m_logo);
        tabsLine->removeWidget(m_search);
        tabsLine->removeWidget(m_gear);
        tools->addWidget(m_search);
        tools->addWidget(m_gear);
        line->insertWidget(0, m_logo);
        line->insertWidget(m_tabsIndex, m_tabs, 1);
        m_tabsIndex = -1;
    }
    m_logo->show();
    m_tabs->show();
    m_gear->show();
}

// The page number moves from the bar at the bottom between the buttons at the top.
void AdaptiveLayout::arrangePages(bool up)
{
    auto *below = qobject_cast<QHBoxLayout *>(m_window->statusBar()->layout());
    auto *above = qobject_cast<QHBoxLayout *>(m_window->topToolbar()->layout());
    m_window->statusBar()->setVisible(!up);
    // Beside the tabs they keep what is left, in a row of their own the number is centred.
    const auto space = [&]() {
        for (int at : { above->indexOf(m_pageParts.at(1).first) - 1, above->indexOf(m_pageParts.at(2).first) + 1 }) {
            above->itemAt(at)->spacerItem()->changeSize(m_low ? 12 : 0, 0,
                m_low ? QSizePolicy::Fixed : QSizePolicy::Expanding, QSizePolicy::Minimum);
            above->setStretch(at, m_low ? 0 : 1);
        }
        above->invalidate();
    };
    if (up == !m_pageParts.isEmpty()) {
        if (up) space();
        return;
    }
    // The button that folds the modes away stays behind in the hidden bar.
    QWidget *modes = m_modes->bar();
    if (up) m_modesOff = modes->isHidden();
    modes->setVisible(up || !m_modesOff);
    if (up) {
        QWidget *info = below->itemAt(0)->widget();
        QWidget *page = m_window->statusBar()->findChild<QLineEdit *>(QStringLiteral("PageInput"));
        QWidget *total = m_window->statusBar()->findChild<QLabel *>(QStringLiteral("PageTotalLabel"));
        m_pageParts = { { info, 0 }, { page, below->indexOf(page) }, { total, below->indexOf(total) } };
        info->setMinimumWidth(0);
        info->setMaximumWidth(QWIDGETSIZE_MAX);
        for (const auto &part : std::as_const(m_pageParts)) below->removeWidget(part.first);
        int at = 0;
        for (IconButton *button : barButtons())
            if (button->iconName() == QLatin1String("redo-2")) at = above->indexOf(button) + 1;
        above->insertStretch(at++, 1);
        above->insertWidget(at++, page);
        above->insertSpacing(at++, 5);
        above->insertWidget(at++, total);
        above->insertStretch(at++, 1);
        above->insertWidget(at, info);
        space();
    } else {
        const int at = above->indexOf(m_pageParts.at(1).first) - 1;
        for (const auto &part : std::as_const(m_pageParts)) above->removeWidget(part.first);
        for (int i = 0; i < 3; ++i) delete above->takeAt(at);
        for (const auto &part : std::as_const(m_pageParts)) below->insertWidget(part.second, part.first);
        m_pageParts.clear();
    }
    for (QPushButton *badge : std::as_const(m_badges)) {
        badge->setStyleSheet(up ? QStringLiteral("padding: 0;") : QString());
        badge->setMinimumWidth(up ? kBadge : 0);
        badge->setMaximumWidth(up ? kBadge : QWIDGETSIZE_MAX);
        badge->setFixedHeight(up ? 40 : 32);
    }
    m_window->statusBar()->refreshTheme();
}

void AdaptiveLayout::sizeButtons()
{
    const QList<IconButton *> top = barButtons();
    int shown = 0;
    for (const IconButton *button : top) shown += button->iconName().startsWith(QLatin1String("zoom-")) ? 0 : 1;
    int room = m_window->width() - 90;
    for (const QPushButton *badge : std::as_const(m_badges)) room -= badge->isHidden() ? 0 : kBadge;
    const int width = m_compact ? qBound(kLeastButton, room / qMax(1, shown), kMostButton) : kButton;
    for (IconButton *button : top)
        button->setFixedSize(width, m_compact ? kTopHeight - 8 : kButton);
    for (IconButton *button : { m_search, m_gear })
        button->setFixedSize(m_compact ? 40 : kButton, m_compact ? 40 : kButton);

    // All tools beside each other, or a comfortable size and a row that slides.
    int tools = 0;
    const QList<IconButton *> all = m_tools->bar()->findChildren<IconButton *>();
    for (const IconButton *button : all) tools += button->isHidden() ? 0 : 1;
    const int share = (m_window->width() - 8) / qMax(1, tools);
    const int pitch = share < kLeastPitch ? kToolPitch : qMin(share, kMostPitch);
    for (IconButton *button : all)
        button->setFixedSize(m_compact ? pitch - 2 : kButton, m_compact ? kToolsHeight - 10 : kButton);
}

void AdaptiveLayout::arrangeTools(bool compact)
{
    m_root->removeWidget(m_tools);
    m_row->removeWidget(m_tools);
    auto *outer = qobject_cast<QBoxLayout *>(m_tools->bar()->layout());
    const auto direction = compact ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom;
    outer->setDirection(direction);
    outer->setContentsMargins(compact ? QMargins(8, 5, 8, 5) : QMargins(8, 12, 8, 12));
    for (int i = 0; i < outer->count(); ++i)
        if (auto *inner = qobject_cast<QBoxLayout *>(outer->itemAt(i)->layout()))
            inner->setDirection(direction);
    if (compact) {
        m_tools->setAlong(Qt::Horizontal, kToolsHeight);
    } else {
        m_tools->setAlong(Qt::Vertical, kToolsWidth);
        m_row->insertWidget(0, m_tools);
    }
}

void AdaptiveLayout::arrangeModes(bool compact)
{
    m_root->removeWidget(m_modes);
    m_row->removeWidget(m_modes);
    auto *line = qobject_cast<QBoxLayout *>(m_modes->bar()->layout());
    line->setDirection(compact ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    line->setContentsMargins(compact ? QMargins(2, 6, 2, 4) : m_low ? QMargins(8, 4, 8, 4) : QMargins(8, 16, 8, 16));
    line->setSpacing(compact || m_low ? 0 : 4);
    if (compact) {
        m_modes->setAlong(Qt::Horizontal, kModesHeight);
    } else {
        m_modes->setAlong(Qt::Vertical, RightSidebar::kWidth);
        m_row->addWidget(m_modes);
        m_modes->setVisible(!m_modes->bar()->isHidden());
        m_tools->show();
    }
}

void AdaptiveLayout::sizeModes()
{
    const QList<QToolButton *> buttons = m_modes->bar()->findChildren<QToolButton *>();
    if (buttons.isEmpty()) return;
    // On its side a phone shows all of them below each other, as tight as it takes.
    const int margins = m_modes->bar()->layout()->contentsMargins().top() * 2;
    const int below = (m_window->height() - kTopHeight - margins) / int(buttons.size());
    const int tall = !m_low ? 80 : qBound(kLeastMode, below, kLowMode);
    QFont font = m_window->font();
    if (m_compact || tall < kLowMode) font.setPixelSize(10);
    // Long words get more of the row than short ones.
    const QFontMetrics words(font);
    int spare = m_window->width() - 4;
    for (const QToolButton *button : buttons) spare -= words.horizontalAdvance(button->text()) + kWordRoom;
    const int extra = qMax(0, spare) / int(buttons.size());
    for (QToolButton *button : buttons) {
        button->setFont(font);
        button->setFixedSize(m_compact ? QSize(words.horizontalAdvance(button->text()) + kWordRoom + extra,
                                               kModesHeight - 10)
                                       : QSize(RightSidebar::kWidth - 16, tall));
    }
}

void AdaptiveLayout::sizeStatusBar()
{
    // The groups left and right are equally wide to keep the page number centred.
    const int side = qBound(40, (m_window->width() - 220) / 2, kStatusSide);
    for (QWidget *group : m_window->statusBar()->findChildren<QWidget *>(
             QString(), Qt::FindDirectChildrenOnly))
        if (group->metaObject() == &QWidget::staticMetaObject) group->setFixedWidth(side);
}

void AdaptiveLayout::sizeStart(StartPage *start)
{
    // Both rails and the margins of the canvas take their part on the desktop.
    const int taken = m_compact ? 32 : kToolsWidth + RightSidebar::kWidth + 90;
    start->setFixedWidth(qMin(kStartWidth, m_window->width() - taken));
}

void AdaptiveLayout::sizePanel(QWidget *panel)
{
    if (!m_compact) {
        panel->setMinimumHeight(0);
        panel->setMaximumHeight(QWIDGETSIZE_MAX);
        return;
    }
    panel->setMinimumWidth(0);
    panel->setMaximumWidth(QWIDGETSIZE_MAX);
    int height = (m_window->height() - m_root->contentsMargins().bottom()) * 2 / 5;
    // One with little in it leaves the rest to the page.
    if (QLayout *all = panel->layout(); all && all->count() == 1)
        if (auto *area = qobject_cast<QScrollArea *>(all->itemAt(0)->widget()); area && area->widget())
            height = qMin(height, area->widget()->sizeHint().height() + 2);
    panel->setFixedHeight(height);
}

void AdaptiveLayout::styleBars()
{
    if (m_styling) return;
    m_styling = true;
    m_search->setIconName(QStringLiteral("search"), Theme::IconMuted);
    m_search->setToolTip(QCoreApplication::translate("FindController", "Find in document"));
    m_present->setIconName(QStringLiteral("presentation"), Theme::IconNormal);
    m_present->setToolTip(QCoreApplication::translate("PresentationWindow", "Presentation"));
    // On a phone the rails lie below the page, so their line moves to the top edge.
    const QString line = Theme::DarkMode ? QStringLiteral("#484848") : QStringLiteral("#E5E7EB");
    const QString rule = QStringLiteral("#%1 { border: none; border-top: 1px solid %2; }");
    for (const BarScroller *scroller : { m_tools, m_modes })
        scroller->bar()->setStyleSheet(m_compact ? rule.arg(scroller->bar()->objectName(), line)
                                                 : QString());
    for (QWidget *panel : std::as_const(m_panels))
        panel->setStyleSheet(m_compact && !panel->objectName().isEmpty() ? rule.arg(panel->objectName(), line)
                                                                         : QString());
    m_sheets->refreshTheme();
    Mobile::paintSurroundings();
    m_styling = false;
}

void AdaptiveLayout::followKeyboard()
{
    // Android lays the keyboard over the window instead of making it smaller, and
    // gives its place in pixels.
    const QInputMethod *input = QGuiApplication::inputMethod();
    const QRectF keys = input->isVisible() ? input->keyboardRectangle() : QRectF();
    const QWidget *central = m_window->centralWidget();
    const int bottom = central->mapTo(m_window, QPoint(0, central->height())).y();
    const int covered = keys.isEmpty() ? 0
        : qMax(0, bottom - qRound(keys.top() / m_window->devicePixelRatio()));

    // While typing the page needs the room more than the bars around it.
    const bool typing  = input->isVisible();
    const bool crowded = covered > 0 && bottom - covered < kCrowdedBelow;
    const auto typedInto = [this](const QWidget *bar) { return bar->isAncestorOf(m_window->focusWidget()); };
    QWidget *top = m_window->topToolbar(), *status = m_window->statusBar();
    m_shelf->setVisible(m_compact && !typing);
    top->setVisible(!crowded || typedInto(top));
    status->setVisible(!m_compact && !m_low && (!crowded || typedInto(status)));

    m_root->setContentsMargins(0, 0, 0, covered);
    m_bookmarks->setCovered(covered);
    m_sheets->setCovered(covered);
    for (QWidget *panel : std::as_const(m_panels))
        if (!panel->isHidden()) sizePanel(panel);
}

void AdaptiveLayout::takeView(DocumentView *view)
{
    auto *touch = new DocumentTouch(view);
    m_sheets->take(view);
    connect(touch, &DocumentTouch::slid, this, [this, view](int by) { slid(view, by); });
    connect(touch, &DocumentTouch::tapped, m_shelf, [this]() { m_shelf->setOpen(true); });
    connect(view, &DocumentView::viewModeChanged, m_shelf, [this]() { m_shelf->setOpen(true); });
    if (auto *start = view->findChild<StartPage *>()) {
        sizeStart(start);
        // Nothing can be dropped here, so the sign itself opens a document.
        for (QLabel *sign : start->findChildren<QLabel *>(QString(), Qt::FindDirectChildrenOnly)) {
            const bool title = sign->objectName() == QLatin1String("StartTitle");
            if (!title && sign->pixmap().isNull()) continue;
            sign->setProperty("opens", true);
            sign->setCursor(Qt::PointingHandCursor);
            sign->installEventFilter(this);
        }
    }
    setUpView(view);
    connect(view, &QObject::destroyed, this, [this, view]() { m_fitted.remove(view); });
    connect(view, &DocumentView::fileOpened, this, [this, view]() {
        QTimer::singleShot(0, view, [this, view]() { fitPage(view); });
    });
}

// Reading on slips the bars below out of the way, going back brings them in again.
void AdaptiveLayout::slid(DocumentView *view, int by)
{
    const QString tool = view->activeToolId();
    const bool reading = tool.isEmpty() || tool == QLatin1String("select") || tool == QLatin1String("pan");
    if (!m_compact || !reading) return;
    if ((by > 0) != (m_way > 0)) m_way = 0;
    m_way += by;
    const QScrollBar *bar = view->verticalScrollBar();
    if (bar->value() == 0 || m_way < -kShowAfter)
        m_shelf->setOpen(true);
    else if (m_way > kHideAfter && bar->maximum() > view->viewport()->height() / 2)
        m_shelf->setOpen(false);
}

void AdaptiveLayout::fitPage(DocumentView *view)
{
    if (view->pageCount() == 0) return;
    QScrollBar *bar = view->verticalScrollBar();
    const bool atTop = bar->value() == 0;
    view->setZoom(PageFit::zoom(view));
    m_fitted.insert(view, view->zoomPercent());
    // The zoom puts its own place in again a moment later.
    if (atTop) QTimer::singleShot(0, bar, [bar]() { bar->setValue(0); });
}
