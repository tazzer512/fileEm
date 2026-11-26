#pragma once
// The Details view of a tab (port of FileTable): the list of files with its columns. Columns can
// be turned on and off, moved and resized, the header sorts, and all of it is remembered in the
// session. Typing a name's first letters finds it.

#include <QMenu>
#include <QPointer>
#include <QTableView>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <vector>

#include "core/columns.h"
#include "core/list_status.h"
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
    void toggle_focused();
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

signals:
    void open_requested();
    void layout_changed();
    void sort_changed();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    void apply_layout();
    void apply_sort();
    void save_layout();
    void column_moved();
    void type_character(const QString& text);

    FileListModel& model_;
    Session& session_;
    columns::Layout layout_;
    columns::Sort sort_;
    bool applying_ = false;
    TypeAhead type_ahead_;
    QPointer<QMenu> menu_;
    QPointer<QMenu> context_menu_;
    MenuProvider menu_provider_;
    /// Where a Shift range starts (Qt's own anchor can't reach rows outside the view).
    QPersistentModelIndex anchor_;
};

}  // namespace fileem::ui
