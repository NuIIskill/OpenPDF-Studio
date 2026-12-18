#include "engine/import/NumberFormat.hpp"

#include <QDate>
#include <QList>
#include <QLocale>
#include <QStringList>
#include <QTime>

#include <cmath>
#include <optional>

namespace {

// Stands before the character a section fills the cell's spare width with.
constexpr QChar FillMark(0xFDD0);

enum class Kind { Literal, Digit, Point, Comma, Percent, Exponent, Slash, Text, Date, AmPm, Elapsed, General };

struct Token {
    Kind    kind { Kind::Literal };
    QString text;
};

struct Section {
    QList<Token> tokens;
    QColor  color;
    QString compare;
    double  against  { 0.0 };
    bool    date     { false };
    bool    number   { false };
    bool    text     { false };
    bool    general  { false };
    bool    longDate { false };
    bool    longTime { false };
};

// [Color1] to [Color56] count into the legacy palette from its ninth entry.
constexpr QRgb ColorN[56] = {
    0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFF00FF, 0x00FFFF,
    0x800000, 0x008000, 0x000080, 0x808000, 0x800080, 0x008080, 0xC0C0C0, 0x808080,
    0x9999FF, 0x993366, 0xFFFFCC, 0xCCFFFF, 0x660066, 0xFF8080, 0x0066CC, 0xCCCCFF,
    0x000080, 0xFF00FF, 0xFFFF00, 0x00FFFF, 0x800080, 0x800000, 0x008080, 0x0000FF,
    0x00CCFF, 0xCCFFFF, 0xCCFFCC, 0xFFFF99, 0x99CCFF, 0xFF99CC, 0xCC99FF, 0xFFCC99,
    0x3366FF, 0x33CCCC, 0x99CC00, 0xFFCC00, 0xFF9900, 0xFF6600, 0x666699, 0x969696,
    0x003366, 0x339966, 0x003300, 0x333300, 0x993300, 0x993366, 0x333399, 0x333333,
};

QStringList splitSections(const QString &code)
{
    QStringList parts;
    QString current;
    bool quoted = false, bracket = false;
    for (qsizetype i = 0; i < code.size(); ++i) {
        const QChar c = code.at(i);
        if (!quoted && !bracket && (c == u'\\' || c == u'_' || c == u'*') && i + 1 < code.size()) {
            current += c;
            current += code.at(++i);
            continue;
        }
        if (!bracket && c == u'"') quoted = !quoted;
        else if (!quoted && c == u'[') bracket = true;
        else if (!quoted && c == u']') bracket = false;
        else if (!quoted && !bracket && c == u';') {
            parts.append(current);
            current.clear();
            continue;
        }
        current += c;
    }
    parts.append(current);
    return parts;
}

void readBracket(const QString &content, Section &section)
{
    static const QList<std::pair<QString, QRgb>> named {
        { QStringLiteral("black"), 0x000000 },   { QStringLiteral("white"), 0xFFFFFF },
        { QStringLiteral("red"), 0xFF0000 },     { QStringLiteral("green"), 0x00FF00 },
        { QStringLiteral("blue"), 0x0000FF },    { QStringLiteral("yellow"), 0xFFFF00 },
        { QStringLiteral("magenta"), 0xFF00FF }, { QStringLiteral("cyan"), 0x00FFFF },
    };
    const QString lower = content.toLower();
    for (const auto &[name, rgb] : named)
        if (lower == name) {
            section.color = QColor(rgb);
            return;
        }
    if (lower.startsWith(QLatin1String("color"))) {
        const int index = lower.mid(5).toInt();
        if (index >= 1 && index <= 56) section.color = QColor(ColorN[index - 1]);
        return;
    }
    for (const QString op : { QStringLiteral("<="), QStringLiteral(">="), QStringLiteral("<>"),
                              QStringLiteral("<"), QStringLiteral(">"), QStringLiteral("=") })
        if (content.startsWith(op)) {
            section.compare = op;
            section.against = content.mid(op.size()).trimmed().toDouble();
            return;
        }
    if (content.startsWith(u'$')) {
        const qsizetype dash = content.indexOf(u'-');
        const QString symbol = content.mid(1, dash < 0 ? -1 : dash - 1);
        if (!symbol.isEmpty()) section.tokens.append({ Kind::Literal, symbol });
        const QString locale = dash < 0 ? QString() : content.mid(dash + 1).toUpper();
        section.longDate = locale.endsWith(QLatin1String("F800"));
        section.longTime = locale.endsWith(QLatin1String("F400"));
        return;
    }
    if (!lower.isEmpty() && (lower.front() == u'h' || lower.front() == u'm' || lower.front() == u's')
            && lower.count(lower.front()) == lower.size())
        section.tokens.append({ Kind::Elapsed, lower });
}

void addLiteral(Section &section, const QString &text)
{
    if (!section.tokens.isEmpty() && section.tokens.last().kind == Kind::Literal)
        section.tokens.last().text += text;
    else
        section.tokens.append({ Kind::Literal, text });
}

bool startsHere(const QString &text, qsizetype at, QLatin1StringView word)
{
    return QStringView(text).mid(at, word.size()).compare(word, Qt::CaseInsensitive) == 0;
}

// "m" and "mm" are minutes after an hour or before a second, months anywhere else.
void markMinutes(Section &section)
{
    QList<Token> &tokens = section.tokens;
    for (qsizetype i = 0; i < tokens.size(); ++i) {
        Token &token = tokens[i];
        if (token.kind != Kind::Date || token.text.front() != u'm' || token.text.size() > 2) continue;
        bool minutes = false;
        for (qsizetype j = i - 1; j >= 0; --j)
            if (tokens[j].kind == Kind::Date || tokens[j].kind == Kind::Elapsed) {
                minutes = tokens[j].text.front() == u'h';
                break;
            }
        for (qsizetype j = i + 1; j < tokens.size() && !minutes; ++j)
            if (tokens[j].kind == Kind::Date || tokens[j].kind == Kind::Elapsed) {
                minutes = tokens[j].text.front() == u's';
                break;
            }
        if (minutes) token.text = QString(token.text.size(), u'n');
    }
}

Section parse(const QString &code)
{
    Section section;
    for (qsizetype i = 0; i < code.size(); ++i) {
        const QChar c = code.at(i);
        const QChar lower = c.toLower();
        if (c == u'"') {
            qsizetype end = code.indexOf(u'"', i + 1);
            if (end < 0) end = code.size();
            addLiteral(section, code.mid(i + 1, end - i - 1));
            i = end;
        } else if (c == u'\\') {
            if (i + 1 < code.size()) addLiteral(section, QString(code.at(++i)));
        } else if (c == u'_') {
            ++i;
            addLiteral(section, QStringLiteral(" "));
        } else if (c == u'*') {
            if (i + 1 < code.size()) addLiteral(section, QString(FillMark) + code.at(++i));
        } else if (c == u'[') {
            qsizetype end = code.indexOf(u']', i + 1);
            if (end < 0) end = code.size();
            readBracket(code.mid(i + 1, end - i - 1), section);
            i = end;
        } else if (c == u'0' || c == u'#' || c == u'?') {
            section.tokens.append({ Kind::Digit, QString(c) });
        } else if (c == u'.') {
            section.tokens.append({ Kind::Point, {} });
        } else if (c == u',') {
            section.tokens.append({ Kind::Comma, {} });
        } else if (c == u'%') {
            section.tokens.append({ Kind::Percent, {} });
        } else if (lower == u'e' && i + 1 < code.size()
                   && (code.at(i + 1) == u'+' || code.at(i + 1) == u'-')) {
            section.tokens.append({ Kind::Exponent, QString(code.at(++i)) });
        } else if (c == u'/') {
            section.tokens.append({ Kind::Slash, {} });
        } else if (c == u'@') {
            section.tokens.append({ Kind::Text, {} });
        } else if (startsHere(code, i, QLatin1StringView("general"))) {
            section.tokens.append({ Kind::General, {} });
            i += 6;
        } else if (startsHere(code, i, QLatin1StringView("am/pm"))) {
            section.tokens.append({ Kind::AmPm, code.mid(i, 5) });
            i += 4;
        } else if (startsHere(code, i, QLatin1StringView("a/p"))) {
            section.tokens.append({ Kind::AmPm, code.mid(i, 3) });
            i += 2;
        } else if (QStringView(u"ymdhs").contains(lower)) {
            qsizetype end = i + 1;
            while (end < code.size() && code.at(end).toLower() == lower) ++end;
            section.tokens.append({ Kind::Date, QString(end - i, lower) });
            i = end - 1;
        } else {
            addLiteral(section, QString(c));
        }
    }
    markMinutes(section);
    for (const Token &token : std::as_const(section.tokens)) {
        section.date    |= token.kind == Kind::Date || token.kind == Kind::AmPm || token.kind == Kind::Elapsed;
        section.number  |= token.kind == Kind::Digit;
        section.text    |= token.kind == Kind::Text;
        section.general |= token.kind == Kind::General;
    }
    section.date |= section.longDate || section.longTime;
    return section;
}

/// The decimal digits of a value that is not negative, rounded to so many
/// places as Excel rounds: from its first 15 significant digits, halves up.
struct Digits {
    QString whole;   // without leading zeros, empty for none
    QString part;
};

Digits rounded(double value, int decimals)
{
    Digits out;
    decimals = qBound(0, decimals, 30);
    if (!(value > 0.0) || !std::isfinite(value)) {
        out.part = QString(decimals, u'0');
        return out;
    }
    const QString e = QString::number(value, 'e', 14);
    const qsizetype at = e.indexOf(u'e');
    int exponent = e.mid(at + 1).toInt();
    QString digits = e.left(1) + e.mid(2, at - 2);
    const int keep = exponent + 1 + decimals;
    if (keep < 0) {
        out.part = QString(decimals, u'0');
        return out;
    }
    if (keep < digits.size()) {
        const bool up = digits.at(keep) >= u'5';
        digits.truncate(keep);
        if (up) {
            qsizetype i = keep - 1;
            while (i >= 0 && digits.at(i) == u'9') digits[i--] = u'0';
            if (i >= 0) digits[i] = QChar(digits.at(i).unicode() + 1);
            else { digits.prepend(u'1'); ++exponent; }
        }
    } else {
        digits += QString(keep - digits.size(), u'0');
    }
    const int wholeCount = exponent + 1;
    if (wholeCount <= 0) {
        out.part = QString(-wholeCount, u'0') + digits;
    } else {
        out.whole = digits.left(wholeCount);
        out.part  = digits.mid(wholeCount);
    }
    out.part = out.part.leftJustified(decimals, u'0', true);
    while (out.whole.startsWith(u'0')) out.whole.remove(0, 1);
    return out;
}

QString grouped(const QString &whole)
{
    const QString separator = QLocale().groupSeparator();
    QString out;
    for (qsizetype i = 0; i < whole.size(); ++i) {
        if (i > 0 && (whole.size() - i) % 3 == 0) out += separator;
        out += whole.at(i);
    }
    return out;
}

QString withoutTrailingZeros(QString part)
{
    while (part.endsWith(u'0')) part.chop(1);
    return part;
}

// Whole digits right to left into their placeholders; what is left over goes
// in front of the first one.
void fillWhole(const QList<Token> &tokens, const QList<int> &places, const QString &digits,
               bool grouping, QStringList &out)
{
    if (places.isEmpty()) return;
    if (grouping) {
        int zeros = 0, spaces = 0;
        for (int at : places) {
            zeros  += tokens[at].text == u"0";
            spaces += tokens[at].text == u"?";
        }
        const QString padded = digits.rightJustified(zeros, u'0');
        out[places.first()] = QString(qMax(0, int(zeros + spaces - padded.size())), u' ')
                            + grouped(padded);
        return;
    }
    qsizetype next = digits.size() - 1;
    for (qsizetype k = places.size() - 1; k >= 0; --k) {
        const QString &holder = tokens[places[k]].text;
        out[places[k]] = next >= 0 ? QString(digits.at(next--))
                       : holder == u"0" ? QStringLiteral("0")
                       : holder == u"?" ? QStringLiteral(" ") : QString();
    }
    if (next >= 0) out[places.first()].prepend(digits.left(next + 1));
}

QString plainNumber(const QList<Token> &tokens, double value)
{
    qsizetype pointAt = -1;
    for (qsizetype i = 0; i < tokens.size() && pointAt < 0; ++i)
        if (tokens[i].kind == Kind::Point) pointAt = i;
    const qsizetype wholeEnd = pointAt >= 0 ? pointAt : tokens.size();
    QList<int> wholePlaces, partPlaces;
    for (qsizetype i = 0; i < tokens.size(); ++i)
        if (tokens[i].kind == Kind::Digit) (i < wholeEnd ? wholePlaces : partPlaces).append(int(i));
    bool grouping = false;
    for (qsizetype i = 0; i < wholeEnd; ++i)
        grouping |= tokens[i].kind == Kind::Comma && !wholePlaces.isEmpty()
                 && i > wholePlaces.first() && i < wholePlaces.last();

    const Digits digits = rounded(value, int(partPlaces.size()));
    QStringList out(tokens.size());
    fillWhole(tokens, wholePlaces, digits.whole, grouping, out);
    if (wholePlaces.isEmpty() && pointAt >= 0) out[pointAt] = digits.whole;

    qsizetype shown = partPlaces.size() - 1;
    while (shown >= 0 && digits.part.at(shown) == u'0' && tokens[partPlaces[shown]].text != u"0") --shown;
    for (qsizetype k = 0; k < partPlaces.size(); ++k)
        out[partPlaces[k]] = k <= shown ? QString(digits.part.at(k))
                           : tokens[partPlaces[k]].text == u"?" ? QStringLiteral(" ") : QString();

    QString text;
    for (qsizetype i = 0; i < tokens.size(); ++i) {
        switch (tokens[i].kind) {
        case Kind::Literal: text += tokens[i].text; break;
        case Kind::Digit:   text += out[i]; break;
        case Kind::Point:   text += out[i] + (i == pointAt ? QLocale().decimalPoint() : QStringLiteral(".")); break;
        case Kind::Percent: text += u'%'; break;
        case Kind::Slash:   text += u'/'; break;
        case Kind::General: text += NumberFormat::general(value); break;
        default: break;
        }
    }
    return text;
}

QString scientific(const QList<Token> &tokens, qsizetype expAt, double value)
{
    const QList<Token> mantissa = tokens.mid(0, expAt);
    int wholes = 0, decimals = 0, expDigits = 0;
    bool afterPoint = false, engineering = false;
    for (const Token &token : mantissa) {
        if (token.kind == Kind::Point) afterPoint = true;
        if (token.kind != Kind::Digit) continue;
        if (afterPoint) ++decimals;
        else if (wholes++ == 0) engineering = token.text != u"0";
    }
    qsizetype rest = expAt + 1;
    while (rest < tokens.size() && tokens[rest].kind == Kind::Digit) { ++expDigits; ++rest; }
    engineering = engineering && wholes > 1;
    const int step = engineering ? wholes : 1;

    int exponent = 0;
    if (value > 0.0) {
        exponent = int(std::floor(std::log10(value)));
        exponent = engineering ? int(std::floor(double(exponent) / step)) * step
                               : exponent - qMax(0, wholes - 1);
        const double limit = std::pow(10.0, engineering ? step : qMax(1, wholes));
        const Digits check = rounded(value / std::pow(10.0, exponent), decimals);
        if (check.whole.toDouble() >= limit) exponent += step;
    }
    QString text = plainNumber(mantissa, value / std::pow(10.0, exponent));
    text += QStringLiteral("E");
    text += exponent < 0 ? QStringLiteral("-") : tokens[expAt].text == u"+" ? QStringLiteral("+") : QString();
    text += QString::number(std::abs(exponent)).rightJustified(qMax(1, expDigits), u'0');
    for (qsizetype i = rest; i < tokens.size(); ++i)
        if (tokens[i].kind == Kind::Literal) text += tokens[i].text;
    return text;
}

QString fraction(const QList<Token> &tokens, qsizetype slashAt, double value)
{
    qsizetype numeratorStart = slashAt;
    while (numeratorStart > 0 && tokens[numeratorStart - 1].kind == Kind::Digit) --numeratorStart;
    const int numeratorPlaces = int(slashAt - numeratorStart);
    int denominatorPlaces = 0, fixed = 0;
    qsizetype after = slashAt + 1;
    while (after < tokens.size() && tokens[after].kind == Kind::Digit) { ++denominatorPlaces; ++after; }
    if (denominatorPlaces == 0 && after < tokens.size() && tokens[after].kind == Kind::Literal)
        fixed = tokens[after++].text.trimmed().toInt();
    bool hasWhole = false;
    for (qsizetype i = 0; i < numeratorStart; ++i) hasWhole |= tokens[i].kind == Kind::Digit;

    double whole = hasWhole ? std::floor(value) : 0.0;
    const double rest = value - whole;
    long long numerator = 0, denominator = 1;
    if (fixed > 0) {
        denominator = fixed;
        numerator = std::llround(rest * fixed);
    } else {
        const long long most = qMax(1LL, (long long)std::pow(10.0, qMin(denominatorPlaces, 4)) - 1);
        double best = 2.0;
        for (long long q = 1; q <= most; ++q) {
            const long long p = std::llround(rest * q);
            const double error = std::abs(rest - double(p) / q);
            if (error < best - 1e-12) { best = error; numerator = p; denominator = q; }
        }
    }
    if (hasWhole && numerator == denominator) { whole += 1.0; numerator = 0; }

    QString text;
    for (qsizetype i = 0; i < tokens.size(); ++i) {
        const Token &token = tokens[i];
        if (i < numeratorStart && token.kind == Kind::Digit) {
            const bool first = i == 0 || tokens[i - 1].kind != Kind::Digit;
            if (first) text += whole > 0.0 || numerator == 0 ? QString::number(qint64(whole)) : QString();
        } else if (i < numeratorStart && token.kind == Kind::Literal) {
            text += hasWhole && numerator == 0 ? QString(token.text.size(), u' ') : token.text;
        } else if (i == numeratorStart) {
            const QString shown = numerator == 0 && hasWhole ? QString() : QString::number(numerator);
            text += shown.rightJustified(numeratorPlaces, u' ');
            text += numerator == 0 && hasWhole ? QStringLiteral(" ") : QStringLiteral("/");
            const QString below = numerator == 0 && hasWhole ? QString() : QString::number(denominator);
            text += below.leftJustified(qMax(denominatorPlaces, int(below.size())), u' ');
            i = after - 1;
        } else if (i > slashAt && token.kind == Kind::Literal) {
            text += token.text;
        }
    }
    return text;
}

QString numberText(const Section &section, double value)
{
    const QList<Token> &tokens = section.tokens;
    qsizetype expAt = -1, last = -1, slashAt = -1;
    int percents = 0;
    for (qsizetype i = 0; i < tokens.size(); ++i) {
        if (tokens[i].kind == Kind::Exponent && expAt < 0) expAt = i;
        if (tokens[i].kind == Kind::Percent) ++percents;
        if (tokens[i].kind == Kind::Digit && expAt < 0) last = i;
        if (tokens[i].kind == Kind::Slash && slashAt < 0 && i > 0 && tokens[i - 1].kind == Kind::Digit)
            slashAt = i;
    }
    int scaling = 0;
    for (qsizetype i = last + 1; i < tokens.size() && tokens[i].kind == Kind::Comma; ++i) ++scaling;
    const double scaled = value * std::pow(100.0, percents) / std::pow(1000.0, scaling);

    if (expAt >= 0) return scientific(tokens, expAt, scaled);
    if (slashAt >= 0) return fraction(tokens, slashAt, scaled);
    return plainNumber(tokens, scaled);
}

QString shortName(QString name)
{
    while (name.endsWith(u'.')) name.chop(1);
    return name;
}

QString dateText(const Section &section, double value, bool date1904, bool *hashes)
{
    qsizetype pointAt = -1;
    int fractionDigits = 0;
    for (qsizetype i = 0; i < section.tokens.size(); ++i)
        if (section.tokens[i].kind == Kind::Point) {
            pointAt = i;
            for (qsizetype j = i + 1; j < section.tokens.size() && section.tokens[j].kind == Kind::Digit; ++j)
                ++fractionDigits;
            break;
        }
    if (value < 0.0 || value >= 2958466.0) {
        *hashes = true;
        return {};
    }
    const qint64 scale = qint64(std::pow(10.0, qMin(fractionDigits, 3)));
    qint64 days = qint64(std::floor(value));
    qint64 units = std::llround((value - double(days)) * 86400.0 * scale);
    if (units >= 86400 * scale) { ++days; units = 0; }
    const qint64 seconds = units / scale;

    int year = 1900, month = 2, day = 29, weekday = 3;
    if (date1904 || days != 60) {
        const QDate date = date1904 ? QDate(1904, 1, 1).addDays(days)
                         : days < 60 ? QDate(1899, 12, 31).addDays(days)
                                     : QDate(1899, 12, 30).addDays(days);
        year = date.year(); month = date.month(); day = date.day(); weekday = date.dayOfWeek();
        if (section.longDate) return QLocale().toString(date, QLocale::LongFormat);
    }
    const QTime time = QTime(0, 0).addSecs(int(seconds));
    if (section.longTime) return QLocale().toString(time, QLocale::ShortFormat);

    const QLocale locale;
    bool twelve = false;
    for (const Token &token : section.tokens) twelve |= token.kind == Kind::AmPm;
    const auto two = [](qint64 number, qsizetype size) {
        return QString::number(number).rightJustified(size >= 2 ? 2 : 1, u'0');
    };
    QString text;
    for (qsizetype i = 0; i < section.tokens.size(); ++i) {
        const Token &token = section.tokens[i];
        const QString &code = token.text;
        const qsizetype n = code.size();
        switch (token.kind) {
        case Kind::Literal: text += code; break;
        case Kind::Date:
            switch (code.front().unicode()) {
            case 'y': text += n <= 2 ? two(year % 100, 2) : QString::number(year); break;
            case 'm': text += n <= 2 ? two(month, n)
                            : n == 3 ? shortName(locale.standaloneMonthName(month, QLocale::ShortFormat))
                            : n == 4 ? locale.standaloneMonthName(month, QLocale::LongFormat)
                                     : locale.standaloneMonthName(month, QLocale::LongFormat).left(1);
                      break;
            case 'd': text += n <= 2 ? two(day, n)
                            : n == 3 ? shortName(locale.dayName(weekday, QLocale::ShortFormat))
                                     : locale.dayName(weekday, QLocale::LongFormat);
                      break;
            case 'h': text += two(twelve ? (time.hour() + 11) % 12 + 1 : time.hour(), n); break;
            case 'n': text += two(time.minute(), n); break;
            case 's': text += two(time.second(), n); break;
            default: break;
            }
            break;
        case Kind::AmPm: {
            const bool pm = time.hour() >= 12;
            QString mark = code.size() == 5 ? (pm ? QStringLiteral("PM") : QStringLiteral("AM"))
                                            : (pm ? QStringLiteral("P") : QStringLiteral("A"));
            text += code.front().isLower() ? mark.toLower() : mark;
            break;
        }
        case Kind::Elapsed: {
            const qint64 total = days * 86400 + seconds;
            const qint64 amount = code.front() == u'h' ? total / 3600
                                : code.front() == u'm' ? total / 60 : total;
            text += QString::number(amount).rightJustified(n, u'0');
            break;
        }
        case Kind::Point:
            if (i == pointAt && fractionDigits > 0) {
                text += locale.decimalPoint();
                text += QString::number(units % scale).rightJustified(qMin(fractionDigits, 3), u'0');
                i += fractionDigits;
            } else {
                text += u'.';
            }
            break;
        case Kind::Digit:   text += code; break;
        case Kind::Comma:   text += u','; break;
        case Kind::Percent: text += u'%'; break;
        case Kind::Slash:   text += u'/'; break;
        default: break;
        }
    }
    return text;
}

void takeFill(NumberFormat::Shown &shown)
{
    for (qsizetype at = shown.text.indexOf(FillMark); at >= 0; at = shown.text.indexOf(FillMark)) {
        shown.fillAt = at;
        shown.fill   = shown.text.at(at + 1);
        shown.text.remove(at, 2);
    }
}

bool meets(const Section &section, double value)
{
    const QString &op = section.compare;
    const double against = section.against;
    if (op.isEmpty())  return true;
    if (op == u"<")  return value < against;
    if (op == u">")  return value > against;
    if (op == u"=")  return value == against;
    if (op == u"<=") return value <= against;
    if (op == u">=") return value >= against;
    return value != against;
}

QString localeShortDate()
{
    QString code = QLocale().dateFormat(QLocale::ShortFormat);
    code.replace(u'M', u'm');
    code.remove(u'\'');
    if (!code.contains(QLatin1String("yyyy"))) code.replace(QLatin1String("yy"), QLatin1String("yyyy"));
    return code;
}

QString localeCurrency(const QString &number)
{
    const QLocale locale;
    const QString symbol = u'"' + locale.currencySymbol() + u'"';
    return locale.toCurrencyString(1.0).startsWith(locale.currencySymbol())
        ? symbol + number : number + QStringLiteral(" ") + symbol;
}

}

