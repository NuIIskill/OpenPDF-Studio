#include "ui/edit/EditOpener.hpp"

#include "engine/document/DocumentSource.hpp"
#include "ui/edit/EditOpen.hpp"
#include "ui/view/PageCanvas.hpp"
#include "ui/view/ZoomController.hpp"

#include <QFontMetricsF>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <optional>
#include <QLabel>

bool EditOpener::findAtPoint(EditOpen &o)
{
    if (m_session->findEditAt(o.page, o.pdfPt, &o.sessionEdit, m_layer)) {
        o.block         = TextBlock{ o.page, o.sessionEdit.pdfBounds,
                                     o.sessionEdit.newText };
        o.isSessionEdit = true;
    }

    if (!o.isSessionEdit && m_src->contentProvider())
        o.contentItem = m_src->contentProvider()->itemAt(o.page, o.pdfPt);

    if (!o.isSessionEdit && !o.contentItem.isValid() && m_src->contentProvider()) {
        const ContentItem nonText = m_src->contentProvider()->itemAt(
            o.page, o.pdfPt,
            contentTypeBit(ContentItem::Type::Image)
                | contentTypeBit(ContentItem::Type::Media),
            0.0);
        if (nonText.isValid()) {
            const double pageArea = o.pageSize.width() * o.pageSize.height();
            const double itemArea = nonText.bounds.width()
                                  * nonText.bounds.height();
            if (pageArea > 0.0 && itemArea / pageArea < 0.8)
                return false;
        }
    }

    if (!o.isSessionEdit && o.contentItem.isFormField())
        o.block = TextBlock{ o.page, o.contentItem.bounds, o.contentItem.text };

    if (!o.block.isValid()) {
        if (auto *backend = m_src->backend())
            o.block = backend->textAt(o.page, o.pdfPt, o.erasedZones);
    }

    // A click beside document text edited before opens it, as it did before
    // the edit, unless other text of the document lies nearer.
    if (!o.isSessionEdit && !o.contentItem.isFormField()) {
        const EditSession::Edit *near = nullptr;
        double nearest = 40.0;
        for (const EditSession::Edit &e : m_session->edits()) {
            if (e.page != o.page || e.newText.isEmpty() || !e.formField.isEmpty()
                    || e.sourceRect.isNull())
                continue;
            const double d = distanceTo(EditSession::shownBounds(e), o.pdfPt);
            if (d <= nearest) { nearest = d; near = &e; }
        }
        if (near && (!o.block.isValid() || nearest < distanceTo(o.block.pdfBounds, o.pdfPt))) {
            o.sessionEdit   = *near;
            o.block         = TextBlock{ o.page, near->pdfBounds, near->newText };
            o.isSessionEdit = true;
            o.contentItem   = ContentItem{};
        }
    }
    return true;
}

void EditOpener::setTurn(EditOpen &o)
{
    // Turned text is edited upright, in a frame turned back about its middle;
    // a scan lying a little askew is edited where it is.
    if (o.isSessionEdit && !qFuzzyIsNull(o.sessionEdit.box.rotationDeg)
            && !(o.sessionEdit.scanned && std::abs(o.sessionEdit.box.rotationDeg) <= kScanAskewDeg)) {
        o.turn      = o.sessionEdit.box.rotationDeg;
        o.turnPivot = o.sessionEdit.pdfBounds.center();
    } else if (o.isSessionEdit && !qFuzzyIsNull(o.sessionEdit.box.rotationDeg)) {
        o.turnPivot = o.sessionEdit.pdfBounds.center();
    } else if (!o.isSessionEdit && o.block.turn != 0 && !o.contentItem.isFormField()) {
        o.turn      = o.block.turn;
        o.turnPivot = o.block.pdfBounds.center();
        const QTransform toLocal = o.toShown().inverted();
        o.block.pdfBounds = toLocal.mapRect(o.block.pdfBounds);
        if (o.contentItem.turn != o.block.turn) o.contentItem = ContentItem{};
        if (o.contentItem.isValid()) {
            o.contentItem.bounds = toLocal.mapRect(o.contentItem.bounds);
            if (!o.contentItem.textOrigin.isNull())
                o.contentItem.textOrigin = toLocal.map(o.contentItem.textOrigin);
        }
    }
}

