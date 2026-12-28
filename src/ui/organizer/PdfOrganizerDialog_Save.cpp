#include "ui/organizer/PdfOrganizerDialog.hpp"
#include "app/PdfPwStore.hpp"
#include "engine/document/OrganizerWriter.hpp"

#ifdef OPENPDF_MOBILE
#include "FileAccess.hpp"
#else
#include <QFileDialog>
#endif
#include <QMessageBox>
#include <QFileInfo>
#include <QSet>
#include <algorithm>

#include "engine/document/PdfBackend.hpp"

bool PdfOrganizerDialog::writePdf(const WriteGrant &output)
{
    const QString outPath = output.path();
    const QList<const PageEntry *> entries = pagesToSave();
    QList<OrganizerPage> pages;
    pages.reserve(entries.size());
    for (const PageEntry *e : entries)
        pages.append({ e->pdfPath, e->pageIndex, e->isBlank, e->rotation });

    const OrganizerWriter::Result r = OrganizerWriter(pages, m_docs).write(output);
    if (r.ok) return true;

    switch (r.error) {
    case OrganizerWriter::Error::RenderFailures:
        QMessageBox::warning(this, tr("Save failed"),
                             tr("%1 of %2 pages could not be rendered, so the "
                                "document would have been saved blank. Your PDF "
                                "was not changed.")
                                 .arg(r.lostPages).arg(r.totalPages));
        break;
    case OrganizerWriter::Error::WriteFailed:
        QMessageBox::warning(this, tr("Save failed"),
                             tr("The organized document could not be written to "
                                "\"%1\". Your PDF was not changed.")
                                 .arg(QFileInfo(outPath).fileName()));
        break;
    case OrganizerWriter::Error::None:
        break;
    }
    return false;
}

QList<const PageEntry *> PdfOrganizerDialog::pagesToSave() const
{
    QList<const PageEntry *> pages;
#ifndef OPENPDF_MOBILE  // here the selection only says which pages the buttons move or turn
    for (const PageEntry &e : m_pages) {
        if (e.selected)
            pages.append(&e);
    }
    if (!pages.isEmpty())
        return pages;
#endif

    pages.reserve(m_pages.size());
    for (const PageEntry &e : m_pages)
        pages.append(&e);
    return pages;
}

bool PdfOrganizerDialog::writeForTest(const WriteGrant &output)
{
    return writePdf(output);
}

// Both write the working copy the document view handed over; the view takes
// it into the history, and Save As then saves the document like any other.
void PdfOrganizerDialog::save()
{
    if (m_pages.isEmpty()) {
        QMessageBox::warning(this, tr("Empty"),
                             tr("Add at least one page before saving."));
        return;
    }
    if (!m_workingCopy || !writePdf(*m_workingCopy)) return;
    m_resultPath = m_workingCopy->path();
    m_saveAsPath.clear();
    accept();
}

void PdfOrganizerDialog::saveAs()
{
    if (m_pages.isEmpty()) {
        QMessageBox::warning(this, tr("Empty"),
                             tr("Add at least one page before saving."));
        return;
    }

#ifdef OPENPDF_MOBILE
    const QString outPath = FileAccess::saveFile(
#else
    const QString outPath = QFileDialog::getSaveFileName(
#endif
        this, tr("Save PDF As"), m_targetPath, tr("PDF files (*.pdf)"));
    if (outPath.isEmpty() || !m_workingCopy || !writePdf(*m_workingCopy)) {
#ifdef OPENPDF_MOBILE
        if (!outPath.isEmpty()) FileAccess::dropEmpty(outPath);
#endif
        return;
    }
    m_resultPath = m_workingCopy->path();
    m_saveAsPath = outPath;
    accept();
}

DocumentHistory::Change PdfOrganizerDialog::appliedChange() const
{
    using Kind = DocumentHistory::Kind;

    const QList<const PageEntry *> pages = pagesToSave();
    DocumentHistory::Change c;
    c.kind  = Kind::PagesOrganized;
    c.count = static_cast<int>(pages.size());

    QList<int> survivors;
    QSet<int>  seen;
    int rotated = 0, added = 0;
    int firstRotatedPos = -1, firstAddedPos = -1, rotation = 0;

    for (int i = 0; i < pages.size(); ++i) {
        const PageEntry &e = *pages[i];
        const bool fromSource = !e.isBlank && !m_initialPath.isEmpty()
                             && e.pdfPath == m_initialPath && !seen.contains(e.pageIndex);
        if (fromSource) {
            seen.insert(e.pageIndex);
            survivors.append(e.pageIndex);
        } else {
            if (added++ == 0) firstAddedPos = i;
        }
        if (e.rotation != 0) {
            if (rotated++ == 0) { firstRotatedPos = i; rotation = e.rotation; }
        }
    }

    const int deleted = qMax(0, m_initialCount - static_cast<int>(survivors.size()));
    int firstDeleted = -1;
    if (deleted > 0) {
        for (int p = 0; p < m_initialCount; ++p)
            if (!seen.contains(p)) { firstDeleted = p; break; }
    }
    const bool reordered = !std::is_sorted(survivors.cbegin(), survivors.cend());

    const int kinds = (deleted > 0) + (added > 0) + (rotated > 0) + (reordered ? 1 : 0);
    if (kinds != 1) return c;

    if (rotated > 0) {
        c.kind  = Kind::PageRotated;
        c.count = rotated;
        c.page  = firstRotatedPos;

        c.value = rotation == 270 ? -90 : rotation;
    } else if (deleted > 0) {
        c.kind  = Kind::PageDeleted;
        c.count = deleted;
        c.page  = firstDeleted;
    } else if (added > 0) {
        c.kind  = Kind::PageAdded;
        c.count = added;
        c.page  = firstAddedPos;
    } else {
        c.kind = Kind::PagesReordered;
    }
    return c;
}
