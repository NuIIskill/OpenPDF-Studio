#pragma once

#include <QString>
#include <QStringList>

#include <optional>

/// What a text read off a PDF page is as a spreadsheet value: a number or date
/// with the Excel format that shows it the way the page did, or just text.
namespace CellValue {

struct Value {
    bool    numeric { false };
    double  number  { 0.0 };
    QString format;   // empty for General
};

// The decimal mark the numbers among these texts use where they show it
// unmistakably: true for a comma, false for a point, nothing when none does.
std::optional<bool> decimalCommaOf(const QStringList &texts);

// decimalComma decides a number such as "1,234" or "1.234" that could be read either way.
Value of(const QString &text, std::optional<bool> decimalComma);

}