bool EditOpener::resolveEditTarget(const QPoint &canvasPos, EditOpen &o, int &lastCommittedPage,
                                   const QRectF &lastCommittedOrigBounds)
{
    m_ocrMissing = false;
    auto [pageIdx, pageLbl] = m_canvas->pageAtCanvasPos(canvasPos);
    if (pageIdx < 0) return false;

    o.page     = pageIdx;
    o.label    = pageLbl;
    o.scale    = PdfRenderer::screenScale(m_zoom->zoom());
    o.pdfPt    = QPointF(canvasPos - pageLbl->pos()) / o.scale;
    o.clickPt  = o.pdfPt;
    o.pageSize = m_src->renderer()->pageSizePts(pageIdx);
    o.renderer = m_src->renderer();

    o.erasedZones = m_session->blankRegions(pageIdx);

    if (!findAtPoint(o)) return false;

    // A scan another program read, or one with a little text set onto it, is read again here where that can be done.
    PdfBackend *backend = m_src->backend();
    const bool layer = m_ocr && backend && backend->hasSelectableText(pageIdx) && backend->scanBelowText(pageIdx);
    const bool scan = m_ocr && backend
                   && (layer ? !backend->hasScanText(pageIdx) : !o.block.isValid() && !backend->hasSelectableText(pageIdx));
    // Languages installed while the document is open count right away.
    if (scan) m_ocr->refresh();
    m_ocrMissing = scan && !layer && !m_ocr->isReady();
    // A scan is read once, by the same OCR as the search, and from then on
    // edited as the text it holds.
    if (scan && m_ocr->isReady() && waitForScan(pageIdx) && !o.isSessionEdit)
        o.block = backend->textAt(pageIdx, o.pdfPt, o.erasedZones);

    if (!o.block.isValid()) return false;

    if (o.block.page == lastCommittedPage &&
        o.block.pdfBounds.intersects(lastCommittedOrigBounds)) {
        lastCommittedPage = -1;
        return false;
    }
    lastCommittedPage = -1;

    // The text left beside a removed part still opens, from its gap too; the
    // text found never holds removed characters.
    const bool onText = o.block.pdfBounds.adjusted(-1, -1, 1, 1).contains(o.pdfPt);
    if (!o.isSessionEdit && ((m_session->isBlankAt(o.block.page, o.pdfPt) && !onText)
                             || (o.contentItem.isFormField()
                                 && m_session->isBlankCovering(o.block.page, o.block.pdfBounds))))
        return false;

    if (o.isSessionEdit) {
        o.pdfPt = o.block.pdfBounds.center();
    } else if (!o.contentItem.isFormField()) {
        o.pdfPt = o.block.pdfBounds.center();
        if (m_src->contentProvider()) {
            // A line read over columns has its middle between them: the text clicked comes first.
            ContentItem atBlock = m_src->contentProvider()->itemAt(o.block.page, o.clickPt, kTextualContentTypes, 0.0);
            if (!atBlock.isValid() || !atBlock.bounds.intersects(o.block.pdfBounds))
                atBlock = m_src->contentProvider()->itemAt(o.block.page, o.pdfPt);
            o.contentItem = atBlock.isFormField() ? ContentItem{} : atBlock;
        }
    }

    setTurn(o);
    if (o.contentItem.isValid() && !o.contentItem.isFormField()
            && !o.contentItem.bounds.intersects(o.block.pdfBounds))
        o.contentItem = ContentItem{};

    o.displayText = o.block.text;
    return true;
}

