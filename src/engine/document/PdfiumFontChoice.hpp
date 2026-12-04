#pragma once

#include "engine/document/PdfiumFonts.hpp"

#include <fpdfview.h>

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

namespace PdfiumText {

/// Picks the font for each character of one style: its own where it can draw it, a similar one where not.
class FontChoice
{
public:
    FontChoice(FPDF_DOCUMENT doc, FPDF_PAGE page, FPDF_FONT primary, const QString &known)
        : m_doc(doc), m_page(page), m_primary(primary)
    {
        for (const uint cp : known.toUcs4()) m_known.insert(cp);
    }

    void prepare(const QString &text)
    {
        QList<uint> unverified;
        for (const uint cp : text.toUcs4())
            if (!QChar::isSpace(cp) && !m_known.contains(cp) && !m_verified.contains(cp)
                    && !unverified.contains(cp) && PdfiumFonts::hasGlyph(m_primary, cp))
                unverified.append(cp);
        m_decodable += PdfiumFonts::decodable(m_doc, m_page, m_primary, unverified);
        m_verified += QSet<uint>(unverified.cbegin(), unverified.cend());
    }

    FPDF_FONT fontFor(char32_t cp)
    {
        const auto cached = m_fonts.constFind(uint(cp));
        if (cached != m_fonts.cend()) return *cached;
        if (!m_verified.contains(uint(cp))) prepare(QString::fromUcs4(&cp, 1));
        const bool own = QChar::isSpace(cp) || m_known.contains(uint(cp))
            || (PdfiumFonts::hasGlyph(m_primary, cp) && m_decodable.contains(uint(cp)));
        FPDF_FONT font = own ? m_primary : PdfiumFonts::fallbackFont(m_doc, m_primary, cp);
        m_fonts.insert(uint(cp), font);
        return font;
    }

private:
    FPDF_DOCUMENT          m_doc;
    FPDF_PAGE              m_page;
    FPDF_FONT              m_primary;
    QSet<uint>             m_known;
    QSet<uint>             m_verified;
    QSet<uint>             m_decodable;
    QHash<uint, FPDF_FONT> m_fonts;
};

}
