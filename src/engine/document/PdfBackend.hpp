#pragma once

#include "engine/document/DocumentInfo.hpp"
#include "engine/document/PdfBookmark.hpp"
#include "engine/document/WriteGrant.hpp"
#include "engine/edit/EditSession.hpp"
#include "engine/edit/TextBlock.hpp"
#include "engine/edit/TextLayout.hpp"

#include <QColor>
#include <QImage>
#include <QList>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QTransform>

#include <functional>
#include <memory>
#include <optional>

class ContentProvider;

/// Defines document operations for one open PDF.
class PdfBackend
{
public:

    using PasswordAsker =
        std::function<std::optional<QString>(const QString &file, bool retry)>;

    virtual ~PdfBackend() = default;

    static std::unique_ptr<PdfBackend> create();

    virtual QString name() const = 0;

    virtual bool open(const QString &path, const PasswordAsker &ask) = 0;

    virtual void close() = 0;

    QString path() const { return m_path; }
    bool    isOpen() const { return !m_path.isEmpty(); }

    virtual int pageCount() const = 0;

    virtual QList<PdfBookmark> bookmarks() const { return {}; }

    virtual DocumentInfo::Permissions permissions() const { return {}; }
    virtual bool isOwnerPassword(const QString &file, const QString &password) const
    { Q_UNUSED(file) Q_UNUSED(password) return false; }

    struct Link {
        QRectF  bounds;
        QString url;
        int     targetPage { -1 };
        QList<QRectF> textRects;
        bool styledByOpenPdf { false };
    };

    virtual QList<Link> pageLinks(int page) const { Q_UNUSED(page) return {}; }

    struct Note {
        QString id;
        QString title;
        QString text;
        QRectF  bounds;
        bool    pinned { false };
        QList<QRectF> textRects;
        QString quote;
        QColor  color;
    };

    virtual QList<Note> pageNotes(int page) const { Q_UNUSED(page) return {}; }

    /// An image object of a page, keyed by its place among the page's objects.
    struct PageImage {
        QList<int> key;
        QRectF     bounds;
    };

    /// One widget of an interactive form field as the file has it.
    struct FormWidget {
        enum class Kind { Text, CheckBox, Radio, ComboBox, ListBox, Button, Signature };

        QString     name;
        QString     tooltip;
        Kind        kind { Kind::Text };
        int         page { -1 };
        QRectF      bounds;
        QString     value;
        QString     exportValue;
        bool        checked { false };
        QStringList options;
        int         selected { -1 };
        int         flags { 0 };
        double      fontSize { 0.0 };
        int         alignment { 0 };
        QColor      textColor { Qt::black };
        QString     keystroke;
        QString     format;
        QString     validate;
        QString     calculate;
    };

    virtual bool hasForms() const { return false; }
    virtual QList<FormWidget> pageForms(int page) const { Q_UNUSED(page) return {}; }

    virtual QList<PageImage> pageImages(int page) const { Q_UNUSED(page) return {}; }
    virtual QImage pageImage(int page, const QList<int> &key) const
    { Q_UNUSED(page) Q_UNUSED(key) return {}; }
    virtual QByteArray imageBlend(int page, const QList<int> &key) const
    { Q_UNUSED(page) Q_UNUSED(key) return {}; }

    /// How one of the copies a text is drawn in looks.
    struct TextCopy {
        QByteArray blend;
        QColor     color;
    };
    virtual QList<TextCopy> textCopies(int page, const QRectF &area) const
    { Q_UNUSED(page) Q_UNUSED(area) return {}; }

    virtual QSizeF pageSizePts(int page) const = 0;

    virtual QSize pixelSize(int page, qreal scale) const = 0;

    virtual QImage renderPage(int page, qreal scale) const = 0;

    virtual QImage renderPage(int page, qreal scale,
                              const EditSession *session) const = 0;

