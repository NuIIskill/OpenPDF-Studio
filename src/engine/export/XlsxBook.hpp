#pragma once

#include <QColor>
#include <QHash>
#include <QList>
#include <QMarginsF>
#include <QRect>
#include <QSizeF>
#include <QString>

/// A workbook as the Excel export fills it, and the .xlsx file it is written to.
namespace XlsxBook {

struct Look {
    QString family;              // empty for the workbook's Calibri
    double  sizePt { 11.0 };
    bool    bold   { false };
    bool    italic { false };
    QColor  color;               // invalid for automatic
    QColor  fill;                // invalid for none
    QColor  border;              // invalid for none, else thin on every side
    Qt::Alignment align;         // empty for General
    bool    wrap   { false };
    QString format;              // empty for General

    bool operator==(const Look &) const = default;
};

struct Cell {
    int     row { 0 };
    int     col { 0 };
    QString text;
    bool    numeric { false };
    double  number  { 0.0 };
    Look    look;
};

struct Sheet {
    QString            name;
    QList<Cell>        cells;
    QHash<int, double> columnPt;
    QHash<int, double> rowPt;
    QList<QRect>       merged;   // x is the column, y the row
    QSizeF             paperPt { 595.0, 842.0 };
    QMarginsF          marginsPt { 50.4, 54.0, 50.4, 54.0 };
};

bool write(const QString &path, const QList<Sheet> &sheets);

}
