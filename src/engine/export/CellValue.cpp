#include "engine/export/CellValue.hpp"

#include <QDate>
#include <QLocale>
#include <QRegularExpression>

namespace {

/// A number as the page writes it, taken apart: its digits with their
/// separators, and what stands around them.
struct Parts {
    QString core;
    QString prefix;
    QString suffix;
    bool    prefixSpaced { false };
    bool    suffixSpaced { false };
    bool    percent      { false };
    bool    negative     { false };
    bool    parentheses  { false };
};

bool isMinus(QChar c) { return c == u'-' || c == QChar(0x2212); }

bool isGroupSpace(QChar c) { return c == u' ' || c == QChar(0x00A0) || c == QChar(0x202F) || c == u'\''; }

const QStringList &currencies()
{
    static const QStringList symbols {
        QStringLiteral("EUR"), QStringLiteral("USD"), QStringLiteral("GBP"), QStringLiteral("CHF"),
        QStringLiteral("€"), QStringLiteral("$"), QStringLiteral("£"), QStringLiteral("¥"),
    };
    return symbols;
}

bool takeCurrency(QString &text, bool atStart, QString *symbol, bool *spaced)
{
    for (const QString &candidate : currencies()) {
        if (atStart ? !text.startsWith(candidate) : !text.endsWith(candidate)) continue;
        *symbol = candidate;
        text = atStart ? text.mid(candidate.size()) : text.chopped(candidate.size());
        const QString trimmed = text.trimmed();
        *spaced = trimmed.size() != text.size();
        text = trimmed;
        return true;
    }
    return false;
}

std::optional<Parts> partsOf(QString text)
{
    Parts parts;
    text = text.trimmed();
    if (text.size() > 2 && text.front() == u'(' && text.back() == u')') {
        parts.parentheses = parts.negative = true;
        text = text.mid(1, text.size() - 2).trimmed();
    }
    if (!text.isEmpty() && isMinus(text.front())) {
        parts.negative = true;
        text = text.mid(1).trimmed();
    }
    if (text.endsWith(u'%')) {
        parts.percent = true;
        text.chop(1);
        text = text.trimmed();
    }
    if (takeCurrency(text, true, &parts.prefix, &parts.prefixSpaced) && !text.isEmpty() && isMinus(text.front())) {
        if (parts.negative) return {};
        parts.negative = true;
        text = text.mid(1).trimmed();
    }
    if (parts.prefix.isEmpty()) takeCurrency(text, false, &parts.suffix, &parts.suffixSpaced);
    if (text.isEmpty() || !text.front().isDigit() || !text.back().isDigit()) return {};
    for (const QChar c : std::as_const(text))
        if (!c.isDigit() && c != u'.' && c != u',' && !isGroupSpace(c)) return {};
    parts.core = text;
    return parts;
}

/// The digits of a number: those of its whole part and those after the decimal mark.
struct Reading {
    QString whole;
    QString part;
    bool    grouped { false };
};

bool readGroups(const QString &text, QChar separator, QString *digits)
{
    const QStringList groups = text.split(separator);
    if (groups.first().isEmpty() || groups.first().size() > 3) return false;
    for (qsizetype i = 1; i < groups.size(); ++i)
        if (groups[i].size() != 3) return false;
    *digits = groups.join(QString());
    return true;
}

std::optional<Reading> readCore(const QString &core, QChar ambiguousDecimal, bool *ambiguous)
{
    *ambiguous = false;
    QString text = core;
    QChar space;
    for (const QChar c : core)
        if (isGroupSpace(c)) {
            if (!space.isNull() && space != c) return {};
            space = c;
        }
    const qsizetype dots = text.count(u'.'), commas = text.count(u',');
    QChar decimal, group = space;
    if (dots && commas) {
        decimal = text.lastIndexOf(u'.') > text.lastIndexOf(u',') ? u'.' : u',';
        if (!group.isNull()) return {};
        group = decimal == u'.' ? u',' : u'.';
        if (text.count(decimal) != 1) return {};
    } else if (dots + commas > 0) {
        const QChar mark = dots ? u'.' : u',';
        const qsizetype at = text.indexOf(mark);
        if (dots + commas > 1) {
            if (!group.isNull()) return {};
            group = mark;
        } else if (text.size() - at - 1 != 3 || text.left(at) == u"0" || !group.isNull()) {
            decimal = mark;
        } else {
            *ambiguous = true;
            if (mark == ambiguousDecimal) decimal = mark;
            else group = mark;
        }
    }

    Reading reading;
    const qsizetype at = decimal.isNull() ? -1 : text.indexOf(decimal);
    if (at >= 0) {
        reading.part = text.mid(at + 1);
        text.truncate(at);
        for (const QChar c : std::as_const(reading.part)) if (!c.isDigit()) return {};
    }
    reading.grouped = !group.isNull() && text.contains(group);
    if (reading.grouped) {
        if (!readGroups(text, group, &reading.whole)) return {};
    } else {
        reading.whole = text;
    }
    for (const QChar c : std::as_const(reading.whole)) if (!c.isDigit()) return {};
    if (reading.whole.isEmpty()) return {};
    return reading;
}

QString quoted(const QString &text) { return u'"' + text + u'"'; }

QString formatOf(const Parts &parts, const Reading &reading)
{
    // General shows such a number just as it came, without a trailing zero.
    if (!reading.grouped && !reading.part.endsWith(u'0') && reading.whole.size() + reading.part.size() <= 10
            && !parts.percent && parts.prefix.isEmpty() && parts.suffix.isEmpty() && !parts.parentheses)
        return {};
    QString shown = reading.grouped ? QStringLiteral("#,##0") : QStringLiteral("0");
    if (!reading.part.isEmpty()) shown += u'.' + QString(reading.part.size(), u'0');
    if (parts.percent) shown += u'%';
    if (!parts.prefix.isEmpty()) shown.prepend(quoted(parts.prefix + (parts.prefixSpaced ? QStringLiteral(" ") : QString())));
    if (!parts.suffix.isEmpty()) shown += quoted((parts.suffixSpaced ? QStringLiteral(" ") : QString()) + parts.suffix);
    return parts.parentheses ? shown + QStringLiteral(";(") + shown + u')' : shown;
}

const QRegularExpression &slashed()
{
    static const QRegularExpression pattern(QStringLiteral("^(\\d{1,2})/(\\d{1,2})/(\\d{4})$"));
    return pattern;
}

QString datePart(const QString &digits, QChar letter)
{
    return QString(digits.size() == 2 ? 2 : 1, letter);
}

std::optional<CellValue::Value> dateOf(const QString &text, bool monthFirst)
{
    static const QRegularExpression dotted(QStringLiteral("^(\\d{1,2})\\.(\\d{1,2})\\.(\\d{4})$"));
    static const QRegularExpression iso(QStringLiteral("^(\\d{4})-(\\d{2})-(\\d{2})$"));
    QDate date;
    QString format;
    if (const QRegularExpressionMatch match = dotted.match(text); match.hasMatch()) {
        date = QDate(match.captured(3).toInt(), match.captured(2).toInt(), match.captured(1).toInt());
        format = datePart(match.captured(1), u'd') + QStringLiteral("\\.") + datePart(match.captured(2), u'm')
               + QStringLiteral("\\.yyyy");
    } else if (const QRegularExpressionMatch match = slashed().match(text); match.hasMatch()) {
        const int month = monthFirst ? 1 : 2, day = monthFirst ? 2 : 1;
        date = QDate(match.captured(3).toInt(), match.captured(month).toInt(), match.captured(day).toInt());
        // Escaped, as Excel would put the locale's own separator for a bare slash.
        format = datePart(match.captured(1), monthFirst ? u'm' : u'd') + QStringLiteral("\\/")
               + datePart(match.captured(2), monthFirst ? u'd' : u'm') + QStringLiteral("\\/yyyy");
    } else if (const QRegularExpressionMatch match = iso.match(text); match.hasMatch()) {
        date = QDate(match.captured(1).toInt(), match.captured(2).toInt(), match.captured(3).toInt());
        format = QStringLiteral("yyyy\\-mm\\-dd");
    }
    if (!date.isValid() || date < QDate(1900, 3, 1)) return {};
    return CellValue::Value { true, double(QDate(1899, 12, 30).daysTo(date)), format };
}

}

