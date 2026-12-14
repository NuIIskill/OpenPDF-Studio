#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QTransform>

#include "engine/document/WriteGrant.hpp"

/// Corrects a saved file with qpdf (original page content, the ToUnicode maps of the fonts the editor embedded) and reads the blend modes PDFium does not tell.
namespace OriginalContent {

enum ObjectType { Text = 1, Path = 2, Image = 3, Shading = 4, Form = 5 };

struct Scan {
    QList<int>  objects;
    QList<bool> spacedText;
};

struct Page {
    QSet<int>              removed;
    QHash<int, QTransform> textMatrices;
    bool                   appended { false };
};

struct Blends {
    QHash<QList<int>, QByteArray> modes;
    QHash<QList<int>, int>        counts;
    QSet<QList<int>>              groups;
};

QHash<int, Scan> scan(const QString &source, const QList<int> &pages);

Blends blends(const QString &source, int page);

bool restore(const QString &source, const WriteGrant &output, const QHash<int, Page> &pages,
             const QHash<QByteArray, QMap<quint32, uint>> &toUnicode);

}
