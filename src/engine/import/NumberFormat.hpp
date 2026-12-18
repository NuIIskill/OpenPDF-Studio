#pragma once

#include <QColor>
#include <QString>

/// Writes a cell's number or text the way an Excel number format code shows it,
/// with the separators, dates and month names of the system's locale.
namespace NumberFormat {

struct Shown {
    QString text;
    QColor  color;
    bool    hashes  { false };
    bool    general { false };
    // Where the cell's spare width is filled, and with what.
    qsizetype fillAt { -1 };
    QChar     fill   { u' ' };
};

QString builtIn(int id);
Shown number(double value, const QString &code, bool date1904);
Shown text(const QString &value, const QString &code);

QString general(double value, int characters = 11);

}
