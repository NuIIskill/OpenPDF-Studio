#pragma once

#include "engine/import/NumberText.hpp"
#include "engine/import/OfficeStyle.hpp"

#include <QHash>
#include <QMarginsF>
#include <QSizeF>
#include <QString>

QT_BEGIN_NAMESPACE
class QXmlStreamReader;
QT_END_NAMESPACE

class ZipArchive;

/// The style side of an odt: content.xml's automatic styles, styles.xml's named
/// ones, the list styles and the page geometry.
class OdfStyles
{
public:
    void load(const ZipArchive &zip, const QByteArray &content);

    TextStyle  textFor(const QString &styleName) const;
    BlockStyle blockFor(const QString &styleName) const;
    CellStyle  cellFor(const QString &styleName) const;

    bool   isNumbered(const QString &listStyleName, int level) const;
    double columnWidthPt(const QString &styleName) const;

    QSizeF    pageSizePt() const { return m_pageSizePt; }
    QMarginsF marginsPt()  const { return m_marginsPt; }

    /// The page a master page lays out, with the room its header and footer
    /// take whatever they hold and the gap they keep to the text.
    struct PageSetup {
        QSizeF    sizePt;
        QMarginsF marginsPt;
        double    headerRoomPt { 0.0 };
        double    headerGapPt  { 0.0 };
        double    footerRoomPt { 0.0 };
        double    footerGapPt  { 0.0 };
        NumberText::Format numberFormat { NumberText::Format::Decimal };
    };
    PageSetup pageSetup(const QString &masterPage) const;
    // The master page a paragraph of this style begins, and the number its page gets.
    QString            masterPageOf(const QString &styleName) const;
    std::optional<int> pageNumberOf(const QString &styleName) const;
    QString   defaultFamily() const;
    double    defaultSizePt() const;

    void readTabStops(QXmlStreamReader &xml, BlockStyle *block);
    void readStyleProperties(QXmlStreamReader &xml, TextStyle *text, BlockStyle *block,
                             CellStyle *cell = nullptr);

private:
    struct Style {
        QString    parent;
        QString    family;
        TextStyle  text;
        BlockStyle block;
        CellStyle  cell;
        double     columnWidthPt { 0.0 };
        QString    masterPage;
        std::optional<int> pageNumber;
    };

    QStringList chainFor(const QString &styleName) const;

    void readStyleDocument(const QByteArray &data);
    void readStyle(QXmlStreamReader &xml);
    void readListStyle(QXmlStreamReader &xml);
    void readPageLayout(QXmlStreamReader &xml);
    void readFontFace(QXmlStreamReader &xml);

    QHash<QString, Style>   m_styles;
    QHash<QString, QString> m_fontFamilies;
    QHash<QString, bool>    m_listLevels;      // "Name/level" to numbered
    QString                 m_defaultStyle;
    QHash<QString, PageSetup> m_pageLayouts;
    QHash<QString, QString>   m_masterLayouts;

    QSizeF    m_pageSizePt { 595.0, 842.0 };
    QMarginsF m_marginsPt  { 56.7, 56.7, 56.7, 56.7 };
};
