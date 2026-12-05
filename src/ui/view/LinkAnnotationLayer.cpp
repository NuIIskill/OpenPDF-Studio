#include "ui/view/LinkAnnotationLayer.hpp"
#include "app/AppSettings.hpp"
#include "ui/widgets/ContextMenu.hpp"

#include "engine/document/PdfBackend.hpp"
#include "engine/edit/EditSession.hpp"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDataStream>
#include <QDesktopServices>
#include <QFrame>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QMouseEvent>
#include <QUndoCommand>
#include <QUndoStack>
#include <QUrl>

#include <utility>

class LinkUndoCommand : public QUndoCommand
{
public:
    LinkUndoCommand(LinkAnnotationLayer *layer,
                    QList<LinkAnnotationLayer::State> before,
                    QList<LinkAnnotationLayer::State> after,
                    const QString &text)
        : QUndoCommand(text)
        , m_layer(layer)
        , m_before(std::move(before))
        , m_after(std::move(after))
    {}

    void undo() override { m_layer->restoreState(m_before); }
    void redo() override
    {
        if (m_firstRedo) { m_firstRedo = false; return; }
        m_layer->restoreState(m_after);
    }

private:
    LinkAnnotationLayer *m_layer { nullptr };
    QList<LinkAnnotationLayer::State> m_before;
    QList<LinkAnnotationLayer::State> m_after;
    bool m_firstRedo { true };
};

LinkAnnotationLayer::LinkAnnotationLayer(PageCanvas *canvas, QObject *parent)
    : QObject(parent)
    , m_canvas(canvas)
{
    m_canvas->canvasWidget()->installEventFilter(this);
}

void LinkAnnotationLayer::setSource(PdfBackend *backend, EditSession *session,
                                    QUndoStack *undo)
{
    m_backend = backend;
    m_session = session;
    m_undo    = undo;
}

void LinkAnnotationLayer::addPage(int page, const QList<PdfBackend::Link> &links)
{
    for (const PdfBackend::Link &link : links) {
        if (link.targetPage >= 0) {
            m_jumps[page].append({ link.bounds, link.targetPage });
            continue;
        }
        Entry entry;
        entry.page           = page;
        entry.originalBounds = link.bounds;
        entry.bounds         = link.bounds;
        entry.originalUrl    = link.url;
        entry.url            = link.url;
        entry.textRects      = link.textRects;
        entry.existing       = true;
        entry.colorText      = link.styledByOpenPdf;
        addEntry(std::move(entry), false);
    }
    if (!links.isEmpty()) relayout();
    // The pointing hand over a jump needs the moves without a button held.
    if (m_jumpsActive && m_jumps.contains(page))
        m_canvas->canvasWidget()->setMouseTracking(true);
}

void LinkAnnotationLayer::clear()
{
    m_jumps.clear();
    m_pressedJump = -1;
    showJumpCursor(false);
    clearEntries();
}

void LinkAnnotationLayer::clearEntries()
{
    m_pressedLink = nullptr;
    for (const Entry &entry : std::as_const(m_entries))
        delete entry.widget;
    m_entries.clear();
}

void LinkAnnotationLayer::setJumpsActive(bool active)
{
    m_jumpsActive = active;
    m_pressedJump = -1;
    if (!active) showJumpCursor(false);
    else if (!m_jumps.isEmpty()) m_canvas->canvasWidget()->setMouseTracking(true);
}

int LinkAnnotationLayer::jumpTargetAt(const QPoint &canvasPos) const
{
    const auto [page, label] = m_canvas->pageAtCanvasPos(canvasPos);
    const auto jumps = m_jumps.constFind(page);
    if (!label || jumps == m_jumps.cend()) return -1;
    const QPointF onPage = QPointF(canvasPos - label->pos()) / m_canvas->screenScale();
    // Where two overlap, the later one lies on top.
    for (auto jump = jumps->crbegin(); jump != jumps->crend(); ++jump)
        if (jump->bounds.contains(onPage)) return jump->targetPage;
    return -1;
}

