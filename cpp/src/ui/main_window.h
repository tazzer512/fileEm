#pragma once

#include <QMainWindow>

namespace fileem::ui {

/// The main window. Empty for now (M0); M6 adds the tree and the file list.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
};

}  // namespace fileem::ui
