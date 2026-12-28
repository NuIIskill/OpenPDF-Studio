#include "ui/bars/TopToolbar.hpp"
#include "ui/bars/DocTabBar.hpp"
#ifndef OPENPDF_MOBILE
#include "ui/bars/HeldClick.hpp"
#include "ui/bars/HeldStep.hpp"
#endif
#include "ui/widgets/IconButton.hpp"
#include "ui/theme/Theme.hpp"
#ifdef OPENPDF_MOBILE
#  include "Feel.hpp"
#  include "Logo.hpp"
#endif

#include <QHBoxLayout>
#include <QLabel>
#include <QFrame>
#include <QTimer>

TopToolbar::TopToolbar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("TopToolbar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(56);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    buildLayout();
}

void TopToolbar::setFileName(const QString &name)
{
    setTabLabel(m_tabs->currentIndex(), name);
}

void TopToolbar::setZoom(int percent)
{
    m_zoomLabel->setText(QStringLiteral("%1 %").arg(percent));
}

void TopToolbar::setViewMode(bool gridView)
{
    m_viewSingleBtn->setChecked(!gridView);
    m_viewGridBtn->setChecked(gridView);
}

void TopToolbar::setUndoRedoAvailable(bool canUndo, bool canRedo)
{
    m_undoBtn->setEnabled(canUndo);
    m_redoBtn->setEnabled(canRedo);
}

#ifndef OPENPDF_MOBILE
void TopToolbar::actOnHold(const std::function<DocumentView *()> &view, std::function<void()> saveAs)
{
    new HeldStep(m_undoBtn, false, view);
    new HeldStep(m_redoBtn, true, view);
    new HeldClick(m_saveBtn, std::move(saveAs));
}
#endif

void TopToolbar::flashSaved()
{
    m_saveBtn->setIconName(QStringLiteral("save"), Theme::Success);
    m_saveFlash->start();
#ifdef OPENPDF_MOBILE
    Feel::pulse(Feel::Done);
#endif
}

void TopToolbar::refreshTheme()
{
    const QColor nc = Theme::IconNormal;
    for (IconButton *btn : { m_saveBtn, m_printBtn, m_undoBtn, m_redoBtn,
                              m_zoomOutBtn, m_zoomInBtn, m_viewSingleBtn, m_viewGridBtn })
        btn->setIconName(btn->iconName(), nc);
    m_tabs->refreshTheme();
}

void TopToolbar::retranslateUi()
{
    m_saveBtn->setToolTip(tr("Save"));
    m_printBtn->setToolTip(tr("Print"));
    m_undoBtn->setToolTip(tr("Undo"));
    m_redoBtn->setToolTip(tr("Redo"));
    m_zoomOutBtn->setToolTip(tr("Zoom Out"));
    m_zoomInBtn->setToolTip(tr("Zoom In"));
    m_viewSingleBtn->setToolTip(tr("Single Page"));
    m_viewGridBtn->setToolTip(tr("Grid View"));

    for (int i = 0; i < m_tabs->count(); ++i)
        if (m_tabs->isPlaceholder(i)) m_tabs->setTabText(i, tr("No Document"), true);
}

void TopToolbar::insertTab(int index, const QString &label)
{
    m_tabs->insertTab(index, label.isEmpty() ? tr("No Document") : label, label.isEmpty());
}

void TopToolbar::removeTab(int index)
{
    m_tabs->removeTab(index);
}

void TopToolbar::setTabLabel(int index, const QString &label)
{
    m_tabs->setTabText(index, label.isEmpty() ? tr("No Document") : label, label.isEmpty());
}

void TopToolbar::setCurrentTab(int index)
{
    m_tabs->setCurrentIndex(index);
}

int TopToolbar::currentTab() const
{
    return m_tabs->currentIndex();
}

int TopToolbar::tabCount() const
{
    return m_tabs->count();
}

void TopToolbar::setTabPreview(std::function<QPixmap(int)> source)
{
    m_tabs->setPreviewSource(std::move(source));
}

bool TopToolbar::takeTabDrag(QDropEvent *event, bool dropped)
{
    return m_tabs->takeFromWindow(event, dropped);
}

void TopToolbar::clearTabDrag()
{
    m_tabs->clearInsertMark();
}

void TopToolbar::addFileButtons(QHBoxLayout *layout)
{
    m_saveBtn = new IconButton(this);
    m_saveBtn->setIconName(QStringLiteral("save"));
    m_saveBtn->setToolTip(tr("Save"));
    connect(m_saveBtn, &QPushButton::clicked, this, &TopToolbar::saveRequested);
    m_saveFlash = new QTimer(this);
    m_saveFlash->setSingleShot(true);
    m_saveFlash->setInterval(1800);
    connect(m_saveFlash, &QTimer::timeout, this, [this] {
        m_saveBtn->setIconName(QStringLiteral("save"), Theme::IconNormal);
    });
    layout->addWidget(m_saveBtn);

    m_printBtn = new IconButton(this);
    m_printBtn->setIconName(QStringLiteral("printer"));
    m_printBtn->setToolTip(tr("Print"));
    connect(m_printBtn, &QPushButton::clicked, this, &TopToolbar::printRequested);
    layout->addWidget(m_printBtn);
}

