#pragma once

#include "engine/document/PdfBackend.hpp"

#include <QHash>
#include <QPointF>
#include <QString>

#include <compare>
#include <optional>

class DocumentView;
class TextSelectionController;

/// Marks text of the page word by word for a resting finger, as Android does. Places are in the viewport.
class PageMark
{
public:
    explicit PageMark(DocumentView *view) : m_view(view) {}

    /// Whether holding at this place marks text, once there is some.
    bool takes(const QPointF &at) const;
    /// Marks the word at the place, or takes the nearer end of what is marked there already.
    /// False where no text is, unless the nearest will do.
    bool mark(const QPointF &at, bool nearest = false);
    /// Goes on to this place by whole words.
    void markTo(const QPointF &at);
    /// Takes one end; moveEnd() then adds whole words and gives back single letters.
    void takeEnd(bool last);
    void moveEnd(const QPointF &at);
    /// Everything on the page the marked text begins on.
    void markPage();
    void again();  // what another tool took away

    /// Whether the page shows what was marked here.
    bool isShown() const;
    TextSelectionController *selection() const;

private:
    struct Char {
        int       page;
        qsizetype index;
        auto operator<=>(const Char &) const = default;
    };
    struct Range { Char first, last; };

    const PdfBackend::Selection &textOf(int page);
    std::optional<Char> charAt(const QPointF &at, double reach);
    Range wordAt(Char at);
    qsizetype lineOf(Char at);
    void show(const Range &range);

    DocumentView *m_view;
    QHash<int, PdfBackend::Selection> m_texts;  // pages a finger went over since it came down
    Range   m_fixed {};  // stays marked wherever the finger goes
    Range   m_shown {};
    Char    m_far   {};  // how far the finger took the end it has
    bool    m_letters { false };
    QString m_marked;
};
