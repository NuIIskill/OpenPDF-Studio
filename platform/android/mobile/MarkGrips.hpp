#pragma once

#include <QObject>
#include <QPointF>
#include <QRectF>

QT_BEGIN_NAMESPACE
class QTimer;
class QWidget;
QT_END_NAMESPACE

class DocumentView;
class PageMark;

/// What stands at marked text, as Android has it: a grip at either end to take more
/// or less, and a bar with what can be done with it, which is in nobody's way.
class MarkGrips : public QObject
{
    Q_OBJECT
public:
    enum End { None, First, Last };

    MarkGrips(DocumentView *view, PageMark *words);

    /// The grip a finger at this place of the viewport means.
    End at(const QPointF &place) const;
    /// The middle of the letter at that end, in the viewport.
    QPointF letter(End end) const;

    /// While a finger marks, scrolls or zooms the bar stays away.
    void setBusy(bool busy);
    void markAgain();

Q_SIGNALS:
    void noteRequested();

private:
    void follow();
    void showBar();
    QRectF rectAt(End end) const;  // on the canvas

    DocumentView *m_view;
    PageMark     *m_words;
    QWidget      *m_first;
    QWidget      *m_last;
    QWidget      *m_bar   { nullptr };
    QTimer       *m_still;
    bool          m_busy  { false };
};
