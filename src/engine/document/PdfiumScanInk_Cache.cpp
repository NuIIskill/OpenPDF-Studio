#include "engine/document/PdfiumScanInk.hpp"

#include "engine/document/PdfiumImages.hpp"
#include "engine/edit/ScanRules.hpp"

#include <fpdf_edit.h>

namespace PdfiumScanInk {

QImage Cache::find(int page, const QRect &px, int pageWidthPx, bool cleared) const
{
    for (const Entry &e : m_entries)
        if (e.page == page && e.px == px && e.pageWidthPx == pageWidthPx && e.cleared == cleared) return e.pixels;
    return {};
}

void Cache::add(int page, const QRect &px, int pageWidthPx, const QImage &pixels, bool cleared)
{
    constexpr qsizetype kMost = 2048;
    if (m_entries.size() >= kMost) m_entries.remove(0, kMost / 4);
    m_entries.append({ page, px, pageWidthPx, pixels, cleared });
}

bool Cache::findLook(const QString &key, Look *look) const
{
    for (const auto &[k, l] : m_looks)
        if (k == key) { *look = l; return true; }
    return false;
}

void Cache::addLook(const QString &key, const Look &look)
{
    constexpr qsizetype kMost = 64;
    if (m_looks.size() >= kMost) m_looks.remove(0, kMost / 4);
    m_looks.append({ key, look });
}

bool Cache::findLetters(int page, int pageWidthPx, QList<QRect> *letters) const
{
    for (const Letters &l : m_letters)
        if (l.page == page && l.pageWidthPx == pageWidthPx) { *letters = l.boxes; return true; }
    return false;
}

void Cache::addLetters(int page, int pageWidthPx, const QList<QRect> &letters)
{
    constexpr qsizetype kMost = 8;
    if (m_letters.size() >= kMost) m_letters.removeFirst();
    m_letters.append({ page, pageWidthPx, letters });
}

QImage Cache::findWhole(int page, const QSize &pagePx) const
{
    for (const Whole &w : m_wholes)
        if (w.page == page && w.pagePx == pagePx) return w.pixels;
    return {};
}

void Cache::addWhole(int page, const QSize &pagePx, const QImage &pixels)
{
    constexpr qsizetype kMost = 2;
    if (m_wholes.size() >= kMost) m_wholes.removeFirst();
    m_wholes.append({ page, pagePx, pixels });
}

void Cache::clear()
{
    m_entries.clear();
    m_looks.clear();
    m_letters.clear();
    m_wholes.clear();
}

}