QString NumberFormat::builtIn(int id)
{
    switch (id) {
    case 1:  return QStringLiteral("0");
    case 2:  return QStringLiteral("0.00");
    case 3:  return QStringLiteral("#,##0");
    case 4:  return QStringLiteral("#,##0.00");
    case 5:  return localeCurrency(QStringLiteral("#,##0")) + u";-" + localeCurrency(QStringLiteral("#,##0"));
    case 6:  return localeCurrency(QStringLiteral("#,##0")) + u";[Red]-" + localeCurrency(QStringLiteral("#,##0"));
    case 7:  return localeCurrency(QStringLiteral("#,##0.00")) + u";-" + localeCurrency(QStringLiteral("#,##0.00"));
    case 8:  return localeCurrency(QStringLiteral("#,##0.00")) + u";[Red]-" + localeCurrency(QStringLiteral("#,##0.00"));
    case 9:  return QStringLiteral("0%");
    case 10: return QStringLiteral("0.00%");
    case 11: return QStringLiteral("0.00E+00");
    case 12: return QStringLiteral("# ?/?");
    case 13: return QStringLiteral("# ?\?/?\?");
    case 15: return QStringLiteral("d-mmm-yy");
    case 16: return QStringLiteral("d-mmm");
    case 17: return QStringLiteral("mmm-yy");
    case 18: return QStringLiteral("h:mm AM/PM");
    case 19: return QStringLiteral("h:mm:ss AM/PM");
    case 20: return QStringLiteral("h:mm");
    case 21: return QStringLiteral("h:mm:ss");
    case 22: return localeShortDate() + QStringLiteral(" h:mm");
    case 37: return QStringLiteral("#,##0 ;(#,##0)");
    case 38: return QStringLiteral("#,##0 ;[Red](#,##0)");
    case 39: return QStringLiteral("#,##0.00;(#,##0.00)");
    case 40: return QStringLiteral("#,##0.00;[Red](#,##0.00)");
    case 41: return QStringLiteral("_-* #,##0_-;-* #,##0_-;_-* \"-\"_-;_-@_-");
    case 42: return QStringLiteral("_-") + localeCurrency(QStringLiteral("#,##0")) + QStringLiteral("_-;-")
                  + localeCurrency(QStringLiteral("#,##0")) + QStringLiteral("_-;_-* \"-\"_-;_-@_-");
    case 43: return QStringLiteral("_-* #,##0.00_-;-* #,##0.00_-;_-* \"-\"??_-;_-@_-");
    case 44: return QStringLiteral("_-") + localeCurrency(QStringLiteral("#,##0.00")) + QStringLiteral("_-;-")
                  + localeCurrency(QStringLiteral("#,##0.00")) + QStringLiteral("_-;_-* \"-\"??_-;_-@_-");
    case 45: return QStringLiteral("mm:ss");
    case 46: return QStringLiteral("[h]:mm:ss");
    case 47: return QStringLiteral("mm:ss.0");
    case 48: return QStringLiteral("##0.0E+0");
    case 49: return QStringLiteral("@");
    default: break;
    }
    // 14 and the East Asian date formats of 27 to 36 and 50 to 81.
    if (id == 14 || (id >= 27 && id <= 36) || (id >= 50 && id <= 81)) return localeShortDate();
    return QStringLiteral("General");
}

