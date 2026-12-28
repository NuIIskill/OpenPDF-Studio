#include "ui/history/HistoryDialog.hpp"
#include "ui/history/HistoryRow.hpp"
#include "ui/DocumentView.hpp"
#include "ui/theme/Theme.hpp"
#ifdef OPENPDF_MOBILE
#  include "ui/widgets/ContextMenu.hpp"
#endif

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

HistoryDialog::HistoryDialog(const DocumentHistory *history, const QString &documentName,
                             QWidget *parent)
    : QDialog(parent)
    , m_history(history)
    , m_documentName(documentName)
{
    setWindowTitle(tr("Change history - OpenPDF Studio"));
    setMinimumSize(620, 520);
    resize(700, 620);

    buildUi();

    if (m_history) {
        connect(m_history, &DocumentHistory::changed, this, [this]() {
            rebuildList();
        });
    }
    rebuildList();
}

HistoryDialog *HistoryDialog::openFor(DocumentView *view, QWidget *parent)
{
    if (!view || view->contentFile().isEmpty()) {
        auto *dlg = new HistoryDialog(nullptr, QString(), parent);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->open();
        return dlg;
    }

    auto *dlg = new HistoryDialog(view->history(),
                                  QFileInfo(view->currentFile()).fileName(), parent);
    dlg->setAttribute(Qt::WA_DeleteOnClose);

    const auto syncButtons = [view, dlg]() {
        const DocumentHistory *history = view->history();
        dlg->setUndoRedoAvailable(history->canRestore(history->currentIndex() - 1),
                                  history->canRestore(history->currentIndex() + 1));
    };
    syncButtons();
    connect(view->history(), &DocumentHistory::changed, dlg, syncButtons);

    connect(dlg, &HistoryDialog::undoRequested, view, &DocumentView::undo);
    connect(dlg, &HistoryDialog::redoRequested, view, &DocumentView::redo);
    connect(dlg, &HistoryDialog::clearRequested, view, &DocumentView::clearHistory);
    connect(dlg, &HistoryDialog::restoreRequested, dlg, [view, dlg](int index) {
        if (view->restoreHistoryState(index)) return;
        QMessageBox::warning(dlg, tr("Change history") + QStringLiteral(" - OpenPDF Studio"),
                             tr("This state could not be restored. The copy of "
                                "the document it was kept in is no longer there."));
    });
    dlg->open();
    return dlg;
}

void HistoryDialog::addActions(QVBoxLayout *root)
{
    auto *actions = new QHBoxLayout;
    actions->setContentsMargins(0, 16, 0, 0);
    actions->setSpacing(10);

    m_restoreBtn = new QPushButton(this);
    m_restoreBtn->setObjectName(QStringLiteral("HistoryBtn"));
    m_restoreBtn->setCursor(Qt::PointingHandCursor);
    connect(m_restoreBtn, &QPushButton::clicked, this, [this]() {
        requestRestore(m_selected);
    });
    actions->addWidget(m_restoreBtn, 1);

    m_undoBtn = new QPushButton(this);
    m_undoBtn->setObjectName(QStringLiteral("HistoryBtn"));
    m_undoBtn->setCursor(Qt::PointingHandCursor);
    connect(m_undoBtn, &QPushButton::clicked, this, &HistoryDialog::undoRequested);
    actions->addWidget(m_undoBtn, 1);

    m_redoBtn = new QPushButton(this);
    m_redoBtn->setObjectName(QStringLiteral("HistoryBtn"));
    m_redoBtn->setCursor(Qt::PointingHandCursor);
    connect(m_redoBtn, &QPushButton::clicked, this, &HistoryDialog::redoRequested);
    actions->addWidget(m_redoBtn, 1);

    root->addLayout(actions);
}

