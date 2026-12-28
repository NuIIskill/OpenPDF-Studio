#include "ToolSheets.hpp"

#include "FieldStrip.hpp"
#include "ListSheet.hpp"
#include "MarkGrips.hpp"
#include "NoteSheet.hpp"
#include "RedactStrip.hpp"
#include "SheetLook.hpp"
#include "Words.hpp"
#include "ui/DocumentView.hpp"
#include "ui/MainWindow.hpp"
#include "ui/forms/FormFieldPanel.hpp"
#include "ui/notes/NoteLayer.hpp"
#include "ui/notes/NotesPanel.hpp"
#include "ui/panels/LeftSidebar.hpp"
#include "ui/redact/RedactionPanel.hpp"
#include "ui/view/SignaturePlacement.hpp"

#include <QAbstractButton>
#include <QApplication>
#include <QBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>

#include <algorithm>

ToolSheets::ToolSheets(MainWindow *window, QBoxLayout *row, QStackedWidget *views)
    : QObject(window)
    , m_window(window)
    , m_views(views)
{
    QWidget *central = window->centralWidget();
    auto *notes  = central->findChild<NotesPanel *>();
    auto *redact = central->findChild<RedactionPanel *>();
    auto *fields = central->findChild<FormFieldPanel *>();
    m_notes  = new NoteSheet(notes, central);
    m_redact = new RedactStrip(redact, central);
    m_fields = new FieldStrip(fields, central);
    m_hint   = SheetLook::strip(central);
    m_sign   = SheetLook::strip(central);
    m_sign->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);  // three lines on a narrow phone
    auto *cancel = new QPushButton(m_sign);
    cancel->setObjectName(QStringLiteral("SettingsCancelBtn"));
    cancel->setFocusPolicy(Qt::NoFocus);
    cancel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_sign->layout()->addWidget(cancel);
    connect(cancel, &QPushButton::clicked, this, [this]() {
        if (SignaturePlacement *signature = placement()) signature->cancel();
    });
    // Below the page in every layout, a finger never carries the signature about.
    auto *root = qobject_cast<QBoxLayout *>(central->layout());
    root->insertWidget(root->indexOf(row) + 1, m_sign);
    const auto list = [this, row, central](QWidget *panel, const char *tool, const char *close) {
        auto *sheet = new ListSheet(panel, row, central);
        m_lists.insert(QLatin1String(tool), sheet);
        // The cross on a list goes back to the page, the tool stays in hand.
        m_crosses << panel->findChild<QAbstractButton *>(QLatin1String(close));
        return sheet;
    };
    ListSheet *noteList   = list(notes, "comment", "NotesClose");
    ListSheet *redactList = list(redact, "redact", "RedactionClose");
    ListSheet *fieldSheet = list(fields, "form", "FormFieldClose");
    for (QWidget *sheet : std::initializer_list<QWidget *> { m_notes, m_redact, m_fields, m_hint }) {
        row->addWidget(sheet);
        m_panels << sheet;
    }
    m_panels << notes << redact << fields;
    connect(m_notes, &NoteSheet::listRequested, noteList, &ListSheet::open);
    connect(m_redact, &RedactStrip::listRequested, redactList, &ListSheet::open);
    connect(m_fields, &FieldStrip::detailsRequested, fieldSheet, &ListSheet::open);
    connect(m_fields, &FieldStrip::doneRequested, this, &ToolSheets::escape);
    connect(notes, &NotesPanel::noteSelected, noteList, &ListSheet::close);
    connect(redact, &RedactionPanel::regionActivated, redactList, &ListSheet::close);
    connect(fields, &FormFieldPanel::changed, fieldSheet, [fields, fieldSheet]() {
        if (!fields->spec()) fieldSheet->close();
    });

    // Heard after the window, which may ask first. A tool it puts back shows on the buttons only.
    connect(window->leftSidebar(), &LeftSidebar::toolSelected, this, &ToolSheets::follow);
    for (QAbstractButton *button : window->leftSidebar()->findChildren<QAbstractButton *>())
        connect(button, &QAbstractButton::toggled, this, [this]() { QTimer::singleShot(0, this, &ToolSheets::follow); });
    connect(views, &QStackedWidget::currentChanged, this, &ToolSheets::follow);
    // The window hands the tool on to the document in front only after that.
    connect(views, &QStackedWidget::currentChanged, this, &ToolSheets::follow, Qt::QueuedConnection);
    qApp->installEventFilter(this);
}

void ToolSheets::setOn(bool on, bool low)
{
    m_on  = on;
    m_low = low;
    const QString tool = view() ? view()->activeToolId() : QString();
    for (auto it = m_lists.cbegin(); it != m_lists.cend(); ++it) it.value()->setOn(on, it.key() == tool);
    m_window->centralWidget()->findChild<NotesPanel *>()->setListOnly(on);
    follow();
}

void ToolSheets::setCovered(int bottom)
{
    for (ListSheet *list : std::as_const(m_lists)) list->setCovered(bottom);
}

