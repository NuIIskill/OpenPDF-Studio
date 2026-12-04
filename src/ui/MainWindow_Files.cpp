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

#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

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
