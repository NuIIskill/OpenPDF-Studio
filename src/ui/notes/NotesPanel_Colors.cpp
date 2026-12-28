#include "ui/notes/NotesPanel.hpp"

#include "ui/notes/NoteColorRow.hpp"
#include "ui/notes/NoteDrag.hpp"

#include <QTimer>

NoteColorRow *NotesPanel::makeColorRow(QWidget *parent)
{
    auto *row = new NoteColorRow(parent);
    row->setPalette(m_palette);
    row->setHint(m_colorHint ? m_hintStage : 0);
    if (m_popColor.isValid()) row->pop(m_popColor);
    connect(row, &NoteColorRow::picked, this, &NotesPanel::tookColor);
    connect(row, &NoteColorRow::dragStarted, this, [this]() {
        if (!m_colorHint && !m_repeatHints) return;
        for (NoteColorRow *r : m_listWidget->findChildren<NoteColorRow *>()) r->setDropTargets(true);
    });
    connect(row, &NoteColorRow::dragEnded, this, [this]() {
        for (NoteColorRow *r : m_listWidget->findChildren<NoteColorRow *>()) r->setDropTargets(false);
    });
    row->setMixedColor(m_mixedColor);
    connect(row, &NoteColorRow::mixed, this, [this](const QColor &color) { m_mixedColor = color; });
#ifdef OPENPDF_MOBILE
    connect(row, &NoteColorRow::mixed, this, &NotesPanel::keepColor);
#endif
    connect(row, &NoteColorRow::dropped, this, &NotesPanel::colorDropped);
    connect(row, &NoteColorRow::removed, this, [this](int slot) {
        if (slot < 0 || slot >= m_palette.size()) return;
        m_palette[slot] = QColor();
        Q_EMIT paletteChanged(m_palette);
        QTimer::singleShot(0, this, &NotesPanel::rebuildList);
    });
    connect(row, &NoteColorRow::filled, this, [this](int slot, const QColor &color) {
        if (slot < 0 || slot >= m_palette.size()) return;
        m_palette[slot] = color;
        Q_EMIT paletteChanged(m_palette);
        QTimer::singleShot(0, this, &NotesPanel::rebuildList);
    });
    connect(row, &NoteColorRow::resetRequested, this, [this]() {
        m_palette = NoteColorRow::defaultPalette();
        Q_EMIT paletteChanged(m_palette);
        QTimer::singleShot(0, this, &NotesPanel::rebuildList);
    });
    return row;
}

void NotesPanel::setHints(bool colorHint, bool draftNudge, bool repeat)
{
    m_colorHint = colorHint;
#ifdef OPENPDF_MOBILE
    m_colorHint = repeat = false;  // it tells how colors are dragged
#endif
    m_hintStage = 1;
    m_draftNudge = draftNudge;
    m_repeatHints = repeat;
    m_colorHintShown = false;
    m_draftNudgeShown = false;
    rebuildList();
}

void NotesPanel::tookColor(const QColor &color)
{
    // The taken swatch swells in the row built anew; with a color in hand, the
    // hint moves on from the mixer to the swatches it can be dropped on.
    m_popColor = color;
    QTimer::singleShot(400, this, [this]() { m_popColor = QColor(); });
    if (m_colorHint && m_hintStage == 1) m_hintStage = 2;
    QTimer::singleShot(0, this, &NotesPanel::rebuildList);
}

void NotesPanel::colorLearned()
{
    // One color dragged somewhere is enough to know how it works.
    if (!m_colorHint) return;
    m_colorHint = false;
    Q_EMIT colorHintSeen();
    QTimer::singleShot(0, this, &NotesPanel::rebuildList);
}

void NotesPanel::setPalette(const QList<QColor> &colors)
{
    m_palette = colors.mid(0, NoteColorRow::MaxColors);
    while (m_palette.size() < NoteColorRow::MaxColors) m_palette << QColor();
    rebuildList();
}

void NotesPanel::colorDropped(const QColor &color, const QPoint &globalPos, int fromSlot)
{
    // Into a row of colors keeps it, onto a card or the draft colors that note;
    // let go over the page, the page decides. Found inside the panel, not on
    // the screen: on Wayland a global point can name another screen.
    const QPoint local = mapFromGlobal(globalPos);
    colorLearned();
    if (!rect().contains(local)) {
        Q_EMIT colorDroppedOnPage(color, globalPos);
        return;
    }
    for (QWidget *w = childAt(local); w; w = w->parentWidget()) {
        if (const QVariant slot = w->property("swatchSlot"); slot.isValid()) {
            // A bubble of the collection moves to the place it is let go on,
            // trading with what is there; a mixed color fills or replaces it.
            const int to = slot.toInt();
            if (to < 0 || to >= m_palette.size() || to == fromSlot) return;
            if (fromSlot >= 0 && fromSlot < m_palette.size()) m_palette.swapItemsAt(fromSlot, to);
            else m_palette[to] = color;
            Q_EMIT paletteChanged(m_palette);
            rebuildList();
            return;
        }
        if (qobject_cast<NoteColorRow *>(w)) {
            if (fromSlot < 0) keepColor(color);
            return;
        }
        if (const QVariant id = w->property("noteId"); id.isValid()) {
            commitEdit();
            Q_EMIT colorRequested(id.toString(), color);
            return;
        }
        if (w->property("draft").toBool()) {
            m_draftColor = color;
            rebuildList();
            return;
        }
        if (w == this) return;
    }
}

void NotesPanel::keepColor(const QColor &color)
{
    const int free = int(m_palette.indexOf(QColor()));
    if (m_palette.contains(color) || free < 0) return;
    m_palette[free] = color;
    Q_EMIT paletteChanged(m_palette);
    rebuildList();
}
