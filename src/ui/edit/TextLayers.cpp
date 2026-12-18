#include "ui/edit/TextLayers.hpp"

#include "ui/view/PageCanvas.hpp"
#include "ui/widgets/CopyList.hpp"

#include <QLabel>
#include <QPainter>
#include <QTimer>

namespace {

constexpr int kRestMs = 150;

// A letter of the text in the copy's colour, on paper it shows on.
QImage letterOf(const QColor &color)
{
    constexpr int side = 48;
    const QColor ink = color.isValid() ? color : QColor(Qt::black);
    QImage image(side, side, QImage::Format_RGB32);
    image.fill(qGray(ink.rgb()) > 190 ? QColor(0x40, 0x40, 0x40) : QColor(Qt::white));
    QPainter p(&image);
    p.setRenderHint(QPainter::TextAntialiasing);
    QFont font;
    font.setBold(true);
    font.setPixelSize(34);
    p.setFont(font);
    p.setPen(ink);
    p.drawText(image.rect(), Qt::AlignCenter, QStringLiteral("T"));
    return image;
}

}

TextLayers::TextLayers(EditController *edit, PageCanvas *canvas, QObject *parent)
    : QObject(parent)
    , m_edit(edit)
    , m_canvas(canvas)
    , m_rest(new QTimer(this))
{
    m_rest->setSingleShot(true);
    m_rest->setInterval(kRestMs);
    connect(m_rest, &QTimer::timeout, this, [this] {
        const auto [page, label] = m_canvas->pageAtCanvasPos(m_pointer);
        if (page < 0) return;
        m_edit->readTextOf(page);
        update();
    });
    connect(edit, &EditController::textBoxEditingChanged, this, &TextLayers::update);
    connect(edit, &EditController::textBoxPropertiesChanged, this, &TextLayers::update);
    connect(edit, &EditController::pageNeedsRerender, this, &TextLayers::update);
}

QPoint TextLayers::toCanvas(int page, const QPointF &pdfPt) const
{
    const QLabel *label = page >= 0 && page < m_canvas->pageLabelCount() ? m_canvas->pageLabel(page) : nullptr;
    return label ? label->pos() + (pdfPt * m_canvas->screenScale()).toPoint() : QPoint(-1, -1);
}

QRect TextLayers::canvasRect(const EditController::Stack &stack) const
{
    return QRect(toCanvas(stack.page, stack.bounds.topLeft()), toCanvas(stack.page, stack.bounds.bottomRight()))
        .adjusted(-4, -4, 4, 4);
}

void TextLayers::pointAt(const QPoint &canvasPos)
{
    m_pointer = canvasPos;
    update();
}

void TextLayers::setShift(bool held)
{
    if (m_shift == held) return;
    m_shift = held;
    update();
}

void TextLayers::update()
{
    // On the way from a text to its list the pointer has not left it.
    if (!(m_shift && m_list && m_list->isVisible() && m_list->reach().contains(m_pointer))) {
        const auto [page, label] = m_canvas->pageAtCanvasPos(m_pointer);
        if (page >= 0) m_at = QPointF(m_pointer - label->pos()) / m_canvas->screenScale();
        m_stack = page >= 0 ? m_edit->stackAt(page, m_at) : EditController::Stack();
        if (page >= 0 && !m_edit->hasTextOf(page)) m_rest->start();
        else m_rest->stop();
    }
    const EditController::Stack shown = m_stack.page >= 0 ? m_stack : m_edit->openStack();
    if (shown.page >= 0) {
        if (!m_badge) m_badge = new CopyBadge(m_canvas->canvasWidget());
        m_badge->showAt(canvasRect(shown), int(shown.layers.size()));
    } else if (m_badge) {
        m_badge->hide();
    }
    if (m_stack.page >= 0 && m_shift) list();
    else if (m_list) m_list->hide();
}

void TextLayers::list()
{
    if (!m_list) {
        m_list = new CopyList(m_canvas->canvasWidget());
        connect(m_list, &CopyList::pulled, this, &TextLayers::pull);
    }
    const bool same = m_listed.page == m_stack.page && m_listed.bounds == m_stack.bounds && m_listed.layers == m_stack.layers;
    if (same && m_list->isVisible()) {
        m_list->moveUnder(canvasRect(m_stack));
        return;
    }
    const QList<PdfBackend::TextCopy> looks = m_edit->looksOf(m_stack);
    QList<QByteArray> blends;
    for (const PdfBackend::TextCopy &look : looks) blends.append(look.blend);
    const QStringList names = CopyList::namesOf(blends);
    QList<CopyList::Row> rows;
    for (qsizetype i = 0; i < looks.size(); ++i) rows.append({ letterOf(looks.at(i).color), names.at(i) });
    m_listed = m_stack;
    m_list->showUnder(canvasRect(m_stack), rows);
}

void TextLayers::pull(int row, const QPoint &globalPos)
{
    if (row < 0 || row >= m_listed.layers.size()) return;
    const int    layer = m_listed.layers.at(row);
    const QPoint at    = toCanvas(m_listed.page, m_at);
    m_pointer = QPoint(-1, -1);
    m_list->hide();
    m_edit->takeCopy(at, layer, globalPos);
}