void HistoryDialog::addFooter(QVBoxLayout *root)
{
    auto *footer = new QHBoxLayout;
    footer->setContentsMargins(0, 14, 0, 0);
    footer->setSpacing(10);

    m_clearBtn = new QPushButton(this);
    m_clearBtn->setObjectName(QStringLiteral("HistoryClearBtn"));
    m_clearBtn->setCursor(Qt::PointingHandCursor);
    connect(m_clearBtn, &QPushButton::clicked, this, [this]() {
        if (!m_history || m_history->count() < 2) return;
        const auto answer = QMessageBox::question(
            this, tr("Clear history") + QStringLiteral(" - OpenPDF Studio"),
            tr("Forget every recorded step except the one the document is at?\n\n"
               "The document itself is not changed, only the list of states you "
               "can go back to."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer == QMessageBox::Yes) Q_EMIT clearRequested();
    });
    footer->addWidget(m_clearBtn);
    footer->addStretch(1);

    m_closeBtn = new QPushButton(this);
    m_closeBtn->setObjectName(QStringLiteral("HistoryCloseBtn"));
    m_closeBtn->setCursor(Qt::PointingHandCursor);
    m_closeBtn->setDefault(true);
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(m_closeBtn);

    root->addLayout(footer);
}

void HistoryDialog::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 18);
    root->setSpacing(0);

    auto *headerRow = new QHBoxLayout;
    headerRow->setSpacing(10);

    m_titleIcon = new QLabel(this);
    m_titleIcon->setFixedSize(24, 24);
    headerRow->addWidget(m_titleIcon);

    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("HistoryHeadline"));
    headerRow->addWidget(m_title);
    headerRow->addStretch(1);
    root->addLayout(headerRow);

    m_subtitle = new QLabel(this);
    m_subtitle->setObjectName(QStringLiteral("HistorySubtitle"));
    m_subtitle->setWordWrap(true);
    m_subtitle->setContentsMargins(0, 6, 0, 14);
    root->addWidget(m_subtitle);

    m_scroll = new QScrollArea(this);
    m_scroll->setObjectName(QStringLiteral("HistoryScroll"));
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_list = new QWidget;
    m_list->setObjectName(QStringLiteral("HistoryList"));
    m_listLayout = new QVBoxLayout(m_list);
    m_listLayout->setContentsMargins(0, 0, 0, 0);
    m_listLayout->setSpacing(0);
    m_listLayout->addStretch(1);
    m_scroll->setWidget(m_list);
    root->addWidget(m_scroll, 1);

    m_empty = new QLabel(this);
    m_empty->setObjectName(QStringLiteral("HistorySubtitle"));
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->hide();
    root->addWidget(m_empty, 1);

    addActions(root);

    addFooter(root);

    retranslateUi();
}

void HistoryDialog::retranslateUi()
{
    setWindowTitle(tr("Change history - OpenPDF Studio"));
    m_title->setText(tr("Change history"));
    m_subtitle->setText(m_documentName.isEmpty()
        ? tr("Every change made to this document, newest first.")
        : tr("Every change made to \"%1\", newest first.").arg(m_documentName));
    m_subtitle->setVisible(m_history);
    m_empty->setText(m_history ? tr("No changes recorded yet.")
                               : tr("Open a document to see its change history."));
    m_restoreBtn->setText(tr("Go back to this state"));
    m_undoBtn->setText(tr("Undo"));
    m_redoBtn->setText(tr("Redo"));
    m_clearBtn->setText(tr("Clear history"));
    m_closeBtn->setText(tr("Close"));

    const QPixmap head = Theme::renderSvg(QStringLiteral("history"),
                                          Theme::IconNormal, 22);
    if (!head.isNull()) m_titleIcon->setPixmap(head);
    const auto setIcon = [](QPushButton *b, const QString &name) {
        const QPixmap px = Theme::renderSvg(name, Theme::IconNormal, 16);
        if (!px.isNull()) b->setIcon(QIcon(px));
    };
    setIcon(m_restoreBtn, QStringLiteral("refresh-cw"));
    setIcon(m_undoBtn,    QStringLiteral("undo-2"));
    setIcon(m_redoBtn,    QStringLiteral("redo-2"));
    const QPixmap trash = Theme::renderSvg(QStringLiteral("trash-2"),
                                           QColor(Theme::DarkMode ? QStringLiteral("#F87171")
                                                                  : QStringLiteral("#DC2626")),
                                           16);
    if (!trash.isNull()) m_clearBtn->setIcon(QIcon(trash));

    rebuildList();
}

void HistoryDialog::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange) retranslateUi();
    QDialog::changeEvent(e);
}

