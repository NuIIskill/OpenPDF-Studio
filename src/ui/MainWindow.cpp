#include "ui/MainWindow.hpp"

#include "ui/PresentationWindow.hpp"
#include "ui/DocumentView.hpp"
#include "ui/bookmarks/BookmarkPanel.hpp"
#include "ui/notes/NoteColorRow.hpp"
#include "ui/notes/NoteLayer.hpp"
#include "ui/notes/NotesPanel.hpp"
#include "ui/forms/FormFieldPanel.hpp"
#include "ui/redact/RedactionPanel.hpp"
#include "ui/bars/TopToolbar.hpp"
#include "ui/bars/FormatBar.hpp"
#include "ui/draw/DrawBar.hpp"
#include "ui/bars/StatusBar.hpp"
#include "ui/widgets/SaveIndicator.hpp"
#include "ui/ShellFileDrop.hpp"
#include "ui/panels/LeftSidebar.hpp"
#include "ui/panels/ToolPanels.hpp"
#include "ui/panels/RightSidebar.hpp"
#include "ui/panels/TextPropertiesPanel.hpp"
#include "ui/settings/SettingsPanel.hpp"
#include "ui/organizer/PageAppend.hpp"
#include "ui/organizer/PdfOrganizerDialog.hpp"
#include "ui/export/ExportDialog.hpp"
#include "ui/history/HistoryDialog.hpp"
#include "ui/session/SessionRecovery.hpp"
#include "ui/view/DocumentInfoLoader.hpp"
#include "engine/historymanager/DocumentHistory.hpp"
#include "engine/import/DocumentImport.hpp"
#include "ui/theme/Theme.hpp"
#include "app/AppSettings.hpp"
#include "app/DefaultPdfApp.hpp"
#ifdef OPENPDF_MOBILE
#  include "DefaultApp.hpp"
#endif
#include "app/UpdateChecker.hpp"
#include "drm/LicenseNotice.hpp"

#include <QApplication>
#include <QDesktopServices>
#include <QDebug>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QTranslator>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QCloseEvent>
#include <QStyle>
#include <QShortcut>

MainWindow::MainWindow(AppSettings *settings, MainWindow *origin)
    : m_appSettings(settings)
{
    setWindowTitle(QStringLiteral("OpenPDF Studio"));
#ifndef OPENPDF_MOBILE
    setMinimumSize(1280, 800);
#endif
    setAcceptDrops(true);
    s_windows.append(this);
    m_recovery = origin ? origin->m_recovery : new SessionRecovery(this);
    m_first    = !origin;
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

    if (!m_first) return;
    QTimer::singleShot(0, this, &MainWindow::showLicenseNotices);
#ifndef OPENPDF_MOBILE
    QTimer::singleShot(0, this, &MainWindow::checkForUpdates);
#endif
}

MainWindow::~MainWindow()
{
    s_windows.removeAll(this);
    // The other windows use this one's session recovery, so they go first.
    if (m_first) qDeleteAll(QList<MainWindow *>(s_windows));
}

SettingsPanel *MainWindow::openSettings()
{
    auto *panel = new SettingsPanel(m_appSettings, this);
    const auto inAllWindows = [](void (MainWindow::*apply)()) {
        return [apply]() {
            for (MainWindow *window : std::as_const(s_windows)) (window->*apply)();
        };
    };
    connect(panel, &SettingsPanel::themeChangeRequested, this, [](const QString &mode) {
        Theme::apply(mode);
        for (MainWindow *window : std::as_const(s_windows)) window->refreshTheme();
    });
    connect(panel, &SettingsPanel::languageChangeRequested, this, &MainWindow::applyLanguage);
    connect(panel, &SettingsPanel::shortcutsChanged, this,
            inAllWindows(&MainWindow::loadShortcuts));
    connect(panel, &SettingsPanel::zoomSettingsChanged, this,
            inAllWindows(&MainWindow::loadZoomSettings));
    connect(panel, &SettingsPanel::hintAnimationsChanged, this,
            inAllWindows(&MainWindow::loadHintAnimations));
    connect(panel, &SettingsPanel::panelLayoutSettingChanged,
            this, &MainWindow::savePanelLayout);
    connect(panel, &SettingsPanel::signatureTrustChanged, this, []() {
        for (MainWindow *window : std::as_const(s_windows))
            for (DocumentView *dv : std::as_const(window->m_docViews))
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
#ifdef OPENPDF_MOBILE
        box->setInformativeText(DefaultApp::how());
#endif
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
#ifdef OPENPDF_MOBILE
    return;  // the download page is the desktop's
#endif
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

void MainWindow::addToolPanels(QWidget *central, QHBoxLayout *row)
{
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
}

void MainWindow::loadNotePalette()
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
    loadNotePalette();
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

    addToolPanels(central, row);

    row->addWidget(m_rightSidebar, 0);
    root->addLayout(row, 1);

    m_statusBar = new StatusBar(central);
    root->addWidget(m_statusBar);

    m_saveIndicator = new SaveIndicator(m_docStack);

    addDocView();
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

void MainWindow::applyTheme(const QString &mode)
{
    Theme::apply(mode);
    refreshTheme();
}

void MainWindow::refreshTheme()
{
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
    static QTranslator translator;
    QApplication::removeTranslator(&translator);

    if (lang != QLatin1String("en")) {
        const QString path = QStringLiteral(":/i18n/openpdf_%1.qm").arg(lang);
        if (translator.load(path)) {
            QApplication::installTranslator(&translator);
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

    bool last = true;
    for (const MainWindow *window : std::as_const(s_windows))
        if (window != this && window->isVisible()) last = false;
    if (last) {
        m_recovery->finish();
    } else {
        for (int i = 0; i < m_docViews.size(); ++i) {
            m_recovery->forget(m_docViews.at(i));
            if (!m_first) continue;
            m_docViews.at(i)->clearDocument();
            m_topToolbar->setTabLabel(i, {});
        }
    }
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
#ifdef OPENPDF_MOBILE
    m_rightSidebar->setVisible(!collapsed);
    return;
#endif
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
