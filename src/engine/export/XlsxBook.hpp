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
    QString family;
    double  sizePt { 11.0 };
    bool    bold   { false };
    bool    italic { false };
    QColor  color;
    QColor  fill;
    QColor  border;
    Qt::Alignment align;
    bool    wrap   { false };
    QString format;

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
    QList<QRect>       merged;
    QSizeF             paperPt { 595.0, 842.0 };
    QMarginsF          marginsPt { 50.4, 54.0, 50.4, 54.0 };
};

bool write(const QString &path, const QList<Sheet> &sheets);

}
