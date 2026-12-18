#include "engine/document/PdfiumText.hpp"

#include "engine/document/PdfiumFontChoice.hpp"
#include "engine/document/PdfiumFonts.hpp"
#include "engine/document/PdfiumObjects.hpp"
#include "engine/document/PdfiumPageSpace.hpp"
#include "engine/edit/StandardFont.hpp"

#include <fpdf_edit.h>
#include <fpdf_text.h>

#include <QHash>
#include <QSet>

#include <cmath>
#include <limits>

namespace {

using PdfiumObjects::rotateObject;
using PdfiumObjects::setColor;

QRectF objectBoundsQt(FPDF_PAGEOBJECT obj, const PdfiumPageSpace &space)
{
    float left = 0, bottom = 0, right = 0, top = 0;
    if (!FPDFPageObj_GetBounds(obj, &left, &bottom, &right, &top)) return {};
    return space.toView(left, bottom, right, top);
}

QString writableText(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c.isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            out += c;
            out += text.at(++i);
        } else if (c == u'\t') {
            out += u' ';
        } else if (c == u'\n' || (c.unicode() >= 0x20 && !c.isSurrogate())) {
            out += c;
        }
    }
    return out;
}

QByteArray standardFontLike(FPDF_FONT font, const EditSession::Edit &edit)
{
    QString family = edit.fontFamily;
    bool bold      = edit.bold;
    bool italic    = edit.italic;
    if (font) {
        char name[128] = {};
        if (!edit.familyChanged && FPDFFont_GetBaseFontName(font, name, sizeof(name)) > 0) {
            family = QString::fromLatin1(name);
            constexpr int kSerifFlag = 1 << 1;
            if (FPDFFont_GetFlags(font) & kSerifFlag)
                family += QLatin1String(" Serif");
        }
        const PdfiumFonts::Face own = PdfiumFonts::faceOf(font);
        if (!edit.boldChanged)   bold   = bold || own.bold;
        if (!edit.italicChanged) italic = italic || own.italic;
    }
    return PdfiumFonts::standardFontFor(family, bold, italic);
}

using Copies = QList<PdfiumTextCopies::Copy>;

struct Sources {
    QList<int>             characters;
    QList<FPDF_PAGEOBJECT> objects;
    QList<double>          rise;
};

// The text object each character of the original lines was drawn by, and how
// far it sits above the line's baseline; a space the text page made up takes
// the object of the character before it.
Sources sourceObjects(FPDF_TEXTPAGE textPage, const PdfiumPageSpace &space,
                      const QList<TextLayout::OriginalLine> &originals, const Copies &only)
{
    struct Glyph {
        double x, y;
        int    character;
    };
    QList<Glyph> glyphs;
    for (int i = 0, n = FPDFText_CountChars(textPage); i < n; ++i) {
        FPDF_PAGEOBJECT object = FPDFText_GetTextObject(textPage, i);
        double x = 0, y = 0;
        // Turned glyphs lie in another direction than the lines they are matched with.
        if (!object || FPDFText_IsGenerated(textPage, i) == 1
                || !space.upright(FPDFText_GetCharAngle(textPage, i))
                || !FPDFText_GetCharOrigin(textPage, i, &x, &y)
                || (!only.isEmpty() && std::none_of(only.cbegin(), only.cend(), [object](const auto &c) { return c.object == object; })))
            continue;
        const QPointF shown = space.toView(x, y);
        glyphs.append({ shown.x(), shown.y(), i });
    }

    Sources out;
    for (int l = 0; l < originals.size(); ++l) {
        const TextLayout::OriginalLine &line = originals.at(l);
        if (l > 0) {
            out.characters.append(-1);
            out.rise.append(0.0);
        }
        const double reach = qMax(1.5, line.rect.height() * 0.6);
        QList<Glyph> row;
        for (const Glyph &g : std::as_const(glyphs))
            if (std::abs(g.y - line.baseline) <= reach) row.append(g);
        for (int k = 0; k < line.text.size(); ++k) {
            const Glyph *best = nullptr;
            if (!line.text.at(k).isSpace() && !line.text.at(k).isLowSurrogate()) {
                const double x = line.charX.value(k, line.endX);
                double bestScore = 0.75;
                for (const Glyph &g : std::as_const(row)) {
                    const double score = std::abs(g.x - x) + 0.1 * std::abs(g.y - line.baseline);
                    if (score < bestScore) { bestScore = score; best = &g; }
                }
            }
            if (best) {
                out.characters.append(best->character);
                out.rise.append(line.baseline - best->y);
            } else {
                out.characters.append(line.text.at(k).isLowSurrogate() && !out.characters.isEmpty()
                                          ? out.characters.last() : -1);
                out.rise.append(0.0);
            }
        }
    }
    int last = -1;
    for (int &character : out.characters) {
        if (character >= 0) last = character;
        else                character = last;
    }
    int next = -1;
    for (qsizetype i = out.characters.size() - 1; i >= 0; --i) {
        if (out.characters[i] >= 0) next = out.characters[i];
        else                        out.characters[i] = next;
    }
    for (const int character : std::as_const(out.characters))
        out.objects.append(character >= 0 ? FPDFText_GetTextObject(textPage, character) : nullptr);
    return out;
}

