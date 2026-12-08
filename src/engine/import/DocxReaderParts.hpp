#pragma once

#include "engine/import/DocumentBuilder.hpp"
#include "engine/import/DocxStyles.hpp"

#include <QHash>
#include <QList>
#include <QString>

#include <memory>

QT_BEGIN_NAMESPACE
class QXmlStreamReader;
QT_END_NAMESPACE

class ZipArchive;

/// What the files of the docx reader share: the state of the part being read.
namespace DocxParts {

struct Context {
    const ZipArchive &zip;
    const DocxStyles &styles;
    DocumentBuilder  &builder;
    int tableDepth { 0 };
    QList<bool> breaksAfterSections;
    int sectionsRead { 0 };
    QHash<int, QList<int>> listCounts;

    // A field from its begin mark to its end mark; they can span runs.
    struct Field {
        QString instruction;
        bool    inResult { false };
        bool    wrote    { false };
    };
    QList<Field> fields;

    // Set while a header or footer is read: its own relationships, and page
    // numbers and framed paragraphs mean something there.
    bool band { false };
    const QHash<QString, QString> *relationships { nullptr };

    // The headers and footers of the section being read, the place in the text
    // where it began, and the parts read so far by their file.
    DocumentBuilder::PageBands bands;
    int sectionStart { 0 };
    QHash<QString, std::shared_ptr<DocumentBuilder>> bandParts;
};

inline QString relationTarget(const Context &context, const QString &id)
{
    return context.relationships ? context.relationships->value(id)
                                 : context.styles.relationshipTarget(id);
}

void readDrawing(QXmlStreamReader &xml, Context &context);

}