void EditOpener::applyEditTargetBounds(EditOpen &o)
{
    o.editPage           = o.block.page;
    o.sourcePage     = o.block.page;
    o.bounds         = o.block.pdfBounds;
    clampToPage(o, o.bounds);
    o.originalBounds = o.bounds;
    o.needsBlank     = true;
    o.eraseBounds    = o.toShown().mapRect(o.bounds);
    if (o.isSessionEdit) {
        o.needsBlank  = !o.sessionEdit.eraseRects.isEmpty();
        o.eraseBounds = o.sessionEdit.sourceRect.isNull()
                                    ? o.bounds : o.sessionEdit.sourceRect;
        const int source = o.sessionEdit.sourcePage >= 0 ? o.sessionEdit.sourcePage : o.block.page;
        for (const EditSession::Edit &e : m_session->edits()) {
            if (!e.newText.isNull() || e.pdfBounds != o.eraseBounds
                    || e.formField != o.sessionEdit.formField)
                continue;
            if (o.blankPage < 0 || e.page == source) o.blankPage = e.page;
        }
        if (o.blankPage >= 0) o.sourcePage = o.blankPage;
    }
    o.box = o.isSessionEdit ? o.sessionEdit.box : TextBoxProperties{};
    if (!o.isSessionEdit) o.box.rotationDeg = o.turn;
    o.fieldName.clear();

    if (!o.isSessionEdit && o.contentItem.isValid()) {
        if (!o.contentItem.bounds.isEmpty()) {
            const double fs = o.contentItem.fontSizePt > 0.0
                                  ? o.contentItem.fontSizePt : 12.0;
            const bool extractorUsable = o.block.pdfBounds.height() > 0.5
                                      && o.block.pdfBounds.height() <= fs * 2.5;
            if (!extractorUsable || o.contentItem.isFormField()) {
                o.bounds         = o.contentItem.bounds;
                o.originalBounds = o.contentItem.bounds;
                clampToPage(o, o.bounds);
            }
        }
        if (o.contentItem.type == ContentItem::Type::Paragraph
                || (o.contentItem.type == ContentItem::Type::TableCell
                    && o.contentItem.text.contains(u'\n'))) {

            o.paragraphBounds = true;
            TextBlock para;
            if (auto *backend = m_src->backend())
                para = backend->blockInRect(o.block.page, o.toShown().mapRect(o.contentItem.bounds),
                                            o.erasedZones);
            para.pdfBounds = o.toShown().inverted().mapRect(para.pdfBounds);

            const bool paraSane = para.isValid() && para.turn == o.block.turn
                               && para.pdfBounds.height() < o.pageSize.height() * 0.5;
            if (paraSane && !para.text.isEmpty()) {
                o.displayText    = para.text;
                o.bounds         = para.pdfBounds;
                o.originalBounds = para.pdfBounds;
                clampToPage(o, o.bounds);
            } else {
                o.paragraphBounds = false;
            }
        }
        if (o.contentItem.isFormField()) {
            o.fieldName = o.contentItem.fieldName;
            o.displayText         = o.contentItem.text;

            o.needsBlank = !o.contentItem.text.isEmpty();
        }
    }
    o.originalText = o.displayText;
    o.pdfText      = o.isSessionEdit ? o.sessionEdit.originalText
                                               : o.displayText;
    if (o.isSessionEdit)
        o.fieldName = o.sessionEdit.formField;
    // Text whose only visible form is a scan's pixels: what shows is measured there.
    if (o.isSessionEdit)
        o.scanned = o.sessionEdit.scanned;
    else if (!o.scanned && o.fieldName.isEmpty() && m_src->backend())
        // On a page read here that holds no text of its own, every line is the scan's, wherever its layer set the letters.
        o.scanned = m_src->backend()->hiddenText(o.block.page, o.toShown().mapRect(o.originalBounds))
                 || (m_src->backend()->hasScanText(o.block.page) && !m_src->backend()->hasSelectableText(o.block.page));
}

bool EditOpener::chooseFontSize(EditOpen &o)
{
    bool sizeIsExact = false;
    o.sizeChangedByUser = false;
    if (o.isSessionEdit && o.sessionEdit.fontSizePt > 0.0) {
        o.fontSizePt = qMax(4.0, o.sessionEdit.fontSizePt);
        o.sizeChangedByUser = o.sessionEdit.sizeChanged;
        sizeIsExact = true;
    } else {
        const double detectedPt = (!o.scanned && o.contentItem.isValid()
                                   && o.contentItem.fontSizePt > 0.0)
                                      ? o.contentItem.fontSizePt : 0.0;
        if (detectedPt > 0.0 && detectedPt <= 144.0) {
            const double polyEst   = o.block.pdfBounds.height() / 0.72;
            const bool   plausible = (detectedPt <= polyEst * 4.0)
                                   || (o.block.pdfBounds.height() >= 20.0);
            if (plausible) {

                o.fontSizePt = qMax(4.0, detectedPt);
                sizeIsExact = o.contentItem.fontSizeExact;
            } else {
                o.fontSizePt = qMax(4.0, qMin(polyEst, 28.0));
            }
        } else {
            const int    lineCount = qMax(1, o.displayText.count(u'\n') + 1);
            const double lineH     = qMin(o.bounds.height() / lineCount,
                                          20.0);
            o.fontSizePt = qMax(4.0, lineH / 0.72);
        }
    }

    if (!o.isSessionEdit && !o.contentItem.isFormField()) {
        const double lineGlyphH = o.block.pdfBounds.height();
        if (lineGlyphH > 4.0 && lineGlyphH < 60.0
                && o.fontSizePt > lineGlyphH * 1.5) {
            o.fontSizePt = qMax(4.0, lineGlyphH * 1.05);
            sizeIsExact = false;
        }
    }
    return sizeIsExact;
}

