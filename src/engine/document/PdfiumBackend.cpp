#include "engine/document/PdfiumBackend.hpp"

#include "app/PdfPwStore.hpp"
#include "engine/document/OriginalContent.hpp"
#include "engine/document/PdfiumContentProvider.hpp"
#include "engine/document/PdfiumEdits.hpp"
#include "engine/document/PdfiumFonts.hpp"
#include "engine/document/PdfiumForms.hpp"
#include "engine/document/PdfiumImages.hpp"
#include "engine/document/PdfiumLines.hpp"
#include "engine/document/PdfiumLock.hpp"
#include "engine/document/PdfiumPageSpace.hpp"
#include "engine/document/PdfiumScanText.hpp"
#include "engine/document/PdfiumWriter.hpp"
#include "engine/edit/ContentMap.hpp"
#include "engine/edit/ContentModel.hpp"
#include "engine/edit/EditSession.hpp"

#include <fpdf_edit.h>
#include <fpdf_annot.h>
#include <fpdf_doc.h>

#include <QDebug>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace {

int g_pdfiumUsers = 0;

void retainPdfium()
{
    if (g_pdfiumUsers++ > 0) return;
    FPDF_LIBRARY_CONFIG config;
    config.version          = 2;
    config.m_pUserFontPaths = nullptr;
    config.m_pIsolate       = nullptr;
    config.m_v8EmbedderSlot = 0;
    FPDF_InitLibraryWithConfig(&config);
}

void releasePdfium()
{
    if (--g_pdfiumUsers > 0) return;
    FPDF_DestroyLibrary();
}

FPDF_DOCUMENT loadWith(const QByteArray &utf8Path, const QString &password,
                       unsigned long *error)
{
    PdfiumLock lock;
    const QByteArray pw = password.toUtf8();
    FPDF_DOCUMENT doc = FPDF_LoadDocument(utf8Path.constData(),
                                          pw.isEmpty() ? nullptr : pw.constData());
    *error = doc ? FPDF_ERR_SUCCESS : FPDF_GetLastError();
    return doc;
}


QString bookmarkTitle(FPDF_BOOKMARK bookmark)
{
    const unsigned long bytes = FPDFBookmark_GetTitle(bookmark, nullptr, 0);
    if (bytes <= sizeof(char16_t)) return {};

    std::vector<char16_t> buffer((bytes + sizeof(char16_t) - 1)
                                 / sizeof(char16_t));
    const unsigned long written = FPDFBookmark_GetTitle(
        bookmark, buffer.data(), static_cast<unsigned long>(
            buffer.size() * sizeof(char16_t)));
    if (written <= sizeof(char16_t)) return {};
    return QString::fromUtf16(buffer.data(),
                              static_cast<qsizetype>(written / sizeof(char16_t) - 1));
}

int bookmarkPage(FPDF_DOCUMENT document, FPDF_BOOKMARK bookmark, bool &supported)
{
    FPDF_DEST dest = FPDFBookmark_GetDest(document, bookmark);
    if (!dest) {
        FPDF_ACTION action = FPDFBookmark_GetAction(bookmark);
        if (action) {
            if (FPDFAction_GetType(action) != PDFACTION_GOTO) {
                supported = false;
                return -1;
            }
            dest = FPDFAction_GetDest(document, action);
        }
    }
    return dest ? FPDFDest_GetDestPageIndex(document, dest) : -1;
}

QList<PdfBookmark> bookmarkLevel(FPDF_DOCUMENT document, FPDF_BOOKMARK parent,
                                 int depth, int &remaining)
{
    QList<PdfBookmark> result;
    if (depth >= 64 || remaining <= 0) return result;

    for (FPDF_BOOKMARK item = FPDFBookmark_GetFirstChild(document, parent);
         item && remaining > 0;
         item = FPDFBookmark_GetNextSibling(document, item)) {
        --remaining;
        PdfBookmark bookmark;
        bookmark.title    = bookmarkTitle(item).trimmed();
        bookmark.page     = bookmarkPage(document, item, bookmark.supported);
        bookmark.expanded = FPDFBookmark_GetCount(item) >= 0;
        bookmark.children = bookmarkLevel(document, item, depth + 1, remaining);
        if (bookmark.title.isEmpty())
            bookmark.title = QStringLiteral("Untitled bookmark");
        result.append(std::move(bookmark));
    }
    return result;
}

