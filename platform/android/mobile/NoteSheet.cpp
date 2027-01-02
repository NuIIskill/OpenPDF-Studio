#include "NoteSheet.hpp"

#include "SheetLook.hpp"
#include "Words.hpp"
#include "ui/DocumentView.hpp"
#include "ui/notes/NoteColorRow.hpp"
#include "ui/notes/NoteLayer.hpp"
#include "ui/notes/NotesPanel.hpp"
#include "ui/theme/Theme.hpp"

#include <QApplication>
#include <QHBoxLayout>
#include <QInputMethod>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QtMath>

#include <algorithm>

namespace {

constexpr int kPage     = 150;  // the page keeps at least
constexpr int kAround   = 24;   // of the page beside the open note
constexpr int kSettleMs = 80;   // until the page has its new size

}

NoteSheet::NoteSheet(NotesPanel *list, QWidget *parent)
    : QWidget(parent)
    , m_list(list)
{
    SheetLook::prepare(this);
    build();
    refreshTheme();
    hide();
    qApp->installEventFilter(this);
    // Not on coming back: the keyboard takes the last word up again and the note would read empty.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive) takeOver();
    });
    connect(QGuiApplication::inputMethod(), &QInputMethod::visibleChanged, this, &NoteSheet::fit);
}

void NoteSheet::build()
{
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);

    m_strip = new QWidget(this);
    auto *strip = new QHBoxLayout(m_strip);
    strip->setContentsMargins(SheetLook::kStrip);
    strip->setSpacing(4);
    m_how = SheetLook::hint(m_strip);
    strip->addWidget(m_how, 1);
    m_all = SheetLook::listButton(m_strip);
    connect(m_all, &QToolButton::clicked, this, &NoteSheet::listRequested);
    strip->addWidget(m_all);
    all->addWidget(m_strip);

    m_card = new QWidget(this);
    auto *card = new QVBoxLayout(m_card);
    card->setContentsMargins(14, 6, 8, 6);
    card->setSpacing(2);
    auto *top = new QHBoxLayout;
    top->setSpacing(4);
    m_title = new QLineEdit(m_card);
    m_title->setObjectName(QStringLiteral("NoteTitleEdit"));
    m_title->installEventFilter(this);
    top->addWidget(m_title, 1);
    m_remove = SheetLook::action(m_card);
    connect(m_remove, &QToolButton::clicked, this, [this]() {
        // Undoing brings back what was typed as well.
        takeOver();
        if (m_view) m_view->deleteNote(m_id);
    });
    top->addWidget(m_remove);
    m_done = new QPushButton(m_card);
    m_done->setObjectName(QStringLiteral("NotesNew"));
    m_done->setFixedSize(SheetLook::kButton + 4, SheetLook::kButton - 4);
    m_done->setIconSize(QSize(18, 18));
    m_done->setFocusPolicy(Qt::NoFocus);
    connect(m_done, &QPushButton::clicked, this, [this]() { finish(true); });
    top->addWidget(m_done);
    card->addLayout(top);

    m_text = new QTextEdit(m_card);
    m_text->setObjectName(QStringLiteral("NoteTextEdit"));
    m_text->setAcceptRichText(false);
    m_text->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_text->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_text->document()->setDocumentMargin(0);
    connect(m_text, &QTextEdit::textChanged, this, &NoteSheet::fit);
    card->addWidget(m_text);

    m_colors = new NoteColorRow(m_card);
    connect(m_colors, &NoteColorRow::picked, this, [this](const QColor &color) {
        takeOver();
        if (m_view && !m_id.isEmpty()) m_view->noteLayer()->setColor(m_id, color);
    });
    connect(m_colors, &NoteColorRow::mixed, m_list, &NotesPanel::keepColor);
    const auto changePalette = [this](QList<QColor> colors) {
        m_list->setPalette(colors);
        Q_EMIT m_list->paletteChanged(m_list->palette());
    };
    connect(m_colors, &NoteColorRow::removed, this, [this, changePalette](int slot) {
        QList<QColor> colors = m_list->palette();
        if (slot >= 0 && slot < colors.size()) colors[slot] = QColor();
        changePalette(colors);
    });
    connect(m_colors, &NoteColorRow::resetRequested, this,
            [changePalette]() { changePalette(NoteColorRow::defaultPalette()); });
    connect(m_list, &NotesPanel::paletteChanged, this, [this](const QList<QColor> &colors) {
        // The row may be the one whose click is being handled.
        QTimer::singleShot(0, this, [this, colors]() { m_colors->setPalette(colors); });
    });
    card->addWidget(m_colors);

    m_foot = new QWidget(m_card);
    auto *foot = new QHBoxLayout(m_foot);
    foot->setContentsMargins(3, 0, 0, 0);
    foot->setSpacing(4);
    m_where = new QLabel(m_foot);
    m_where->setObjectName(QStringLiteral("NoteCardMeta"));
    m_where->setTextFormat(Qt::PlainText);
    m_where->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    foot->addWidget(m_where, 1);
    m_unlink = SheetLook::action(m_foot);
    connect(m_unlink, &QToolButton::clicked, this, [this]() {
        takeOver();
        if (m_view) m_view->noteLayer()->unlink(m_id);
    });
    foot->addWidget(m_unlink);
    m_pin = SheetLook::action(m_foot);
    m_pin->setCheckable(true);
    connect(m_pin, &QToolButton::clicked, this, [this](bool on) {
        takeOver();
        if (m_view) m_view->setNotePinned(m_id, on);
    });
    foot->addWidget(m_pin);
    card->addWidget(m_foot);
    m_card->hide();
    all->addWidget(m_card);
}

