#include "ui/elided_label.h"

#include <QFontMetrics>
#include <QResizeEvent>

namespace fileem::ui {

ElidedLabel::ElidedLabel(QWidget* parent) : QLabel(parent) {
    setTextFormat(Qt::PlainText);  // file names are never markup
    setWordWrap(false);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);  // takes the width it is given, asks for none
}

void ElidedLabel::set_full_text(const QString& text) {
    if (text == full_) {
        return;
    }
    full_ = text;
    setToolTip(text);
    elide();
}

QSize ElidedLabel::sizeHint() const {
    return {0, QLabel::sizeHint().height()};
}

QSize ElidedLabel::minimumSizeHint() const {
    return {0, QLabel::minimumSizeHint().height()};
}

void ElidedLabel::resizeEvent(QResizeEvent* event) {
    QLabel::resizeEvent(event);
    elide();
}

void ElidedLabel::elide() {
    const int width = contentsRect().width();
    setText(width > 0 ? fontMetrics().elidedText(full_, Qt::ElideLeft, width) : full_);
}

}  // namespace fileem::ui
