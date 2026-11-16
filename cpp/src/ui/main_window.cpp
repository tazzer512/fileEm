#include "ui/main_window.h"

namespace fileem::ui {

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setObjectName(QStringLiteral("main-window"));
    setWindowTitle(QStringLiteral("fileEm"));
    resize(1100, 700);
}

}  // namespace fileem::ui
