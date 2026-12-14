#pragma once

#include "engine/import/Spreadsheet.hpp"

#include <QString>

class ZipArchive;

/// Reads the visible sheets of an .xlsx workbook with their cells, looks and print settings.
namespace XlsxReader {

bool read(const ZipArchive &zip, Spreadsheet::Workbook *book, QString *error = nullptr);

}
