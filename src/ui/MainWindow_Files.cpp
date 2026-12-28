#include "ui/MainWindow.hpp"

#include "ui/DocumentView.hpp"
#include "ui/notes/NoteLayer.hpp"
#include "ui/bars/TopToolbar.hpp"
#include "ui/widgets/SaveIndicator.hpp"
#include "ui/organizer/PageAppend.hpp"
#include "ui/export/ExportDialog.hpp"
#include "ui/export/Exporting.hpp"
#include "ui/export/Printing.hpp"
#include "ui/import/Importing.hpp"
#include "ui/protect/PermissionGate.hpp"
#include "ui/protect/ProtectDialog.hpp"
#include "ui/sign/DigitalSigning.hpp"
#include "ui/sign/SignDialog.hpp"
#include "ui/session/SessionRecovery.hpp"
#include "engine/historymanager/DocumentHistory.hpp"
#include "engine/import/DocumentImport.hpp"
#include "app/AppSettings.hpp"
#include "app/SessionStore.hpp"

#ifdef OPENPDF_MOBILE
#include "FileAccess.hpp"
#else
#include <QFileDialog>
#endif
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>

void MainWindow::onOpenFile(OpenMode mode)
{
#ifdef OPENPDF_MOBILE
    const QString path = FileAccess::openFile(
#else
    const QString path = QFileDialog::getOpenFileName(
#endif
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
#ifdef OPENPDF_MOBILE
    if (const int open = tabOf(path); open >= 0) return onTabActivated(open);
#endif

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

#ifdef OPENPDF_MOBILE
int MainWindow::tabOf(const QString &path) const
{
    for (int i = 0; i < m_docViews.size(); ++i)
        if (m_docViews.at(i)->pageCount() > 0 && m_docViews.at(i)->currentFile() == path) return i;
    return -1;
}
#endif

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
#ifdef OPENPDF_MOBILE
    // A document the app was started with is the one to look at.
    DocumentView *const asked = currentDocView() && currentDocView()->pageCount() > 0 ? currentDocView() : nullptr;
#endif
    for (const SessionStore::OpenDocument &doc : documents) {
#ifdef OPENPDF_MOBILE
        if (!doc.dirty && tabOf(doc.target) >= 0) {
            SessionRecovery::discard(doc);
            continue;
        }
#endif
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
#ifdef OPENPDF_MOBILE
        dv->setProperty("resumePage", page);
#else
        QMetaObject::invokeMethod(dv, [dv, page] { dv->goToPage(page); },
                                  Qt::QueuedConnection);
#endif
        if (first < 0) first = m_docViews.indexOf(dv);
#ifdef OPENPDF_MOBILE
        if (doc.front) first = m_docViews.indexOf(dv);
#endif
    }
#ifdef OPENPDF_MOBILE
    if (asked) first = m_docViews.indexOf(asked);
#endif
    if (first >= 0) onTabActivated(first);

    m_recovery->begin();
}

bool MainWindow::saveDocument(DocumentView *dv, const QString &path)
{
    if (!dv || path.isEmpty()) return false;
#ifdef OPENPDF_MOBILE
    // Asked for another place before anything is written and counts as saved. Never about a
    // place just chosen: that is simply written to, or the question would come back for ever.
    if (path == dv->currentFile() && !FileAccess::writableOrTell(path))
        return saveDocument(dv, askSavePath(dv));
#endif
    if (dv->saveToFile(path)) {
#ifdef OPENPDF_MOBILE
        const bool sent = FileAccess::publish(path);
        dv->setUnsent(!sent);
        if (!sent) return saveElsewhere(dv, path);
        // A copy made because the original could only be read is the one to come back to.
        m_appSettings->addRecentFile(path);
#endif
        const int i = m_docViews.indexOf(dv);
        if (i >= 0) m_topToolbar->setTabLabel(i, dv->displayName());
        m_saveIndicator->flash(QFileInfo(path).fileName());
        m_topToolbar->flashSaved();
        return true;
    }
#ifdef OPENPDF_MOBILE
    if (path != dv->currentFile()) FileAccess::dropEmpty(path);
#endif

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

#ifdef OPENPDF_MOBILE
bool MainWindow::saveElsewhere(DocumentView *dv, const QString &path)
{
    QMessageBox::warning(
        this, tr("Save failed"),
        tr("Could not write \"%1\".\n\nThe file may be write-protected or "
           "open in another program. The document is unchanged. Try saving "
           "it under a different name.")
            .arg(QFileInfo(path).fileName()));
    const QString other = askSavePath(dv);
    return saveDocument(dv, other);
}
#endif

QString MainWindow::askSavePath(DocumentView *dv)
{
#ifdef OPENPDF_MOBILE
    // Android makes the file as soon as a place is chosen, it would stay empty.
    if (dv->pageCount() <= 0) return {};
#endif
#ifdef OPENPDF_MOBILE
    QString suggested = dv->suggestedSavePath();
    if (suggested.isEmpty()) suggested = dv->currentFile();
    if (suggested.isEmpty()) suggested = QStringLiteral("Dokument.pdf");
    return FileAccess::saveFile(this, tr("Save PDF As"), suggested,
                                        tr("PDF files (*.pdf)"));
#else
    return QFileDialog::getSaveFileName(this, tr("Save PDF As"), dv->suggestedSavePath(),
                                        tr("PDF files (*.pdf)"));
#endif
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