void EditOpener::chooseEditorFont(EditOpen &o)
{
    bool sizeIsExact = chooseFontSize(o);

    if (o.isSessionEdit) {
        o.fontFamily = o.sessionEdit.fontFamily;
        o.bold       = o.sessionEdit.bold;
        o.italic     = o.sessionEdit.italic;
        o.underline  = o.sessionEdit.underline;
        o.familyChangedByUser = o.sessionEdit.familyChanged;
        o.boldChangedByUser   = o.sessionEdit.boldChanged;
        o.italicChangedByUser = o.sessionEdit.italicChanged;
    } else if (!o.scanned && !o.contentItem.fontFamily.isEmpty()) {
        o.fontFamily = o.contentItem.fontFamily;
        o.bold       = o.contentItem.bold;
        o.italic     = o.contentItem.italic;
        o.underline  = false;
    } else {
        o.fontFamily.clear();
        o.bold       = false;
        o.italic     = false;
        o.underline  = false;
    }

    if (!o.isSessionEdit && !o.scanned && !o.contentItem.isFormField()) {
        if (auto *backend = m_src->backend()) {
            const QString embedded =
                backend->embeddedFontFamily(o.block.page, o.pdfPt);
            if (!embedded.isEmpty()) o.fontFamily = embedded;
            o.exactFont = backend->exactFontAt(o.block.page, o.pdfPt);
        }
    }

    o.colorChangedByUser = o.isSessionEdit && o.sessionEdit.colorChanged;
    o.measurable = !sizeIsExact && !o.isSessionEdit && !o.contentItem.isFormField()
                && !o.displayText.isEmpty() && o.canSample() && qFuzzyIsNull(o.turn);
    if (!o.measurable) return;

    // A scan is set in the face its pixels match, at the size its words are wide.
    ScanFont::Match &face = o.scanFace;
    face = {};
    if (o.scanned) matchScanFace(o);

    // A scan set in the face found, from its first line on, needs no other measure.
    if (face.isValid() && face.lines.value(0).sizePt > 0.0) return;
    // A scan's text layer may lie a little beside its pixels.
    const InkMetrics::MeasuredInk origInk = o.measuredInk(o.scanned ? o.inkAround(o.bounds) : o.bounds);
    QFont probe(o.fontFamily.isEmpty()
                    ? QStringLiteral("Helvetica") : o.fontFamily);
    probe.setStyleHint(QFont::SansSerif);
    probe.setBold(o.bold);
    probe.setItalic(o.italic);
    o.probeInk = InkMetrics::fontInkPerPt(o.displayText, probe);
    if (!face.isValid() && origInk.height > 1.0 && o.probeInk.heightPerPt > 0.05) {

        const double fitted = origInk.height / o.probeInk.heightPerPt;
        o.fontSizePt = qBound(qMax(4.0, o.fontSizePt * 0.6), fitted,
                              qMax(5.0, o.fontSizePt * 1.5));
    }
    if (o.scanned && !face.isValid()) {
        // Bold strokes are wider than about a ninth of the size.
        const double stroke = o.strokeWidth(o.inkAround(o.block.pdfBounds));
        o.bold = stroke > 0.0 && stroke > o.fontSizePt * 0.115;
    }
}

