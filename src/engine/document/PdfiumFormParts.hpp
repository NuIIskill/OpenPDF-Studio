#pragma once

#include "engine/document/OriginalContent.hpp"

#include <fpdfview.h>

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QRectF>
#include <QString>
#include <QTransform>

#include <optional>
#include <vector>

class PdfiumPageSpace;

/// Takes the forms placed on a page apart, on that page only, so that what is inside one can change on its own; the parts keep the blend mode and opacity the form was drawn with.
class PdfiumFormParts
{
public:
    PdfiumFormParts(FPDF_PAGE page, const QString &path, int pageIndex);

    bool hoist(FPDF_PAGEOBJECT object, const QList<FPDF_PAGEOBJECT> &forms,
               std::vector<FPDF_PAGEOBJECT> &removed);
    void hoistText(const QList<QRectF> &areas, const PdfiumPageSpace &space,
                   std::vector<FPDF_PAGEOBJECT> &removed);
    QByteArray blendOf(FPDF_PAGEOBJECT object);

    static QTransform matrixOf(FPDF_PAGEOBJECT object);
    static int indexOnPage(FPDF_PAGE page, FPDF_PAGEOBJECT object);
    static void transform(FPDF_PAGEOBJECT object, const QTransform &t);

private:
    const OriginalContent::Blends &read();
    QList<int> placeOf(FPDF_PAGEOBJECT object);
    void dissolve(FPDF_PAGEOBJECT form, std::vector<FPDF_PAGEOBJECT> &removed);

    FPDF_PAGE                              m_page;
    QString                                m_path;
    int                                    m_pageIndex;
    QList<FPDF_PAGEOBJECT>                 m_untouched;
    std::optional<OriginalContent::Blends> m_read;
    QHash<FPDF_PAGEOBJECT, QList<int>>     m_places;
    QHash<FPDF_PAGEOBJECT, QByteArray>     m_given;
    QHash<FPDF_PAGEOBJECT, unsigned int>   m_faded;
};
