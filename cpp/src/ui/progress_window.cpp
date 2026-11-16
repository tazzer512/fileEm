#include "ui/progress_window.h"

#include <QVBoxLayout>

namespace fileem::ui {

ProgressWindow::ProgressWindow(QWidget* owner) : QWidget(owner, Qt::Tool) {
    setObjectName(QStringLiteral("progress-window"));
    setWindowTitle(QStringLiteral("Operations in progress"));
    auto* layout = new QVBoxLayout(this);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    setMinimumWidth(420);
}

void ProgressWindow::add(int id, const QString& title) {
    Row row{new QLabel(title, this), new QProgressBar(this)};
    row.title->setTextFormat(Qt::PlainText);
    row.bar->setRange(0, 1000);
    layout()->addWidget(row.title);
    layout()->addWidget(row.bar);
    rows_[id] = row;
    show();
}

void ProgressWindow::update(int id, double fraction) {
    const auto it = rows_.find(id);
    if (it != rows_.end()) {
        it->second.bar->setValue(static_cast<int>(fraction * 1000));
    }
}

void ProgressWindow::remove(int id) {
    const auto it = rows_.find(id);
    if (it == rows_.end()) {
        return;
    }
    delete it->second.title;
    delete it->second.bar;
    rows_.erase(it);
    if (rows_.empty()) {
        hide();
    }
}

}  // namespace fileem::ui
