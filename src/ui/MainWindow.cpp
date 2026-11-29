#include "ui/MainWindow.hpp"

#include "ui/PresentationWindow.hpp"
#include "ui/DocumentView.hpp"
#include "ui/bookmarks/BookmarkPanel.hpp"
#include "ui/notes/NoteColorRow.hpp"
#include "ui/notes/NoteLayer.hpp"
#include "ui/notes/NotesPanel.hpp"
#include "ui/forms/FormFieldPanel.hpp"
#include "ui/redact/RedactionPanel.hpp"
#include "ui/open/StartPage.hpp"
#include "ui/bars/TopToolbar.hpp"
#include "ui/bars/FormatBar.hpp"
#include "ui/draw/DrawBar.hpp"
#include "ui/bars/StatusBar.hpp"
#include "ui/SaveIndicator.hpp"
#include "ui/ShellFileDrop.hpp"
#include "ui/panels/LeftSidebar.hpp"
#include "ui/panels/ToolPanels.hpp"
#include "ui/panels/RightSidebar.hpp"
#include "ui/panels/TextPropertiesPanel.hpp"
#include "ui/settings/SettingsPanel.hpp"
#include "ui/organizer/PageAppend.hpp"
#include "ui/organizer/PdfOrganizerDialog.hpp"
#include "ui/export/ExportDialog.hpp"
#include "ui/export/Exporting.hpp"
#include "ui/export/Printing.hpp"
#include "ui/history/HistoryDialog.hpp"
#include "ui/import/Importing.hpp"
#include "ui/info/InfoCenter.hpp"
#include "ui/protect/PermissionGate.hpp"
#include "ui/protect/ProtectDialog.hpp"
#include "ui/sign/DigitalSigning.hpp"
#include "ui/sign/SignDialog.hpp"
#include "ui/session/SessionRecovery.hpp"
#include "ui/view/DocumentInfoLoader.hpp"
#include "engine/historymanager/DocumentHistory.hpp"
#include "engine/import/DocumentImport.hpp"
#include "ui/theme/Theme.hpp"
#include "app/AppSettings.hpp"
#include "app/DefaultPdfApp.hpp"
#include "app/SessionStore.hpp"
#include "app/UpdateChecker.hpp"
#include "drm/LicenseNotice.hpp"

#include <QApplication>
#include <QDesktopServices>
#include <QUrl>
#include <QDebug>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QCloseEvent>
#include <QKeySequence>
#include <QShortcut>

#include <functional>

MainWindow::MainWindow(AppSettings *settings, QWidget *parent)
    : QMainWindow(parent)
    , m_appSettings(settings)
{
    setWindowTitle(QStringLiteral("OpenPDF Studio"));
    setMinimumSize(1280, 800);
    m_recovery = new SessionRecovery(this);
    buildUi();
    connectSignals();
    applyPanelLayout();

    ShellFileDrop::enable(this, [this](const QStringList &paths) {
        for (const QString &path : paths)
            if (DocumentImport::isPdf(path) || DocumentImport::isSupported(path)) {
                openPath(path);
                return;
            }
    });

    QTimer::singleShot(0, this, &MainWindow::showLicenseNotices);
    QTimer::singleShot(0, this, &MainWindow::checkForUpdates);
}

SettingsPanel *MainWindow::openSettings()
{
    auto *panel = new SettingsPanel(m_appSettings, this);
    connect(panel, &SettingsPanel::themeChangeRequested,    this, &MainWindow::applyTheme);
    connect(panel, &SettingsPanel::languageChangeRequested, this, &MainWindow::applyLanguage);
    connect(panel, &SettingsPanel::shortcutsChanged,        this, &MainWindow::loadShortcuts);
    connect(panel, &SettingsPanel::zoomSettingsChanged,     this, &MainWindow::loadZoomSettings);
    connect(panel, &SettingsPanel::hintAnimationsChanged,   this, &MainWindow::loadHintAnimations);
    connect(panel, &SettingsPanel::panelLayoutSettingChanged,
            this, &MainWindow::savePanelLayout);
    connect(panel, &SettingsPanel::signatureTrustChanged, this, [this]() {
        for (DocumentView *dv : std::as_const(m_docViews))
            dv->documentInfo()->reverifySignatures();
    });
    panel->open();
    return panel;
}

void MainWindow::openAddOns()
{
    openSettings()->showAddOnsPage();
}

void MainWindow::showLicenseNotices()
{
    LicenseNotice::askUsageIfUnknown(this, [this]() { offerDefaultPdfApp(); });
    LicenseNotice::showExpiryReminderIfDue(this, [this]() {
        openSettings()->showLicensePage();
    });
}