// Whether text the edit replaces is turned: kept, it would stay turned.
bool turnedIn(FPDF_TEXTPAGE textPage, const PdfiumPageSpace &space, const EditSession::Edit &edit)
{
    const QList<QRectF> areas = !edit.eraseRects.isEmpty() ? edit.eraseRects
                              : edit.sourceRect.isNull()   ? QList<QRectF>()
                                                           : QList<QRectF>{ edit.sourceRect };
    for (int i = 0, n = areas.isEmpty() ? 0 : FPDFText_CountChars(textPage); i < n; ++i) {
        double l = 0, r = 0, b = 0, t = 0;
        if (space.upright(FPDFText_GetCharAngle(textPage, i))
                || !FPDFText_GetCharBox(textPage, i, &l, &r, &b, &t))
            continue;
        const QPointF at = space.toView(l, b, r, t).center();
        for (const QRectF &area : areas)
            if (area.contains(at)) return true;
    }
    return false;
}

// A scan's text layer places its characters only roughly, and text set on it
// flows in its own face; lines fitted to the scan's ink hold where the matched
// face covered its words, and keep those places among each other wherever
// their box is moved to.
bool placedOnScan(const EditSession::Edit &edit)
{
    return edit.scanFitted && edit.hasTextOrigin && !edit.originalLines.isEmpty() && !edit.originalLines.first().charX.isEmpty();
}

QByteArray baseFontName(FPDF_FONT font)
{
    char name[256] = {};
    return font && FPDFFont_GetBaseFontName(font, name, sizeof(name)) > 0 ? QByteArray(name)
                                                                          : QByteArray();
}

// PDFium's page writer names a font in the written content by its BaseFont,
// so of two fonts with one name both are written as whichever came first.
QHash<QByteArray, QSet<FPDF_FONT>> fontsByName(FPDF_PAGE page)
{
    QHash<QByteArray, QSet<FPDF_FONT>> out;
    for (int i = 0, n = FPDFPage_CountObjects(page); i < n; ++i) {
        FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
        if (obj && FPDFPageObj_GetType(obj) == FPDF_PAGEOBJ_TEXT)
            if (FPDF_FONT font = FPDFTextObj_GetFont(obj)) out[baseFontName(font)].insert(font);
    }
    return out;
}

}

