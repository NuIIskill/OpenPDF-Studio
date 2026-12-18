#pragma once

#include "engine/export/DocxExporter.hpp"

#include <QList>
#include <QString>

/// Exports PDF content as an Excel workbook with one sheet per page.
class XlsxExporter
{
public:
    static bool exportToXlsx(const QString &outputPath, const QList<DocxPage> &pages,
                             const QList<int> &pageIndexes = {});
};