void MainWindow::offerDefaultPdfApp()
{
    static const QString kNotice = QStringLiteral("defaultPdfApp");
    if (m_appSettings->noticeHidden(kNotice))
        return;

    DefaultPdfApp::query(this, [this](DefaultPdfApp::State state) {
        if (state == DefaultPdfApp::State::Unknown)
            return;
        if (state == DefaultPdfApp::State::Default) {
            m_appSettings->setNoticeHidden(kNotice, true);
            return;
        }

        auto *box = new QMessageBox(this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setIcon(QMessageBox::Question);
        box->setWindowTitle(tr("Default PDF Application"));
        box->setText(tr("OpenPDF Studio is not your default application for PDF files. "
                        "Would you like to make it the default?"));
        if (DefaultPdfApp::needsSystemSettings())
            box->setInformativeText(tr("Windows then opens its settings for default apps, "
                                       "where you choose OpenPDF Studio for PDF files."));
        QPushButton *makeBtn = box->addButton(tr("Make Default"), QMessageBox::AcceptRole);
        box->addButton(tr("No"), QMessageBox::RejectRole);
        box->setDefaultButton(makeBtn);
        connect(box, &QMessageBox::finished, this, [this, box, makeBtn]() {
            if (!box->clickedButton())
                return;
            m_appSettings->setNoticeHidden(kNotice, true);
            if (box->clickedButton() == makeBtn && !DefaultPdfApp::makeDefault())
                QMessageBox::warning(this, tr("Default PDF Application"),
                                     tr("OpenPDF Studio could not be made the default "
                                        "application for PDF files."));
        });
        box->open();
    });
}

void MainWindow::checkForUpdates()
{
    if (!m_updateChecker) {
        m_updateChecker = new UpdateChecker(m_appSettings, this);
        connect(m_updateChecker, &UpdateChecker::finished, this,
                [this](const UpdateCheckResult &result) {

            if (!result.ok || !result.updateAvailable)
                return;

            auto *box = new QMessageBox(this);
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setIcon(QMessageBox::Information);
            box->setWindowTitle(tr("Update available"));
            box->setText(tr("OpenPDF Studio %1 is available.").arg(result.latest));
            box->setInformativeText(tr("You are running %1.").arg(result.current));
            QPushButton *openBtn = box->addButton(tr("Open download page"),
                                                  QMessageBox::AcceptRole);
            box->addButton(tr("Later"), QMessageBox::RejectRole);
            box->setDefaultButton(openBtn);
            connect(box, &QMessageBox::finished, box, [box, openBtn]() {
                if (box->clickedButton() == openBtn)
                    QDesktopServices::openUrl(UpdateChecker::downloadPageUrl());
            });

            box->open();
        });
    }
    m_updateChecker->checkIfDue();
}

void MainWindow::buildUi()
{
    auto *central = new QWidget(this);
    setCentralWidget(central);

    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_topToolbar = new TopToolbar(central);
    root->addWidget(m_topToolbar);

    m_formatBar = new FormatBar(central);
    m_formatBar->hide();
    root->addWidget(m_formatBar);

    m_drawBar = new DrawBar(central);
    m_drawBar->hide();
    root->addWidget(m_drawBar);

    m_splitter = new QSplitter(Qt::Horizontal, central);
    m_splitter->setHandleWidth(1);
    m_splitter->setChildrenCollapsible(false);
    m_leftSidebar = new LeftSidebar(m_appSettings, m_splitter);
    m_bookmarkPanel = new BookmarkPanel(m_splitter);
    m_bookmarkPanel->hide();
    m_docStack    = new QStackedWidget(m_splitter);
    m_splitter->addWidget(m_leftSidebar);
    m_splitter->addWidget(m_bookmarkPanel);
    m_splitter->addWidget(m_docStack);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 0);
    m_splitter->setStretchFactor(2, 1);

    m_textPanel    = new TextPropertiesPanel(central);
    m_notesPanel   = new NotesPanel(central);
    m_notesPanel->setDocumentAvailable(false);
    {
        // Twelve places, empty ones kept as empty names; colors kept separately
        // by an earlier version fill free places once.
        const QStringList stored = m_appSettings->notePalette();
        QList<QColor> palette;
        for (const QString &name : stored) palette << QColor(name);
        if (stored.isEmpty()) palette = NoteColorRow::defaultPalette();
        while (palette.size() < NoteColorRow::MaxColors) palette << QColor();
        const QStringList earlier = m_appSettings->noteColors();
        for (const QString &name : earlier) {
            const QColor color(name);
            const int free = int(palette.indexOf(QColor()));
            if (color.isValid() && !palette.contains(color) && free >= 0) palette[free] = color;
        }
        if (!earlier.isEmpty()) {
            QStringList names;
            for (const QColor &color : std::as_const(palette))
                names << (color.isValid() ? color.name() : QString());
            m_appSettings->setNotePalette(names);
            m_appSettings->setNoteColors({});
        }
        m_notesPanel->setPalette(palette);
    }
    m_rightSidebar = new RightSidebar(central);
    m_textPanel->setFixedWidth(0);
    m_textPanel->hide();
    m_notesPanel->setFixedWidth(0);
    m_notesPanel->hide();

    auto *row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    row->addWidget(m_splitter,     1);
    row->addWidget(m_textPanel,    0);
    row->addWidget(m_notesPanel,   0);
    m_toolPanels.insert(QStringLiteral("comment"), { m_notesPanel, 356 });

    auto *redactionPanel = new RedactionPanel(central);
    redactionPanel->setFixedWidth(0);
    redactionPanel->hide();
    row->addWidget(redactionPanel, 0);
    m_toolPanels.insert(QStringLiteral("redact"), { redactionPanel, RedactionPanel::kWidth });
    connect(redactionPanel, &RedactionPanel::closeRequested, this, [this]() {
        onToolSelected(QStringLiteral("select"));
    });

    m_formPanel = new FormFieldPanel(central);
    m_formPanel->setDocumentAvailable(false);
    m_formPanel->setFixedWidth(0);
    m_formPanel->hide();
    row->addWidget(m_formPanel, 0);
    m_toolPanels.insert(QStringLiteral("form"), { m_formPanel, FormFieldPanel::kWidth });
    connect(m_formPanel, &FormFieldPanel::closeRequested, this, [this]() {
        onToolSelected(QStringLiteral("select"));
    });
    connect(m_formPanel, &FormFieldPanel::kindHintSeen, this, [this]() {
        m_appSettings->setFormKindHintSeen(true);
    });
    loadHintAnimations();

    for (const ToolPanels::Panel &def : ToolPanels::all()) {
        QWidget *panel = def.create(central);
        if (!panel) continue;
        panel->setFixedWidth(0);
        panel->hide();
        row->addWidget(panel, 0);
        m_toolPanels.insert(def.toolId, { panel, def.width });
    }

    row->addWidget(m_rightSidebar, 0);
    root->addLayout(row, 1);

    m_statusBar = new StatusBar(central);
    root->addWidget(m_statusBar);

    m_saveIndicator = new SaveIndicator(m_docStack);

    addDocView();
}

void MainWindow::connectSignals()
{
    connectBars();
    connectPanels();
    connectEditBars();
    setupShortcuts();
    loadZoomSettings();
}

