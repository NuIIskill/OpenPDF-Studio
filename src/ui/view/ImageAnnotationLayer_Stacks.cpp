#include "ui/view/ImageAnnotationLayer.hpp"

#include "ui/theme/Theme.hpp"
#include "ui/view/ImageAnnotation.hpp"
#include "ui/widgets/CopyList.hpp"

#include "engine/document/PdfBackend.hpp"
#include "engine/render/PdfRenderer.hpp"

#include <QFrame>
#include <QTransform>

#include <algorithm>

namespace {

constexpr int kSnap = 6;

QList<QList<int>> topFirst(const QList<int> &key, const QList<QList<int>> &copies)
{
    QList<QList<int>> keys = QList<QList<int>> { key } + copies;
    std::sort(keys.begin(), keys.end(), [](const QList<int> &a, const QList<int> &b) { return b < a; });
    return keys;
}

}

void ImageAnnotationLayer::setShift(bool held)
{
    if (m_shift == held) return;
    m_shift = held;
    updateLayers();
    for (const Entry &e : std::as_const(m_placed))
        if (e.taken) showHome(static_cast<ImageAnnotation *>(e.widget));
}

QImage ImageAnnotationLayer::imageOf(int page, const QList<int> &key) const
{
    // As the page shows it: replaced or turned as the session has it.
    int turns = 0;
    if (m_session)
        for (const EditSession::ImageChange &c : m_session->imageChanges())
            if (c.page == page && c.key == key) {
                if (!c.replacement.isNull()) return c.replacement;
                turns = c.quarterTurns;
                break;
            }
    if (!m_renderer || !m_renderer->backend()) return {};
    const QImage image = m_renderer->backend()->pageImage(page, key);
    return turns ? image.transformed(QTransform().rotate(90.0 * turns)) : image;
}

void ImageAnnotationLayer::pointAt(const QPoint &canvasPos)
{
    m_pointer = canvasPos;
    updateLayers();
}

int ImageAnnotationLayer::detectedStack(int page, const QList<QList<int>> &keys) const
{
    for (int i = 0; i < m_detected.size(); ++i)
        if (m_detected[i].page == page && topFirst(m_detected[i].key, m_detected[i].copies) == keys) return i;
    return -1;
}

ImageAnnotationLayer::Stack ImageAnnotationLayer::stackInView() const
{
    // The stack under the pointer, else the selected one.
    if (!m_toolActive || m_tracking) return {};
    const auto lying = [this](int i) -> Stack {
        const Detected &d = m_detected[i];
        return { d.page, canvasRect(d.page, d.pdfRect), topFirst(d.key, d.copies) };
    };
    // On the way from a picture to its list the pointer has not left it.
    const bool onTheWay = m_layers && m_layers->isVisible() && m_layers->reach().contains(m_pointer);
    const QWidget *under = m_canvas->canvasWidget()->childAt(m_pointer);
    Stack pointed, selected;
    for (const Entry &e : m_placed) {
        if (e.taken) return {};
        if (!e.widget || e.copies.isEmpty() || !e.widget->isVisible()) continue;
        auto *ann = static_cast<ImageAnnotation *>(e.widget);
        const Stack stack { e.page, ann->geometry(), topFirst(e.key, e.copies), ann };
        if (onTheWay && ann == m_layersFor) return stack;
        if (under && (under == ann || ann->isAncestorOf(under))) pointed = stack;
        if (ann->hasFocus()) selected = stack;
    }
    if (onTheWay && !m_layersFor)
        if (const int i = detectedStack(m_layersPage, m_layerKeys); i >= 0) return lying(i);
    if (pointed.page >= 0) return pointed;
    if (m_hovered >= 0 && !m_detected[m_hovered].copies.isEmpty()) return lying(m_hovered);
    return selected;
}