NumberFormat::Shown NumberFormat::number(double value, const QString &code, bool date1904)
{
    Shown shown;
    if (!std::isfinite(value)) {
        shown.text = QStringLiteral("#NUM!");
        return shown;
    }
    QList<Section> sections;
    const QStringList parts = splitSections(code);
    for (qsizetype i = 0; i < parts.size() && i < 3; ++i) {
        Section section = parse(parts[i]);
        if (section.text && !section.number && !section.date) continue;
        sections.append(section);
    }
    if (sections.isEmpty() || (sections.size() == 1 && sections[0].general
                               && sections[0].tokens.size() == 1)) {
        shown.text = general(value);
        shown.general = true;
        shown.color = sections.isEmpty() ? QColor() : sections[0].color;
        return shown;
    }

    const Section *section = &sections[0];
    bool minus = false;
    const bool conditional = !sections[0].compare.isEmpty()
                          || (sections.size() > 1 && !sections[1].compare.isEmpty());
    if (conditional) {
        if (meets(sections[0], value)) section = &sections[0];
        else if (sections.size() > 1 && meets(sections[1], value)) section = &sections[1];
        else section = &sections.last();
        minus = value < 0.0 && section->compare.isEmpty() && section == &sections[0];
    } else if (value > 0.0 || sections.size() == 1) {
        minus = value < 0.0;
    } else if (value < 0.0) {
        section = &sections[1];
    } else if (sections.size() >= 3) {
        section = &sections[2];
    }

    shown.color = section->color;
    if (section->date) {
        shown.text = dateText(*section, value, date1904, &shown.hashes);
        takeFill(shown);
        return shown;
    }
    shown.text = numberText(*section, std::abs(value));
    if (minus) shown.text.prepend(u'-');
    takeFill(shown);
    return shown;
}