void MainWindow::connectBars()
{
    connect(m_topToolbar, &TopToolbar::newTabRequested,       this, &MainWindow::onNewTab);
    connect(m_topToolbar, &TopToolbar::tabActivated,          this, &MainWindow::onTabActivated);
    connect(m_topToolbar, &TopToolbar::tabCloseRequested,     this, &MainWindow::onTabCloseRequested);
    connect(m_topToolbar, &TopToolbar::tabMoved, this,
            [this](int from, int to) { m_docViews.move(from, to); });
    connect(m_topToolbar, &TopToolbar::openFileRequested,     this, [this]() { onOpenFile(); });
    connect(m_topToolbar, &TopToolbar::saveRequested,         this, &MainWindow::onSave);
    connect(m_topToolbar, &TopToolbar::printRequested,        this, &MainWindow::onPrint);
    connect(m_topToolbar, &TopToolbar::undoRequested,         this, &MainWindow::onUndo);
    connect(m_topToolbar, &TopToolbar::redoRequested,         this, &MainWindow::onRedo);
    connect(m_topToolbar, &TopToolbar::zoomInRequested,       this, &MainWindow::onZoomIn);
    connect(m_topToolbar, &TopToolbar::zoomOutRequested,      this, &MainWindow::onZoomOut);
    connect(m_topToolbar, &TopToolbar::viewModeChanged, this, [this](bool grid) {
        if (DocumentView *dv = currentDocView())
            dv->setViewMode(grid ? DocumentView::ViewMode::Grid : DocumentView::ViewMode::Single);
    });

    connect(m_leftSidebar, &LeftSidebar::toolSelected,        this, [this](const QString &tool) {
        onToolSelected(tool);
        if (m_activeTool == QLatin1String("attach"))
            if (DocumentView *dv = currentDocView()) dv->linkSelection();
    });
    connect(m_leftSidebar, &LeftSidebar::settingsRequested, this, [this]() { openSettings(); });
    connect(m_rightSidebar, &RightSidebar::modeSelected, this, &MainWindow::onModeSelected);


    connect(m_statusBar, &StatusBar::previousPageRequested, this, [this]() {
        if (DocumentView *dv = currentDocView())
            dv->goToPage(dv->currentPage() - 1);
    });
    connect(m_statusBar, &StatusBar::nextPageRequested, this, [this]() {
        if (DocumentView *dv = currentDocView())
            dv->goToPage(dv->currentPage() + 1);
    });
    connect(m_statusBar, &StatusBar::pageRequested, this, [this](int page) {
        if (DocumentView *dv = currentDocView())
            dv->goToPage(page - 1);
    });
    connect(m_statusBar, &StatusBar::infoRequested, this, [this]() {
        InfoCenter::toggle(currentDocView(), this, m_statusBar->infoAnchor());
    });
    connect(m_statusBar, &StatusBar::signaturesRequested, this, [this]() {
        InfoCenter::toggle(currentDocView(), this, m_statusBar->infoAnchor(),
                           QStringLiteral("signatures"));
    });
    connect(m_statusBar, &StatusBar::protectionRequested, this, [this]() {
        InfoCenter::dismiss();
        onModeSelected(QStringLiteral("protect"));
    });
    connect(m_statusBar, &StatusBar::panelToggleRequested,  this, [this]() {
        setRightSidebarCollapsed(!m_rightSidebarCollapsed);

        savePanelLayout();
    });
}

void MainWindow::connectPanels()
{
    connect(m_bookmarkPanel, &BookmarkPanel::closeRequested, this, [this]() {
        onToolSelected(QStringLiteral("select"));
    });
    connect(m_bookmarkPanel, &BookmarkPanel::pageRequested, this, [this](int page) {
        if (DocumentView *dv = currentDocView()) dv->goToPage(page);
    });
    connect(m_bookmarkPanel, &BookmarkPanel::bookmarksEdited, this,
            [this](const QList<PdfBookmark> &bookmarks) {
        DocumentView *dv = currentDocView();
        if (!dv) return;
        if (PermissionGate::request(dv, PermissionGate::Action::Modify, this))
            dv->setBookmarks(bookmarks);
        else
            refreshBookmarkPanel();
    });
    connect(m_notesPanel, &NotesPanel::closeRequested, this, [this]() {
        onToolSelected(QStringLiteral("select"));
    });
    connect(m_notesPanel, &NotesPanel::placeRequested, this,
            [this](const QString &id, const QPoint &globalTopLeft) {
        if (DocumentView *dv = currentDocView())
            dv->noteLayer()->dropAt(id, {}, {}, globalTopLeft);
    });
    connect(m_notesPanel, &NotesPanel::draftDropped, this,
            [this](const QString &title, const QString &text, const QColor &color,
                   const QPoint &globalTopLeft) {
        DocumentView *dv = currentDocView();
        m_notesPanel->draftPlaced(dv && dv->noteLayer()->dropAt({}, title, text, globalTopLeft, color));
    });
    connect(m_notesPanel, &NotesPanel::colorDroppedOnPage, this,
            [this](const QColor &color, const QPoint &globalPos) {
        if (DocumentView *dv = currentDocView()) dv->noteLayer()->colorAt(globalPos, color);
    });
    const auto names = [](const QList<QColor> &colors) {
        QStringList list;
        for (const QColor &color : colors) list << (color.isValid() ? color.name() : QString());
        return list;
    };
    connect(m_notesPanel, &NotesPanel::colorHintSeen, this, [this]() {
        m_appSettings->setNoteColorHintSeen(true);
    });
    connect(m_notesPanel, &NotesPanel::draftNudgeSeen, this, [this]() {
        m_appSettings->setNoteDraftNudgeSeen(true);
    });
    connect(m_notesPanel, &NotesPanel::paletteChanged, this, [this, names](const QList<QColor> &colors) {
        m_appSettings->setNotePalette(names(colors));
    });
    connect(m_notesPanel, &NotesPanel::colorRequested, this,
            [this](const QString &id, const QColor &color) {
        if (DocumentView *dv = currentDocView()) dv->noteLayer()->setColor(id, color);
    });
    connect(m_notesPanel, &NotesPanel::dragHovered, this, [this](const QPoint &globalTopLeft) {
        if (DocumentView *dv = currentDocView()) dv->noteLayer()->previewAt(globalTopLeft);
    });
    connect(m_notesPanel, &NotesPanel::unlinkRequested, this, [this](const QString &id) {
        if (DocumentView *dv = currentDocView()) dv->noteLayer()->unlink(id);
    });
    connect(m_notesPanel, &NotesPanel::noteSelected, this, [this](const QString &id) {
        if (DocumentView *dv = currentDocView()) dv->selectNote(id);
    });
    connect(m_notesPanel, &NotesPanel::saveRequested, this,
            [this](const QString &id, const QString &title, const QString &text) {
        if (DocumentView *dv = currentDocView()) dv->updateNote(id, title, text);
    });
    connect(m_notesPanel, &NotesPanel::deleteRequested, this, [this](const QString &id) {
        if (DocumentView *dv = currentDocView()) dv->deleteNote(id);
    });
    connect(m_notesPanel, &NotesPanel::pinRequested, this,
            [this](const QString &id, bool pinned) {
        if (DocumentView *dv = currentDocView()) dv->setNotePinned(id, pinned);
    });

    connect(m_textPanel, &TextPropertiesPanel::propertiesChanged, this,
            [this](const TextBoxProperties &properties) {
        if (DocumentView *dv = currentDocView())
            dv->setTextBoxProperties(properties);
    });
}