CellValue::Hints CellValue::hintsOf(const QStringList &texts)
{
    int commas = 0, points = 0, monthsFirst = 0, daysFirst = 0;
    for (const QString &text : texts) {
        if (const QRegularExpressionMatch match = slashed().match(text.trimmed()); match.hasMatch()) {
            monthsFirst += match.captured(2).toInt() > 12;
            daysFirst   += match.captured(1).toInt() > 12;
            continue;
        }
        const std::optional<Parts> parts = partsOf(text);
        if (!parts) continue;
        bool ambiguous = false;
        const std::optional<Reading> reading = readCore(parts->core, u'.', &ambiguous);
        if (!reading || ambiguous) continue;
        QChar decimal;
        if (!reading->part.isEmpty()) {
            decimal = parts->core.at(parts->core.size() - reading->part.size() - 1);
        } else if (reading->grouped) {
            // Groups set apart by one mark leave the other for the decimals.
            if (parts->core.contains(u'.')) decimal = u',';
            else if (parts->core.contains(u',')) decimal = u'.';
        }
        commas += decimal == u',';
        points += decimal == u'.';
    }
    Hints hints;
    if (commas != points) hints.decimalComma = commas > points;
    if (monthsFirst != daysFirst) hints.monthFirst = monthsFirst > daysFirst;
    return hints;
}

CellValue::Value CellValue::of(const QString &text, const Hints &hints)
{
    const QString trimmed = text.trimmed();
    const bool monthFirst = hints.monthFirst
        ? *hints.monthFirst : QLocale().dateFormat(QLocale::ShortFormat).startsWith(u'M');
    if (std::optional<Value> date = dateOf(trimmed, monthFirst)) return *date;

    const std::optional<Parts> parts = partsOf(trimmed);
    if (!parts) return {};
    const bool comma = hints.decimalComma ? *hints.decimalComma : QLocale().decimalPoint() == u",";
    bool ambiguous = false;
    const std::optional<Reading> reading = readCore(parts->core, comma ? u',' : u'.', &ambiguous);
    if (!reading) return {};
    // Leading zeros mark a code, and more digits than Excel keeps an identifier.
    if (reading->whole.size() > 1 && reading->whole.front() == u'0') return {};
    if (reading->whole.size() + reading->part.size() > 15) return {};

    bool ok = false;
    double number = (reading->whole + (reading->part.isEmpty() ? QString() : u'.' + reading->part)).toDouble(&ok);
    if (!ok) return {};
    // A hundredth taken in binary leaves digits the text never had.
    if (parts->percent) number = QString::number(number / 100.0, 'g', 15).toDouble();
    if (parts->negative) number = -number;
    return { true, number, formatOf(*parts, *reading) };
}