void NoteSheet::refreshTheme()
{
    SheetLook::paint(this);
    m_all->setIcon(Theme::makeIcon(QStringLiteral("list"), Theme::IconMuted));
    m_remove->setIcon(Theme::makeIcon(QStringLiteral("trash-2"), Theme::IconMuted));
    m_unlink->setIcon(Theme::makeIcon(QStringLiteral("x"), Theme::IconMuted));
    m_pin->setIcon(Theme::makeIcon(QStringLiteral("pin"), Theme::IconMuted, Theme::Primary));
    m_done->setIcon(Theme::makeIcon(QStringLiteral("check"), Qt::white, Qt::white, Qt::white, 18));
    m_how->setText(Words::get(Words::NoteHow));
    m_all->setAccessibleName(NotesPanel::tr("Notes"));
    m_remove->setAccessibleName(NotesPanel::tr("Delete note"));
    m_unlink->setAccessibleName(NotesPanel::tr("Unlink from the text"));
    m_pin->setAccessibleName(NotesPanel::tr("Pin to top"));
    m_done->setAccessibleName(QStringLiteral("OK"));
    m_title->setPlaceholderText(NotesPanel::tr("Title"));
    m_text->setPlaceholderText(NotesPanel::tr("Write a note…"));
}

void NoteSheet::setView(DocumentView *view)
{
    if (view == m_view && isVisibleTo(parentWidget()) == bool(view)) return;
    if (m_view && m_view != view) {
        takeOver();
        disconnect(m_view, nullptr, this, nullptr);
        disconnect(m_view->noteLayer(), nullptr, this, nullptr);
        m_view->noteLayer()->setSheet(false);
        m_view->viewport()->removeEventFilter(this);
    }
    m_view = view;
    close();
    setVisible(view);
    if (!view) return;
    connect(view, &DocumentView::notesChanged, this, &NoteSheet::take);
    connect(view, &DocumentView::noteSelected, this, &NoteSheet::open);
    connect(view->noteLayer(), &NoteLayer::noteLeft, this, &NoteSheet::close);
    view->viewport()->installEventFilter(this);
    view->noteLayer()->setSheet(true);
    m_colors->setPalette(m_list->palette());
    take(view->notes());
    if (const QString id = view->noteLayer()->openId(); !id.isEmpty()) open(id);
}

void NoteSheet::take(const QList<NoteData> &notes)
{
    m_notes = notes;
    const auto count = std::count_if(notes.cbegin(), notes.cend(), [](const NoteData &n) { return !n.removed; });
    m_all->setText(QString::number(count));
    m_all->setVisible(count > 0);
    if (m_id.isEmpty()) return;
    if (const NoteData *note = find(m_id)) fill(*note);
    else close();
}

const NoteData *NoteSheet::find(const QString &id) const
{
    for (const NoteData &note : m_notes)
        if (note.id == id && !note.removed) return &note;
    return nullptr;
}

void NoteSheet::open(const QString &id)
{
    const NoteData *note = find(id);
    if (!note) return;
    const bool other = id != m_id;
    m_id = id;
    if (other) {
        m_note = {};
        m_title->clear();
        m_text->clear();
    }
    fill(*note);
    m_strip->hide();
    m_card->show();
    fit();
    // One without a text is there to be written.
    if (other && note->text.isEmpty()) {
        m_text->setFocus(Qt::OtherFocusReason);
        QTimer::singleShot(0, this, []() { QGuiApplication::inputMethod()->show(); });
    }
}