void LinkAnnotationLayer::showJumpCursor(bool over)
{
    if (m_overJump == over) return;
    m_overJump = over;
    if (over) m_canvas->canvasWidget()->setCursor(Qt::PointingHandCursor);
    else      m_canvas->canvasWidget()->unsetCursor();
}

void LinkAnnotationLayer::watchCanvas(QEvent *event)
{
    if (!m_jumpsActive || m_jumps.isEmpty()) return;
    QWidget *canvas = m_canvas->canvasWidget();

    if (event->type() == QEvent::Move) {
        showJumpCursor(QApplication::mouseButtons() == Qt::NoButton && canvas->underMouse()
                       && jumpTargetAt(canvas->mapFromGlobal(QCursor::pos())) >= 0);
    } else if (event->type() == QEvent::Leave) {
        showJumpCursor(false);
    } else if (event->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        const bool plain = mouse->button() == Qt::LeftButton
                        && mouse->modifiers() == Qt::NoModifier;
        m_pressedJump = plain ? jumpTargetAt(mouse->pos()) : -1;
        m_pressGlobal = mouse->globalPosition().toPoint();
    } else if (event->type() == QEvent::MouseMove) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->buttons() == Qt::NoButton) {
            showJumpCursor(jumpTargetAt(mouse->pos()) >= 0);
        } else if ((mouse->globalPosition().toPoint() - m_pressGlobal).manhattanLength()
                       > QApplication::startDragDistance()) {
            m_pressedJump = -1;
            showJumpCursor(false);
        }
    } else if (event->type() == QEvent::MouseButtonRelease) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton) return;
        const int target = std::exchange(m_pressedJump, -1);
        if (target >= 0 && jumpTargetAt(mouse->pos()) == target) Q_EMIT jumpRequested(target);
    }
}

void LinkAnnotationLayer::setToolActive(bool active)
{
    Q_UNUSED(active)
    for (const Entry &entry : std::as_const(m_entries))
        if (entry.widget) entry.widget->setVisible(!entry.removed);
}

void LinkAnnotationLayer::addEntry(Entry entry, bool position)
{
    auto *frame = new QFrame(m_canvas->canvasWidget());
    frame->setObjectName(QStringLiteral("LinkAnnotation"));
    frame->setCursor(Qt::PointingHandCursor);
    frame->setToolTip(entry.url);
    frame->installEventFilter(this);
    frame->setContextMenuPolicy(Qt::CustomContextMenu);
    frame->setStyleSheet(QStringLiteral(
        "QFrame#LinkAnnotation {"
        " background: transparent;"
        " border: none;"
        "}"));
    connect(frame, &QWidget::customContextMenuRequested, this,
            [this, frame](const QPoint &pos) {
        showContextMenu(frame, frame->mapToGlobal(pos));
    });
    const bool removed = entry.removed;
    entry.widget = frame;
    m_entries.append(std::move(entry));
    if (position) relayout();
    frame->setVisible(!removed);
}