void EditOpener::anchorEditOrigin(EditOpen &o)
{

    o.lineSpacingPt = o.isSessionEdit ? o.sessionEdit.lineSpacingPt
                                                : o.contentItem.lineSpacingPt;

    o.hasOrigin = false;
    const QList<ScanFont::Fit> &fits = o.scanFace.lines;
    if (!o.isSessionEdit && o.scanFace.isValid() && !fits.isEmpty() && fits.first().sizePt > 0.0) {
        // On a scan the pen starts where the matched face covered the first line.
        o.hasOrigin = true;
        o.textOrigin = fits.first().originPt;
        // Lines set where the scan's words are start at their first word, and
        // the box holds each to its pen's end.
        if (!o.scanOriginals.isEmpty()) {
            o.textOrigin = QPointF(o.scanOriginals.first().charX.first(), o.scanOriginals.first().baseline);
            for (const TextLayout::OriginalLine &line : std::as_const(o.scanOriginals))
                o.bounds.setRight(qMax(o.bounds.right(), line.endX + 0.5));
        }
        QList<double> steps;
        for (int i = 1; i < fits.size(); ++i)
            if (fits.at(i).sizePt > 0.0 && fits.at(i - 1).sizePt > 0.0)
                steps.append(fits.at(i).originPt.y() - fits.at(i - 1).originPt.y());
        std::sort(steps.begin(), steps.end());
        if (!steps.isEmpty()) o.lineSpacingPt = steps.at(steps.size() / 2);
    } else if (o.isSessionEdit) {
        o.hasOrigin = o.sessionEdit.hasTextOrigin;
        o.textOrigin = o.block.pdfBounds.topLeft() + o.sessionEdit.textOriginOffset;
    } else if (!o.scanned && !o.contentItem.textOrigin.isNull()
               && o.contentItem.textOrigin.y() >= o.bounds.top() - 1.0
               && o.contentItem.textOrigin.y()
                      <= o.bounds.top()
                             + o.fontSizePt * 1.6) {

        o.hasOrigin = true;
        o.textOrigin = o.contentItem.textOrigin;
    } else if (o.measurable && o.probeInk.risePerPt > 0.05) {
        const QRectF top = o.scanned ? o.inkAround(scanLines(o).first())
                                     : QRectF(o.bounds.left(), o.bounds.top(), o.bounds.width(),
                                              qMin(o.bounds.height(), o.fontSizePt * 1.5));
        const InkMetrics::MeasuredInk first = o.measuredInk(top);
        if (first.height > 1.0) {
            o.hasOrigin = true;
            o.textOrigin = QPointF(
                first.left - o.probeInk.bearingPerPt * o.fontSizePt,
                first.top  + o.probeInk.risePerPt    * o.fontSizePt);
        }
    }
}

void EditOpener::fitEditHeight(EditOpen &o)
{
    if (o.fontSizePt <= 0) return;

    QFont line(o.fontFamily.isEmpty()
                   ? QStringLiteral("Helvetica") : o.fontFamily);
    line.setStyleHint(QFont::SansSerif);
    line.setPixelSize(qMax(1, qRound(o.fontSizePt * o.scale)));
    line.setBold(o.bold);
    line.setItalic(o.italic);
    const QFontMetricsF fm(line);
    const double scale = qMax(0.01, o.scale);

    if (o.hasOrigin) {
        const double baseline = o.textOrigin.y();
        o.bounds.setTop(qMin(o.bounds.top(),
                                     baseline - fm.ascent() / scale));
        o.bounds.setBottom(qMax(o.bounds.bottom(),
                                        baseline + fm.descent() / scale));
        clampToPage(o, o.bounds);
    } else if (o.bounds.height() < fm.height() / scale) {
        o.bounds.setHeight(fm.height() / scale);
        clampToPage(o, o.bounds);
    }

    if (!o.paragraphBounds) {
        const double capH = o.fontSizePt * 5.0;
        if (o.bounds.height() > capH) {
            o.bounds.setHeight(capH);
            clampToPage(o, o.bounds);
        }
    }
    o.originalBounds = o.bounds;
}