int jumpPage(FPDF_DOCUMENT document, FPDF_LINK link, FPDF_ACTION action)
{
    if (action && FPDFAction_GetType(action) != PDFACTION_GOTO) return -1;
    // Answers for /Dest and for the action's /D, given as an array or by name.
    const FPDF_DEST dest = FPDFLink_GetDest(document, link);
    return dest ? FPDFDest_GetDestPageIndex(document, dest) : -1;
}

QString markName(FPDF_PAGEOBJECTMARK mark)
{
    unsigned long bytes = 0;
    if (!mark || !FPDFPageObjMark_GetName(mark, nullptr, 0, &bytes) || bytes <= 2)
        return {};
    std::vector<unsigned short> buffer(bytes / 2 + 1, 0);
    if (!FPDFPageObjMark_GetName(mark, buffer.data(), bytes, &bytes)) return {};
    return QString::fromUtf16(reinterpret_cast<const char16_t *>(buffer.data()));
}

bool isOpenPdfLinkStyle(FPDF_PAGEOBJECT object)
{
    const int count = FPDFPageObj_CountMarks(object);
    for (int i = 0; i < count; ++i)
        if (markName(FPDFPageObj_GetMark(object, static_cast<unsigned long>(i)))
                == QLatin1String("OpenPDFLinkStyle"))
            return true;
    return false;
}

bool objectTouches(FPDF_PAGEOBJECT object, const QList<QRectF> &rects,
                   const PdfiumPageSpace &space)
{
    float left = 0, bottom = 0, right = 0, top = 0;
    if (!FPDFPageObj_GetBounds(object, &left, &bottom, &right, &top)) return false;
    const QRectF bounds = space.toView(left, bottom, right, top);
    for (const QRectF &rect : rects)
        if (rect.intersects(bounds) || rect.contains(bounds.center())) return true;
    return false;
}

}

PdfiumBackend::PdfiumBackend()
{
    PdfiumLock lock;
    retainPdfium();
}

PdfiumBackend::~PdfiumBackend()
{
    PdfiumLock lock;
    dropBackgroundPages();
    dropReadPages();
    {
        std::lock_guard guard(m_metricsMutex);
        m_metricsCache.clear();
    }
    m_scanText.reset();
    m_shownOnScan.clear();
    m_scanPatches.clear();
    m_scanPictures.clear();
    dropFormDoc();
    m_docForms.reset();
    if (m_doc) {
        PdfiumFonts::releaseFonts(m_doc);
        FPDF_CloseDocument(m_doc);
    }
    releasePdfium();
}

bool PdfiumBackend::open(const QString &path, const PasswordAsker &ask)
{
    if (path.isEmpty()) return false;
    const QByteArray utf8 = path.toUtf8();

    unsigned long error = FPDF_ERR_SUCCESS;
    FPDF_DOCUMENT opened = loadWith(utf8, PdfPwStore::get(path), &error);

    for (int attempt = 0; ask && !opened && error == FPDF_ERR_PASSWORD;
         ++attempt) {
        const std::optional<QString> entered = ask(path, attempt > 0);
        if (!entered) break;
        opened = loadWith(utf8, *entered, &error);
        if (opened) {

            PdfPwStore::set(path, *entered);
        }
    }

    if (!opened) {
        qWarning() << "PdfiumBackend: could not open" << path
                   << "- error" << error;

        return false;
    }

    PdfiumLock lock;
    dropBackgroundPages();
    dropReadPages();
    m_scanText.reset();
    m_shownOnScan.clear();
    m_scanPatches.clear();
    m_scanPictures.clear();
    m_scanInk.clear();
    dropFormDoc();
    m_docForms.reset();
    if (m_doc) {
        PdfiumFonts::releaseFonts(m_doc);
        FPDF_CloseDocument(m_doc);
    }
    m_doc  = opened;
    m_docForms = std::make_unique<PdfiumForms>(m_doc);
    m_path = path;
    m_pageSizes.clear();
    for (int page = 0, count = FPDF_GetPageCount(m_doc); page < count; ++page) {
        FS_SIZEF size {};
        FPDF_GetPageSizeByIndexF(m_doc, page, &size);
        m_pageSizes.push_back(QSizeF(size.width, size.height));
    }
    return true;
}

