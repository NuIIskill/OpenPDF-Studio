#pragma once

#include <QPointer>
#include <QWidget>

QT_BEGIN_NAMESPACE
class QAbstractButton;
class QDialog;
class QMessageBox;
QT_END_NAMESPACE

/// Gives a dialog smaller than the screen round corners and darkens what lies behind it:
/// Android's windows have neither a frame nor a shadow.
class DialogLook : public QWidget
{
public:
    /// Before its window exists, so that the corners can be see-through.
    static void prepare(QDialog *dialog);
    static void dress(QDialog *dialog);
    static void fitInput(QDialog *dialog);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    explicit DialogLook(QDialog *dialog);
    ~DialogLook() override;

    static void quiet(QAbstractButton *button);
    static void styleMessage(QMessageBox *box);
    static void sizeMessage(QMessageBox *box);
    [[nodiscard]] bool fillsScreen() const;
    void darken(bool on);

    QPointer<QWidget> m_shade;
};