void EditOpener::sampleEditColors(EditOpen &o)
{

    if (o.isSessionEdit && o.sessionEdit.textColor.isValid()) {
        o.color = o.sessionEdit.textColor;
    } else if (!o.isSessionEdit && !o.scanned && o.contentItem.isValid()
               && o.contentItem.textColor.isValid()) {
        o.color = o.contentItem.textColor;
    } else if (o.canSample()) {
        o.color = o.sampleTextColor(o.toShown().mapRect(o.block.pdfBounds));
        // A scan's strokes are blurred and lighter than the ink they were
        // printed in; the edit is drawn crisp in that ink, keeping the hue.
        const double ink = o.scanFace.isValid() ? o.scanFace.inkGray : -1.0;
        const double sampled = qGray(o.color.rgb());
        if (o.scanned && ink >= 0.0 && sampled > ink && sampled > 0.0) {
            const double f = ink / sampled;
            o.color = QColor(qRound(o.color.red() * f), qRound(o.color.green() * f), qRound(o.color.blue() * f));
        }
    }

    o.bgColor = Qt::white;
    if (o.isSessionEdit && o.sessionEdit.bgColor.isValid()) {
        o.bgColor = o.sessionEdit.bgColor;
        return;
    }
    QColor bg;
    if (!o.scanned && o.contentItem.isValid() && o.contentItem.bgColor.isValid()) {
        const QColor c   = o.contentItem.bgColor;
        const qreal  lum = 0.299 * c.redF() + 0.587 * c.greenF()
                         + 0.114 * c.blueF();
        if (lum >= 0.70) bg = c;
    }
    if (!bg.isValid() && o.canSample())
        bg = o.sampleBackgroundColor(o.toShown().mapRect(o.bounds));
    if (bg.isValid()) o.bgColor = bg;
}

void EditOpener::fitEditWidth(EditOpen &o)
{

    if (o.fontSizePt <= 0 || o.displayText.isEmpty()) return;

    QFont measure(o.fontFamily.isEmpty()
                      ? QStringLiteral("Helvetica")
                      : o.fontFamily);
    measure.setStyleHint(QFont::SansSerif);

    measure.setPixelSize(qMax(1, qRound(o.fontSizePt)));
    measure.setBold(o.bold);
    measure.setItalic(o.italic);
    const QFontMetricsF fm(measure);
    qreal needW = 0.0;
    const QStringList lines = o.displayText.split(u'\n');
    for (const QString &ln : lines)
        needW = qMax(needW, fm.horizontalAdvance(ln));
    needW += 1.5;
    if (needW > o.bounds.width())
        o.bounds.setWidth(
            qFuzzyIsNull(o.turn) ? qMin(needW, o.pageSize.width() - o.bounds.left() - 2.0) : needW);
}


bool EditOpener::open(const QPoint &from, const QPoint &to, bool framed, int &lastCommittedPage,
                      const QRectF &lastCommittedOrigBounds, EditTarget &target)
{
    EditOpen o;
    o.color = target.color;
    // A change of the document's edits changes what its pages show.
    if (const QList<EditSession::Edit> shown = m_session ? m_session->snapshotEdits() : QList<EditSession::Edit>();
            shown != m_faces.shown) {
        m_faces.shown = shown;
        m_faces.found.clear();
    }
    o.faces = &m_faces.found;
    QPoint at = from;
    QList<TextLayout::OriginalLine> lines;
    Cut cut;
    if (framed) {
        lines = linesInFrame(from, to, &at, nullptr, &cut);
        forgetFrameLines();
        if (lines.isEmpty()) return false;
    }
    if (!resolveEditTarget(at, o, lastCommittedPage, lastCommittedOrigBounds)) return false;
    if (cut.valid && !(o.isSessionEdit && o.sessionEdit == cut.edit)) return false;
    EditOpen whole = o;
    if (framed && !cut.valid && (framesWholeScanUnit(o, lines, from, to) || framesScanLines(o, lines, from, to)
                                 || framesScanUnits(o, lines, from, to, lastCommittedPage, lastCommittedOrigBounds))) {
        target = o;
        return true;
    }
    const bool scoped = framed && !cut.valid && scopeToFrame(o, lines);
    if (scoped) o.selectionIn = o.displayText;

    if (!fit(o)) return false;
    if (cut.valid) scopeToCut(o, lines, cut);
    if (scoped) findUnit(whole, o, cut.gapLines, cut.wholeLines);
    if (cut.valid && !cut.lines.isEmpty()) {
        o.hasUnit            = true;
        o.unit               = cut.edit;
        o.unit.originalLines = cut.lines;
        o.unit.laid          = true;
        o.unitSources        = cut.sources;
        o.unitMarks          = cut.marks;
    }

    target = o;
    return true;
}

void EditOpener::placeTurnedWindow(EditOpen &o)
{
    if (qFuzzyIsNull(o.turn)) return;
    const QPointF by = windowSpot(o.toShown().mapRect(o.bounds), o.bounds.size(), o.pageSize)
                     - o.bounds.topLeft();
    o.turnPivot += turnedPivotShift(o.turn, by);
    o.bounds.translate(by);
    o.originalBounds.translate(by);
    o.block.pdfBounds.translate(by);
    o.textOrigin += by;
}