void PdfiumBackend::close()
{
    PdfiumLock lock;
    dropBackgroundPages();
    dropReadPages();
    {
        std::lock_guard guard(m_metricsMutex);
        m_metricsCache.clear();
    }
    m_scanText.reset();
    m_shownOnScan.clear();
    m_scanPatches.clear();
    m_scanPictures.clear();
    m_scanInk.clear();
    dropFormDoc();
    m_docForms.reset();
    if (m_doc) {
        PdfiumFonts::releaseFonts(m_doc);
        FPDF_CloseDocument(m_doc);
        m_doc = nullptr;
    }
    m_path.clear();
    m_pageSizes.clear();
}

int PdfiumBackend::pageCount() const
{
    return static_cast<int>(m_pageSizes.size());
}

QList<PdfBookmark> PdfiumBackend::bookmarks() const
{
    PdfiumLock lock;
    if (!m_doc) return {};
    int remaining = 10000;
    return bookmarkLevel(m_doc, nullptr, 0, remaining);
}

QList<PdfBackend::Link> PdfiumBackend::pageLinks(int page) const
{
    PdfiumLock lock;
    QList<Link> result;
    if (!m_doc || page < 0 || page >= pageCount()) return result;

    FPDF_PAGE pg = FPDF_LoadPage(m_doc, page);
    if (!pg) return result;
    const PdfiumPageSpace space(pg);

    const int count = FPDFPage_GetAnnotCount(pg);
    for (int i = 0; i < count; ++i) {
        FPDF_ANNOTATION annot = FPDFPage_GetAnnot(pg, i);
        if (!annot) continue;
        if (FPDFAnnot_GetSubtype(annot) != FPDF_ANNOT_LINK) {
            FPDFPage_CloseAnnot(annot);
            continue;
        }

        const FPDF_LINK link = FPDFAnnot_GetLink(annot);
        const FPDF_ACTION action = link ? FPDFLink_GetAction(link) : nullptr;
        FS_RECTF rect {};
        const int target = link ? jumpPage(m_doc, link, action) : -1;
        if (target >= 0 && target < pageCount() && FPDFAnnot_GetRect(annot, &rect)) {
            Link jump;
            jump.bounds     = space.toView(rect.left, rect.bottom, rect.right, rect.top);
            jump.targetPage = target;
            result.append(std::move(jump));
        }
        if (!action || FPDFAction_GetType(action) != PDFACTION_URI
                || !FPDFAnnot_GetRect(annot, &rect)) {
            FPDFPage_CloseAnnot(annot);
            continue;
        }

        const unsigned long bytes = FPDFAction_GetURIPath(m_doc, action, nullptr, 0);
        if (bytes > 1) {
            std::vector<char> buffer(bytes, 0);
            if (FPDFAction_GetURIPath(m_doc, action, buffer.data(), bytes) > 1) {
                Link item;
                item.bounds = space.toView(rect.left, rect.bottom, rect.right, rect.top);
                item.url = QString::fromUtf8(buffer.data());
                const int quadCount = FPDFLink_CountQuadPoints(link);
                for (int quadIndex = 0; quadIndex < quadCount; ++quadIndex) {
                    FS_QUADPOINTSF quad {};
                    if (!FPDFLink_GetQuadPoints(link, quadIndex, &quad)) continue;
                    const float minX = std::min({ quad.x1, quad.x2, quad.x3, quad.x4 });
                    const float maxX = std::max({ quad.x1, quad.x2, quad.x3, quad.x4 });
                    const float minY = std::min({ quad.y1, quad.y2, quad.y3, quad.y4 });
                    const float maxY = std::max({ quad.y1, quad.y2, quad.y3, quad.y4 });
                    item.textRects.append(space.toView(minX, minY, maxX, maxY));
                }
                if (item.textRects.isEmpty()) item.textRects.append(item.bounds);
                const int objectCount = FPDFPage_CountObjects(pg);
                for (int objectIndex = 0; objectIndex < objectCount; ++objectIndex) {
                    FPDF_PAGEOBJECT object = FPDFPage_GetObject(pg, objectIndex);
                    if (object && isOpenPdfLinkStyle(object)
                            && objectTouches(object, item.textRects, space)) {
                        item.styledByOpenPdf = true;
                        break;
                    }
                }
                if (item.bounds.isValid() && !item.url.isEmpty())
                    result.append(std::move(item));
            }
        }
        FPDFPage_CloseAnnot(annot);
    }
    FPDF_ClosePage(pg);
    return result;
}

