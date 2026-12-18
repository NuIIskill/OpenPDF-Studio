#pragma once

#include "engine/import/Spreadsheet.hpp"

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QString>

QT_BEGIN_NAMESPACE
class QXmlStreamReader;
QT_END_NAMESPACE

/// Reads the theme and the fonts, fills, borders and number formats of an .xlsx into cell looks.
namespace XlsxStyles {

struct Theme {
    QList<QColor> colors;
    QList<QColor> indexed;
    QString       minorFont { QStringLiteral("Calibri") };
    QString       majorFont { QStringLiteral("Calibri Light") };
};

Theme theme(const QByteArray &themeXml, const QByteArray &stylesXml);
void read(const QByteArray &stylesXml, const Theme &theme, Spreadsheet::Workbook *book);
Spreadsheet::Font font(QXmlStreamReader &xml, const Theme &theme, const Spreadsheet::Font &base);

}