bool LinkAnnotationLayer::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_canvas->canvasWidget()) {
        // Only looked at: the press, the drag and the release stay the tool's.
        watchCanvas(event);
        return false;
    }
    auto *frame = qobject_cast<QFrame *>(watched);
    if (!frame || indexOf(frame) < 0)
        return QObject::eventFilter(watched, event);

    if (event->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton) {
            m_pressedLink = frame;
            m_pressGlobal = mouse->globalPosition().toPoint();
            return true;
        }
    } else if (event->type() == QEvent::MouseMove && m_pressedLink == frame) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if ((mouse->globalPosition().toPoint() - m_pressGlobal).manhattanLength()
                > QApplication::startDragDistance())
            m_pressedLink = nullptr;
        return true;
    } else if (event->type() == QEvent::MouseButtonRelease) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton) {
            const bool open = m_pressedLink == frame;
            m_pressedLink = nullptr;
            if (open) {
                const int index = indexOf(frame);
                if (index >= 0) openExternal(m_entries.at(index).url);
            }
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

int LinkAnnotationLayer::indexOf(QFrame *widget) const
{
    for (int i = 0; i < m_entries.size(); ++i)
        if (m_entries.at(i).widget == widget) return i;
    return -1;
}

void LinkAnnotationLayer::openExternal(const QString &address)
{
    const QString policy = AppSettings().externalLinks();
    if (policy == QLatin1String("never")) return;

    const QUrl url = QUrl::fromUserInput(address);
    if (policy != QLatin1String("always")) {
        QMessageBox question(m_canvas->canvasWidget());
        question.setIcon(QMessageBox::Question);
        question.setWindowTitle(tr("Link"));
        question.setText(tr("Open this link in the browser?"));
        question.setInformativeText(url.toDisplayString());
        QAbstractButton *openButton =
            question.addButton(tr("Open Link"), QMessageBox::AcceptRole);
        question.addButton(QMessageBox::Cancel);
        question.setDefaultButton(QMessageBox::Cancel);
        question.exec();
        if (question.clickedButton() != openButton) return;
    }
    QDesktopServices::openUrl(url);
}

QString LinkAnnotationLayer::askForUrl(const QString &current)
{
    QInputDialog dialog(m_canvas->canvasWidget());
    dialog.setWindowTitle(tr("Link"));
    dialog.setLabelText(tr("Link address:"));
    dialog.setTextValue(current.isEmpty()
        ? QStringLiteral("https://") : QUrl(current).toDisplayString());
    dialog.setOkButtonText(tr("Set Link"));
    if (dialog.exec() != QDialog::Accepted) return {};
    const QString value = dialog.textValue().trimmed();
    if (value.isEmpty()) return {};

    const QUrl url = QUrl::fromUserInput(value);
    if (!url.isValid() || url.scheme().isEmpty()) return {};
    return url.toString(QUrl::FullyEncoded);
}

void LinkAnnotationLayer::showContextMenu(QFrame *widget, const QPoint &globalPos)
{
    const int index = indexOf(widget);
    if (index < 0) return;

    ContextMenu menu(m_canvas->canvasWidget());
    QAction *open = menu.addAction("globe", tr("Open Link"));
    QAction *newTab = menu.addAction("file-plus", tr("Open Link in New Tab"));
    const bool opens = AppSettings().externalLinks() != QLatin1String("never");
    open->setEnabled(opens);
    newTab->setEnabled(opens);
    QAction *copy = menu.addAction("copy", tr("Copy Link Address"));
    menu.addSeparator();
    QAction *edit = menu.addAction("pencil", tr("Edit Link"));
    QAction *remove = menu.addDangerAction("trash-2", tr("Delete Link"));
    menu.addSeparator();
    QAction *add = menu.addAction("link", tr("Add Link..."));

    QAction *chosen = menu.exec(globalPos);
    if (!chosen) return;

    if (chosen == open || chosen == newTab) {
        openExternal(m_entries.at(index).url);
        return;
    }
    if (chosen == copy) {
        QApplication::clipboard()->setText(m_entries.at(index).url);
        return;
    }
    if (chosen == edit) {
        const QString url = askForUrl(m_entries.at(index).url);
        if (url.isEmpty()) return;
        if (m_beforeChange) m_beforeChange();
        const QList<State> before = state();
        const int page = m_entries.at(index).page;
        m_entries[index].url = url;
        widget->setToolTip(url);
        syncSession();
        pushUndo(before, tr("Edit link"));
        Q_EMIT linkEdited(page);
        return;
    }
    if (chosen == remove) {
        if (m_beforeChange) m_beforeChange();
        const QList<State> before = state();
        const int page = m_entries.at(index).page;
        const bool recolor = m_entries.at(index).colorText;
        if (m_entries.at(index).existing) {
            m_entries[index].removed = true;
            widget->hide();
        } else {
            delete m_entries.at(index).widget;
            m_entries.removeAt(index);
        }
        syncSession();
        pushUndo(before, tr("Delete link"));
        if (recolor) Q_EMIT pageNeedsRerender(page);
        Q_EMIT linkRemoved(page);
        return;
    }
    if (chosen == add)
        addAt(widget->geometry().bottomLeft() + QPoint(0, 8));
}

bool LinkAnnotationLayer::showEmptyContextMenu(
    const QPoint &canvasPos, const QPoint &globalPos,
    const QList<TextSelectionController::SelectionPart> &selection)
{
    ContextMenu menu(m_canvas->canvasWidget());
    QAction *add = menu.addAction("link", tr("Add Link..."));
    if (menu.exec(globalPos) != add) return false;
    if (!selection.isEmpty()) return addSelection(selection);
    addAt(canvasPos);
    return false;
}

bool LinkAnnotationLayer::addSelection(
    const QList<TextSelectionController::SelectionPart> &selection)
{
    if (!m_session) return false;
    const QString url = askForUrl();
    if (url.isEmpty()) return false;
    if (m_beforeChange) m_beforeChange();
    const QList<State> before = state();

    QList<int> pages;
    for (const auto &part : selection) {
        if (part.page < 0 || part.rects.isEmpty()) continue;
        QRectF bounds;
        for (const QRectF &rect : part.rects)
            bounds = bounds.isNull() ? rect : bounds.united(rect);
        if (!bounds.isValid()) continue;

        Entry entry;
        entry.page      = part.page;
        entry.bounds    = bounds;
        entry.url       = url;
        entry.textRects = part.rects;
        entry.colorText = true;
        addEntry(std::move(entry));
        if (!pages.contains(part.page)) pages.append(part.page);
    }
    if (pages.isEmpty()) return false;
    syncSession();
    pushUndo(before, tr("Add link"));
    for (int page : std::as_const(pages)) Q_EMIT pageNeedsRerender(page);
    Q_EMIT linkAdded(pages.first(), pages.size());
    return true;
}

void LinkAnnotationLayer::addAt(const QPoint &canvasPos)
{
    auto [page, label] = m_canvas->pageAtCanvasPos(canvasPos);
    if (page < 0 || !label) return;
    const QRect pageRect = label->geometry();
    const int width = qMin(180, pageRect.right() - canvasPos.x() + 1);
    const int height = qMin(28, pageRect.bottom() - canvasPos.y() + 1);
    if (width < 20 || height < 10) return;
    addInRect(QRect(canvasPos, QSize(width, height)));
}

void LinkAnnotationLayer::addInRect(const QRect &canvasRect)
{
    auto [page, label] = m_canvas->pageAtCanvasPos(canvasRect.center());
    if (page < 0 || !label || !m_session) return;
    const QString url = askForUrl();
    if (url.isEmpty()) return;

    const QRect rect = canvasRect.normalized().intersected(label->geometry());
    if (rect.width() < 10 || rect.height() < 8) return;
    if (m_beforeChange) m_beforeChange();
    const QList<State> before = state();
    const qreal scale = m_canvas->screenScale();

    Entry entry;
    entry.page   = page;
    entry.bounds = QRectF(QPointF(rect.topLeft() - label->pos()) / scale,
                          QSizeF(rect.size()) / scale);
    entry.url    = url;
    addEntry(std::move(entry));
    syncSession();
    pushUndo(before, tr("Add link"));
    Q_EMIT pageNeedsRerender(page);
    Q_EMIT linkAdded(page, 1);
}

void LinkAnnotationLayer::syncSession()
{
    if (!m_session) return;
    QList<EditSession::LinkEdit> edits;
    for (const Entry &entry : std::as_const(m_entries)) {
        if (!entry.existing && entry.removed) continue;
        if (entry.existing && !entry.removed
                && entry.bounds == entry.originalBounds
                && entry.url == entry.originalUrl)
            continue;
        EditSession::LinkEdit edit;
        edit.page           = entry.page;
        edit.originalBounds = entry.originalBounds;
        edit.pdfBounds      = entry.bounds;
        edit.originalUrl    = entry.originalUrl;
        edit.url            = entry.url;
        edit.textRects      = entry.textRects;
        edit.existing       = entry.existing;
        edit.removed        = entry.removed;
        edit.colorText      = entry.colorText;
        edits.append(std::move(edit));
    }
    m_session->replaceLinkEdits(std::move(edits));
}

QList<LinkAnnotationLayer::State> LinkAnnotationLayer::state() const
{
    QList<State> result;
    result.reserve(m_entries.size());
    for (const Entry &entry : m_entries) {
        State item;
        item.page           = entry.page;
        item.originalBounds = entry.originalBounds;
        item.bounds         = entry.bounds;
        item.originalUrl    = entry.originalUrl;
        item.url            = entry.url;
        item.textRects      = entry.textRects;
        item.existing       = entry.existing;
        item.removed        = entry.removed;
        item.colorText      = entry.colorText;
        result.append(std::move(item));
    }
    return result;
}

void LinkAnnotationLayer::restoreState(const QList<State> &restored)
{
    QList<int> pages;
    for (const Entry &entry : std::as_const(m_entries))
        if (!pages.contains(entry.page)) pages.append(entry.page);

    clearEntries();
    for (const State &item : restored) {
        Entry entry;
        entry.page           = item.page;
        entry.originalBounds = item.originalBounds;
        entry.bounds         = item.bounds;
        entry.originalUrl    = item.originalUrl;
        entry.url            = item.url;
        entry.textRects      = item.textRects;
        entry.existing       = item.existing;
        entry.removed        = item.removed;
        entry.colorText      = item.colorText;
        addEntry(std::move(entry), false);
        if (!pages.contains(item.page)) pages.append(item.page);
    }
    relayout();
    syncSession();
    for (int page : std::as_const(pages))
        if (page >= 0) Q_EMIT pageNeedsRerender(page);
}

QByteArray LinkAnnotationLayer::encodedState() const
{
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);
    const QList<State> links = state();
    out << quint8(1) << qint32(links.size());
    for (const State &l : links)
        out << qint32(l.page) << l.originalBounds << l.bounds << l.originalUrl << l.url
            << l.textRects << l.existing << l.removed << l.colorText;
    return data;
}