void MainWindow::connectEditBars()
{
    connect(m_formatBar, &FormatBar::fontSizeChanged, this, [this](double pt) {
        if (DocumentView *dv = currentDocView())
            dv->setEditorFontSize(pt);
    });

    connect(m_formatBar, &FormatBar::textColorChanged, this, [this](const QColor &c) {
        if (DocumentView *dv = currentDocView())
            dv->setEditorTextColor(c);
    });

    connect(m_formatBar, &FormatBar::fontFamilyChanged, this, [this](const QString &f) {
        if (DocumentView *dv = currentDocView())
            dv->setEditorFontFamily(f);
    });
    connect(m_formatBar, &FormatBar::boldToggled, this, [this](bool on) {
        if (DocumentView *dv = currentDocView())
            dv->setEditorBold(on);
    });
    connect(m_formatBar, &FormatBar::italicToggled, this, [this](bool on) {
        if (DocumentView *dv = currentDocView())
            dv->setEditorItalic(on);
    });
    connect(m_formatBar, &FormatBar::underlineToggled, this, [this](bool on) {
        if (DocumentView *dv = currentDocView())
            dv->setEditorUnderline(on);
    });
    connect(m_formatBar, &FormatBar::alignmentChanged, this, [this](Qt::Alignment a) {
        if (DocumentView *dv = currentDocView()) dv->setEditorAlignment(a);
    });
    connect(m_formatBar, &FormatBar::listStyleChanged, this,
            [this](TextBoxProperties::ListStyle style) {
        if (DocumentView *dv = currentDocView()) dv->setEditorListStyle(style);
    });
    connect(m_formatBar, &FormatBar::indentChanged, this, [this](int delta) {
        if (DocumentView *dv = currentDocView()) dv->changeEditorIndent(delta);
    });
    connect(m_formatBar, &FormatBar::lineSpacingChanged, this, [this](double multiplier) {
        if (DocumentView *dv = currentDocView()) dv->setEditorLineSpacing(multiplier);
    });
    connect(m_formatBar, &FormatBar::advancedToggled, this, [this](bool on) {
        if (on) openTextPanel(); else closeTextPanel();
    });

    connect(m_drawBar, &DrawBar::toolChanged, this, [this](DrawTool tool) {
        if (DocumentView *dv = currentDocView()) dv->setDrawTool(tool);
    });
    connect(m_drawBar, &DrawBar::widthChanged, this, [this](qreal widthPt) {
        if (DocumentView *dv = currentDocView()) dv->setDrawWidth(widthPt);
    });
    connect(m_drawBar, &DrawBar::colorChanged, this, [this](const QColor &color) {
        if (DocumentView *dv = currentDocView()) dv->setDrawColor(color);
    });
}

void MainWindow::setupShortcuts()
{
    struct ShortcutDef { const char *key; const char *defaultSeq; std::function<void()> action; };
    const ShortcutDef shortcuts[] = {
        { "save",         "Ctrl+S",       [this]() { onSave(); } },
        { "saveas",       "Ctrl+Shift+S", [this]() { onSaveAs(); } },
        { "print",        "Ctrl+P",       [this]() { onPrint(); } },
        { "open",         "Ctrl+O",       [this]() { onOpenFile(); } },
        { "openhere",     "Ctrl+Shift+O", [this]() { onOpenFile(OpenMode::Append); } },
        { "undo",         "Ctrl+Z",       [this]() { stepHistory(false, false); } },
        { "redo",         "Ctrl+Y",       [this]() { stepHistory(true, false); } },
        { "find",         "Ctrl+F",       [this]() {
            if (DocumentView *dv = currentDocView()) dv->openFind();
        } },
        { "texttool",     "T",            [this]() { onToolSelected(QStringLiteral("text")); } },
        { "comment",      "N",            [this]() { onToolSelected(QStringLiteral("comment")); } },
        { "zoomin",       "Ctrl++",       [this]() { onZoomIn(); } },
        { "zoomout",      "Ctrl+-",       [this]() { onZoomOut(); } },
        { "presentation", "F5",           [this]() { onStartPresentation(); } },
    };
    for (const ShortcutDef &def : shortcuts) {
        auto *sc = new QShortcut(QKeySequence{}, this);
        connect(sc, &QShortcut::activated, this, def.action);
        m_shortcuts.insert(QLatin1String(def.key),
                           { sc, QKeySequence::fromString(QLatin1String(def.defaultSeq),
                                                          QKeySequence::PortableText) });
    }
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), this), &QShortcut::activated,
            this, [this]() { stepShown(false); });
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Y), this), &QShortcut::activated,
            this, [this]() { stepShown(true); });
    loadShortcuts();
}

DocumentView *MainWindow::addDocView()
{
    auto *dv = new DocumentView(m_docStack);
    dv->setTextBoxDefaults(m_textPanel->defaultProperties());
    dv->setZoomSettings(m_appSettings->zoomStep(), m_appSettings->ctrlWheelZoom(),
                        m_appSettings->zoomToPointer(), m_appSettings->wheelAction());
    m_docViews.append(dv);
    m_docStack->addWidget(dv);
    m_recovery->watch(dv);

    auto *start = new StartPage(m_appSettings);
    dv->setStartWidget(start);
    connect(start, &StartPage::openRequested, this, [this](const QString &path) {
        for (int i = 0; i < m_docViews.size(); ++i)
            if (QFileInfo(m_docViews.at(i)->currentFile()) == QFileInfo(path)) {
                onTabActivated(i);
                return;
            }
        openPath(path);
    });

    const int idx = m_topToolbar->addTab();

    // Queued: a dropped Word file takes long enough to convert that the
    // dragging application would sit and wait inside its own drop event.
    connect(dv, &DocumentView::fileDropped, this,
            [this](const QString &path) { openPath(path, OpenMode::Replace); },
            Qt::QueuedConnection);

    connect(dv, &DocumentView::fileOpened, this, [this, dv](const QString &path, int pages) {
        Q_UNUSED(path)
        const int i = m_docViews.indexOf(dv);
        if (i >= 0)
            m_topToolbar->setTabLabel(i, dv->displayName());
        m_statusBar->setPageInfo(1, pages);
        if (dv == currentDocView()) m_notesPanel->setDocumentAvailable(pages > 0);
        if (dv == currentDocView()) m_formPanel->setDocumentAvailable(pages > 0);
        if (dv == currentDocView()) refreshBookmarkPanel();
        if (dv == currentDocView()) refreshDocumentInfo();
    });
    connect(dv->documentInfo(), &DocumentInfoLoader::changed, this, [this, dv]() {
        if (dv == currentDocView()) refreshDocumentInfo();
    });
    connect(dv->history(), &DocumentHistory::changed, this, [this, dv]() {
        if (dv == currentDocView()) refreshUndoRedo();
    });

    connect(dv, &DocumentView::hintChanged, this, [this, dv](const QString &text) {
        if (dv == currentDocView()) m_statusBar->setHint(text);
    });
    connect(dv, &DocumentView::toolResetRequested, this, [this, dv]() {
        if (dv == currentDocView()) onToolSelected(QStringLiteral("select"));
    });

    connect(dv, &DocumentView::pageChanged, this, [this, dv](int current, int total) {
        if (dv == currentDocView()) {
            m_statusBar->setPageInfo(current, total);
            m_bookmarkPanel->setCurrentPage(current - 1);
        }
    });

    connect(dv, &DocumentView::viewModeChanged, this, [this, dv](DocumentView::ViewMode mode) {
        if (dv == currentDocView())
            m_topToolbar->setViewMode(mode == DocumentView::ViewMode::Grid);
    });

    connect(dv, &DocumentView::editorFontSizeChanged,
            m_formatBar, &FormatBar::setFontSize);

    connect(dv, &DocumentView::editorFontChanged, this,
            [this, dv](const QString &family, bool bold, bool italic,
                       bool underline) {
        if (dv != currentDocView()) return;
        m_formatBar->setFontFamily(family);
        m_formatBar->setBoldChecked(bold);
        m_formatBar->setItalicChecked(italic);
        m_formatBar->setUnderlineChecked(underline);
    });
    connect(dv, &DocumentView::editorTextColorChanged, this, [this, dv](const QColor &color) {
        if (dv == currentDocView()) m_formatBar->setTextColor(color);
    });
    connect(dv, &DocumentView::editorLineSpacingChanged, this, [this, dv](double multiplier) {
        if (dv == currentDocView()) m_formatBar->setLineSpacing(multiplier);
    });
    connect(dv, &DocumentView::textBoxPropertiesChanged, this,
            [this, dv](const TextBoxProperties &properties) {
        if (dv == currentDocView()) {
            m_textPanel->setProperties(properties);
            m_formatBar->setAlignment(properties.horizontalAlign);
            if (properties.lineSpacingMultiplier > 0.0)
                m_formatBar->setLineSpacing(properties.lineSpacingMultiplier);
        }
    });
    connect(dv, &DocumentView::textBoxEditingChanged, this,
            [this, dv](bool active) {
        if (dv == currentDocView())
            m_textPanel->setEditorActive(active);
    });
    connect(dv, &DocumentView::notesChanged, this,
            [this, dv](const QList<NoteData> &notes) {
        if (dv == currentDocView()) m_notesPanel->setNotes(notes);
    });
    connect(dv, &DocumentView::noteSelected, this,
            [this, dv](const QString &id) {
        if (dv == currentDocView()) m_notesPanel->setSelectedNote(id);
    });

    connect(dv, &DocumentView::zoomChanged, this, [this, dv](int percent) {
        if (dv == currentDocView()) {
            m_zoom = percent;
            m_topToolbar->setZoom(percent);
        }
    });

    m_docStack->setCurrentWidget(dv);
    m_topToolbar->setCurrentTab(idx);
    m_notesPanel->setNotes(dv->notes());
    m_notesPanel->setDocumentAvailable(dv->pageCount() > 0);
    m_formPanel->setDocumentAvailable(dv->pageCount() > 0);
    refreshUndoRedo();
    return dv;
}