void HistoryDialog::rebuildList()
{
    if (!m_listLayout) return;

    for (HistoryRow *row : std::as_const(m_rows)) {
        m_listLayout->removeWidget(row);
        row->hide();
        row->deleteLater();
    }
    m_rows.clear();

    const QList<DocumentHistory::Entry> entries =
        m_history ? m_history->entries() : QList<DocumentHistory::Entry>{};

    m_scroll->setVisible(!entries.isEmpty());
    m_empty->setVisible(entries.isEmpty());

    for (int i = static_cast<int>(entries.size()) - 1; i >= 0; --i) {
        const DocumentHistory::Entry &e = entries[i];
        auto *row = new HistoryRow(i, i + 1,
                                   e.time.toString(QStringLiteral("HH:mm")),
                                   titleFor(e), detailFor(e), iconFor(e.kind),
                                    i == entries.size() - 1,
                                     i == 0, m_list);
        connect(row, &HistoryRow::clicked, this, &HistoryDialog::selectRow);
        connect(row, &HistoryRow::doubleClicked, this, &HistoryDialog::requestRestore);
        connect(row, &HistoryRow::menuRequested, this,
                [this](int index, const QPoint &globalPos) {
#ifdef OPENPDF_MOBILE
            ContextMenu menu(this);
            QAction *back = menu.addAction("rotate-ccw", tr("Go back to this state"));
            QAction *copy = menu.addAction("copy", tr("Copy details"));
#else
            QMenu menu(this);
            QAction *back = menu.addAction(tr("Go back to this state"));
            QAction *copy = menu.addAction(tr("Copy details"));
#endif
            back->setEnabled(m_history && index != m_history->currentIndex()
                             && m_history->canRestore(index));
            QAction *chosen = menu.exec(globalPos);
            if (chosen == back) {
                requestRestore(index);
            } else if (chosen == copy && m_history
                       && index < m_history->entries().size()) {
                const DocumentHistory::Entry &entry = m_history->entries()[index];
                QString line = entry.time.toString(QStringLiteral("HH:mm"))
                             + QStringLiteral(" - ") + titleFor(entry);
                const QString detail = detailFor(entry);
                if (!detail.isEmpty()) line += QStringLiteral(" - ") + detail;
                QApplication::clipboard()->setText(line);
            }
        });
        m_listLayout->insertWidget(m_listLayout->count() - 1, row);
        m_rows.append(row);
    }

    const int current = m_history ? m_history->currentIndex() : -1;
    if (m_selected < 0 || m_selected >= entries.size()) m_selected = current;
    for (HistoryRow *row : std::as_const(m_rows))
        row->setSelected(row->index() == m_selected);

    updateButtons();
}

void HistoryDialog::selectRow(int index)
{
    m_selected = index;
    for (HistoryRow *row : std::as_const(m_rows))
        row->setSelected(row->index() == index);
    updateButtons();
}

void HistoryDialog::updateButtons()
{
    const int current = m_history ? m_history->currentIndex() : -1;
    m_restoreBtn->setEnabled(m_selected >= 0 && m_selected != current
                             && m_history->canRestore(m_selected));
    m_undoBtn->setEnabled(m_canUndo);
    m_redoBtn->setEnabled(m_canRedo);
    m_clearBtn->setEnabled(m_history && m_history->count() > 1);
}

void HistoryDialog::setUndoRedoAvailable(bool canUndo, bool canRedo)
{
    m_canUndo = canUndo;
    m_canRedo = canRedo;
    updateButtons();
}

