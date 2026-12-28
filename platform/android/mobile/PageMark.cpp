#include "PageMark.hpp"

#include "HeldShift.hpp"
#include "ui/DocumentView.hpp"
#include "ui/view/TextSelectionController.hpp"

#include <QLabel>
#include <QSignalBlocker>
#include <QTextBoundaryFinder>

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace {

constexpr double kReach    = 12;  // from the text to a finger that still means it
constexpr double kLineCost = 8;   // the line the finger is in counts before the next letter

}

bool PageMark::takes(const QPointF &at) const
{
    const QString tool = m_view->activeToolId();
    return (tool.isEmpty() || tool == QLatin1String("select") || tool == QLatin1String("attach")
            || tool == QLatin1String("comment"))
        && m_view->pageCount() > 0 && m_view->viewMode() == DocumentView::ViewMode::Single
        && HeldShift::onPage(m_view, at);
}

bool PageMark::isShown() const
{
    return !m_marked.isEmpty() && m_view->viewMode() == DocumentView::ViewMode::Single
        && m_view->selectedText() == m_marked;
}

bool PageMark::mark(const QPointF &at, bool nearest)
{
    m_texts.clear();
    const std::optional<Char> here = charAt(at, nearest ? std::numeric_limits<double>::max() : kReach);
    if (!here) return false;
    if (isShown() && *here >= m_shown.first && *here <= m_shown.last) {
        const auto [first, last] = m_shown;
        const bool toEnd = here->page == last.page
            && (here->page != first.page || last.index - here->index <= here->index - first.index);
        m_fixed = toEnd ? Range { first, first } : Range { last, last };
        return true;
    }
    m_fixed = wordAt(*here);
    show(m_fixed);
    return true;
}

void PageMark::markTo(const QPointF &at)
{
    const std::optional<Char> here = charAt(at, std::numeric_limits<double>::max());
    if (!here) return;
    const Range word = wordAt(*here);
    show({ std::min(m_fixed.first, word.first), std::max(m_fixed.last, word.last) });
}

void PageMark::takeEnd(bool last)
{
    m_texts.clear();
    const Char stays = last ? m_shown.first : m_shown.last;
    m_fixed   = { stays, stays };
    m_far     = last ? m_shown.last : m_shown.first;
    m_letters = false;
}

void PageMark::moveEnd(const QPointF &at)
{
    const std::optional<Char> here = charAt(at, std::numeric_limits<double>::max());
    if (!here || (*here == m_far && !m_letters)) return;
    const bool down = *here >= m_fixed.first;
    Char edge = *here;
    if (here->page == m_far.page && lineOf(*here) == lineOf(m_far)
            && (down ? *here <= m_far : *here >= m_far)) {
        // A finger that trembles gives nothing back yet.
        if (!m_letters && std::abs(m_far.index - here->index) < 2) return;
        m_letters = true;
    } else {
        m_letters = false;
        m_far = *here;
        edge  = down ? wordAt(*here).last : wordAt(*here).first;
    }
    show({ std::min(m_fixed.first, edge), std::max(m_fixed.last, edge) });
}

void PageMark::markPage()
{
    const int page = m_shown.first.page;
    show({ { page, 0 }, { page, textOf(page).text.size() - 1 } });
}

void PageMark::again()
{
    m_texts.clear();
    if (!m_marked.isEmpty()) show(m_shown);
}

TextSelectionController *PageMark::selection() const
{
    return m_view->findChild<TextSelectionController *>();
}

const PdfBackend::Selection &PageMark::textOf(int page)
{
    auto known = m_texts.find(page);
    if (known == m_texts.end()) known = m_texts.insert(page, selection()->textOf(page));
    return *known;
}

std::optional<PageMark::Char> PageMark::charAt(const QPointF &at, double reach)
{
    const QPoint onCanvas = m_view->canvasWidget()->mapFrom(m_view->viewport(), at.toPoint());
    auto [page, label] = m_view->pageAtCanvasPos(onCanvas);
    // Beside the page its lines go on.
    if (!label) std::tie(page, label) = m_view->pageAtCanvasPos({ m_view->canvasWidget()->width() / 2, onCanvas.y() });
    if (!label) return {};
    const double scale = m_view->screenScale();
    const QPointF place = QPointF(onCanvas - label->pos()) / scale;
    const PdfBackend::Selection &text = textOf(page);

    std::optional<Char> best;
    double least = std::numeric_limits<double>::max();
    qsizetype start = 0;
    for (qsizetype i = 0; i < text.lines.size(); ++i) {
        if (start > 0) ++start;  // the line break
        const QRectF &line = text.rects[i];
        const double up   = std::max({ 0.0, line.top() - place.y(), place.y() - line.bottom() });
        const double side = std::max({ 0.0, line.left() - place.x(), place.x() - line.right() });
        const qsizetype end = start + text.lines[i].text.size();
        if (std::hypot(up, side) * scale <= reach)
            for (qsizetype k = start; k < end; ++k) {
                const QPointF off = text.sources[k].at - place;
                const double far = up * kLineCost + std::hypot(off.x(), off.y());
                if (far < least) { least = far; best = Char { page, k }; }
            }
        start = end;
    }
    return best;
}

PageMark::Range PageMark::wordAt(Char at)
{
    const QString &text = textOf(at.page).text;
    const qsizetype from = text.lastIndexOf(u'\n', at.index) + 1;
    const qsizetype to   = text.indexOf(u'\n', at.index);
    const QString line = text.mid(from, to < 0 ? -1 : to - from);
    qsizetype in = at.index - from;
    // Between two words the one before is meant.
    while (in > 0 && line[in].isSpace()) --in;
    QTextBoundaryFinder words(QTextBoundaryFinder::Word, line);
    words.setPosition(in + 1);
    const qsizetype first = words.toPreviousBoundary();
    const qsizetype last  = words.toNextBoundary();
    return { { at.page, from + qMax<qsizetype>(0, first) },
             { at.page, from + (last > 0 ? last : line.size()) - 1 } };
}

qsizetype PageMark::lineOf(Char at)
{
    return textOf(at.page).text.lastIndexOf(u'\n', at.index);
}

void PageMark::show(const Range &range)
{
    if (range.first == m_shown.first && range.last == m_shown.last && isShown()) return;
    const auto placeOf = [this](const Char &c) { return textOf(c.page).sources.value(c.index).at; };
    m_shown  = range;
    {
        const QSignalBlocker quiet(selection());
        selection()->mark(range.first.page, placeOf(range.first), range.last.page, placeOf(range.last));
    }
    m_marked = m_view->selectedText();
    Q_EMIT selection()->shown();
}
