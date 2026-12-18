#include "ui/export/Exporting.hpp"

#include "ui/DocumentView.hpp"
#include "ui/widgets/SaveIndicator.hpp"
#include "ui/export/ExportCopy.hpp"
#ifdef OPENPDF_MOBILE
#include "FileAccess.hpp"
#endif
#include "app/SafeWrite.hpp"
#include "engine/export/DocxExporter.hpp"
#include "engine/export/MarkupExporter.hpp"
#include "engine/export/OdtExporter.hpp"
#include "engine/export/XlsxExporter.hpp"
#include "engine/document/WriteGrant.hpp"
#include "engine/export/PdfExporter.hpp"

#include <QApplication>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <atomic>
#include <functional>

namespace {

constexpr int MinBusyMs = 1000;

/// Holds back closing the window while a long export runs and remembers that it was asked for.
class CloseGuard : public QObject
{
public:
    explicit CloseGuard(QWidget *window) : m_window(window) { m_window->installEventFilter(this); }
    ~CloseGuard() override { m_window->removeEventFilter(this); }

    bool requested() const { return m_requested.load(); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched != m_window || event->type() != QEvent::Close) return false;
        m_requested.store(true);
        event->ignore();
        return true;
    }

private:
    QWidget          *m_window;
    std::atomic<bool> m_requested { false };
};

bool copyFile(const QString &source, const WriteGrant &output)
{
    const QString target = output.path();
    const QString staging = SafeWrite::stagingPath(target);
    if (staging.isEmpty()) return false;
    QFile::remove(staging);
    if (!QFile::copy(source, staging)) {
        SafeWrite::discard(staging);
        return false;
    }
    return SafeWrite::commit(staging, target);
}

void runInBackground(const std::function<void()> &work)
{
    QEventLoop loop;
    QThread *thread = QThread::create(work);
    QObject::connect(thread, &QThread::finished, &loop, &QEventLoop::quit);
    thread->start();
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    thread->wait();
    delete thread;
}

bool writePdf(const QString &source, int pageCount, const ExportRequest &request,
              const WriteGrant &output, QString *failure, QStringList *changes)
{
    const QString shownName = QFileInfo(request.path).fileName();
    PdfExportOptions opt;
    opt.pages           = request.pages;
    opt.includeComments = request.includeComments;
    opt.keepForms       = request.keepForms;
    opt.embedFonts      = request.embedFonts;
    opt.compressImages  = request.compressImages;
    opt.imageQuality    = request.imageQuality;
    opt.pdfA            = request.format == QLatin1String("pdfa");

    const bool plainRequest = request.pages.size() == pageCount
                           && request.includeComments && request.keepForms
                           && request.embedFonts && !opt.pdfA;
    bool ok = false;
    PdfA::Report report;
    if (pdfExportAvailable())
        runInBackground([&] { ok = exportPdf(source, output, opt, &report); });
    if (!ok && plainRequest) ok = copyFile(source, output);
    *changes = report.changes;
    if (!ok && !report.blockers.isEmpty()) {
        *failure = Exporting::tr("\"%1\" cannot be exported as PDF/A:\n\n%2")
                       .arg(shownName, QStringLiteral("• ") + report.blockers.join(QStringLiteral("\n• ")));
        return false;
    }
    *failure = ok ? QString{}
                  : pdfExportAvailable()
                      ? Exporting::tr("Could not write \"%1\".").arg(shownName)

                      : Exporting::tr("Could not write \"%1\".\n\n"
                                      "Selecting pages for a PDF needs qpdf, which this "
                                      "build does not include. "
                                      "Exporting as Word or PNG is unaffected.")
                            .arg(shownName);
    return ok;
}

}

namespace {

/// What an export format is: flowing text, plain text or one image per page.
struct Format {
    bool    odt, markdown, html, excel, flowing, text, jpeg, image;
    QString imageName;
};

Format formatOf(const QString &format)
{
    const bool odt      = format == QLatin1String("odt");
    const bool markdown = format == QLatin1String("markdown");
    const bool html     = format == QLatin1String("html");
    const bool excel    = format == QLatin1String("excel");
    const bool flowing  = odt || markdown || html || excel || format == QLatin1String("word");
    const bool text     = format == QLatin1String("txt");
    const bool jpeg     = format == QLatin1String("jpeg");
    const bool image    = jpeg || format == QLatin1String("image")
                       || format == QLatin1String("tiff")
                       || format == QLatin1String("webp");
    const QString imageName = jpeg ? QStringLiteral("JPEG")
                            : format == QLatin1String("tiff") ? QStringLiteral("TIFF")
                            : format == QLatin1String("webp") ? QStringLiteral("WebP")
                                                                      : QStringLiteral("PNG");
    return { odt, markdown, html, excel, flowing, text, jpeg, image, imageName };
}

bool writeFlowing(const Format &kind, const ExportRequest &request, const QList<DocxPage> &content,
                  const QString &title)
{
    bool ok = false;
    const QString &path = request.path;
    runInBackground([&] {
        ok = kind.odt      ? OdtExporter::exportToOdt(path, content)
           : kind.markdown ? MarkupExporter::exportToMarkdown(path, content)
           : kind.html     ? MarkupExporter::exportToHtml(path, content, title)
           : kind.excel    ? XlsxExporter::exportToXlsx(path, content, request.pages)
                           : DocxExporter::exportToDocx(path, content, title);
    });
    return ok;
}

void stayBusy(const QElapsedTimer &busy)
{
    if (busy.elapsed() < MinBusyMs) {
        QEventLoop wait;
        QTimer::singleShot(int(MinBusyMs - busy.elapsed()), &wait, &QEventLoop::quit);
        wait.exec(QEventLoop::ExcludeUserInputEvents);
    }
}

}

