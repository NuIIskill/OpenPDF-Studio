#pragma once

#include "engine/document/WriteGrant.hpp"
#include "engine/import/DocumentBuilder.hpp"

#include <QList>
#include <QString>

/// Writes the document a DocumentBuilder holds into a PDF, one page at a time.
namespace TextDocumentPdf {

// tooLong: the document is longer than Qt can lay out at the builder's
// resolution, and nothing of use was written. framesOnText: asked for, a frame
// with a fixed place on its page that stands on text stops the writing too.
bool write(const DocumentBuilder &builder, const WriteGrant &outPdf,
           QString *error = nullptr, bool *tooLong = nullptr, bool *framesOnText = nullptr);

}
