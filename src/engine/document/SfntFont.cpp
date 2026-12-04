#include "engine/document/SfntFont.hpp"

#include "engine/document/BigEndian.hpp"

#include <QRawFont>

#include <algorithm>

namespace {

constexpr const char *kSfntTags[] = {
    "BASE", "CFF ", "DSIG", "GDEF", "GPOS", "GSUB", "LTSH", "MATH", "OS/2",
    "PCLT", "VDMX", "VORG", "cmap", "cvt ", "fpgm", "gasp", "glyf", "hdmx",
    "head", "hhea", "hmtx", "kern", "loca", "maxp", "name", "post", "prep",
    "vhea", "vmtx"
};

using BigEndian::put16;
using BigEndian::put32;

quint32 tableSum(const QByteArray &table)
{
    quint32 sum = 0;
    for (int i = 0; i < table.size(); i += 4) {
        quint32 word = 0;
        for (int b = 0; b < 4; ++b)
            word = (word << 8)
                 | (i + b < table.size() ? quint8(table.at(i + b)) : 0);
        sum += word;
    }
    return sum;
}

}

namespace SfntFont {

QByteArray assembleSfnt(Tables tables, bool cff)
{
    std::sort(tables.begin(), tables.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });

    const int count = tables.size();
    int power = 1;
    while (power * 2 <= count) power *= 2;
    int selector = 0;
    for (int p = power; p > 1; p >>= 1) ++selector;

    QByteArray header;
    put32(header, cff ? 0x4F54544F : 0x00010000);
    put16(header, quint16(count));
    put16(header, quint16(power * 16));
    put16(header, quint16(selector));
    put16(header, quint16((count - power) * 16));

    QByteArray directory, body;
    quint32 offset = quint32(12 + 16 * count);
    for (const auto &t : std::as_const(tables)) {
        directory.append(t.first);
        put32(directory, tableSum(t.second));
        put32(directory, offset);
        put32(directory, quint32(t.second.size()));
        body.append(t.second);
        const int padding = (4 - (t.second.size() % 4)) % 4;
        body.append(QByteArray(padding, '\0'));
        offset += quint32(t.second.size() + padding);
    }
    return header + directory + body;
}

QByteArray buildSfnt(const QRawFont &raw)
{
    Tables tables;
    for (const char *tag : kSfntTags) {
        const QByteArray data = raw.fontTable(tag);
        if (!data.isEmpty()) tables.append({ QByteArray(tag), data });
    }
    const auto has = [&tables](const char *tag) {
        return std::any_of(tables.cbegin(), tables.cend(),
                           [tag](const auto &t) { return t.first == tag; });
    };
    const bool cff = has("CFF ");
    if (!cff && !has("glyf")) return {};
    return assembleSfnt(tables, cff);
}

QString postScriptName(const QString &family, const QString &style)
{
    QString out;
    for (const QChar c : family + u'-' + style)
        if (c.unicode() < 128 && (c.isLetterOrNumber() || c == u'-')) out += c;
    return out;
}

QByteArray nameTable(const QString &family, const QString &style, const QString &postScript)
{
    const QList<QPair<quint16, QString>> names = {
        { 1, family }, { 2, style }, { 4, family + u' ' + style }, { 6, postScript } };

    QByteArray records, strings;
    for (const auto &name : names) {
        QByteArray utf16;
        for (const QChar c : name.second) put16(utf16, c.unicode());
        put16(records, 3);
        put16(records, 1);
        put16(records, 0x409);
        put16(records, name.first);
        put16(records, quint16(utf16.size()));
        put16(records, quint16(strings.size()));
        strings += utf16;
    }
    QByteArray table;
    put16(table, 0);
    put16(table, quint16(names.size()));
    put16(table, quint16(6 + 12 * names.size()));
    return table + records + strings;
}

QByteArray renamedSfnt(const QByteArray &font, const QString &family, const QString &style,
                       const QString &postScript)
{
    const auto u16 = [&font](qsizetype at) {
        return quint16((quint8(font.at(at)) << 8) | quint8(font.at(at + 1)));
    };
    const auto u32 = [&u16](qsizetype at) { return (quint32(u16(at)) << 16) | u16(at + 2); };
    if (font.size() < 12) return {};
    const quint32 version = u32(0);
    if (version != 0x00010000 && version != 0x74727565 && version != 0x4F54544F) return {};
    const int count = u16(4);
    if (12 + 16 * qsizetype(count) > font.size()) return {};

    Tables tables;
    for (int i = 0; i < count; ++i) {
        const qsizetype at = 12 + 16 * qsizetype(i);
        const QByteArray tag = font.mid(at, 4);
        const quint32 offset = u32(at + 8), length = u32(at + 12);
        if (quint64(offset) + length > quint64(font.size())) return {};
        if (tag != "name") tables.append({ tag, font.mid(offset, length) });
    }
    tables.append({ QByteArrayLiteral("name"), nameTable(family, style, postScript) });
    return assembleSfnt(tables, version == 0x4F54544F);
}

}