    virtual QImage renderPageInBackground(int page, qreal scale, const EditSession *session,
                                          const std::function<bool()> &cancelled,
                                          const QRect &area = {}, quint64 state = 0,
                                          quint64 kin = 0) const
    {
        Q_UNUSED(cancelled) Q_UNUSED(state) Q_UNUSED(kin)
        const QImage image = renderPage(page, scale, session);
        return area.isEmpty() ? image : image.copy(area);
    }

    /// A render of the part of a page that differs from the unedited page.
    struct AreaRender {
        QImage image;
        QRect  pixels;
        QRect  changed;
    };

    virtual AreaRender renderChanges(int page, qreal scale, const EditSession *session,
                                     const QRect &include, bool wholePage) const = 0;

    virtual QImage renderEditText(int page, qreal scale, const QList<EditSession::Edit> &edits,
                                  const QRect &pixels, bool lifted = false) const;

    virtual std::unique_ptr<ContentProvider> makeContentProvider() const = 0;

    virtual bool saveWithEdits(const WriteGrant &output, const EditSession &session,
                               const std::function<bool()> &cancelled = {}) const = 0;

    virtual TextBlock textAt(int page, const QPointF &pdfPt,
                             const QList<QRectF> &exclude = {}) const = 0;

    virtual TextBlock blockInRect(int page, const QRectF &rect,
                                  const QList<QRectF> &exclude = {}) const = 0;

    struct Selection {
        QList<QRectF> rects;
        QString       text;
        QList<TextLayout::Source> sources;
        QList<TextLayout::OriginalLine> lines;
    };

    struct TextMatch {
        int           page { -1 };
        QList<QRectF> rects;
    };

    virtual QList<TextMatch> findText(const QString &text) const = 0;
    virtual QList<TextMatch> findTextOnPage(int page, const QString &text) const = 0;

    virtual Selection selectPage(int page,
                                 const std::optional<QPointF> &from,
                                 const std::optional<QPointF> &to) const = 0;

    virtual Selection sentenceAt(int page, const QPointF &pdfPt) const
    { Q_UNUSED(page) Q_UNUSED(pdfPt) return {}; }

    virtual bool hasSelectableText(int page) const = 0;
    virtual bool hiddenText(int page, const QRectF &area) const;

    /// A line of a scan as OCR read it, each character with its box on the page.
    struct ScanLine {
        QString       text;
        QList<QRectF> boxes;
    };

    virtual void setScanText(int page, const QList<ScanLine> &lines)
    { Q_UNUSED(page) Q_UNUSED(lines) }
    virtual bool hasScanText(int page) const { Q_UNUSED(page) return false; }
    virtual bool scanBelowText(int page) const { Q_UNUSED(page) return false; }
    virtual QList<QRectF> scanPatches(int page) const { Q_UNUSED(page) return {}; }
    virtual QList<QRectF> scanPictures(int page) const { Q_UNUSED(page) return {}; }
    virtual QList<TextMatch> findScanText(int page, const QString &text) const
    { Q_UNUSED(page) Q_UNUSED(text) return {}; }

    virtual QString embeddedFontFamily(int page, const QPointF &pdfPt) const;

    virtual bool exactFontAt(int page, const QPointF &pdfPt) const;

    virtual double textWidthPt(int page, const QPointF &pdfPt,
                               const QString &text, double sizePt) const;

    virtual double standardTextWidthPt(const QString &family, bool bold,
                                       bool italic, const QString &text,
                                       double sizePt) const;

    virtual bool canEmbedFont(const QString &family, bool bold,
                              bool italic) const;

    virtual TextLayout::Metrics editMetrics(const EditSession::Edit &edit) const;
    virtual QList<TextLayout::OriginalLine> editLines(const EditSession::Edit &edit,
                                                      QList<QList<TextLayout::Source>> *sources,
                                                      QList<QList<TextLayout::Mark>> *marks = nullptr) const;

    virtual QList<TextLayout::OriginalLine> originalLines(int page, const QRectF &area,
                                                          const QList<QRectF> &exclude,
                                                          const QTransform &frame = {}) const;

    virtual QList<QRectF> glyphRects(int page, const QRectF &area,
                                     const QList<QRectF> &exclude = {}) const = 0;

protected:
    QString m_path;
};