QList<PdfBackend::PageImage> PdfiumBackend::pageImages(int page) const
{
    PdfiumLock lock;
    QList<PageImage> result;
    if (!m_doc || page < 0 || page >= pageCount()) return result;
    FPDF_PAGE pg = FPDF_LoadPage(m_doc, page);
    if (!pg) return result;
    for (const PdfiumImages::Found &found : PdfiumImages::find(pg))
        result.append({ found.key, found.visible });
    FPDF_ClosePage(pg);
    return result;
}

QImage PdfiumBackend::pageImage(int page, const QList<int> &key) const
{
    PdfiumLock lock;
    if (!m_doc || page < 0 || page >= pageCount()) return {};
    FPDF_PAGE pg = FPDF_LoadPage(m_doc, page);
    if (!pg) return {};
    QImage image;
    for (const PdfiumImages::Found &found : PdfiumImages::find(pg))
        if (found.key == key) { image = PdfiumImages::extract(m_doc, pg, found); break; }
    FPDF_ClosePage(pg);
    return image;
}

QByteArray PdfiumBackend::imageBlend(int page, const QList<int> &key) const
{
    // The file is followed only where it holds as many objects as PDFium reads from it.
    const OriginalContent::Blends blends = OriginalContent::blends(m_path, page);
    PdfiumLock lock;
    if (!m_doc || key.isEmpty() || page < 0 || page >= pageCount()) return {};
    FPDF_PAGE pg = FPDF_LoadPage(m_doc, page);
    if (!pg) return {};
    bool agrees = blends.counts.value({}, -1) == FPDFPage_CountObjects(pg);
    FPDF_PAGEOBJECT object = agrees ? FPDFPage_GetObject(pg, key[0]) : nullptr;
    for (int n = 1; agrees && n < key.size(); ++n) {
        agrees = object && FPDFPageObj_GetType(object) == FPDF_PAGEOBJ_FORM
              && blends.counts.value(key.first(n), -1) == FPDFFormObj_CountObjects(object);
        object = agrees ? FPDFFormObj_GetObject(object, static_cast<unsigned long>(key[n])) : nullptr;
    }
    FPDF_ClosePage(pg);
    if (!object) return {};
    for (qsizetype n = key.size(); n > 0; --n)
        if (const QByteArray mode = blends.modes.value(key.first(n)); !mode.isEmpty()) return mode;
    return QByteArrayLiteral("Normal");
}

QSizeF PdfiumBackend::pageSizePts(int page) const
{
    if (page < 0 || page >= pageCount()) return {};
    return m_pageSizes[static_cast<size_t>(page)];
}

QSize PdfiumBackend::pixelSize(int page, qreal scale) const
{

    const QSizeF pts = pageSizePts(page);
    return QSize(qRound(pts.width() * scale), qRound(pts.height() * scale));
}

std::unique_ptr<ContentProvider> PdfiumBackend::makeContentProvider() const
{
    if (!m_doc) return nullptr;
    return std::make_unique<PdfiumContentProvider>(
        m_doc, [this](int page, FPDF_PAGE &pg, FPDF_TEXTPAGE &text, QList<QRectF> &boxes) {
            pg   = readPage(page);
            text = readText(page);
            if (!pg || !text || !readScan(page, pg, text)) return false;
            boxes = m_scanText->boxes(page);
            return true;
        });
}

bool PdfiumBackend::saveWithEdits(const WriteGrant &output,
                                  const EditSession &session,
                                  const std::function<bool()> &cancelled) const
{
    return PdfiumWriter::save(m_path, output, session, cancelled);
}