DocumentView *MainWindow::currentDocView() const
{
    return qobject_cast<DocumentView *>(m_docStack->currentWidget());
}

void MainWindow::onNewTab()
{
    DocumentView *dv = addDocView();
    dv->setEditMode(m_editMode);
    onTabActivated(m_docViews.indexOf(dv));
}

void MainWindow::onTabActivated(int index)
{
    if (index < 0 || index >= m_docViews.size()) return;
    m_docStack->setCurrentWidget(m_docViews[index]);
    m_topToolbar->setCurrentTab(index);

    const DocumentView *dv = m_docViews[index];

    m_statusBar->setPageInfo(dv->currentPage() + 1,
                             dv->pageCount() > 0 ? dv->pageCount() : 1);
    m_topToolbar->setZoom(m_zoom);
    m_topToolbar->setViewMode(dv->viewMode() == DocumentView::ViewMode::Grid);
    refreshBookmarkPanel();
    m_notesPanel->setNotes(dv->notes());
    m_notesPanel->setDocumentAvailable(dv->pageCount() > 0);
    m_formPanel->setDocumentAvailable(dv->pageCount() > 0);
    InfoCenter::dismiss();
    refreshDocumentInfo();
    refreshUndoRedo();
    const std::optional<PermissionGate::Action> needed = PermissionGate::forTool(m_activeTool);
    onToolSelected(!needed || PermissionGate::allowed(dv, *needed) ? m_activeTool
                                                                   : QStringLiteral("select"));
}

void MainWindow::onTabCloseRequested(int index)
{
    if (index < 0 || index >= m_docViews.size()) return;
    DocumentView *dv = m_docViews[index];

    if (!confirmAndSave(dv)) return;
    m_recovery->forget(dv);
    InfoCenter::dismiss();

    if (m_docViews.size() <= 1) {
        dv->clearDocument();
        m_topToolbar->setTabLabel(0, {});
        m_statusBar->setPageInfo(1, 1);
        m_notesPanel->setDocumentAvailable(false);
        m_formPanel->setDocumentAvailable(false);
        refreshBookmarkPanel();
        return;
    }

    m_docViews.takeAt(index);
    m_docStack->removeWidget(dv);
    dv->deleteLater();
    m_topToolbar->removeTab(index);

    onTabActivated(qMin(index, m_docViews.size() - 1));
}

void MainWindow::onOpenFile(OpenMode mode)
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open Document"), {}, Importing::openFilter());
    if (path.isEmpty()) return;
    openPath(path, mode);
}

void MainWindow::openPath(const QString &path, OpenMode mode)
{
    if (path.isEmpty()) return;

    if (mode == OpenMode::Append && (!currentDocView() || currentDocView()->pageCount() <= 0))
        mode = OpenMode::NewTab;

    if (!DocumentImport::isPdf(path)) {
        if (DocumentImport::isSupported(path) || Importing::formatFor(path)) {
            openImported(path, mode);
            return;
        }
        QMessageBox::warning(
            this, tr("Cannot open file"),
            tr("\"%1\" is not a PDF and cannot be turned into one.")
                .arg(QFileInfo(path).fileName()));
        return;
    }

    if (mode == OpenMode::Append) {
        appendPages(path, QFileInfo(path).fileName());
        return;
    }

    // A new tab is only made when the current one already holds a document.
    DocumentView *dv = currentDocView();
    bool added = false;
    if (mode == OpenMode::Replace) {
        if (!confirmAndSave(dv)) return;
    } else if (!dv || dv->pageCount() > 0) {
        dv = addDocView();
        added = true;
    }
    if (!dv) return;

    if (!dv->openFile(path) && added) {
        onTabCloseRequested(m_docViews.indexOf(dv));
        return;
    }
    onTabActivated(m_docViews.indexOf(dv));
    applyOpeningMode();
    m_appSettings->setLastOpenedFile(path);
    m_appSettings->addRecentFile(path);
    m_appSettings->sync();
}

