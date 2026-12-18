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
    QString format;
};

struct Hints {
    std::optional<bool> decimalComma;
    std::optional<bool> monthFirst;
};

Hints hintsOf(const QStringList &texts);

Value of(const QString &text, const Hints &hints);

}
