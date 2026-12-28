#pragma once

#include <QFontComboBox>

/// The fonts for a text on a phone: the user's own first, and without the many
/// Android has for one script each, as missing characters find their font anyway.
class FontList : public QFontComboBox
{
    Q_OBJECT
public:
    explicit FontList(QWidget *parent);

    void showPopup() override;
};