void ToolSheets::refreshTheme()
{
    m_notes->refreshTheme();
    m_redact->refreshTheme();
    m_fields->refreshTheme();
    SheetLook::paint(m_hint);
    SheetLook::paint(m_sign);
    follow();
}

DocumentView *ToolSheets::view() const
{
    return qobject_cast<DocumentView *>(m_views->currentWidget());
}

SignaturePlacement *ToolSheets::placement() const
{
    auto *signature = view() ? view()->findChild<SignaturePlacement *>() : nullptr;
    return signature && signature->isActive() ? signature : nullptr;
}

void ToolSheets::take(DocumentView *view)
{
    // Queued: the page must not move under the finger that places it.
    connect(view->findChild<SignaturePlacement *>(), &SignaturePlacement::activeChanged, this, &ToolSheets::follow,
            Qt::QueuedConnection);
    connect(view, &DocumentView::fileOpened, this, &ToolSheets::follow);
    connect(view, &DocumentView::viewModeChanged, this, &ToolSheets::follow);
    connect(view->noteLayer(), &NoteLayer::editRequested, this, [this, view](const QString &id) { edit(view, id); },
            Qt::QueuedConnection);
    connect(view->findChild<MarkGrips *>(), &MarkGrips::noteRequested, this, [this, view]() { noteMarked(view); });
}

void ToolSheets::follow()
{
    DocumentView *view = this->view();
    const bool signs = placement() != nullptr;
    if (signs) {
        m_notes->leave();
        m_sign->findChild<QLabel *>()->setText(Words::get(Words::SignHow));
        m_sign->findChild<QPushButton *>()->setText(QCoreApplication::translate("SignDialog", "Cancel"));
    }
    m_sign->setVisible(signs);
    const bool pages = m_on && !signs && view && view->pageCount() > 0
        && view->viewMode() == DocumentView::ViewMode::Single;
    const QString tool = pages ? view->activeToolId() : QString();
    m_notes->setView(tool == QLatin1String("comment") ? view : nullptr);
    // Held sideways the panel beside the page has the open note, a box would only cover the text.
    if (view && !m_on) view->noteLayer()->setSheet(m_low && view->activeToolId() == QLatin1String("comment"));
    m_redact->setVisible(tool == QLatin1String("redact"));
    m_fields->setVisible(tool == QLatin1String("form"));
    const bool image = tool == QLatin1String("image"), link = tool == QLatin1String("attach");
    if (image || link)
        m_hint->findChild<QLabel *>()->setText(Words::get(image ? Words::ImageHow : Words::LinkHow));
    m_hint->setVisible(image || link);
}

bool ToolSheets::takeNotes(DocumentView *view)
{
    // The window may ask first, or say no.
    if (view->activeToolId() != QLatin1String("comment"))
        Q_EMIT m_window->leftSidebar()->toolSelected(QStringLiteral("comment"));
    return view->activeToolId() == QLatin1String("comment");
}

void ToolSheets::edit(DocumentView *view, const QString &id)
{
    if (takeNotes(view)) view->selectNote(id);
}

void ToolSheets::noteMarked(DocumentView *view)
{
    if (!takeNotes(view)) return;
    view->findChild<MarkGrips *>()->markAgain();
    view->noteLayer()->noteSelection();
}

void ToolSheets::escape()
{
    QKeyEvent key(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    if (DocumentView *view = this->view()) QApplication::sendEvent(view, &key);
}

bool ToolSheets::leave()
{
    if (SignaturePlacement *signature = placement()) {
        signature->cancel();
        return true;
    }
    if (takeTyped(nullptr)) return true;
    for (ListSheet *list : std::as_const(m_lists))
        if (list->close()) return true;
    if (m_notes->leave()) return true;
    if (m_redact->leaves() || m_fields->leaves()) {
        escape();
        return true;
    }
    return view() && view()->noteLayer()->closeBox();
}

// Beside the page a panel takes what was typed as its field loses the focus,
// and a finger elsewhere does not move that by itself.
bool ToolSheets::takeTyped(const QWidget *touched)
{
    QWidget *typing = m_on ? nullptr : m_window->focusWidget();
    if (!typing || !typing->testAttribute(Qt::WA_InputMethodEnabled)) return false;
    const auto panel = std::find_if(m_panels.cbegin(), m_panels.cend(),
                                    [typing](const QWidget *each) { return each->isAncestorOf(typing); });
    if (panel == m_panels.cend() || (touched && (*panel)->isAncestorOf(touched))) return false;
    typing->clearFocus();
    return true;
}

bool ToolSheets::eventFilter(QObject *watched, QEvent *event)
{
    if ((event->type() == QEvent::TouchBegin || event->type() == QEvent::MouseButtonPress) && watched->isWidgetType()) {
        if (auto *touched = static_cast<QWidget *>(watched); touched->window() == m_window) takeTyped(touched);
        return false;
    }
    if (!m_on || event->type() != QEvent::MouseButtonRelease || !m_crosses.contains(watched)) return false;
    QTimer::singleShot(0, this, [this]() {
        for (ListSheet *list : std::as_const(m_lists)) list->close();
    });
    return true;
}
