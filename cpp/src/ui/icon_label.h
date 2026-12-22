#pragma once
// An icon that stands in a dialog or a progress row (asked for 2026-12-22: the operation's icon). Drawn when it is
// painted, so it follows the theme's colours; never clickable, and not read out (the text beside it says the same).

#include <QWidget>

#include "ui/mdi.h"

class QDialog;

namespace fileem::ui {

class IconLabel : public QWidget {
public:
    IconLabel(mdi::Name icon, int size, QWidget* parent = nullptr);
    QSize sizeHint() const override { return {size_, size_}; }
    /// The icon's name ("mdi2c-content-copy"), also its "icon-id" property.
    QString icon_id() const;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QIcon icon_;
    int size_;
};

/// Puts `icon` left of the dialog's first text (made by ui/dialogs); its object name is "dialog-icon".
void set_dialog_icon(QDialog* dialog, mdi::Name icon);

}  // namespace fileem::ui