void ImageAnnotationLayer::updateLayers()
{
    // A stack shows how many copies it holds; while Shift is held it lists them to be taken apart.
    const Stack stack = stackInView();
    if (stack.page >= 0) {
        if (!m_badge) m_badge = new CopyBadge(m_canvas->canvasWidget());
        m_badge->showAt(stack.geo, int(stack.keys.size()));
    } else if (m_badge) {
        m_badge->hide();
    }
    if (stack.page < 0 || !m_shift) {
        if (m_layers) {
            m_layers->hide();
            m_layers->setFocusProxy(nullptr);
        }
        m_layersFor = nullptr;
        return;
    }
    if (!m_layers) {
        m_layers = new CopyList(m_canvas->canvasWidget());
        connect(m_layers, &CopyList::pulled, this, &ImageAnnotationLayer::pullOut);
    }
    // A press on the list leaves the picture selected.
    m_layers->setFocusProxy(stack.ann);
    if (stack.ann == m_layersFor && stack.page == m_layersPage && stack.keys == m_layerKeys && m_layers->isVisible()) {
        m_layers->moveUnder(stack.geo);
        return;
    }
    const PdfBackend *backend = m_renderer ? m_renderer->backend() : nullptr;
    QList<QByteArray> blends;
    for (const QList<int> &key : stack.keys)
        blends.append(backend ? backend->imageBlend(stack.page, key) : QByteArray());
    const QStringList names = CopyList::namesOf(blends);
    QList<CopyList::Row> rows;
    for (qsizetype i = 0; i < stack.keys.size(); ++i) rows.append({ imageOf(stack.page, stack.keys[i]), names[i] });
    m_layersFor  = stack.ann;
    m_layersPage = stack.page;
    m_layerKeys  = stack.keys;
    m_layers->showUnder(stack.geo, rows);
}

void ImageAnnotationLayer::pullOut(int row, const QPoint &globalPos)
{
    // A copy dragged out of the list leaves its stack and follows the pointer.
    if (row < 0 || row >= m_layerKeys.size()) return;
    const QList<int> key = m_layerKeys[row];
    ImageAnnotation *ann = m_layersFor;
    m_pointer = QPoint(-1, -1);
    if (!ann)
        if (const int lying = detectedStack(m_layersPage, m_layerKeys); lying >= 0) ann = liftDetected(lying);
    Entry *stack = ann ? entryFor(ann) : nullptr;
    if (!stack || stack->taken) return;
    if (stack->key == key) stack->key = stack->copies.takeFirst();
    else if (!stack->copies.removeOne(key)) return;
    stack->image = imageOf(stack->page, stack->key);
    ann->setOriginalPixmap(QPixmap::fromImage(stack->image));
    const int    page   = stack->page;
    const QRectF bounds = stack->pdfBounds;
    const QRectF from   = stack->from;
    m_layers->hide();
    m_layersFor = nullptr;

    addEntry(page, bounds, imageOf(page, key), ann->geometry(), key);
    Entry &copy = m_placed.last();
    copy.from = from;
    auto *pulled = static_cast<ImageAnnotation *>(copy.widget);
    pulled->raise();
    pulled->setFocus(Qt::OtherFocusReason);
    prepareTake(copy);
    pulled->pickUp(globalPos);
}

bool ImageAnnotationLayer::pluck(const QPoint &canvasPos)
{
    // With its copies listed, a stack gives its top one to the hand that grabs the picture itself.
    if (!m_layers || !m_layers->isVisible() || !stackInView().geo.contains(canvasPos)) return false;
    pullOut(0, m_canvas->canvasWidget()->mapToGlobal(canvasPos));
    return true;
}

