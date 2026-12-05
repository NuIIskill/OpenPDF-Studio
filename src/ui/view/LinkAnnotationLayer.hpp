#pragma once

#include "ui/view/PageCanvas.hpp"
#include "ui/view/TextSelectionController.hpp"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPoint>
#include <QRect>
#include <QRectF>
#include <QString>

#include <functional>

#include "engine/document/PdfBackend.hpp"

QT_BEGIN_NAMESPACE
class QFrame;
class QUndoStack;
QT_END_NAMESPACE

class EditSession;
class LinkUndoCommand;
class PdfBackend;

/// Link hit areas and link-tool interaction for the document canvas.
class LinkAnnotationLayer : public QObject
{
    Q_OBJECT

public:
    explicit LinkAnnotationLayer(PageCanvas *canvas, QObject *parent = nullptr);

    void setSource(PdfBackend *backend, EditSession *session, QUndoStack *undo);

    void addPage(int page, const QList<PdfBackend::Link> &links);
    void setBeforeChange(std::function<void()> hook) { m_beforeChange = std::move(hook); }

    QByteArray encodedState() const;
    void       restoreEncoded(const QByteArray &data);
    void clear();
    void setToolActive(bool active);
    void setJumpsActive(bool active);
    void relayout();

    void addInRect(const QRect &canvasRect);
    bool addSelection(const QList<TextSelectionController::SelectionPart> &selection);
    bool showEmptyContextMenu(
        const QPoint &canvasPos, const QPoint &globalPos,
        const QList<TextSelectionController::SelectionPart> &selection);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

Q_SIGNALS:
    void pageNeedsRerender(int page);
    void jumpRequested(int page);
    void linkAdded(int page, int count);
    void linkEdited(int page);
    void linkRemoved(int page);

private:
    struct Entry {
        int     page { -1 };
        QRectF  originalBounds;
        QRectF  bounds;
        QString originalUrl;
        QString url;
        QList<QRectF> textRects;
        bool    existing { false };
        bool    removed  { false };
        bool    colorText { false };
        QFrame *widget   { nullptr };
    };

    struct State {
        int     page { -1 };
        QRectF  originalBounds;
        QRectF  bounds;
        QString originalUrl;
        QString url;
        QList<QRectF> textRects;
        bool    existing { false };
        bool    removed  { false };
        bool    colorText { false };

        bool operator==(const State &) const = default;
    };

    struct Jump {
        QRectF bounds;
        int    targetPage { -1 };
    };

    void addEntry(Entry entry, bool position = true);
    void clearEntries();
    void watchCanvas(QEvent *event);
    int  jumpTargetAt(const QPoint &canvasPos) const;
    void showJumpCursor(bool over);
    void addAt(const QPoint &canvasPos);
    void showContextMenu(QFrame *widget, const QPoint &globalPos);
    void openExternal(const QString &address);
    QString askForUrl(const QString &current = {});
    void syncSession();
    QList<State> state() const;
    void restoreState(const QList<State> &state);
    void pushUndo(const QList<State> &before, const QString &text);
    int indexOf(QFrame *widget) const;

    friend class LinkUndoCommand;

    PageCanvas  *m_canvas { nullptr };
    QList<Entry> m_entries;
    QFrame      *m_pressedLink { nullptr };
    QPoint       m_pressGlobal;
    QHash<int, QList<Jump>> m_jumps;
    bool         m_jumpsActive { true };
    bool         m_overJump    { false };
    int          m_pressedJump { -1 };
    std::function<void()> m_beforeChange;

    PdfBackend  *m_backend { nullptr };
    EditSession *m_session { nullptr };
    QUndoStack  *m_undo { nullptr };
};