TextBlock PdfiumBackend::textAt(int page, const QPointF &pdfPt,
                                const QList<QRectF> &exclude) const
{
    PdfiumLock lock;
    const std::vector<PdfiumLine> lines =
        linesOfPage(page, exclude, {}, {}, LineSplit::Blocks);

    // Each line is measured in its own direction.
    const auto offsets = [&pdfPt](const PdfiumLine &line) {
        const QRectF &r = line.rect;
        const QPointF p = QTransform().rotate(-line.turn).map(pdfPt);
        return QPointF(qMax(0.0, qMax(r.left() - p.x(), p.x() - r.right())),
                       qMax(0.0, qMax(r.top()  - p.y(), p.y() - r.bottom())));
    };
    // Of lines whose boxes overlap there, as of a skewed scan, the one whose letters lie nearest.
    const auto nearestLetter = [&pdfPt](const PdfiumLine &line) {
        double nearest = std::numeric_limits<double>::max();
        for (const QPointF &at : line.charIn)
            nearest = std::min(nearest, std::hypot(at.x() - pdfPt.x(), at.y() - pdfPt.y()));
        return nearest;
    };
    const PdfiumLine *best = nullptr;
    double bestDist = std::numeric_limits<double>::max();
    double bestLetter = std::numeric_limits<double>::max();
    for (const PdfiumLine &line : lines) {
        const QPointF off = offsets(line);
        const double d  = off.y() * 8.0 + off.x();
        if (d > bestDist) continue;
        const double letter = nearestLetter(line);
        if (d < bestDist || letter < bestLetter) { bestDist = d; bestLetter = letter; best = &line; }
    }
    if (!best) return {};

    const QPointF off = offsets(*best);
    const bool onLine = off.y() <= qMax(2.0, best->rect.height() * 0.25);
    if (onLine ? off.x() > 100.0 : std::hypot(off.x(), off.y()) > 40.0) return {};

    return TextBlock{ page, best->shown, best->text, best->turn };
}

TextBlock PdfiumBackend::blockInRect(int page, const QRectF &rect,
                                     const QList<QRectF> &exclude) const
{
    PdfiumLock lock;
    QRectF  bounds;
    QString text;
    int     turn = -1;
    for (const PdfiumLine &line :
             linesOfPage(page, exclude, {}, {}, LineSplit::Blocks)) {
        if (!rect.contains(line.shown.center()) || (turn >= 0 && line.turn != turn)) continue;
        turn = line.turn;
        if (!text.isEmpty()) text += QLatin1Char('\n');
        text  += line.text;
        bounds = bounds.isNull() ? line.shown : bounds.united(line.shown);
    }
    if (bounds.isNull()) return {};
    return TextBlock{ page, bounds, text, turn };
}

QList<QRectF> PdfiumBackend::glyphRects(int page, const QRectF &area,
                                        const QList<QRectF> &exclude) const
{
    PdfiumLock lock;
    QList<QRectF> out;
    for (const PdfiumLine &line :
             linesOfPage(page, exclude, {}, {}, LineSplit::Blocks))
        if (area.contains(line.shown.center())) out.append(line.shown);
    return out;
}

QList<TextLayout::OriginalLine> PdfiumBackend::originalLines(
    int page, const QRectF &area, const QList<QRectF> &exclude, const QTransform &frame) const
{
    PdfiumLock lock;
    QList<TextLayout::OriginalLine> out;
    for (const PdfiumLine &line :
             linesOfPage(page, exclude, {}, {}, LineSplit::Blocks)) {
        // Only lines that stand upright in the frame, moved into it.
        const QTransform into = QTransform().rotate(line.turn) * frame;
        if (std::abs(into.m11() - 1.0) > 1e-6 || std::abs(into.m22() - 1.0) > 1e-6
                || std::abs(into.m12()) > 1e-6 || std::abs(into.m21()) > 1e-6)
            continue;
        if (!area.contains(frame.map(line.shown.center()))) continue;
        const QPointF by(into.dx(), into.dy());
        TextLayout::OriginalLine o;
        o.rect        = line.rect.translated(by);
        o.text        = line.text;
        o.baseline    = line.baseline + by.y();
        o.charX       = line.charX;
        for (double &x : o.charX) x += by.x();
        o.objectStart = line.objectStart;
        o.endX        = line.endX + by.x();
        out.append(o);
    }
    return out;
}

