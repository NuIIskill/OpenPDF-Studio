#include "ui/export/Printing.hpp"

#ifdef OPENPDF_MOBILE
#include "FileAccess.hpp"
#endif
#include "ui/DocumentView.hpp"
#include "ui/protect/PermissionGate.hpp"

#ifdef HAVE_QT_PRINT
#include "ui/edit/TextBoxFrame.hpp"
#include "ui/export/ExportCopy.hpp"
#include "ui/export/PrintDialog.hpp"

#include <QApplication>
#include <QFileInfo>
#include <QMessageBox>
#include <QPrinter>
#endif

void Printing::run(QWidget *parent, DocumentView *view)
{
#ifdef HAVE_QT_PRINT
    if (!view || view->contentFile().isEmpty() || view->pageCount() <= 0) return;

#ifdef Q_OS_ANDROID
    // No dialog of this app takes the focus from an open text box, so it is taken here.
    if (auto *box = view->findChild<TextBoxFrame *>(); box && box->isVisible())
        Q_EMIT box->committed(box->currentText());
    ExportCopy staged(view);
    if (staged.path().isEmpty()
            || !FileAccess::print(staged.path(), QFileInfo(view->currentFile()).completeBaseName(),
                                  view->pageCount()))
        QMessageBox::warning(parent, tr("Print"), tr("The document could not be printed."));
    return;
#endif

    QApplication::setOverrideCursor(Qt::WaitCursor);
    ExportCopy copy(view);
    const bool opened = copy.open();
    QApplication::restoreOverrideCursor();
    if (!opened) {
        QMessageBox::warning(parent, tr("Print"), tr("The document could not be printed."));
        return;
    }

    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(QFileInfo(view->currentFile()).completeBaseName());

    PrintDialog dlg(&printer, view, copy.sources(), parent);
    if (dlg.exec() != QDialog::Accepted) return;

    PrintJob job = dlg.job();
    if (!PermissionGate::allowed(view, PermissionGate::Action::PrintHighQuality))
        job.maxRenderDpi = 150.0;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = PrintSheets(copy.sources(), job).print(&printer);
    QApplication::restoreOverrideCursor();

    if (!ok)
        QMessageBox::warning(parent, tr("Print"),
                             tr("The document could not be printed."));
#else
    Q_UNUSED(parent)
    Q_UNUSED(view)
#endif
}