bool MainWindow::appendPages(const QString &pdf, const QString &shownName)
{
    DocumentView *dv = currentDocView();
    if (!PermissionGate::request(dv, PermissionGate::Action::Assemble, this)) return false;
    if (PageAppend::append(dv, pdf)) {
        onTabActivated(m_docViews.indexOf(dv));
        return true;
    }
    QMessageBox::warning(this, tr("Cannot add pages"),
                         tr("The pages of \"%1\" could not be added.").arg(shownName));
    return false;
}

void MainWindow::openImported(const QString &path, OpenMode mode)
{
    if (mode == OpenMode::Replace && !confirmAndSave(currentDocView())) return;

    const QFileInfo source(path);
    const QString working = SessionStore::newWorkingFile(path);
    QString error;

    bool converted = false;
    if (working.isEmpty()) {
        error = tr("There is no room to put the converted file.");
    } else {
        const Importing::Result result = Importing::convert(
            this, currentDocView(), m_saveIndicator, path, working, &error);
        if (result == Importing::Result::WindowClosing
            || result == Importing::Result::Cancelled) {
            SessionStore::discard(working);
            return;
        }
        converted = result == Importing::Result::Converted;
    }

    if (!converted) {
        SessionStore::discard(working);
        QMessageBox::warning(
            this, tr("Import failed"),
            tr("\"%1\" could not be turned into a PDF.\n\n%2")
                .arg(source.fileName(), error));
        return;
    }

    if (mode == OpenMode::Append) {
        appendPages(working, source.fileName());
        SessionStore::discard(working);
        return;
    }

    DocumentView *dv = currentDocView();
    if (mode == OpenMode::NewTab && (!dv || dv->pageCount() > 0)) dv = addDocView();
    if (!dv) dv = addDocView();

    // The target stays empty on purpose, so saving asks for a name instead of
    // writing next to the original without being told to.
    const QString suggested =
        source.dir().filePath(source.completeBaseName() + QStringLiteral(".pdf"));
    if (!dv->openWorkingCopy(working, QString(), {}, suggested)) {
        SessionStore::discard(working);
        QMessageBox::warning(
            this, tr("Import failed"),
            tr("\"%1\" was converted, but the result could not be opened.")
                .arg(source.fileName()));
        return;
    }
    onTabActivated(m_docViews.indexOf(dv));
    applyOpeningMode();
}

void MainWindow::applyOpeningMode()
{
    if (m_editMode == m_appSettings->openInReadMode())
        onModeSelected(QStringLiteral("edit"));
}

void MainWindow::restoreSession()
{
    const QList<SessionStore::OpenDocument> documents =
        m_recovery->offerAbandonedDocuments();
    int first = -1;
    for (const SessionStore::OpenDocument &doc : documents) {
        DocumentView *dv = currentDocView();
        if (!dv || dv->pageCount() > 0) dv = addDocView();

        // The change log takes the document up again on its base file, with
        // every step undoable; the recovery copy is for older logs.
        if (!doc.history.isEmpty() && dv->resumeTimeline(doc.history, doc.target)) {
            SessionStore::discard(doc.content);
        } else {
            const bool opened = doc.content.isEmpty()
                ? dv->openFile(doc.target)
                : dv->openWorkingCopy(doc.content, doc.target);
            if (!opened) continue;
            if (!doc.history.isEmpty() && !dv->adoptTimeline(doc.history))
                SessionRecovery::discard({ QString(), QString(), doc.history });
        }

        const int page = doc.page;
        QMetaObject::invokeMethod(dv, [dv, page] { dv->goToPage(page); },
                                  Qt::QueuedConnection);
        if (first < 0) first = m_docViews.indexOf(dv);
    }
    if (first >= 0) onTabActivated(first);

    m_recovery->begin();
}

bool MainWindow::saveDocument(DocumentView *dv, const QString &path)
{
    if (!dv || path.isEmpty()) return false;
    if (dv->saveToFile(path)) {
        const int i = m_docViews.indexOf(dv);
        if (i >= 0) m_topToolbar->setTabLabel(i, dv->displayName());
        m_saveIndicator->flash(QFileInfo(path).fileName());
        m_topToolbar->flashSaved();
        return true;
    }

    if (dv->signatureError() != SignError::None) {
        QMessageBox::warning(this, tr("Save failed"),
                             DigitalSigning::message(dv->signatureError(), path));
        return false;
    }
    if (!dv->saveRefusal().isEmpty()) {
        QMessageBox::warning(this, tr("Save failed"), dv->saveRefusal());
        return false;
    }
    QMessageBox::warning(
        this, tr("Save failed"),
        tr("Could not write \"%1\".\n\nThe file may be write-protected or "
           "open in another program. The document is unchanged. Try saving "
           "it under a different name.")
            .arg(QFileInfo(path).fileName()));
    return false;
}

QString MainWindow::askSavePath(DocumentView *dv)
{
    return QFileDialog::getSaveFileName(this, tr("Save PDF As"), dv->suggestedSavePath(),
                                        tr("PDF files (*.pdf)"));
}

void MainWindow::onSave()
{
    DocumentView *dv = currentDocView();
    if (!dv) return;

    const QString path = dv->currentFile().isEmpty() ? askSavePath(dv) : dv->currentFile();
    if (!path.isEmpty())
        saveDocument(dv, path);
}

void MainWindow::onSaveAs()
{
    DocumentView *dv = currentDocView();
    if (!dv) return;
    const QString path = askSavePath(dv);
    if (!path.isEmpty())
        saveDocument(dv, path);
}

void MainWindow::onPrint()
{
    if (PermissionGate::request(currentDocView(), PermissionGate::Action::Print, this))
        Printing::run(this, currentDocView());
}

void MainWindow::onUndo()
{
    stepHistory(false, QGuiApplication::keyboardModifiers() & Qt::ShiftModifier);
}

void MainWindow::onRedo()
{
    stepHistory(true, QGuiApplication::keyboardModifiers() & Qt::ShiftModifier);
}

void MainWindow::stepHistory(bool forward, bool shown)
{
    DocumentView *dv = currentDocView();
    if (!dv) return;
    if (shown)        dv->showStep(forward);
    else if (forward) dv->redo();
    else              dv->undo();
}

void MainWindow::stepShown(bool forward)
{
    DocumentView *dv = currentDocView();
    if (!dv) return;
    // In an open text box the keys step through what was typed there, as they do without Shift.
    if (dv->typingInBox()) dv->stepInBox(forward);
    else                   dv->showStep(forward);
}

void MainWindow::onStartPresentation()
{
    DocumentView *dv = currentDocView();
    if (!dv || dv->contentFile().isEmpty()) return;

    auto *pw = new PresentationWindow(dv->contentFile(), dv->currentPage());
    pw->show();
}

void MainWindow::onZoomIn()
{
    m_zoom = qMin(m_zoom + 10, 300);
    m_topToolbar->setZoom(m_zoom);
    if (DocumentView *dv = currentDocView())
        dv->zoomSharply(m_zoom);
}