bool PdfiumBackend::hasSelectableText(int page) const
{
    PdfiumLock lock;
    if (!m_doc) return false;
    FPDF_TEXTPAGE tp = readText(page);
    const int chars = tp ? FPDFText_CountChars(tp) : 0;

#ifdef OPENPDF_MOBILE
    // A page of a few words or none at all is no scan while nothing else is on it, and
    // reading it would keep a finger waiting.
    if (chars < 16) {
        FPDF_PAGE pg = tp ? readPage(page) : nullptr;
        const int objects = pg ? FPDFPage_CountObjects(pg) : -1;
        for (int i = 0; i < objects; ++i)
            if (FPDFPageObj_GetType(FPDFPage_GetObject(pg, i)) != FPDF_PAGEOBJ_TEXT) return false;
        return objects >= 0;
    }
#endif
    return chars >= 16;
}

bool PdfiumBackend::hiddenText(int page, const QRectF &area) const
{
    // An OCR layer over a scan: every character there is drawn invisibly.
    PdfiumLock lock;
    if (!m_doc) return false;
    FPDF_PAGE pg = readPage(page);
    FPDF_TEXTPAGE tp = readText(page);
    if (!pg || !tp) return false;
    readScan(page, pg, tp);
    const PdfiumPageSpace space(pg);
    bool any = false;
    for (int i = 0, n = FPDFText_CountChars(tp); i < n; ++i) {
        double l = 0, r = 0, b = 0, t = 0;
        if (FPDFText_IsGenerated(tp, i) == 1 || !FPDFText_GetCharBox(tp, i, &l, &r, &b, &t)) continue;
        const uint code = FPDFText_GetUnicode(tp, i);
        if (code <= 32 || !area.contains(space.toView(l, b, r, t).center())) continue;
        FPDF_PAGEOBJECT obj = FPDFText_GetTextObject(tp, i);
        const int mode = obj ? FPDFTextObj_GetTextRenderMode(obj) : -1;
        if (mode != FPDF_TEXTRENDERMODE_INVISIBLE && mode != FPDF_TEXTRENDERMODE_CLIP) return false;
        any = true;
    }
    return any;
}

namespace {

FPDF_FONT fontAtPoint(FPDF_PAGE pg, const QPointF &pdfPt)
{
    const PdfiumPageSpace space(pg);
    FPDF_FONT best = nullptr;
    double bestArea = 0.0;
    const int count = FPDFPage_CountObjects(pg);
    for (int i = 0; i < count; ++i) {
        FPDF_PAGEOBJECT obj = FPDFPage_GetObject(pg, i);
        if (!obj || FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_TEXT) continue;
        float left = 0, bottom = 0, right = 0, top = 0;
        if (!FPDFPageObj_GetBounds(obj, &left, &bottom, &right, &top)) continue;
        const QRectF box = space.toView(left, bottom, right, top);
        if (!box.adjusted(-2, -2, 2, 2).contains(pdfPt)) continue;
        const double area = box.width() * box.height();
        if (best && area >= bestArea) continue;
        best     = FPDFTextObj_GetFont(obj);
        bestArea = area;
    }
    return best;
}

double widthWithFallback(FPDF_DOCUMENT doc, FPDF_PAGE page, FPDF_FONT font,
                         const QString &text, double sizePt)
{
    QList<uint> unverified;
    for (const uint cp : text.toUcs4())
        if (!QChar::isSpace(cp) && !unverified.contains(cp)
                && PdfiumFonts::hasGlyph(font, cp))
            unverified.append(cp);
    const QSet<uint> decodable = PdfiumFonts::decodable(doc, page, font, unverified);
    double width = 0.0;
    for (const char32_t cp : text.toUcs4()) {
        FPDF_FONT used = font;
        const bool own = QChar::isSpace(cp)
            || (PdfiumFonts::hasGlyph(font, cp) && decodable.contains(uint(cp)));
        if (!own)
            used = PdfiumFonts::fallbackFont(doc, font, cp);
        if (used) width += PdfiumFonts::glyphWidth(used, cp, sizePt);
    }
    return width;
}

}

