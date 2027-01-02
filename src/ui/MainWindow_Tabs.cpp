#include "ui/MainWindow.hpp"

#ifdef OPENPDF_MOBILE
#include "FileAccess.hpp"
#endif

#include "ui/DocumentView.hpp"
#include "ui/bars/FormatBar.hpp"
#include "ui/bars/StatusBar.hpp"
#include "ui/bars/TopToolbar.hpp"
#include "ui/bookmarks/BookmarkPanel.hpp"
#include "ui/forms/FormFieldPanel.hpp"
#include "ui/info/InfoCenter.hpp"
#include "ui/notes/NotesPanel.hpp"
#include "ui/open/StartPage.hpp"
#include "ui/panels/TextPropertiesPanel.hpp"
#include "ui/protect/PermissionGate.hpp"
#include "ui/session/SessionRecovery.hpp"
#include "ui/view/DocumentInfoLoader.hpp"
#include "engine/historymanager/DocumentHistory.hpp"
#include "app/AppSettings.hpp"

#include <QDragEnterEvent>
#include <QFileInfo>
#include <QStackedWidget>
#include <QTimer>

QList<MainWindow *> MainWindow::s_windows;

DocumentView *MainWindow::addDocView()
{
    auto *dv = new DocumentView(m_docStack);
    dv->setStartWidget(new StartPage(m_appSettings));
    attachView(dv, int(m_docViews.size()));
    return dv;
}

void MainWindow::connectDocument(DocumentView *dv)
{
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
        if (dv != currentDocView()) return;
        refreshDocumentInfo();
        const std::optional<PermissionGate::Action> needed = PermissionGate::forTool(m_activeTool);
        if (needed && !PermissionGate::allowed(dv, *needed)) onToolSelected(QStringLiteral("select"));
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
}

void MainWindow::connectEditor(DocumentView *dv)
{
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
}

void MainWindow::attachView(DocumentView *dv, int index)
{
    if (DocumentView *left = currentDocView()) left->finishTyping();
    dv->setTextBoxDefaults(m_textPanel->defaultProperties());
    dv->setZoomSettings(m_appSettings->zoomStep(), m_appSettings->ctrlWheelZoom(),
                        m_appSettings->zoomToPointer(), m_appSettings->wheelAction());
    m_docViews.insert(index, dv);
    m_docStack->addWidget(dv);
    m_recovery->watch(dv);

    if (const auto *start = dv->findChild<StartPage *>())
        connect(start, &StartPage::openRequested, this, [this](const QString &path) {
            for (int i = 0; i < m_docViews.size(); ++i)
                if (QFileInfo(m_docViews.at(i)->currentFile()) == QFileInfo(path)) {
                    onTabActivated(i);
                    return;
                }
#ifdef OPENPDF_MOBILE
            openPath(FileAccess::refreshed(path));
#else
            openPath(path);
#endif
        });

    m_topToolbar->insertTab(index, dv->pageCount() > 0 ? dv->displayName() : QString());

    // Queued: a dropped Word file takes long enough to convert that the
    // dragging application would sit and wait inside its own drop event.
    connect(dv, &DocumentView::fileDropped, this,
            [this](const QString &path) { openPath(path, OpenMode::Replace); },
            Qt::QueuedConnection);

    connectDocument(dv);

    connectEditor(dv);

    connect(dv, &DocumentView::zoomChanged, this, [this, dv](int percent) {
        if (dv == currentDocView()) {
            m_zoom = percent;
            m_topToolbar->setZoom(percent);
        }
    });

    m_docStack->setCurrentWidget(dv);
    m_topToolbar->setCurrentTab(index);
    m_notesPanel->setNotes(dv->notes());
    m_notesPanel->setDocumentAvailable(dv->pageCount() > 0);
    m_formPanel->setDocumentAvailable(dv->pageCount() > 0);
    refreshUndoRedo();
}

DocumentView *MainWindow::detachView(int index)
{
    m_docViews.at(index)->finishTyping();
    DocumentView *dv = m_docViews.takeAt(index);
    InfoCenter::dismiss();

    dv->disconnect(this);
    dv->disconnect(m_formatBar);
    QObject::disconnect(dv->documentInfo(), nullptr, this, nullptr);
    QObject::disconnect(dv->history(), nullptr, this, nullptr);
    if (const auto *start = dv->findChild<StartPage *>())
        QObject::disconnect(start, nullptr, this, nullptr);

    m_docStack->removeWidget(dv);
    dv->setParent(nullptr);
    m_topToolbar->removeTab(index);
    return dv;
}

void MainWindow::adoptView(DocumentView *dv, int index)
{
    DocumentView *spare = m_docViews.size() == 1 && m_docViews.first()->pageCount() <= 0
        ? m_docViews.first() : nullptr;

    attachView(dv, qBound(0, index, int(m_docViews.size())));
    dv->setEditMode(m_editMode);
    m_zoom = dv->zoomPercent();

    if (spare) {
        m_recovery->forget(spare);
        detachView(int(m_docViews.indexOf(spare)))->deleteLater();
    }
    onTabActivated(int(m_docViews.indexOf(dv)));
    raise();
    activateWindow();
}

void MainWindow::sendTab(int index, MainWindow *target, int targetIndex)
{
    if (!target || target == this || index < 0 || index >= m_docViews.size()) return;

    target->adoptView(detachView(index), targetIndex);
    if (m_docViews.isEmpty()) {
        addDocView();
        close();
    } else {
        onTabActivated(qMin(index, int(m_docViews.size()) - 1));
    }
}

void MainWindow::pullOutTab(int index, const QPoint &windowPos)
{
#ifdef OPENPDF_MOBILE
    return;
#endif
    if (index < 0 || index >= m_docViews.size() || m_docViews.size() < 2) return;

    auto *window = new MainWindow(m_appSettings, this);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->resize(isMaximized() || isFullScreen() ? normalGeometry().size() : size());
    window->refreshTheme();
    window->setEditMode(m_editMode);
    sendTab(index, window, 0);
    // Queued behind the tool the new window's sidebar announces for itself.
    QMetaObject::invokeMethod(window, [window, tool = m_activeTool]() {
        window->onToolSelected(tool);
    }, Qt::QueuedConnection);
    // Where the platform lets a window choose its place, the tab ends up under the pointer.
    window->move(windowPos);
    window->show();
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
    // A click on a tab takes no focus either.
    if (DocumentView *left = currentDocView()) left->finishTyping();
    m_docStack->setCurrentWidget(m_docViews[index]);
    m_topToolbar->setCurrentTab(index);

    const DocumentView *dv = m_docViews[index];
#ifdef OPENPDF_MOBILE
    // Once the page has been fitted to the screen, which starts at the top.
    if (const QVariant page = dv->property("resumePage"); page.isValid())
        QTimer::singleShot(300, m_docViews[index], [view = m_docViews[index], page]() {
            view->goToPage(page.toInt());
            view->setProperty("resumePage", QVariant());
        });
#endif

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

void MainWindow::dragEnterEvent(QDragEnterEvent *e)
{
    if (!m_topToolbar->takeTabDrag(e, false)) e->ignore();
}

void MainWindow::dragMoveEvent(QDragMoveEvent *e)
{
    if (!m_topToolbar->takeTabDrag(e, false)) e->ignore();
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent *)
{
    m_topToolbar->clearTabDrag();
}

void MainWindow::dropEvent(QDropEvent *e)
{
    if (!m_topToolbar->takeTabDrag(e, true)) e->ignore();
}