std::optional<ImageAnnotationLayer::Home> ImageAnnotationLayer::homeFor(const Entry &e, const QRect &at, bool anywhere) const
{
    // The stack a copy came from, wherever it was moved, or the copies left where it lay.
    if (e.key.isEmpty()) return std::nullopt;
    std::optional<Home> best;
    int bestAway = 0;
    const auto consider = [&](const QRect &geo, const QRectF &to, int entry, int detected) {
        if (geo.isEmpty() || qAbs(geo.width() - at.width()) > 1 || qAbs(geo.height() - at.height()) > 1) return;
        const int away = qMax(qAbs(geo.left() - at.left()), qAbs(geo.top() - at.top()));
        if ((!anywhere && away > kSnap) || (best && away >= bestAway)) return;
        best = Home { entry, detected, geo, to };
        bestAway = away;
    };
    for (int i = 0; i < m_placed.size(); ++i) {
        const Entry &t = m_placed[i];
        if (t.widget != e.widget && !t.key.isEmpty() && !t.taken && t.page == e.page && samePlace(t.from, e.from))
            consider(canvasRect(t.page, t.pdfBounds), t.pdfBounds, i, -1);
    }
    for (int i = 0; i < m_detected.size(); ++i)
        if (m_detected[i].page == e.page && samePlace(m_detected[i].pdfRect, e.from))
            consider(canvasRect(e.page, m_detected[i].pdfRect), m_detected[i].pdfRect, -1, i);
    return best;
}

void ImageAnnotationLayer::rejoin(ImageAnnotation *ann, const Home &home)
{
    ImageAnnotation *into = home.entry >= 0 ? static_cast<ImageAnnotation *>(m_placed[home.entry].widget)
                                            : liftDetected(home.detected);
    Entry *e = entryFor(ann);
    Entry *stack = into ? entryFor(into) : nullptr;
    if (!e || !stack) return;
    const QList<QList<int>> keys = QList<QList<int>> { e->key } + e->copies;
    if (m_session) {
        // Back in a stack nothing was done to, it has nothing done to it either.
        QList<EditSession::ImageChange> changes = m_session->imageChanges();
        const QList<QList<int>> own = QList<QList<int>> { stack->key } + stack->copies;
        const bool touched = std::any_of(changes.cbegin(), changes.cend(), [&](const EditSession::ImageChange &c) {
            return c.page == stack->page && own.contains(c.key);
        });
        if (!touched) {
            changes.removeIf([&](const EditSession::ImageChange &c) {
                return c.page == e->page && keys.contains(c.key) && !c.removed && c.replacement.isNull()
                    && c.quarterTurns == 0 && samePlace(c.from, c.to);
            });
            m_session->replaceImageChanges(std::move(changes));
        }
    }
    stack->copies += keys;
    m_placed.removeIf([ann](const Entry &x) { return x.widget == ann; });
    ann->hide();
    ann->deleteLater();
    into->raise();
    into->setFocus(Qt::OtherFocusReason);
}

void ImageAnnotationLayer::showHome(ImageAnnotation *ann)
{
    // Where a copy in the hand goes back into its stack: near it, or from anywhere while Shift is held.
    Entry *e = ann ? entryFor(ann) : nullptr;
    std::optional<Home> home;
    if (e && e->taken) {
        scanPage(e->page);
        home = homeFor(*e, ann->geometry(), m_shift);
    }
    if (!home) {
        if (m_home) m_home->hide();
        return;
    }
    if (!m_home) {
        m_home = new QFrame(m_canvas->canvasWidget());
        m_home->setObjectName(QStringLiteral("ImageHome"));
        m_home->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }
    const QColor tint = Theme::DarkMode ? QColor(0x60, 0xA5, 0xFA) : QColor(0x3B, 0x82, 0xF6);
    m_home->setStyleSheet(QStringLiteral("QFrame#ImageHome { border:2px dashed %1; border-radius:4px;"
                                         " background:rgba(%2,%3,%4,24); }")
                              .arg(tint.name()).arg(tint.red()).arg(tint.green()).arg(tint.blue()));
    m_home->setGeometry(home->geo);
    m_home->show();
    m_home->raise();
    ann->raise();
}