// Where the upright window of turned text goes: beside the text, centred on
// it, never over it, on the page.
QPointF EditOpener::windowSpot(const QRectF &shown, const QSizeF &size, const QSizeF &pageSize)
{
    constexpr double kGap = 30.0;
    const QPointF right(shown.right() + kGap, shown.center().y() - size.height() / 2.0);
    const QPointF left(shown.left() - kGap - size.width(), right.y());
    const QPointF below(shown.center().x() - size.width() / 2.0, shown.bottom() + kGap);
    const QPointF above(below.x(), shown.top() - kGap - size.height());
    // The window grows to the right: left of the text comes last.
    const QList<QPointF> spots = shown.height() > shown.width()
        ? QList<QPointF>{ right, below, above, left } : QList<QPointF>{ below, above, right, left };
    const auto onPage = [&](const QPointF &spot) {
        return QPointF(qBound(0.0, spot.x(), qMax(0.0, pageSize.width() - size.width())),
                       qBound(0.0, spot.y(), qMax(0.0, pageSize.height() - size.height())));
    };
    const QRectF keepClear = shown.adjusted(-kGap / 3.0, -kGap / 3.0, kGap / 3.0, kGap / 3.0);
    for (const QPointF &spot : spots)
        if (!QRectF(onPage(spot), size).intersects(keepClear)) return onPage(spot);
    return onPage(spots.first());
}

namespace {

QList<QList<TextLayout::Source>> sourcesOf(PdfBackend *backend, int pageIndex,
                                           const QList<TextLayout::OriginalLine> &lines)
{
    // Each character's style, from the same characters the select tool reads.
    QHash<QPair<qint64, qint64>, TextLayout::Source> at;
    const PdfBackend::Selection page = backend->selectPage(pageIndex, std::nullopt, std::nullopt);
    qsizetype k = 0;
    for (const TextLayout::OriginalLine &line : page.lines) {
        for (qsizetype i = 0; i < line.text.size() && i < line.charX.size(); ++i, ++k)
            at.insert({ qRound64(line.baseline * 10), qRound64(line.charX.at(i) * 100) }, page.sources.value(k));
        ++k;
    }
    // Without a style for every character the original characters give it.
    QList<QList<TextLayout::Source>> sources;
    for (const TextLayout::OriginalLine &line : lines) {
        QList<TextLayout::Source> styles;
        for (qsizetype i = 0; i < line.charX.size(); ++i) {
            const QPair<qint64, qint64> key(qRound64(line.baseline * 10), qRound64(line.charX.at(i) * 100));
            styles.append(at.value(key));
        }
        sources.append(styles);
    }
    return sources;
}

}