void TopToolbar::addHistoryButtons(QHBoxLayout *layout)
{
    m_undoBtn = new IconButton(this);
    m_undoBtn->setIconName(QStringLiteral("undo-2"));
    m_undoBtn->setToolTip(tr("Undo"));
    connect(m_undoBtn, &QPushButton::clicked, this, &TopToolbar::undoRequested);
    layout->addWidget(m_undoBtn);

    m_redoBtn = new IconButton(this);
    m_redoBtn->setIconName(QStringLiteral("redo-2"));
    m_redoBtn->setToolTip(tr("Redo"));
    connect(m_redoBtn, &QPushButton::clicked, this, &TopToolbar::redoRequested);
    layout->addWidget(m_redoBtn);
    setUndoRedoAvailable(false, false);
}

void TopToolbar::addZoomButtons(QHBoxLayout *layout)
{
    m_zoomOutBtn = new IconButton(this);
    m_zoomOutBtn->setIconName(QStringLiteral("zoom-out"));
    m_zoomOutBtn->setToolTip(tr("Zoom Out"));
    connect(m_zoomOutBtn, &QPushButton::clicked, this, &TopToolbar::zoomOutRequested);
    layout->addWidget(m_zoomOutBtn);

    m_zoomLabel = new QLabel(QStringLiteral("100 %"), this);
    m_zoomLabel->setObjectName(QStringLiteral("ZoomLabel"));
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    m_zoomLabel->setMinimumWidth(52);
    layout->addWidget(m_zoomLabel);

    m_zoomInBtn = new IconButton(this);
    m_zoomInBtn->setIconName(QStringLiteral("zoom-in"));
    m_zoomInBtn->setToolTip(tr("Zoom In"));
    connect(m_zoomInBtn, &QPushButton::clicked, this, &TopToolbar::zoomInRequested);
    layout->addWidget(m_zoomInBtn);
}

void TopToolbar::addViewButtons(QHBoxLayout *layout)
{
    m_viewSingleBtn = new IconButton(this);
    m_viewSingleBtn->setIconName(QStringLiteral("square"));
    m_viewSingleBtn->setToolTip(tr("Single Page"));
    m_viewSingleBtn->setCheckable(true);
    m_viewSingleBtn->setChecked(true);
    connect(m_viewSingleBtn, &QPushButton::clicked, this, [this]() {
        m_viewSingleBtn->setChecked(true);
        m_viewGridBtn->setChecked(false);
        Q_EMIT viewModeChanged(false);
    });
    layout->addWidget(m_viewSingleBtn);

    m_viewGridBtn = new IconButton(this);
    m_viewGridBtn->setIconName(QStringLiteral("layout-grid"));
    m_viewGridBtn->setToolTip(tr("Grid View"));
    m_viewGridBtn->setCheckable(true);
    connect(m_viewGridBtn, &QPushButton::clicked, this, [this]() {
        m_viewGridBtn->setChecked(true);
        m_viewSingleBtn->setChecked(false);
        Q_EMIT viewModeChanged(true);
    });
    layout->addWidget(m_viewGridBtn);
}

void TopToolbar::buildLayout()
{
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(12, 0, 12, 0);
    layout->setSpacing(2);

#ifdef OPENPDF_MOBILE
    auto *logo = new Logo(this);
#else
    auto *logo = new QLabel(this);
#endif
    logo->setObjectName(QStringLiteral("AppLogo"));
    logo->setFixedSize(32, 32);
    logo->setPixmap(Theme::renderSvg(QStringLiteral("openpdf-studio"), Qt::white, 32,
                                     logo->devicePixelRatioF()));
    layout->addWidget(logo);
    layout->addSpacing(6);

    auto *appName = new QLabel(QStringLiteral("OpenPDF Studio"), this);
    appName->setObjectName(QStringLiteral("AppNameLabel"));
    layout->addWidget(appName);

    layout->addSpacing(4);
    layout->addWidget(makeSeparator());
    layout->addSpacing(8);

    m_tabs = new DocTabBar(this);
    connect(m_tabs, &DocTabBar::tabActivated,       this, &TopToolbar::tabActivated);
    connect(m_tabs, &DocTabBar::placeholderClicked, this, &TopToolbar::openFileRequested);
    connect(m_tabs, &DocTabBar::closeRequested,     this, &TopToolbar::tabCloseRequested);
    connect(m_tabs, &DocTabBar::newTabRequested,    this, &TopToolbar::newTabRequested);
    connect(m_tabs, &DocTabBar::tabMoved,           this, &TopToolbar::tabMoved);
    connect(m_tabs, &DocTabBar::tabSent,            this, &TopToolbar::tabSent);
    connect(m_tabs, &DocTabBar::tabPulledOut,       this, &TopToolbar::tabPulledOut);
    layout->addWidget(m_tabs, 1);

    layout->addSpacing(4);
    layout->addWidget(makeSeparator());
    layout->addSpacing(4);

    addFileButtons(layout);

    layout->addSpacing(2);
    layout->addWidget(makeSeparator());
    layout->addSpacing(2);

    addHistoryButtons(layout);

    layout->addSpacing(2);
    layout->addWidget(makeSeparator());
    layout->addSpacing(2);

    addZoomButtons(layout);

    layout->addSpacing(2);
    layout->addWidget(makeSeparator());
    layout->addSpacing(2);

    addViewButtons(layout);

}

QWidget *TopToolbar::makeSeparator()
{
    auto *sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("ToolbarSeparator"));
    sep->setFrameShape(QFrame::NoFrame);
    sep->setFixedWidth(1);
    sep->setFixedHeight(22);
    return sep;
}