double PdfiumBackend::textWidthPt(int page, const QPointF &pdfPt,
                                  const QString &text, double sizePt) const
{
    PdfiumLock lock;
    if (!m_doc || text.isEmpty() || sizePt <= 0.0) return text.isEmpty() ? 0.0 : -1.0;
    FPDF_PAGE pg = readPage(page);
    if (!pg) return -1.0;
    FPDF_FONT font = fontAtPoint(pg, pdfPt);
    const double width = font && !PdfiumFonts::isType3(font)
                             ? widthWithFallback(m_doc, pg, font, text, sizePt) : -1.0;
    return width;
}

double PdfiumBackend::standardTextWidthPt(const QString &family, bool bold,
                                          bool italic, const QString &text,
                                          double sizePt) const
{
    PdfiumLock lock;
    if (!m_doc || sizePt <= 0.0) return -1.0;
    if (text.isEmpty()) return 0.0;
    FPDF_FONT font = FPDFText_LoadStandardFont(
        m_doc, PdfiumFonts::standardFontFor(family, bold, italic).constData());
    if (!font) return -1.0;
    const double width = widthWithFallback(m_doc, nullptr, font, text, sizePt);
    FPDFFont_Close(font);
    return width;
}

bool PdfiumBackend::canEmbedFont(const QString &family, bool bold,
                                 bool italic) const
{
    PdfiumLock lock;
    return !PdfiumFonts::fontData(family, bold, italic).isEmpty();
}

TextLayout::Metrics PdfiumBackend::editMetrics(const EditSession::Edit &edit) const
{
    // The box's place only moves the result's origin, its height only counts
    // without a font size and its shape not at all, and the text only needs
    // its characters measured; the editor asks again on every zoom step and
    // keystroke, which must not wait for PDFium.
    EditSession::Edit key = edit;
    key.pdfBounds  = edit.fontSizePt > 0.0 ? QRectF() : QRectF(0, 0, 0, edit.pdfBounds.height());
    key.box.bounds = QRectF();
    key.newText    = QString();
    key.sources    = TextLayout::distinctSources(edit.sources);
    key.marks      = TextLayout::distinctMarks(edit.marks);
    {
        std::lock_guard guard(m_metricsMutex);
        for (const auto &[known, metrics] : m_metricsCache)
            if (known == key && metrics.covers(edit.newText, edit.sources, edit.marks)) {
                TextLayout::Metrics out = metrics;
                out.boxTopLeft = edit.pdfBounds.topLeft();
                return out;
            }
    }
    PdfiumLock lock;
    if (!m_doc || edit.page < 0) return {};
    FPDF_PAGE pg = readPage(edit.page);
    if (!pg) return {};
    const TextLayout::Metrics metrics = PdfiumEdits::metrics(m_doc, pg, readText(edit.page), edit);
    std::lock_guard guard(m_metricsMutex);
    constexpr int kKept = 32;
    m_metricsCache.prepend({ key, metrics });
    if (m_metricsCache.size() > kKept) m_metricsCache.removeLast();
    return metrics;
}

QList<TextLayout::OriginalLine> PdfiumBackend::editLines(
    const EditSession::Edit &edit, QList<QList<TextLayout::Source>> *sources,
    QList<QList<TextLayout::Mark>> *marks) const
{
    PdfiumLock lock;
    if (!m_doc || edit.page < 0) return {};
    FPDF_PAGE pg = readPage(edit.page);
    if (!pg) return {};
    return PdfiumEdits::laidLines(m_doc, pg, readText(edit.page), edit, sources, marks);
}

QString PdfiumBackend::embeddedFontFamily(int page, const QPointF &pdfPt) const
{
    PdfiumLock lock;
    if (!m_doc) return {};
    FPDF_PAGE pg = readPage(page);
    if (!pg) return {};
    return PdfiumFonts::registerWithQt(fontAtPoint(pg, pdfPt));
}

