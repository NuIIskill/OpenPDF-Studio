#pragma once

#include <QColor>
#include <QString>

/// Writes a cell's number or text the way an Excel number format code shows it,
/// with the separators, dates and month names of the system's locale.
namespace NumberFormat {

struct Shown {
    QString text;
    QColor  color;
    // Excel shows the cell filled with # instead, as for a negative date.
    bool    hashes  { false };
    bool    general { false };
};

QString builtIn(int id);
Shown number(double value, const QString &code, bool date1904);
Shown text(const QString &value, const QString &code);

// The value in the General format in at most this many characters, or empty
// when it does not fit even in scientific notation.
QString general(double value, int characters = 11);

}
