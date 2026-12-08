#pragma once

#include <QString>
#include <QStringView>

#include <utility>

/// Numbers written the ways a document counts with: digits, letters, Roman numerals.
namespace NumberText {

enum class Format { Decimal, LowerLetter, UpperLetter, LowerRoman, UpperRoman, None };

inline QString of(int value, Format format)
{
    if (format == Format::None) return {};
    if ((format == Format::LowerLetter || format == Format::UpperLetter) && value > 0) {
        const QString letters((value - 1) / 26 + 1, QChar(u'a' + (value - 1) % 26));
        return format == Format::UpperLetter ? letters.toUpper() : letters;
    }
    if ((format == Format::LowerRoman || format == Format::UpperRoman) && value > 0 && value < 4000) {
        static const std::pair<int, const char *> parts[] = {
            { 1000, "m" }, { 900, "cm" }, { 500, "d" }, { 400, "cd" }, { 100, "c" }, { 90, "xc" },
            { 50, "l" }, { 40, "xl" }, { 10, "x" }, { 9, "ix" }, { 5, "v" }, { 4, "iv" }, { 1, "i" },
        };
        QString roman;
        for (const auto &[worth, sign] : parts)
            for (; value >= worth; value -= worth) roman += QLatin1String(sign);
        return format == Format::UpperRoman ? roman.toUpper() : roman;
    }
    return QString::number(value);
}

// w:numFmt and w:fmt of a docx.
inline Format fromDocx(QStringView name)
{
    if (name == u"lowerLetter") return Format::LowerLetter;
    if (name == u"upperLetter") return Format::UpperLetter;
    if (name == u"lowerRoman")  return Format::LowerRoman;
    if (name == u"upperRoman")  return Format::UpperRoman;
    if (name == u"none")        return Format::None;
    return Format::Decimal;
}

// style:num-format of an odt: "1", "a", "A", "i", "I" or nothing.
inline Format fromOdf(QStringView sample)
{
    if (sample == u"a") return Format::LowerLetter;
    if (sample == u"A") return Format::UpperLetter;
    if (sample == u"i") return Format::LowerRoman;
    if (sample == u"I") return Format::UpperRoman;
    return Format::Decimal;
}

}