void LinkAnnotationLayer::restoreEncoded(const QByteArray &data)
{
    QDataStream in(data);
    in.setVersion(QDataStream::Qt_6_0);
    quint8 version = 0;
    qint32 count = 0;
    in >> version >> count;
    if (version != 1 || count < 0) return;
    QList<State> links;
    for (qint32 i = 0; i < count && in.status() == QDataStream::Ok; ++i) {
        State l;
        qint32 page = -1;
        in >> page >> l.originalBounds >> l.bounds >> l.originalUrl >> l.url
           >> l.textRects >> l.existing >> l.removed >> l.colorText;
        l.page = page;
        links.append(std::move(l));
    }
    if (in.status() != QDataStream::Ok) return;
    if (m_beforeChange) m_beforeChange();
    if (links != state()) restoreState(links);
}

void LinkAnnotationLayer::pushUndo(const QList<State> &before, const QString &text)
{
    const QList<State> after = state();
    if (!m_undo || before == after) return;
    m_undo->push(new LinkUndoCommand(this, before, after, text));
}

void LinkAnnotationLayer::relayout()
{
    const qreal scale = m_canvas->screenScale();
    for (const Entry &entry : std::as_const(m_entries)) {
        if (!entry.widget || entry.page < 0
                || entry.page >= m_canvas->pageLabelCount())
            continue;
        const QLabel *label = m_canvas->pageLabel(entry.page);
        if (!label) continue;
        const QRectF rect(entry.bounds.topLeft() * scale + QPointF(label->pos()),
                          entry.bounds.size() * scale);
        entry.widget->setGeometry(rect.toAlignedRect());
        entry.widget->raise();
    }
}