namespace PdfiumText {

QString objectText(FPDF_PAGEOBJECT obj, FPDF_TEXTPAGE textPage)
{
    if (!textPage) return {};
    const unsigned long bytes = FPDFTextObj_GetText(obj, textPage, nullptr, 0);
    if (bytes <= 2) return {};
    std::vector<unsigned short> buffer(bytes / 2 + 1, 0);
    FPDFTextObj_GetText(obj, textPage, buffer.data(), bytes);
    return QString::fromUtf16(reinterpret_cast<const char16_t *>(buffer.data()));
}

Origin originOf(const QList<FPDF_PAGEOBJECT> &objects, FPDF_TEXTPAGE textPage)
{
    Origin out;
    QList<FPDF_FONT> fonts;
    QHash<FPDF_FONT, int> weight;
    QHash<FPDF_FONT, QString> written;
    for (FPDF_PAGEOBJECT obj : objects) {
        FPDF_FONT font = FPDFTextObj_GetFont(obj);
        if (!fonts.contains(font)) fonts.append(font);
        const QString text = objectText(obj, textPage);
        weight[font] += qMax<int>(1, text.trimmed().size());
        written[font] += text;
    }
    for (FPDF_FONT font : std::as_const(fonts))
        if (!out.font || weight.value(font) > weight.value(out.font)) out.font = font;
    if (!out.font) return out;
    out.text = written.value(out.font);
    for (FPDF_PAGEOBJECT obj : objects) {
        if (FPDFTextObj_GetFont(obj) != out.font) continue;
        float size = 0.f;
        FS_MATRIX m {};
        if (FPDFTextObj_GetFontSize(obj, &size) && size > 0.f) {
            const double scale = FPDFPageObj_GetMatrix(obj, &m) ? std::hypot(m.c, m.d) : 1.0;
            out.sizePt = scale > 0.0 ? size * scale : size;
        }
        out.object = obj;
        break;
    }
    return out;
}

Typeset::Typeset(FPDF_DOCUMENT doc, FPDF_PAGE page, FPDF_TEXTPAGE textPage,
                 const EditSession::Edit &edit, const Origin *origin, bool laidOut,
                 const QHash<int, FPDF_PAGE> *sourcePages, bool keepObjects, PdfiumFormParts *parts,
                 const Copies &drawnBy)
    : m_doc(doc), m_page(page), m_textPage(textPage), m_edit(edit), m_givenPages(sourcePages), m_parts(parts)
{
    m_fontNames = fontsByName(page);
    m_text     = writableText(edit.newText);
    m_original = TextLayout::originalText(edit.originalLines);
    // A scan's text layer is invisible: its objects give neither style nor kept text.
    const Sources sources = textPage && !edit.originalLines.isEmpty() && !edit.scanned
        ? sourceObjects(textPage, PdfiumPageSpace(page), edit.originalLines, drawnBy) : Sources();
    m_mapped = sources.objects.size() == m_original.size()
            && !sources.objects.isEmpty() && sources.objects.first() != nullptr;
    if (m_mapped) {
        QList<Copies> drawn(sources.characters.size(), drawnBy);
        if (drawnBy.isEmpty()) {
            const PdfiumTextCopies copies(page, textPage);
            QHash<int, Copies> at;
            for (qsizetype i = 0; i < drawn.size(); ++i) {
                const int character = sources.characters.at(i);
                if (!at.contains(character)) {
                    const Copies all = copies.at(character);
                    const Copies own = PdfiumTextCopies::of(all, edit.layers);
                    at.insert(character, own);
                    for (const PdfiumTextCopies::Copy &copy : all) m_otherCopies.insert(copy.object);
                    for (const PdfiumTextCopies::Copy &copy : own) m_otherCopies.remove(copy.object);
                }
                drawn[i] = at.value(character);
            }
        }
        holdCopiesTogether(drawn);
        readStyles(sources.objects, sources.rise, drawn);
    }
    else        addDefaultStyle(origin);
    // A scan is set in the face its pixels match; its text layer's glyphs are boxes.
    if (!edit.scanned) {
        findStyleSources();
        addSourceStyles();
    }
    for (const Style &s : std::as_const(m_styles)) m_ownFonts.append(s.font);
    applyOverrides();

    m_charStyles = TextLayout::styleIndices(m_text, m_original, m_originalStyles);
    for (qsizetype i = 0; i < m_charStyles.size() && !edit.scanned && m_text.size() == m_edit.sources.size(); ++i) {
        const qsizetype k = m_sources.indexOf(m_edit.sources.at(i));
        if (k >= 0) m_charStyles[i] = m_sourceStyles.at(k);
    }
    applyMarks();

    const QString measured = TextLayout::measuredCharacters(m_text, edit.box.listStyle)
                           + QLatin1Char(' ');
    for (const Style &s : std::as_const(m_styles)) {
        std::vector<std::unique_ptr<FontChoice>> &fonts = m_fonts.emplace_back();
        for (const Style &each : QList<Style> { s } + s.under) {
            fonts.push_back(std::make_unique<FontChoice>(doc, page, each.font, each.known));
            fonts.back()->prepare(measured);
        }
    }

    m_size = m_styles.at(TextLayout::dominantStyle(m_charStyles, int(m_styles.size()))).size;

    const TextBoxProperties &box = edit.box;
    // Lines where cut text was set already hold what the style changes did.
    // A change taken back again keeps the text where it is.
    const bool resized = edit.sizeChanged
        && !(edit.baseSizePt > 0.0 && std::abs(edit.fontSizePt - edit.baseSizePt) < 0.005);
    // A scan's text set larger or smaller stays its own ink, as large, on its own lines.
    const bool scaled = edit.scanned && resized && edit.baseSizePt > 0.0 && edit.fontSizePt > 0.0;
    if (scaled) m_scanScale = edit.fontSizePt / edit.baseSizePt;
    // Text with parts in another look flows anew, as a box restyled whole
    // does, unless those are a scan's own, placed where it printed them.
    const bool placed = edit.scanned && placedOnScan(edit);
    // A scan's lines stay where they stand however they are aligned: flush right or centred, they grow that
    // way. Spaced further apart they go as they are, and an inset or a place in the box's height moves none.
    TextBoxProperties plain = box;
    if (edit.scanned) {
        plain.horizontalAlign = TextBoxProperties::HorizontalAlign::Left;
        plain.verticalAlign = TextBoxProperties::VerticalAlign::Top;
        plain.characterSpacingPt = 0.0;
        plain.paragraphSpacingPt = 0.0;
        plain.lineSpacingMultiplier = 0.0;
        plain.paddingPt = 0.0;
    }
    m_anchor = !edit.originalLines.isEmpty() && (!edit.scanned || placed)
            && (edit.laid || (!m_restyled && !(m_marked && !placed) && (!resized || scaled))) && TextLayout::anchors(plain);
    m_keep = keepObjects && m_anchor && !edit.scanned && !edit.colorChanged && !edit.underline
          && m_charMarks.isEmpty()
          && box.opacity >= 0.999 && qFuzzyIsNull(box.rotationDeg)
          && !box.backgroundEnabled && !box.borderEnabled
          && !(textPage && turnedIn(textPage, PdfiumPageSpace(page), edit));
    if (!laidOut) return;
    layOut(resized, scaled);
}

void Typeset::layOut(bool resized, bool scaled)
{
    const EditSession::Edit &edit = m_edit;
    const TextBoxProperties &box = edit.box;
    TextLayout::Params params;
    params.lineStepPt         = TextLayout::lineStep(m_size, edit.lineSpacingPt);
    params.lineStepSet        = !qFuzzyIsNull(box.lineSpacingMultiplier);
    params.paragraphSpacingPt = box.paragraphSpacingPt;
    params.charSpacingPt      = box.characterSpacingPt;
    params.list               = box.listStyle;
    params.align              = box.horizontalAlign;
    params.anchor             = m_anchor;
    params.keep               = m_keep;
    params.holdGaps           = edit.scanned;
    params.scanScale          = m_scanScale;
    params.scanWiderPt        = edit.scanned ? box.characterSpacingPt - edit.scanSpacingPt * m_scanScale : 0.0;
    if (edit.scanned) {
        QList<TextLayout::Appearance> looks;
        for (const Style &s : std::as_const(m_styles)) {
            const PdfiumFonts::Face face = PdfiumFonts::faceOf(s.font);
            looks.append({ {}, s.size, face.bold || s.mode == FPDF_TEXTRENDERMODE_FILL_STROKE,
                           face.italic || std::abs(s.c) > 0.05, {} });
        }
        const TextLayout::OnScan on = TextLayout::onScan(m_text, TextLayout::originalText(edit.originalLines), m_charMarks,
                                                         edit.scanMarks, m_unmarked, m_charStyles, m_marks, m_markStyles, looks);
        m_ownStyles = on.own;
        params.anew = on.anew;
        params.own  = [this](int position, char32_t codePoint) {
            return advance(m_ownStyles.value(position, styleAt(position)), codePoint);
        };
    }
    m_layout = TextLayout::layout(m_text, params, box, edit.pdfBounds, m_size, true,
                                  edit.hasTextOrigin, edit.textOriginOffset,
                                  edit.originalLines, advanceFunction());
    // A colour, an underline or a box drawn around them leaves a scan's letters the letters they are;
    // in a box turned further than a scan lies askew they are set anew, turned with it.
    if (edit.scanned && m_layout.anchored && !edit.laid && (!resized || scaled)
            && !edit.familyChanged && !edit.boldChanged && !edit.italicChanged
            && std::abs(box.rotationDeg) <= EditSession::kScanAskewDeg)
        keepScanInk();
}

Typeset::~Typeset()
{
    for (FPDF_FONT font : m_owned) FPDFFont_Close(font);
    for (const auto &[page, text] : m_sourcePages) {
        if (text) FPDFText_ClosePage(text);
        if (page) FPDF_ClosePage(page);
    }
}

void Typeset::addDefaultStyle(const Origin *origin)
{
    const EditSession::Edit &e = m_edit;
    Style s;
    s.size = e.fontSizePt > 0.0 ? e.fontSizePt : qMax(6.0, e.pdfBounds.height() * 0.8);
    if (!e.sizeChanged && origin && origin->sizePt > 0.0) s.size = origin->sizePt;
    if (!e.familyChanged && origin && origin->font && !PdfiumFonts::isType3(origin->font)) {
        s.font  = origin->font;
        s.known = origin->text;
    } else if (e.familyChanged || PdfiumFonts::hasFace(e.fontFamily, e.bold, e.italic)) {
        // Only the family itself; for a name the system lacks Qt would answer
        // with a substitute of its own choosing.
        s.font = PdfiumFonts::loadFont(m_doc, e.fontFamily, e.bold, e.italic);
    }
    if (!s.font) {
        s.font = standardFont(standardFontLike(origin ? origin->font : nullptr, e));
    }
    if (origin && origin->object && m_textPage && !e.scanned) addCopies(s, origin->object);
    m_styles.append(s);
    m_originalStyles = QList<int>(m_original.size(), 0);
}

void Typeset::applyOverrides()
{
    for (Style &s : m_styles) {
        const Style before = s;
        override(s, true);
        for (Style &copy : s.under) override(copy, onText(copy, before));
    }
}

void Typeset::override(Style &s, bool coloured)
{
    const EditSession::Edit &e = m_edit;
    const QColor text = e.textColor.isValid() ? e.textColor : QColor(Qt::black);
    // A new size scales every size of the box alike, so an index or a larger
    // word inside it keeps its proportion.
    const double scale = e.sizeChanged && e.fontSizePt > 0.0 && e.baseSizePt > 0.0
                       ? e.fontSizePt / e.baseSizePt : 1.0;
    if (e.sizeChanged && e.fontSizePt > 0.0)
        s.size = m_mapped && e.baseSizePt > 0.0 ? s.size * scale : e.fontSizePt;
    s.by *= scale;
    if (e.colorChanged && coloured) paint(s, text);
    if (!s.fill.isValid()) s.fill = text;
    if (s.font && !writable(s.font)) {
        // A font sharing its name with another is written as a copy of its own program.
        if (FPDF_FONT copy = PdfiumFonts::embeddedCopy(m_doc, s.font)) {
            s.font = copy;
        } else {
            const PdfiumFonts::Face own = PdfiumFonts::faceOf(s.font);
            FPDF_FONT font = !own.family.isEmpty() && PdfiumFonts::hasFace(own.family, own.bold, own.italic)
                ? PdfiumFonts::loadFont(m_doc, own.family, own.bold, own.italic) : nullptr;
            s.font = font ? font : standardFont(standardFontLike(s.font, e));
        }
        s.known.clear();
    }
    m_restyled |= restyle(s, e);
}

bool Typeset::restyle(Style &s, const EditSession::Edit &e)
{
    if (!s.font || (!e.familyChanged && !e.boldChanged && !e.italicChanged)) return false;
    const PdfiumFonts::Face own = PdfiumFonts::faceOf(s.font);
    const bool drawnBold   = own.bold || s.mode == FPDF_TEXTRENDERMODE_FILL_STROKE;
    const bool drawnItalic = own.italic || std::abs(s.c) > 0.05;
    const bool outline     = s.mode == FPDF_TEXTRENDERMODE_STROKE;
    const QString family = e.familyChanged ? e.fontFamily : own.family;
    const bool bold   = e.boldChanged ? e.bold : drawnBold;
    const bool italic = e.italicChanged ? e.italic : drawnItalic;
    // Bold taken off again, or the family the text has: nothing changes.
    if ((!e.familyChanged || family == own.family) && bold == drawnBold && italic == drawnItalic)
        return false;

    // Each attribute changes on its own: making a box bold keeps its italic
    // words italic and its fonts where they were.
    if (!family.isEmpty() && PdfiumFonts::hasFace(family, bold, italic)) {
        if (FPDF_FONT font = PdfiumFonts::loadFont(m_doc, family, bold, italic)) {
            s.font = font;
            s.known.clear();
            s.c    = 0.0;
            if (!outline) s.mode = 0;
            return true;
        }
    }
    bool fontBold = own.bold, fontItalic = own.italic;
    if (e.familyChanged) {
        FPDF_FONT font = PdfiumFonts::loadFont(m_doc, family, false, false);
        if (!font) font = standardFont(standardFontLike(nullptr, e));
        if (font) {
            s.font = font;
            s.known.clear();
            fontBold = fontItalic = false;
        }
    }
    // Without the face on this system the glyphs at hand are slanted and
    // thickened instead of swapped for another font.
    if (italic && !fontItalic) s.c = std::abs(s.c) > 0.05 ? s.c : 0.21;
    else if (!italic)          s.c = 0.0;
    if (outline) {
        if (bold && !fontBold) s.strokeWidth += s.size * 0.03;
    } else if (bold && !fontBold) {
        s.mode        = FPDF_TEXTRENDERMODE_FILL_STROKE;
        s.stroke      = s.fill;
        s.strokeWidth = s.size * 0.03;
    } else if (!bold) {
        s.mode = 0;
    }
    return true;
}

bool Typeset::writable(FPDF_FONT font) const
{
    // A Type 3 font cannot be written by PDFium's page writer at all.
    return !PdfiumFonts::isType3(font) && m_fontNames.value(baseFontName(font)).size() <= 1;
}

FPDF_FONT Typeset::standardFont(const QByteArray &name)
{
    if (m_fontNames.contains(name)) {
        // The page already has a font of this name; a font of our own keeps
        // the new text apart from it.
        const StandardFont::Kind kind = StandardFont::kindOf(QString::fromLatin1(name));
        const bool bold   = name.contains("Bold");
        const bool italic = name.contains("Italic") || name.contains("Oblique");
        for (const QString &family : StandardFont::qtFamilies(kind))
            if (FPDF_FONT font = PdfiumFonts::loadFont(m_doc, family, bold, italic)) return font;
    }
    FPDF_FONT font = FPDFText_LoadStandardFont(m_doc, name.constData());
    if (font) m_owned.push_back(font);
    return font;
}

double Typeset::advance(int style, char32_t codePoint) const
{
    if (style < 0 || style >= m_styles.size()) return 0.0;
    const Style &s = m_styles.at(style);
    FPDF_FONT font = m_fonts.at(size_t(style)).front()->fontFor(codePoint);
    if (!font) return 0.0;
    return PdfiumFonts::glyphWidth(font, codePoint, s.size) * s.a + s.track;
}

FPDF_FONT Typeset::fontOf(int style, char32_t codePoint) const
{
    return style >= 0 && size_t(style) < m_fonts.size() ? m_fonts.at(size_t(style)).front()->fontFor(codePoint) : nullptr;
}

int Typeset::styleAt(int position) const
{
    if (position >= 0 && position < m_charStyles.size()) return m_charStyles.at(position);
    return m_charStyles.value(0, 0);
}

TextLayout::Advance Typeset::advanceFunction() const
{
    return [this](int position, char32_t codePoint) {
        return advance(styleAt(position), codePoint);
    };
}

// Whether all of the text stays the objects it is.
bool Typeset::untouched() const
{
    return m_layout.anchored && m_layout.lines.size() == m_edit.originalLines.size()
        && std::all_of(m_layout.lines.cbegin(), m_layout.lines.cend(), [](const TextLayout::Line &line) { return line.keep; });
}

QList<FPDF_PAGEOBJECT> Typeset::replaces(const QList<FPDF_PAGEOBJECT> &objects,
                                         const PdfiumPageSpace &space) const
{
    if (!m_layout.anchored) return objects;
    const QList<TextLayout::OriginalLine> &originals = m_edit.originalLines;
    QList<int> keptCount(originals.size(), 0);
    for (const TextLayout::Line &line : m_layout.lines) {
        if (line.original < 0 || line.original >= originals.size()) continue;
        keptCount[line.original] = line.keep ? int(originals.at(line.original).text.size())
                                             : line.keptCount;
    }
    // An object stays exactly when the layout keeps every character of it,
    // decided by the characters, as the layout does, not by the ink, which
    // reaches past the last advance in italics.
    QSet<FPDF_PAGEOBJECT> kept, set = m_otherCopies;
    if (!m_sourceObjects.isEmpty()) {
        int at = 0;
        for (int j = 0; j < originals.size(); ++j) {
            const int n = int(originals.at(j).text.size());
            for (int i = 0; i < n; ++i)
                for (FPDF_PAGEOBJECT obj : m_sourceObjects.value(at + i))
                    (i < keptCount.at(j) ? kept : set).insert(obj);
            at += n + 1;
        }
    }
    QList<double> restartAt(originals.size(), -1.0);
    for (const TextLayout::Line &line : m_layout.lines) {
        if (line.original < 0 || line.original >= originals.size()) continue;
        restartAt[line.original] = line.keep
            ? std::numeric_limits<double>::max()
            : TextLayout::restartX(originals.at(line.original), line.keptCount);
    }
    QList<FPDF_PAGEOBJECT> out;
    for (FPDF_PAGEOBJECT obj : objects) {
        if (kept.contains(obj) || set.contains(obj)) {
            if (set.contains(obj)) out.append(obj);
            continue;
        }
        const QRectF bounds = objectBoundsQt(obj, space);
        // An object no line of the edit accounts for is taken out, as when
        // the lines are where text cut from another box was set.
        bool inLine = false;
        for (int j = 0; j < originals.size() && !inLine; ++j) {
            if (!originals.at(j).rect.adjusted(-0.5, -0.5, 0.5, 0.5).contains(bounds.center()))
                continue;
            inLine = true;
            const double restart = restartAt.at(j) < 0.0 ? -1e9 : restartAt.at(j);
            if (bounds.right() > restart + 0.25) out.append(obj);
        }
        if (!inLine) out.append(obj);
    }
    return out;
}

}
