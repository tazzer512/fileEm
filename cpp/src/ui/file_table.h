#pragma once
// The Details view of a tab (port of FileTable): the list of files with its columns. Columns can
// be turned on and off, moved and resized, the header sorts, and all of it is remembered in the
// session. Typing a name's first letters finds it.

#include <QMenu>
#include <QPointer>
#include <QTableView>
#include <QTimer>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <vector>

#include "core/columns.h"
#include "core/list_status.h"
#include "core/marquee.h"
#include "core/session.h"
#include "ui/file_list_model.h"

namespace fileem::ui {

class FileTable : public QTableView {
    Q_OBJECT

public:
    FileTable(FileListModel& model, Session& session, QWidget* parent = nullptr);

    FileListModel& list_model() { return model_; }
    const columns::Layout& layout() const { return layout_; }
    const columns::Sort& sort() const { return sort_; }

    // ---- columns and sort (what the header and its menu do) ----
    void set_column_visible(columns::Column column, bool visible);
    void set_column_width(columns::Column column, int width);
    /// Moves `column` to the visual position of `before`.
    void move_column_before(columns::Column column, columns::Column before);
    /// Sorts by a column the Sort by menu offers (making it visible), keeping `ascending`.
    void sort_by(columns::Column column, bool ascending);
    /// A click on a header: sorts by it, or flips the direction when it already sorts.
    void header_clicked(columns::Column column);
    /// The menu of the header's right click, built fresh.
    QMenu* column_menu();
    /// The column headers' texts in their visual order, hidden ones left out.
    std::vector<columns::Column> shown_columns() const;
    /// The width the column shows at (fitted to the list's width; the saved one is `layout().width`).
    int column_width(columns::Column column) const { return columnWidth(columns::index(column)); }
    QPoint header_point(columns::Column column) const;

    // ---- rows ----
    /// Runs `change` (which resets the model) keeping the selection and the focused row.
    void keep_selection(const std::function<void()>& change);
    /// Selects the rows showing `paths` with one selection change and focuses the first.
    void restore_selection(const std::vector<std::filesystem::path>& paths, bool scroll);
    std::vector<std::filesystem::path> selected_paths() const;
    std::vector<FileEntry> selected_entries() const;
    int focused_row() const;
    void focus_row(int row);
    void select_only(int row);
    /// Selects the rows from..to (both included, any order) with one selection change; `keep` adds them to what is
    /// selected, else they replace it. Focuses `to`.
    void select_range(int from, int to, bool keep);
    /// Selects or deselects one row, keeping the rest, and focuses it.
    void toggle_row(int row);
    /// Selects exactly the rows set in `rows` with one selection change (the selection box).
    void select_rows(const std::vector<bool>& rows);
    /// Space: selects or deselects the focused row, keeping the rest. The marks then stay while the arrows move.
    void toggle_focused();
    /// Items were marked with Space: plain arrow keys (and typed names) only move the focus and keep the marks, until
    /// the selection is made another way (a click, Shift+arrows, Ctrl+A, another folder). A refresh keeps it.
    bool is_marking() const { return marking_ && selectionModel()->hasSelection(); }
    void stop_marking() { marking_ = false; }
    /// A typed character: the name starting with what was typed gets selected (focused only while marking).
    void type_character(const QString& typed);
    void ensure_visible(int row);
    /// Rows that fit the view (a page).
    int visible_rows() const;
    /// Whether a space belongs to the name being typed.
    bool typing_ahead() const;
    void stop_typing() { type_ahead_.reset(); }

    // ---- the context menu ----
    /// Builds the menu for a request (the window knows the commands); called for every opening, so its
    /// items always match the selection. Returns null for no menu.
    using MenuProvider = std::function<QMenu*()>;
    void set_menu_provider(MenuProvider provider) { menu_provider_ = std::move(provider); }
    /// The context menu that is open, if any.
    QMenu* context_menu() const { return context_menu_; }
    /// Opens the menu at a point of the viewport, or at the focused row when `pos` is null (the Menu key).
    void open_context_menu(std::optional<QPoint> pos);
    /// What a right click does with the selection: on a selected row nothing, on another row that row
    /// alone, on empty space nothing selected.
    void right_press(const QPoint& viewport_pos);
    /// The point of the focused row's name (viewport coordinates), for the menu key.
    QPoint focused_row_point() const;

    // ---- drag and drop, the selection box ----
    /// Where a drop onto empty space (or onto a file) goes, and what a drop does with what was dropped
    /// (the window asks Move or Copy). Without them the list takes no drops.
    using DropSink = std::function<void(const std::vector<std::filesystem::path>&, const std::filesystem::path&)>;
    void set_drop_handling(std::function<std::filesystem::path()> folder, DropSink sink);
    /// A point on the row's icon and name, where a press drags the files (viewport coordinates).
    QPoint name_point(int row) const;
    /// A point of `column` in the row, outside its name: a press there starts the selection box.
    QPoint cell_point(int row, columns::Column column) const;
    /// The selection box is being drawn, and where (viewport coordinates).
    bool marquee_active() const { return marquee_active_; }
    /// For each shown row, whether it shows one of `paths` (a selection kept by path across a refresh).
    std::vector<bool> rows_showing(const std::vector<std::filesystem::path>& paths) const;
    /// The paths of the selected rows.
    std::vector<std::filesystem::path> selected_row_paths() const;
    QRect marquee_rect() const;
    /// The folder row a drag is over (the drop would go into it), or -1.
    int drop_row() const { return drop_row_; }

signals:
    void open_requested();
    void layout_changed();
    void sort_changed();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    bool viewportEvent(QEvent* event) override;

private:
    void apply_layout();
    /// Fits the shown columns to the list's width (`columns::fit`, C++ only): on every resize of the list, when the
    /// layout is applied and when a column is shown or hidden. The saved widths stay; a column the user drags keeps
    /// the width it was dragged to (the list may scroll sideways) until the list is resized.
    void fit_columns();
    void apply_sort();
    void save_layout();
    void column_moved();
    int name_column() const;
    /// The x where the name's icon and text end in the row (viewport coordinates).
    int name_content_right(int row) const;
    void set_drop_row(int row);
    void begin_drag();
    void marquee_move(const QPoint& pos);
    void marquee_update();
    void marquee_scroll();
    void marquee_end();

    FileListModel& model_;
    Session& session_;
    columns::Layout layout_;
    columns::Sort sort_;
    bool applying_ = false;
    /// The list width the columns were last fitted to.
    int fitted_width_ = -1;
    TypeAhead type_ahead_;
    bool marking_ = false;
    QPointer<QMenu> menu_;
    QPointer<QMenu> context_menu_;
    MenuProvider menu_provider_;
    /// Where a Shift range starts (Qt's own anchor can't reach rows outside the view).
    QPersistentModelIndex anchor_;

    std::function<std::filesystem::path()> drop_folder_;
    DropSink drop_sink_;
    int drop_row_ = -1;
    // A press on a name arms a file drag, a press elsewhere the selection box; nothing starts before
    // the mouse moved a few pixels.
    bool drag_armed_ = false;
    bool marquee_armed_ = false;
    bool marquee_active_ = false;
    bool marquee_toggle_ = false;
    QPoint press_pos_;
    QPoint mouse_pos_;
    double anchor_content_y_ = 0;
    std::vector<bool> marquee_base_;
    /// What marquee_base_ holds, by path: a refresh during the box rebuilds the rows from it.
    std::vector<std::filesystem::path> marquee_base_paths_;
    marquee::Rows marquee_rows_{-1, -2};
    QTimer autoscroll_;
};

}  // namespace fileem::ui
