#include "ui/MainWindow.hpp"

#include "ui/DocumentView.hpp"
#include "ui/bookmarks/BookmarkPanel.hpp"
#include "ui/notes/NoteColorRow.hpp"
#include "ui/notes/NoteLayer.hpp"
#include "ui/notes/NotesPanel.hpp"
#include "ui/bars/TopToolbar.hpp"
#include "ui/bars/FormatBar.hpp"
#include "ui/draw/DrawBar.hpp"
#include "ui/bars/StatusBar.hpp"
#include "ui/panels/LeftSidebar.hpp"
#include "ui/panels/RightSidebar.hpp"
#include "ui/panels/TextPropertiesPanel.hpp"
#include "ui/export/ExportDialog.hpp"
#include "ui/history/HistoryDialog.hpp"
#include "ui/info/InfoCenter.hpp"
#include "ui/protect/PermissionGate.hpp"
#include "ui/sign/SignDialog.hpp"
#include "app/AppSettings.hpp"

#include <QWidget>
#include <QKeySequence>
#include <QShortcut>

#include <functional>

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
    connect(m_topToolbar, &TopToolbar::tabSent, this,
            [this](int index, QWidget *target, int targetIndex) {
        sendTab(index, qobject_cast<MainWindow *>(target->window()), targetIndex);
    });
    connect(m_topToolbar, &TopToolbar::tabPulledOut, this, &MainWindow::pullOutTab);
    m_topToolbar->setTabPreview([this](int index) {
        DocumentView *dv = m_docViews.value(index);
        return dv ? dv->grab() : QPixmap();
    });
    connect(m_topToolbar, &TopToolbar::openFileRequested,     this, [this]() { onOpenFile(); });
    connect(m_topToolbar, &TopToolbar::saveRequested,         this, &MainWindow::onSave);
    connect(m_topToolbar, &TopToolbar::printRequested,        this, &MainWindow::onPrint);
    connect(m_topToolbar, &TopToolbar::undoRequested,         this, &MainWindow::onUndo);
    connect(m_topToolbar, &TopToolbar::redoRequested,         this, &MainWindow::onRedo);
#ifndef OPENPDF_MOBILE
    m_topToolbar->actOnHold([this]() { return currentDocView(); }, [this]() { onSaveAs(); });
#endif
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
