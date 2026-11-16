#pragma once
// Minimal stand-in for the progress window (M7a): one title and one bar per operation that ran
// longer than 350 ms. M7b replaces it with real rows.

#include <QLabel>
#include <QProgressBar>
#include <QWidget>
#include <map>
#include <string>

namespace fileem::ui {

class ProgressWindow : public QWidget {
    Q_OBJECT

public:
    explicit ProgressWindow(QWidget* owner);
    void add(int id, const QString& title);
    void update(int id, double fraction);
    void remove(int id);
    int rows() const { return static_cast<int>(rows_.size()); }

private:
    struct Row {
        QLabel* title;
        QProgressBar* bar;
    };
    std::map<int, Row> rows_;
};

}  // namespace fileem::ui
