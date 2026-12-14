#pragma once

#include "engine/import/Spreadsheet.hpp"

#include <QString>

class DocumentBuilder;

/// Lays the sheets of a workbook out on pages the way Excel prints them: in
/// page-sized blocks of rows and columns, with their fills, borders and texts.
namespace SheetPages {

// fileName is what a header's &F stands for.
bool build(const Spreadsheet::Workbook &book, const QString &fileName, DocumentBuilder &builder,
           QString *error = nullptr);

}