bool PdfiumBackend::exactFontAt(int page, const QPointF &pdfPt) const
{
    // Whether text set anew at the point can be written in the font it has:
    // PDFium writes no Type 3 font, and a font left out of the file must be installed.
    PdfiumLock lock;
    if (!m_doc) return true;
    FPDF_PAGE pg = readPage(page);
    FPDF_FONT font = pg ? fontAtPoint(pg, pdfPt) : nullptr;
    if (!font) return true;
    if (PdfiumFonts::isType3(font)) return false;
    // An embedded program is written itself, or a copy of it.
    if (FPDFFont_GetIsEmbedded(font) == 1) return true;
    // So is one of the fourteen every reader has.
    char raw[128] = {};
    FPDFFont_GetBaseFontName(font, raw, sizeof raw);
    static const QStringList kBase14 { "Helvetica", "Times", "Courier", "Symbol", "ZapfDingbats" };
    const QString name = QString::fromLatin1(raw);
    for (const QString &base : kBase14)
        if (name == base || name.startsWith(base + u'-') || (base == "Times" && name.startsWith("Times-")))
            return true;
    const PdfiumFonts::Face face = PdfiumFonts::faceOf(font);
    return !face.family.isEmpty() && PdfiumFonts::hasFace(face.family, face.bold, face.italic);
}

PdfBackend::Selection PdfiumBackend::selectPage(int page,
                                                const std::optional<QPointF> &from,
                                                const std::optional<QPointF> &to) const
{
    PdfiumLock lock;
    Selection out;
    for (const PdfiumLine &line :
             linesOfPage(page, {}, from, to, LineSplit::Baseline)) {
        out.rects.append(line.shown);
        if (!out.text.isEmpty()) {
            out.text += QLatin1Char('\n');
            out.sources.append(TextLayout::Source{});
        }
        out.text += line.text;
        // Where each character sits, so a copy can take its style along.
        for (qsizetype k = 0; k < line.text.size(); ++k)
            out.sources.append({ page, line.charIn.value(k, QPointF(line.rect.left(), line.baseline - 1.0)),
                                 line.charRise.value(k) });
        out.lines.append({ line.rect, line.text, line.baseline, line.charX, line.objectStart, line.endX });
    }
    return out;
}

QList<PdfBackend::TextMatch> PdfiumBackend::findText(const QString &text) const
{
    QList<TextMatch> matches;
    for (int page = 0; page < pageCount(); ++page) matches += findTextOnPage(page, text);
    return matches;
}

QList<PdfBackend::TextMatch> PdfiumBackend::findTextOnPage(int page, const QString &text) const
{
    PdfiumLock lock;
    QList<TextMatch> matches;
    if (!m_doc || text.isEmpty() || page < 0 || page >= pageCount()) return matches;

    std::vector<unsigned short> needle;
    needle.reserve(static_cast<size_t>(text.size()) + 1);
    for (const QChar ch : text)
        needle.push_back(ch.unicode());
    needle.push_back(0);

    FPDF_PAGE pg = FPDF_LoadPage(m_doc, page);
    if (!pg) return matches;
    FPDF_TEXTPAGE textPage = FPDFText_LoadPage(pg);
    if (!textPage) {
        FPDF_ClosePage(pg);
        return matches;
    }

    FPDF_SCHHANDLE search = FPDFText_FindStart(textPage, needle.data(), 0, 0);
    const PdfiumPageSpace space(pg);
    while (search && FPDFText_FindNext(search)) {
        const int start = FPDFText_GetSchResultIndex(search);
        const int count = FPDFText_GetSchCount(search);
        TextMatch match;
        match.page = page;

        const int rectCount = FPDFText_CountRects(textPage, start, count);
        for (int i = 0; i < rectCount; ++i) {
            double left = 0.0, top = 0.0, right = 0.0, bottom = 0.0;
            if (!FPDFText_GetRect(textPage, i, &left, &top, &right, &bottom))
                continue;
            match.rects.append(space.toView(left, bottom, right, top));
        }
        if (!match.rects.isEmpty()) matches.append(std::move(match));
    }

    if (search) FPDFText_FindClose(search);
    FPDFText_ClosePage(textPage);
    FPDF_ClosePage(pg);
    return matches;
}
