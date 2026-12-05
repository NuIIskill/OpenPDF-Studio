#pragma once

#include "engine/document/WriteGrant.hpp"
#include "engine/import/DocumentBuilder.hpp"

#include <QList>
#include <QString>

/// Writes the document a DocumentBuilder holds into a PDF, one page at a time.
namespace TextDocumentPdf {

// tooLong: the document is longer than Qt can lay out at the builder's
// resolution, and nothing of use was written.
bool write(const DocumentBuilder &builder, const WriteGrant &outPdf,
           QString *error = nullptr, bool *tooLong = nullptr);

}