void Exporting::reportDone(QWidget *parent, const ExportRequest &request, SaveIndicator *indicator,
                           const QString &shownName, const QStringList &changes, bool image,
                           const QString &imageName)
{
    const int pages = request.pages.size();
    const bool many = image && pages > 1;
    indicator->showDone(many ? tr("%1 pages exported as %2 images").arg(pages).arg(imageName)
                             : tr("Exported \"%1\"").arg(shownName));
    if (!changes.isEmpty())
        QMessageBox::information(parent, tr("Exported as PDF/A"),
                                 tr("PDF/A needed these changes to \"%1\":\n\n%2")
                                     .arg(shownName, QStringLiteral("• ") + changes.join(QStringLiteral("\n• "))));

    if (request.openAfterExport) {
        const QString target = many ? QFileInfo(request.path).absolutePath() : request.path;
        QDesktopServices::openUrl(QUrl::fromLocalFile(target));
    }
}

void Exporting::run(QWidget *parent, DocumentView *view, const ExportRequest &request,
                    SaveIndicator *indicator)
{
    if (!view || request.path.isEmpty()) return;

    const QString shownName = QFileInfo(request.path).fileName();
    bool ok = false;
    QString failure;
    QStringList changes;

    QElapsedTimer busy;
    busy.start();
    view->setBusy(true);
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    QApplication::setOverrideCursor(Qt::WaitCursor);

    QWidget *window = parent->window();
    CloseGuard guard(window);
    const auto closeWindow = [&] {
        view->setBusy(false);
        QApplication::restoreOverrideCursor();
        indicator->hide();
        QTimer::singleShot(0, window, &QWidget::close);
    };
    const auto reportPage = [&](int done, int total) {
        const QString text = tr("Exporting page %1 of %2…").arg(done + 1).arg(total);
        QMetaObject::invokeMethod(indicator, [indicator, text] {
            indicator->showProgress(text);
        }, Qt::QueuedConnection);
        return !guard.requested();
    };

    const Format kind = formatOf(request.format);
    const auto [odt, markdown, html, excel, flowing, text, jpeg, image, imageName] = kind;

    ExportCopy copy(view);
    // Writing the copy hands the spinner back to the view's own state.
    view->setBusy(true);
    bool readable = !copy.path().isEmpty();
    if (readable && (flowing || image || text)) readable = copy.open();
    const DocumentExporter exporter(copy.sources());

    if (!readable) {
        failure = tr("Could not write \"%1\".").arg(shownName);

    } else if (flowing) {
        DocxExportOptions docxOpt;
        docxOpt.compressImages = request.compressImages;
        docxOpt.imageQuality   = request.imageQuality;
        docxOpt.turnedApart    = kind.excel;

        QList<DocxPage> content;
        runInBackground([&] {
            content = exporter.allPageContent(request.pages, docxOpt, reportPage);
        });
        if (guard.requested()) {
            closeWindow();
            return;
        }

        indicator->showProgress(tr("Writing \"%1\"…").arg(shownName));
        const QString title = QFileInfo(view->currentFile()).completeBaseName();
        ok = writeFlowing(kind, request, content, title);
        failure = tr("Could not write to \"%1\".").arg(request.path);

    } else if (image) {
        runInBackground([&] {
            ok = exporter.exportPagesToImages(request.path, request.imageQuality, request.pages,
                                              reportPage);
        });
        failure = tr("Could not export %1 images to \"%2\".")
                      .arg(imageName, QFileInfo(request.path).absolutePath());

    } else if (text) {
        runInBackground([&] {
            ok = exporter.exportPagesToText(request.path, request.pages, reportPage);
        });
        failure = tr("Could not write to \"%1\".").arg(request.path);

    } else {
        ok = writePdf(copy.path(), view->pageCount(), request, WriteGrant(request.path), &failure,
                      &changes);
    }

    stayBusy(busy);
    if (guard.requested()) {
        closeWindow();
        return;
    }
    view->setBusy(false);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        indicator->hide();
        QMessageBox::warning(parent, tr("Export failed"), failure);
        return;
    }

#ifdef OPENPDF_MOBILE
    if (!FileAccess::handOverOutbox(parent)) {
        indicator->hide();
        return;
    }
#endif
    reportDone(parent, request, indicator, shownName, changes, image, imageName);
}