void HistoryDialog::requestRestore(int index)
{
    if (!m_history || index < 0 || index >= m_history->count()) return;
    if (index == m_history->currentIndex()) return;

    if (m_history->restoringDropsEdits(index)) {
        const auto answer = QMessageBox::question(
            this, tr("Go back to this state") + QStringLiteral(" - OpenPDF Studio"),
            tr("This state is part of an earlier version of the document, so it "
               "has to be loaded again.\n\n"
               "Text, image and drawing edits made since then are not part of any file "
               "yet and will be lost. Continue?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) return;
    }
    Q_EMIT restoreRequested(index);
}

QString HistoryDialog::titleFor(const DocumentHistory::Entry &e)
{
    using Kind = DocumentHistory::Kind;
    switch (e.kind) {
    case Kind::Opened:         return tr("Document opened");
    case Kind::TextEdited:     return tr("Text changed");
    case Kind::TextRemoved:    return tr("Text removed");
    case Kind::ImageInserted:  return tr("Image inserted");
    case Kind::ImageRemoved:   return tr("Image removed");
    case Kind::LinkAdded:      return tr("Link added");
    case Kind::LinkEdited:     return tr("Link changed");
    case Kind::LinkRemoved:    return tr("Link removed");
    case Kind::NoteAdded:      return tr("Note added");
    case Kind::NoteEdited:     return tr("Note changed");
    case Kind::NoteRemoved:    return tr("Note removed");
    case Kind::DrawingAdded:   return tr("Drawing added");
    case Kind::DrawingRemoved: return tr("Drawing removed");
    case Kind::BookmarksChanged: return tr("Bookmarks changed");
    case Kind::OverlayChanged: return e.text.isEmpty() ? tr("Page content changed") : e.text;
    case Kind::PageRotated:    return e.count > 1 ? tr("Pages rotated")
                                                  : tr("Page rotated");
    case Kind::PageDeleted:    return e.count > 1 ? tr("Pages deleted")
                                                  : tr("Page deleted");
    case Kind::PageAdded:      return e.count > 1 ? tr("Pages added")
                                                  : tr("Page added");
    case Kind::PagesReordered: return tr("Pages reordered");
    case Kind::PagesOrganized: return tr("Pages organized");
    case Kind::Saved:          return tr("Document saved");
    case Kind::Reverted:       return tr("Went back to an earlier state");
    case Kind::ImageChanged:   return e.text.isEmpty() ? tr("Image changed") : e.text;
    }
    return {};
}

QString HistoryDialog::detailFor(const DocumentHistory::Entry &e)
{
    using Kind = DocumentHistory::Kind;

    const QString page = e.page >= 0 ? tr("Page %1").arg(e.page + 1) : QString();
    const QString pages = tr("%1 pages").arg(e.count);

    switch (e.kind) {
    case Kind::Opened:
    case Kind::Saved:
        return e.text;
    case Kind::TextEdited:
    case Kind::TextRemoved:
    case Kind::ImageInserted:
    case Kind::ImageRemoved:
    case Kind::ImageChanged:
    case Kind::LinkAdded:
    case Kind::LinkEdited:
    case Kind::LinkRemoved:
    case Kind::NoteAdded:
    case Kind::NoteEdited:
    case Kind::NoteRemoved:
    case Kind::DrawingAdded:
    case Kind::DrawingRemoved:
    case Kind::OverlayChanged:
        return page;
    case Kind::BookmarksChanged:
        return {};
    case Kind::PageRotated: {
        const QString turn = e.value < 0 ? tr("%1° counter-clockwise").arg(-e.value)
                                         : tr("%1° clockwise").arg(e.value);
        if (e.count > 1) return pages + QStringLiteral(" - ") + turn;
        return page.isEmpty() ? turn : page + QStringLiteral(" - ") + turn;
    }
    case Kind::PageDeleted:
    case Kind::PageAdded:
        return e.count > 1 ? pages : page;
    case Kind::PagesReordered:
    case Kind::PagesOrganized:
        return pages;
    case Kind::Reverted:
        return tr("Step %1").arg(e.value);
    }
    return {};
}

QString HistoryDialog::iconFor(DocumentHistory::Kind kind)
{
    using Kind = DocumentHistory::Kind;
    switch (kind) {
    case Kind::Opened:         return QStringLiteral("file");
    case Kind::TextEdited:
    case Kind::TextRemoved:    return QStringLiteral("type");
    case Kind::ImageInserted:
    case Kind::ImageRemoved:
    case Kind::ImageChanged:   return QStringLiteral("image");
    case Kind::LinkAdded:
    case Kind::LinkEdited:     return QStringLiteral("link");
    case Kind::LinkRemoved:    return QStringLiteral("trash-2");
    case Kind::NoteAdded:
    case Kind::NoteEdited:     return QStringLiteral("message-square");
    case Kind::NoteRemoved:    return QStringLiteral("trash-2");
    case Kind::DrawingAdded:   return QStringLiteral("pencil");
    case Kind::DrawingRemoved: return QStringLiteral("trash-2");
    case Kind::BookmarksChanged: return QStringLiteral("bookmark");
    case Kind::OverlayChanged: return QStringLiteral("layers");
    case Kind::PageRotated:    return QStringLiteral("rotate-cw");
    case Kind::PageDeleted:    return QStringLiteral("trash-2");
    case Kind::PageAdded:      return QStringLiteral("file-plus");
    case Kind::PagesReordered: return QStringLiteral("arrow-left-right");
    case Kind::PagesOrganized: return QStringLiteral("layers");
    case Kind::Saved:          return QStringLiteral("save");
    case Kind::Reverted:       return QStringLiteral("refresh-cw");
    }
    return QStringLiteral("file");
}