void MainWindow::onZoomOut()
{
    m_zoom = qMax(m_zoom - 10, 25);
    m_topToolbar->setZoom(m_zoom);
    if (DocumentView *dv = currentDocView())
        dv->zoomSharply(m_zoom);
}

void MainWindow::loadShortcuts()
{
    for (auto it = m_shortcuts.cbegin(); it != m_shortcuts.cend(); ++it)
        it->shortcut->setKey(m_appSettings->shortcut(it.key(), it->defaultKey));
}

void MainWindow::loadZoomSettings()
{
    for (DocumentView *dv : m_docViews)
        dv->setZoomSettings(m_appSettings->zoomStep(), m_appSettings->ctrlWheelZoom(),
                            m_appSettings->zoomToPointer(), m_appSettings->wheelAction());
}

void MainWindow::loadHintAnimations()
{
    const QString mode = m_appSettings->hintAnimations();
    const bool always = mode == QLatin1String("always");
    const bool once = !always && mode != QLatin1String("off");
    m_notesPanel->setHints(always || (once && !m_appSettings->noteColorHintSeen()),
                           always || (once && !m_appSettings->noteDraftNudgeSeen()), always);
    if (m_formPanel) m_formPanel->setHint(always || (once && !m_appSettings->formKindHintSeen()), always);
}

void MainWindow::onModeSelected(const QString &mode)
{
    if (mode == QLatin1String("edit")) {
        setEditMode(!m_editMode);
        if (!m_editMode) {
            closeTextPanel();
            m_formatBar->setAdvancedChecked(false);
            m_formatBar->hide();
            m_drawBar->hide();
            onToolSelected(QStringLiteral("select"));
        }
    } else if (mode == QLatin1String("sign")) {
        SignDialog dlg(this);
        DocumentView *dv = currentDocView();
        if (dlg.exec() == QDialog::Accepted && dv && dv->pageCount() > 0
                && PermissionGate::request(dv, dlg.isDigital() ? PermissionGate::Action::FillForms
                                                               : PermissionGate::Action::Modify,
                                           this)) {
            if (dlg.isDigital()) {
                DigitalSigning::run(dv, dlg.signRequest(), dlg.appearance());
            } else {
                dv->placeSignature(dlg.signatureImage());
            }
        }
    } else if (mode == QLatin1String("protect")) {
        ProtectDialog::run(currentDocView(), this);
    } else if (mode == QLatin1String("export")) {
        DocumentView *dv   = currentDocView();
        if (!PermissionGate::request(dv, PermissionGate::Action::Copy, this)) return;
        const QString file = dv ? dv->currentFile() : QString{};
        const int pageCount = dv ? dv->pageCount() : 1;
        ExportDialog dlg(file, pageCount, dv ? dv->currentPage() : 0, this);
        if (dlg.exec() == QDialog::Accepted && dv)
            Exporting::run(this, dv, dlg.request(), m_saveIndicator);
    } else if (mode == QLatin1String("organize")) {
        DocumentView *dv = currentDocView();
        if (!PermissionGate::request(dv, PermissionGate::Action::Assemble, this)) return;

        auto *dlg = new PdfOrganizerDialog(dv ? dv->contentFile() : QString{}, this);
        if (dv) {
            dlg->setTargetPath(dv->currentFile());
            dlg->setWorkingCopy(dv->newWorkingCopy());
        }
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        connect(dlg, &QDialog::finished, this, [this, dv, dlg](int result) {
            const QString path = dlg->resultPath();
            if (result != QDialog::Accepted || !dv || path.isEmpty()
                    || !dv->openWorkingCopy(path, dlg->targetPath(), dlg->appliedChange())) {
                SessionStore::discard(dlg->workingCopyPath());
                return;
            }
            if (!dlg->saveAsPath().isEmpty()) saveDocument(dv, dlg->saveAsPath());
        });
        dlg->open();
    } else if (mode == QLatin1String("history")) {
        openHistoryDialog();
    }
}

void MainWindow::openHistoryDialog()
{
    HistoryDialog *dlg = HistoryDialog::openFor(currentDocView(), this);
    if (!dlg) {
        m_rightSidebar->setMode(m_editMode ? QStringLiteral("edit") : QString{});
        return;
    }

    m_rightSidebar->setMode(QStringLiteral("history"));
    connect(dlg, &QDialog::finished, this, [this]() {
        m_rightSidebar->setMode(m_editMode ? QStringLiteral("edit") : QString{});
    });
}

void MainWindow::onToolSelected(const QString &tool)
{

    const auto needsEditMode = [](const QString &id) {
        for (const ToolDef &t : LeftSidebar::toolCatalog())
            if (t.id == id) return t.needsEditMode;
        return false;
    };

    const auto fallBackToSelect = [this]() {
        m_activeTool = QStringLiteral("select");
        m_leftSidebar->setActiveTool(m_activeTool);
        m_bookmarkPanel->hide();
        if (DocumentView *dv = currentDocView())
            dv->setTool(DocumentView::Tool::Select);
    };

    const std::optional<PermissionGate::Action> needed = PermissionGate::forTool(tool);
    if (needed && !PermissionGate::request(currentDocView(), *needed, this)) {
        fallBackToSelect();
        return;
    }

    if (needsEditMode(tool) && !m_editMode) {
        const auto ans = QMessageBox::question(
            this,
            tr("Edit Mode"),
            tr("Do you want to enable Edit Mode?"),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Yes);

        if (ans == QMessageBox::No) {
            fallBackToSelect();
            return;
        }

        setEditMode(true);
    }

    m_activeTool = tool;

    m_leftSidebar->setActiveTool(tool);

    const bool showBookmarks = (tool == QLatin1String("bookmark"));
    m_bookmarkPanel->setVisible(showBookmarks);
    if (showBookmarks) refreshBookmarkPanel();

    for (auto it = m_toolPanels.cbegin(); it != m_toolPanels.cend(); ++it) {
        const bool wanted = (it.key() == tool);
        it.value().widget->setFixedWidth(wanted ? it.value().width : 0);
        it.value().widget->setVisible(wanted);
    }

    const bool isText = (tool == QLatin1String("text"));
    const bool isDraw = (tool == QLatin1String("draw"));
    m_formatBar->setVisible(m_editMode && isText);
    m_drawBar->setVisible(m_editMode && isDraw);

    if (!(m_editMode && isText)) {
        closeTextPanel();
        m_formatBar->setAdvancedChecked(false);
    }

    DocumentView *dv = currentDocView();
    if (!dv) return;

    if (tool == QLatin1String("select"))
        dv->setTool(DocumentView::Tool::Select);
    else if (tool == QLatin1String("pan"))
        dv->setTool(DocumentView::Tool::Pan);
    else if (tool == QLatin1String("text"))
        dv->setTool(DocumentView::Tool::Text);
    else if (tool == QLatin1String("image"))
        dv->setTool(DocumentView::Tool::Image);
    else if (tool == QLatin1String("comment"))
        dv->setTool(DocumentView::Tool::Comment);
    else if (tool == QLatin1String("draw")) {
        dv->setDrawTool(m_drawBar->currentTool());
        dv->setDrawColor(m_drawBar->currentColor());
        dv->setDrawWidth(m_drawBar->currentWidth());
        dv->setTool(DocumentView::Tool::Draw);
    }
    else if (tool == QLatin1String("attach"))
        dv->setTool(DocumentView::Tool::Attach);
    else if (tool == QLatin1String("bookmark"))
        dv->setTool(DocumentView::Tool::Select);
    else
        dv->setTool(DocumentView::Tool::Select);

    dv->setActiveToolId(tool);
}

