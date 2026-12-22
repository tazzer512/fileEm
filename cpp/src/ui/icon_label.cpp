#include "ui/icon_label.h"

#include <QBoxLayout>
#include <QDialog>
#include <QPainter>

namespace fileem::ui {

IconLabel::IconLabel(mdi::Name icon, int size, QWidget* parent) : QWidget(parent), icon_(mdi::icon(icon)), size_(size) {
    setFixedSize(size, size);
    setProperty("icon-id", mdi::id(icon));
}

QString IconLabel::icon_id() const {
    return property("icon-id").toString();
}

void IconLabel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    icon_.paint(&p, rect());
}

void set_dialog_icon(QDialog* dialog, mdi::Name icon) {
    auto* column = dialog != nullptr ? qobject_cast<QBoxLayout*>(dialog->layout()) : nullptr;
    QWidget* text = column != nullptr && column->count() > 0 ? column->itemAt(0)->widget() : nullptr;
    if (text == nullptr) {
        return;
    }
    column->removeWidget(text);
    auto* row = new QHBoxLayout;
    row->setSpacing(12);
    auto* label = new IconLabel(icon, 32, dialog);
    label->setObjectName(QStringLiteral("dialog-icon"));
    row->addWidget(label, 0, Qt::AlignTop);
    row->addWidget(text, 1);
    column->insertLayout(0, row);
    label->show();  // the dialog may be open already
}

}  // namespace fileem::ui