NumberFormat::Shown NumberFormat::text(const QString &value, const QString &code)
{
    Shown shown;
    shown.text = value;
    const QStringList parts = splitSections(code);
    std::optional<Section> chosen;
    if (parts.size() >= 4) {
        chosen = parse(parts[3]);
    } else {
        for (const QString &part : parts) {
            const Section section = parse(part);
            if (section.text) chosen = section;
        }
    }
    if (!chosen) return shown;
    shown.text.clear();
    shown.color = chosen->color;
    for (const Token &token : std::as_const(chosen->tokens)) {
        if (token.kind == Kind::Literal) shown.text += token.text;
        else if (token.kind == Kind::Text) shown.text += value;
    }
    takeFill(shown);
    return shown;
}

QString NumberFormat::general(double value, int characters)
{
    if (value == 0.0) return QStringLiteral("0");
    const QString point = QLocale().decimalPoint();
    const bool negative = value < 0.0;
    const double size = std::abs(value);
    const int room = characters - (negative ? 1 : 0);
    const QString sign = negative ? QStringLiteral("-") : QString();
    if (room < 1) return {};

    if (size >= 1.0e-4) {
        const int wholes = size >= 1.0 ? int(std::floor(std::log10(size))) + 1 : 1;
        if (wholes <= room) {
            const Digits digits = rounded(size, qMax(0, room - wholes - 1));
            const QString whole = digits.whole.isEmpty() ? QStringLiteral("0") : digits.whole;
            const QString part = withoutTrailingZeros(digits.part);
            const QString text = part.isEmpty() ? whole : whole + point + part;
            if (text.size() <= room && text != u"0") return sign + text;
        }
    }

    const int exponent = int(std::floor(std::log10(size)));
    for (int decimals = 5; decimals >= 0; --decimals) {
        int power = exponent;
        Digits digits = rounded(size / std::pow(10.0, power), decimals);
        if (digits.whole.size() > 1) digits = rounded(size / std::pow(10.0, ++power), decimals);
        const QString part = withoutTrailingZeros(digits.part);
        QString text = digits.whole.isEmpty() ? QStringLiteral("0") : digits.whole;
        if (!part.isEmpty()) text += point + part;
        text += power < 0 ? QStringLiteral("E-") : QStringLiteral("E+");
        text += QString::number(std::abs(power)).rightJustified(2, u'0');
        if (text.size() <= room) return sign + text;
    }
    return {};
}
