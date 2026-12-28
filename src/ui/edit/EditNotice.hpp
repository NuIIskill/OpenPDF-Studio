#pragma once

#include <QFrame>
#include <QSet>

QT_BEGIN_NAMESPACE
class QLabel;
class QPushButton;
class QTimer;
class QToolButton;
QT_END_NAMESPACE

/// Small note over the document that editing a text will not match it exactly, which the user can turn off.
class EditNotice : public QFrame
{
    Q_OBJECT

public:
    enum class Kind { Scan, Font, Ocr };

    explicit EditNotice(QWidget *host);

    void offer(Kind kind);
    void forgetShown() { m_shown.clear(); }
#ifdef OPENPDF_MOBILE
    void reposition();  // clear of the open text box
#endif
    void retranslateUi();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    static QString keyOf(Kind kind);
#ifndef OPENPDF_MOBILE
    void reposition();
#endif

    QLabel *m_icon { nullptr };
    QLabel *m_text { nullptr };
    QPushButton *m_action { nullptr };
    QPushButton *m_never { nullptr };
    QToolButton *m_close { nullptr };
    QTimer *m_hold { nullptr };
    Kind    m_kind { Kind::Scan };
    QSet<int> m_shown;
};