void NoteSheet::fill(const NoteData &note)
{
    // What is being typed stays as it is.
    if (note.title != m_note.title) m_title->setText(note.title);
    if (note.text != m_note.text) {
        m_text->setPlainText(note.text);
        m_text->moveCursor(QTextCursor::End);
    }
    m_note = note;
    m_colors->setColor(note.color);
    const bool linked = !note.textRects.isEmpty();
    m_where->setText(linked ? NotesPanel::tr("“%1” · p. %2").arg(m_where->fontMetrics().elidedText(
                                  note.quote.simplified(), Qt::ElideRight, 150)).arg(note.page + 1)
                            : NotesPanel::tr("Page %1").arg(note.page + 1));
    m_unlink->setVisible(linked);
    m_pin->setChecked(note.pinned);
}

bool NoteSheet::types() const
{
    const QWidget *in = window()->focusWidget();
    return in && (in == m_title || in == m_text);
}

void NoteSheet::close()
{
    // The page may have the focus by now, or a field elsewhere.
    const QWidget *in = window()->focusWidget();
    if (!m_id.isEmpty() && (types() || !in || !in->testAttribute(Qt::WA_InputMethodEnabled))) {
        QGuiApplication::inputMethod()->hide();
        if (m_view) m_view->setFocus();
    }
    m_id.clear();
    m_note = {};
    m_title->clear();
    m_text->clear();
    m_card->hide();
    m_strip->show();
}

void NoteSheet::takeOver()
{
    if (m_id.isEmpty() || !m_view) return;
    if (types()) QGuiApplication::inputMethod()->commit();
    const QString title = m_title->text().trimmed(), text = m_text->toPlainText().trimmed();
    if (title == m_note.title && text == m_note.text) return;
    m_note.title = title;
    m_note.text  = text;
    m_view->updateNote(m_id, title, text);
}

void NoteSheet::finish(bool keep)
{
    takeOver();
    if (m_view) m_view->noteLayer()->leave(keep);
}

bool NoteSheet::leave()
{
    if (!isVisible() || m_id.isEmpty()) return false;
    finish(false);
    return true;
}

void NoteSheet::fit()
{
    if (m_id.isEmpty() || !m_view) return;
    m_foot->setVisible(!QGuiApplication::inputMethod()->isVisible());
    const int others = m_title->sizeHint().height() + SheetLook::kButton + m_colors->sizeHint().height()
                     + (m_foot->isHidden() ? 0 : SheetLook::kButton);
    const int all  = m_view->viewport()->height() + height();
    const int most = all - others - qMax(kPage, all * 2 / 5);
    // Whole lines, two of them at least.
    m_text->document()->setTextWidth(m_text->viewport()->width());
    const double line = QFontMetricsF(m_text->font()).lineSpacing();
    const int lines = qBound(2, qRound(m_text->document()->size().height() / line), qMax(2, int(most / line)));
    m_text->setFixedHeight(qCeil(lines * line));
}

void NoteSheet::showMarker()
{
    if (m_id.isEmpty() || !m_view) return;
    if (const QWidget *marker = m_view->noteLayer()->marker(m_id))
        m_view->ensureWidgetVisible(const_cast<QWidget *>(marker), kAround, kAround);
}

bool NoteSheet::eventFilter(QObject *watched, QEvent *event)
{
    const QEvent::Type type = event->type();
    if (m_view && watched == m_view->viewport() && type == QEvent::Resize) {
        QTimer::singleShot(kSettleMs, this, [this]() { fit(); showMarker(); });
    } else if (watched == m_title && type == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        if (key != Qt::Key_Return && key != Qt::Key_Enter) return false;
        m_text->setFocus(Qt::TabFocusReason);
        QTimer::singleShot(0, this, []() { QGuiApplication::inputMethod()->show(); });
        return true;
    } else if ((type == QEvent::TouchBegin || type == QEvent::MouseButtonPress) && !m_id.isEmpty()
               && watched->isWidgetType() && !isAncestorOf(static_cast<QWidget *>(watched))
               && static_cast<QWidget *>(watched)->window() == window()) {
        // Whatever is touched next, saving or the page, finds what was typed.
        takeOver();
    }
    return false;
}
