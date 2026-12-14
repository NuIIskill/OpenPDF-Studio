#pragma once

#include "engine/export/DocxExporter.hpp"

#include <QList>
#include <QString>

/// Exports PDF content as an Excel workbook with one sheet per page.
class XlsxExporter
{
public:
    // pageIndexes names the document page of each entry in pages, for the sheet names.
    static bool exportToXlsx(const QString &outputPath, const QList<DocxPage> &pages,
                             const QList<int> &pageIndexes = {});
};
