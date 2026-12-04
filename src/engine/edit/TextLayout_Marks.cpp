#include "engine/edit/TextLayout.hpp"

#include <QtGlobal>

#include <cmath>

bool TextLayout::Mark::styled() const
{
    Mark style = *this;
    style.underline.reset();
    return !style.isEmpty();
}

TextLayout::Mark TextLayout::Mark::over(const Mark &top) const
{
    Mark out = *this;
    if (!top.family.isEmpty()) out.family = top.family;
    if (top.bold)              out.bold = top.bold;
    if (top.italic)            out.italic = top.italic;
    if (top.underline)         out.underline = top.underline;
    if (top.scale > 0.0)       out.scale = (scale > 0.0 ? scale : 1.0) * top.scale;
    if (std::abs(out.scale - 1.0) < 1e-4) out.scale = 0.0;
    if (top.color.isValid())   out.color = top.color;
    return out;
}

TextLayout::Mark TextLayout::Mark::without(const Mark &fields) const
{
    Mark out = *this;
    if (!fields.family.isEmpty()) out.family.clear();
    if (fields.bold)              out.bold.reset();
    if (fields.italic)            out.italic.reset();
    if (fields.underline)         out.underline.reset();
    if (fields.scale > 0.0)       out.scale = 0.0;
    if (fields.color.isValid())   out.color = QColor();
    return out;
}

QList<TextLayout::Mark> TextLayout::distinctMarks(const QList<Mark> &marks)
{
    QList<Mark> out;
    for (const Mark &m : marks)
        if (m.styled() && !out.contains(m)) out.append(m);
    return out;
}

bool TextLayout::Metrics::covers(const QString &text, const QList<Source> &chars,
                                 const QList<Mark> &marked) const
{
    if (advances.isEmpty()) return false;
    const QHash<uint, double> &table = advances.constFirst();
    for (const uint cp : text.toUcs4())
        if (!table.contains(cp)) return false;
    for (const Source &s : chars)
        if (s.isValid() && !sources.contains(s)) return false;
    for (const Mark &m : marked)
        if (m.styled() && !marks.contains(m)) return false;
    return true;
}

QList<int> TextLayout::Metrics::stylesOf(const QString &text, const QList<Source> &chars,
                                         const QList<Mark> &marked) const
{
    QList<int> styles = styleIndices(text, original, originalStyles);
    // A pasted character keeps the style of the one it was copied from.
    for (qsizetype i = 0; i < styles.size() && i < chars.size(); ++i) {
        const qsizetype k = chars.at(i).isValid() ? sources.indexOf(chars.at(i)) : -1;
        if (k >= 0 && k < sourceStyles.size()) styles[i] = sourceStyles.at(k);
    }
    // A marked character takes its style's marked counterpart.
    for (qsizetype i = 0; i < styles.size() && i < marked.size(); ++i) {
        const qsizetype m = marked.at(i).styled() ? marks.indexOf(marked.at(i)) : -1;
        if (m >= 0) styles[i] = markStyles.at(m).value(styles.at(i), styles.at(i));
    }
    return styles;
}

TextLayout::OnScan TextLayout::onScan(const QString &text, const QString &original, const QList<Mark> &marks,
                                      const QList<Mark> &scanMarks, const QList<int> &plain,
                                      const QList<int> &styles, const QList<Mark> &distinct,
                                      const QList<QList<int>> &markStyles, const QList<Appearance> &looks)
{
    OnScan out { QList<bool>(text.size(), false), styles };
    if (marks.isEmpty() && scanMarks.isEmpty()) return out;
    const QList<int> sources = sourcesOf(text, original);
    for (qsizetype i = 0; i < text.size() && i < sources.size(); ++i) {
        const int source = sources.at(i);
        if (source < 0) continue;
        const Mark has = marks.value(i), had = scanMarks.value(source);
        const int base = plain.value(i, 0);
        const qsizetype m = had.styled() ? distinct.indexOf(had) : -1;
        if (i < out.own.size()) out.own[i] = m >= 0 ? markStyles.at(m).value(base, base) : base;
        // Bold or italic set to what the letter is anyway is no other face.
        const Appearance look = looks.value(base);
        const auto same = [&look](const Mark &x, const Mark &y) {
            return x.family == y.family && x.bold.value_or(look.bold) == y.bold.value_or(look.bold)
                && x.italic.value_or(look.italic) == y.italic.value_or(look.italic)
                && std::abs(x.scale - y.scale) < 1e-4;
        };
        out.anew[i] = !text.at(i).isSpace() && !same(has, had);
    }
    return out;
}

TextLayout::OnScan TextLayout::Metrics::onScan(const QString &text, const QList<Source> &chars,
                                               const QList<Mark> &marked, const QList<int> &styles) const
{
    return TextLayout::onScan(text, originalText(originals), marked, scanMarks, stylesOf(text, chars), styles,
                              marks, markStyles, appearances);
}

double TextLayout::Metrics::sizeFor(const QList<int> &styles) const
{
    return sizes.value(dominantStyle(styles, int(sizes.size())), 0.0);
}

TextLayout::Advance TextLayout::Metrics::advanceFor(const QList<int> &styles) const
{
    const QList<QHash<uint, double>> tables = advances;
    return [styles, tables](int position, char32_t codePoint) {
        if (tables.isEmpty()) return 0.0;
        const int style = position >= 0 && position < styles.size() ? styles.at(position)
                                                                       : styles.value(0, 0);
        return tables.at(qBound(0, style, int(tables.size()) - 1)).value(uint(codePoint), 0.0);
    };
}
