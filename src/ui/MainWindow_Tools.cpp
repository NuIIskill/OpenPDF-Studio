#include "ui/MainWindow.hpp"

#include "ui/DocumentView.hpp"
#include "ui/bars/FormatBar.hpp"
#include "ui/draw/DrawBar.hpp"
#include "ui/panels/LeftSidebar.hpp"
#include "ui/panels/RightSidebar.hpp"
#include "ui/organizer/PdfOrganizerDialog.hpp"
#include "ui/export/ExportCopy.hpp"
#include "ui/export/ExportDialog.hpp"
#include "ui/export/Exporting.hpp"
#include "ui/export/Printing.hpp"
#include "ui/history/HistoryDialog.hpp"
#include "ui/protect/PermissionGate.hpp"
#include "ui/protect/ProtectDialog.hpp"
#include "ui/sign/DigitalSigning.hpp"
#include "ui/sign/SignDialog.hpp"
#include "ui/session/SessionRecovery.hpp"
#include "engine/historymanager/DocumentHistory.hpp"
#include "app/SessionStore.hpp"
#include "ui/bookmarks/BookmarkPanel.hpp"

#include <QMessageBox>

#include <memory>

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
        DocumentView *dv = currentDocView();
        if (!PermissionGate::notLocked(dv, this)) return;
        SignDialog dlg(this);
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

#ifdef OPENPDF_MOBILE
        // The content file lacks unsaved notes and drawings, so organize a staged copy.
        std::shared_ptr<ExportCopy> staged;
        if (dv && dv->pageCount() > 0) {
            staged = std::make_shared<ExportCopy>(dv);
            if (staged->path().isEmpty()) {
                const QString refusal = dv->saveRefusal();
                QMessageBox::warning(this, tr("Save failed"),
                                     refusal.isEmpty() ? dv->displayName() : refusal);
                return;
            }
        }
        auto *dlg = new PdfOrganizerDialog(staged ? staged->path() : QString{}, this);
        connect(dlg, &QObject::destroyed, this, [staged] {});
#else
        auto *dlg = new PdfOrganizerDialog(dv ? dv->contentFile() : QString{}, this);
#endif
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
#ifndef OPENPDF_MOBILE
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
#endif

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
