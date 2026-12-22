#pragma once
// The progress window: one per main window, a row for every operation
// that ran longer than 350 ms, stacked, each with a detail line (percent, amount, speed and time
// left), Pause/Resume and Cancel. A name conflict is asked inside the operation's row, never in a
// modal dialog: the operation's thread waits for the answer, the UI thread never blocks.
// The window closes with the last row; closing it cancels every operation; Escape cancels only
// when exactly one row is shown (so it can't hit the wrong operation).

#include <QCheckBox>
#include <QIcon>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QWidget>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/eta.h"
#include "ops/file_operation.h"
#include "ui/elided_label.h"
#include "ui/icon_label.h"

namespace fileem::ui {

/// What a conflict question shows (built on the operation's thread: it reads file attributes).
struct Conflict {
    std::string question;
    std::string source;
    std::string existing;
};

class ProgressWindow : public QWidget {
    Q_OBJECT

public:
    using Answer = std::function<void(ops::Decision)>;

    /// A top-level window with no parent: a window-modal dialog on the main window (rename, errors,
    /// the quit question) blocks that window's whole hierarchy, and the progress rows must stay usable.
    explicit ProgressWindow(const QIcon& icon);
    ~ProgressWindow() override;

    /// Adds the row of an operation (once) and shows the window.
    void add_row(int id, const std::string& title, ops::Handle handle, mdi::Name icon = "mdi2c-content-copy");
    /// Shows `conflict` in the row (adding nothing: the row must exist) and brings the window to the
    /// front. `answer` is called once, on the UI thread, with the user's decision; a question that is
    /// still open when the row goes away answers Cancel.
    void ask(int id, const Conflict& conflict, Answer answer);
    /// Removes the row of a finished operation; the window closes when it was the last one.
    void remove_row(int id);
    /// Updates every row from its operation (progress, current item, detail line, buttons).
    void refresh();
    /// Samples every row's progress for its speed and time left. The 1 s ticker calls it with the
    /// steady clock; tests call it with their own clock after `stop_ticker()`.
    void tick(std::int64_t now_nanos);
    void stop_ticker() { ticker_.stop(); }

    // ---- what a user sees (and tests read) ----
    std::vector<int> row_ids() const;
    bool has_row(int id) const { return rows_.count(id) > 0; }
    bool is_asking(int id) const;
    QPushButton* pause_button(int id) const;
    QPushButton* cancel_button(int id) const;
    /// "Replace", "Skip" or "Keep both" of the open question; null when the row asks nothing.
    QPushButton* conflict_button(int id, const QString& text) const;
    QCheckBox* all_check(int id) const;
    /// The line under the bar: "42%   ·   1.2 GB of 3 GB   ·   40 MB/s   ·   About 1 minute left".
    QString detail_text(int id) const;
    QString row_title(int id) const;
    /// The name of the operation's icon left of the title.
    QString row_icon(int id) const;
    /// The current item under the title: its whole text, and what shows (cut from the left to the width).
    QString current_text(int id) const;
    QString current_shown(int id) const;
    /// The width of every row: the window never grows wider for a long path.
    static constexpr int ROW_WIDTH = 520;

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    struct Row {
        int id = 0;
        std::string title;
        ops::Handle handle;
        bool bytes = true;
        Eta eta;
        QString estimate;
        QWidget* box = nullptr;
        QWidget* separator = nullptr;
        IconLabel* icon = nullptr;
        QLabel* heading = nullptr;
        ElidedLabel* current = nullptr;
        QProgressBar* bar = nullptr;
        QLabel* detail = nullptr;
        QPushButton* pause = nullptr;
        QPushButton* cancel = nullptr;
        QWidget* question = nullptr;
        QPushButton* replace = nullptr;
        QPushButton* skip = nullptr;
        QPushButton* both = nullptr;
        QCheckBox* all = nullptr;
        Answer answer;
        bool cancelled = false;
    };

    Row* find(int id) const;
    void update_row(Row& r);
    void answer_question(Row& r, ops::Decision d);
    void drop_question(Row& r);
    void layout_rows();
    void update_pause_enabled(Row& r);

    std::map<int, std::unique_ptr<Row>> rows_;
    std::vector<int> order_;
    QTimer ticker_;
};

}  // namespace fileem::ui
