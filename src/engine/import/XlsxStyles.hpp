#pragma once

#include "engine/import/Spreadsheet.hpp"

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QString>

/// Reads the theme and the fonts, fills, borders and number formats of an .xlsx into cell looks.
namespace XlsxStyles {

struct Theme {
    QList<QColor> colors;
    QString       minorFont { QStringLiteral("Calibri") };
    QString       majorFont { QStringLiteral("Calibri Light") };
};

Theme theme(const QByteArray &themeXml);
void read(const QByteArray &stylesXml, const Theme &theme, Spreadsheet::Workbook *book);

}