void EditOpener::findUnit(EditOpen &whole, EditOpen &o, const QList<TextLayout::OriginalLine> &gapLines,
                          const QList<TextLayout::OriginalLine> &wholeLines)
{
    // What a click there opens, the paragraph or line, which the framed edit
    // goes back into when it is closed, so the text stays one piece.
    PdfBackend *backend = m_src->backend();
    if (!backend || whole.isSessionEdit || whole.contentItem.isFormField() || !whole.block.isValid())
        return;
    applyEditTargetBounds(whole);
    if (!whole.fieldName.isEmpty()) return;
    chooseEditorFont(whole);
    whole.baseSizePt = whole.fontSizePt;
    anchorEditOrigin(whole);
    fitEditHeight(whole);
    sampleEditColors(whole);
    // A gap framed between two pieces of a line goes back into those two; a
    // frame the paragraph does not hold whole goes back into its lines.
    QList<TextLayout::OriginalLine> lines = !gapLines.isEmpty() ? gapLines
        : backend->originalLines(whole.block.page, whole.originalBounds, whole.erasedZones);
    bool own = !gapLines.isEmpty();
    if (!own) {
        bool holds = !lines.isEmpty() && TextLayout::originalText(lines) == whole.displayText;
        for (const TextLayout::OriginalLine &w : wholeLines) {
            bool found = false;
            for (const TextLayout::OriginalLine &l : std::as_const(lines))
                found |= l.text == w.text && std::abs(l.baseline - w.baseline) < 0.5;
            holds &= found;
        }
        if (!holds) {
            if (wholeLines.isEmpty()) return;
            lines = wholeLines;
            own = true;
        }
    }

    QList<QList<TextLayout::Source>> sources = sourcesOf(backend, whole.block.page, lines);

    EditSession::Edit &u = o.unit;
    u.page          = whole.editPage;
    u.sourcePage    = whole.editPage;
    u.pdfBounds     = whole.bounds;
    u.sourceRect    = whole.eraseBounds.isNull() ? whole.originalBounds : whole.eraseBounds;
    u.fontSizePt    = whole.fontSizePt;
    u.baseSizePt    = whole.baseSizePt;
    u.lineSpacingPt = whole.lineSpacingPt;
    u.originalText  = whole.pdfText;
    u.textColor     = whole.color;
    u.bgColor       = whole.bgColor;
    u.fontFamily    = whole.fontFamily;
    u.bold          = whole.bold;
    u.italic        = whole.italic;
    u.underline     = whole.underline;
    u.eraseRects    = backend->glyphRects(whole.block.page, whole.originalBounds, whole.erasedZones);
    if (own) {
        u.eraseRects.clear();
        u.pdfBounds = QRectF();
        for (const TextLayout::OriginalLine &line : std::as_const(lines)) {
            u.eraseRects.append(line.rect);
            u.pdfBounds = u.pdfBounds.isNull() ? line.rect : u.pdfBounds.united(line.rect);
        }
        u.sourceRect = u.pdfBounds;
    }
    // On a scan the unit covers the ink of its lines and is set anew, all of
    // it, in the face its pixels match: the text layer is invisible. Lines
    // set otherwise, a heading over its paragraph, cannot be one edit.
    if (whole.scanned) {
        for (const TextLayout::OriginalLine &line : std::as_const(lines)) {
            const ScanFont::Match m = whole.scanFont({ whole.scanLine(line.rect, line.text) }, {}, whole.fontFamily);
            if (m.isValid() && (std::abs(m.sizePt - whole.fontSizePt) > whole.fontSizePt * 0.04 || m.bold != whole.bold))
                return;
        }
        u.scanned = true;
        u.eraseRects.clear();
        for (TextLayout::OriginalLine &line : lines) {
            u.eraseRects.append(whole.inkAround(line.rect).adjusted(-0.75, -0.75, 0.75, 0.75));
            line.objectStart = QList<bool>(line.text.size(), false);
        }
        sources.clear();
    }
    // It starts where the matched face covered the pixels, not where the layer put its text.
    if (whole.scanned && whole.hasOrigin) {
        u.hasTextOrigin    = true;
        u.textOriginOffset = whole.textOrigin - u.pdfBounds.topLeft();
    }
    u.originalLines = lines;
    u.box           = whole.box;
    u.box.bounds    = u.pdfBounds;
    u.scanSpacingPt = u.scanned ? u.box.characterSpacingPt : 0.0;
    o.unitSources   = sources;
    o.hasUnit       = true;
}

void EditOpener::clampToPage(const DocumentSource *src, int page, QRectF &r)
{
    if (!src->renderer() || page < 0) return;
    clampTo(QRectF(QPointF(), src->renderer()->pageSizePts(page)), r);
}

void EditOpener::clampToPage(const EditOpen &o, QRectF &r) const
{
    // The window of turned text is put on the page once it is laid out.
    if (!m_src->renderer() || o.editPage < 0 || !qFuzzyIsNull(o.turn)) return;
    clampTo(QRectF(QPointF(), m_src->renderer()->pageSizePts(o.editPage)), r);
}

void EditOpener::clampTo(const QRectF &area, QRectF &r)
{
    r = r.normalized();
    if (r.width()  > area.width())  r.setWidth(area.width());
    if (r.height() > area.height()) r.setHeight(area.height());

    if (r.left()   < area.left())   r.moveLeft(area.left());
    if (r.top()    < area.top())    r.moveTop(area.top());
    if (r.right()  > area.right())  r.moveRight(area.right());
    if (r.bottom() > area.bottom()) r.moveBottom(area.bottom());
}

// How far the pivot of a frame turned by the angle moves for the upright box
// in it to move by the distance while the turned text stays where it is.
QPointF EditOpener::turnedPivotShift(double turn, const QPointF &by)
{
    const QTransform back = QTransform().rotate(-turn);
    const QTransform shift(1.0 - back.m11(), -back.m12(), -back.m21(), 1.0 - back.m22(), 0.0, 0.0);
    return shift.inverted().map(by);
}
