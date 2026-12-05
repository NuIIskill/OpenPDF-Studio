#pragma once

#include "engine/import/OfficeStyle.hpp"

#include <QHash>
#include <QList>
#include <QString>

#include <functional>

QT_BEGIN_NAMESPACE
class QXmlStreamReader;
QT_END_NAMESPACE

class ZipArchive;

/// Where a run or a paragraph in a docx sits in a list, if it does.
struct DocxListRef {
    int numberId { -1 };
    int level    { 0 };
};

/// One level of a docx list: how it writes its number and where it puts it.
struct DocxLevel {
    QString    format;
    QString    text;
    QString    suffix { QStringLiteral("\t") };
    int        start  { 1 };
    BlockStyle block;
};

/// styles.xml, numbering.xml and the relationships of a docx.
class DocxStyles
{
public:
    void load(const ZipArchive &zip);

    TextStyle   textFor(const QString &styleId) const;
    BlockStyle  blockFor(const QString &styleId) const;

    DocxListRef listFor(const QString &styleId) const;

    const TextStyle  &defaultText()  const { return m_defaultText; }
    const BlockStyle &defaultBlock() const { return m_defaultBlock; }

    // The run properties name a font of the document's theme by a placeholder.
    TextStyle themed(TextStyle style) const;

    bool    isNumbered(const DocxListRef &list) const;
    const QList<DocxLevel> &levelsFor(const DocxListRef &list) const;
    // The number of a list paragraph as its level writes it, from the counts of
    // all levels; nothing where a list of Qt's shows it as well.
    std::optional<QString> numberText(const DocxListRef &list, const QList<int> &counts) const;
    QString relationshipTarget(const QString &id) const;
    bool    evenPagesDiffer() const { return m_evenPagesDiffer; }

    static QHash<QString, QString> relationshipsOf(const QByteArray &xml);

    static TextStyle  readRunProperties(QXmlStreamReader &xml);
    static BlockStyle readParagraphProperties(QXmlStreamReader &xml,
                                              QString *styleId = nullptr,
                                              DocxListRef *list = nullptr,
                                              bool *pageBreakBefore = nullptr,
                                              const std::function<void(QXmlStreamReader &)>
                                                  &section = {},
                                              TextStyle *mark = nullptr);

private:
    struct Style {
        QString     basedOn;
        QString     name;
        TextStyle   text;
        BlockStyle  block;
        DocxListRef list;
    };

    QStringList chainFor(const QString &styleId) const;

    void readTheme(const QByteArray &xml);
    void readStyles(const QByteArray &xml);
    void readNumbering(const QByteArray &xml);
    void readSettings(const QByteArray &xml);

    QHash<QString, Style>   m_styles;
    QHash<int, int>         m_numberToAbstract;
    QHash<int, bool>        m_abstractIsNumbered;
    QHash<int, QList<DocxLevel>> m_abstractLevels;
    QHash<QString, QString> m_relationships;
    QString                 m_majorFont;
    QString                 m_minorFont;
    bool                    m_evenPagesDiffer { false };

    // The style Word marks w:default="1"; every paragraph without its own
    // w:pStyle is formatted by it, and files in the wild rely on that.
    QString    m_defaultStyleId;
    TextStyle  m_defaultText;
    BlockStyle m_defaultBlock;
};