void MainWindow::applyTheme(const QString &mode)
{
    Theme::apply(mode);
    m_topToolbar->refreshTheme();
    m_leftSidebar->refreshTheme();
    m_bookmarkPanel->refreshTheme();
    m_notesPanel->refreshTheme();
    m_rightSidebar->refreshTheme();
    m_statusBar->refreshTheme();
    m_formatBar->refreshTheme();
    m_drawBar->refreshTheme();
    for (DocumentView *dv : m_docViews)
        dv->refreshTheme();
    style()->unpolish(this);
    style()->polish(this);
    update();
}

void MainWindow::applyLanguage(const QString &lang)
{
    QApplication::removeTranslator(&m_translator);

    if (lang != QLatin1String("en")) {
        const QString path = QStringLiteral(":/i18n/openpdf_%1.qm").arg(lang);
        if (m_translator.load(path)) {
            QApplication::installTranslator(&m_translator);
            qDebug() << "[i18n] translator loaded:" << path;
        } else {
            qWarning() << "[i18n] FAILED to load translator:" << path;
        }
    }

    m_appSettings->setLanguage(lang);
    m_appSettings->sync();

    retranslateUi();
}

void MainWindow::retranslateUi()
{
    m_topToolbar->retranslateUi();
    m_formatBar->retranslateUi();
    m_drawBar->retranslateUi();
    m_leftSidebar->retranslateUi();
    m_bookmarkPanel->retranslateUi();
    m_notesPanel->retranslateUi();
    m_rightSidebar->retranslateUi();
    m_textPanel->retranslateUi();
    m_statusBar->retranslateUi();
    for (DocumentView *dv : m_docViews)
        dv->retranslateUi();
}

void MainWindow::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QMainWindow::changeEvent(e);
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    for (DocumentView *dv : m_docViews) {
        if (!confirmAndSave(dv)) {
            e->ignore();
            return;
        }
    }
    savePanelLayout();
    m_recovery->finish();
    e->accept();
}

void MainWindow::setEditMode(bool on)
{
    m_editMode = on;
    for (DocumentView *dv : m_docViews)
        dv->setEditMode(on);
    m_rightSidebar->setMode(on ? QStringLiteral("edit") : QString{});
}

void MainWindow::setRightSidebarCollapsed(bool collapsed)
{
    m_rightSidebarCollapsed = collapsed;
    if (collapsed) {
        m_rightSidebar->hide();
        m_rightSidebar->setFixedWidth(0);
    } else {
        m_rightSidebar->setFixedWidth(RightSidebar::kWidth);
        m_rightSidebar->show();
    }
}

void MainWindow::applyPanelLayout()
{
    if (!m_appSettings || !m_appSettings->preservePanelLayout())
        return;

    setRightSidebarCollapsed(m_appSettings->rightPanelCollapsed());

    const QByteArray splitter = m_appSettings->splitterState();
    if (!splitter.isEmpty())
        m_splitter->restoreState(splitter);
    m_bookmarkPanel->setPreferredWidth(m_appSettings->bookmarkPanelWidth());
}

void MainWindow::savePanelLayout()
{
    if (!m_appSettings) return;

    if (!m_appSettings->preservePanelLayout())
        return;

    m_appSettings->setRightPanelCollapsed(m_rightSidebarCollapsed);
    m_appSettings->setSplitterState(m_splitter->saveState());
    m_appSettings->setBookmarkPanelWidth(m_bookmarkPanel->preferredWidth());
    m_leftSidebar->saveToolLayout();
    m_appSettings->sync();
}

void MainWindow::openTextPanel()
{
    if (m_textPanelOpen) return;
    m_textPanelOpen = true;
    m_textPanel->setFixedWidth(TextPropertiesPanel::kWidth);
    m_textPanel->show();
}

void MainWindow::closeTextPanel()
{
    if (!m_textPanelOpen) return;
    m_textPanelOpen = false;
    m_textPanel->hide();
    m_textPanel->setFixedWidth(0);
}

void MainWindow::refreshUndoRedo()
{
    const DocumentView *dv = currentDocView();
    const DocumentHistory *history = dv ? dv->history() : nullptr;
    m_topToolbar->setUndoRedoAvailable(
        history && history->canRestore(history->currentIndex() - 1),
        history && history->canRestore(history->currentIndex() + 1));
}

void MainWindow::refreshDocumentInfo()
{
    const DocumentView *dv = currentDocView();
    const DocumentInfoLoader *loader = dv ? dv->documentInfo() : nullptr;
    m_statusBar->setDocumentInfo(dv && dv->pageCount() > 0,
                                 loader && loader->loaded() ? &loader->info() : nullptr);
}

void MainWindow::refreshBookmarkPanel()
{
    DocumentView *dv = currentDocView();
    if (!dv) {
        m_bookmarkPanel->setDocument({}, 0, false);
        return;
    }
    m_bookmarkPanel->setDocument(dv->bookmarks(), dv->pageCount(),
                                 dv->bookmarkEditingAvailable());
    m_bookmarkPanel->setCurrentPage(dv->currentPage());
}

bool MainWindow::confirmAndSave(DocumentView *dv)
{
    if (!dv || !dv->hasUnsavedEdits()) return true;

    const QString name = dv->displayName().isEmpty()
        ? tr("Untitled") : dv->displayName();

    const QMessageBox::StandardButton btn = QMessageBox::question(
        this,
        tr("Unsaved Changes"),
        tr("Save changes to \"%1\"?").arg(name),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);

    if (btn == QMessageBox::Cancel) return false;

    if (btn == QMessageBox::Save) {
        const QString path = dv->currentFile().isEmpty() ? askSavePath(dv) : dv->currentFile();
        return saveDocument(dv, path);
    }

    return true;
}
