#pragma once
// The icon, list, tiles and content views of a tab, every view but Details (port of FileGrid). It draws the
// tab's list items and uses the table's selection and focus models, so commands, the status line and the
// selection restore work the same in every view. Virtualized: only the items in view are drawn, and the work per
// layout is O(visible items). Items sit in fixed slots (core/grid_layout); List fills columns and scrolls
// sideways, the others fill rows. Image thumbnails come from the window's `Thumbnails`.

#include <QMenu>
#include <QPixmap>
#include <QPointer>
#include <QScrollBar>
#include <QTimer>
#include <QWidget>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

#include "core/grid_layout.h"
#include "core/view_mode.h"
#include "ui/file_table.h"
#include "ui/thumbnails.h"

namespace fileem::ui {

class FileGrid : public QWidget {
    Q_OBJECT

public:
    FileGrid(FileTable& table, Thumbnails& thumbnails, QWidget* parent = nullptr);
    ~FileGrid() override;

    view::Mode mode() const { return mode_; }
    /// Switches the view (Details is the table's: not here); scrolls back to the start.
    void set_mode(view::Mode mode);
    /// + / - size steps of the current view (0: its own size).
    double size_steps() const { return steps_; }
    void set_size_steps(double steps);
    /// The icon size in px of the current view and size steps.
    int icon_px() const { return view::icon_size(mode_, steps_); }
    FileTable& table() const { return table_; }

    /// Scrolls just enough to show the item in `row`.
    void ensure_visible(int row);
    void scroll_to_start();

    // ---- what is where (tests read these; the keys, clicks and the box use them) ----
    int lanes() const { return layout_.lanes; }
    /// The rows in view (drawn), ascending.
    std::vector<int> visible_indices() const;
    /// The slot of a row in widget coordinates at the current scroll position (not clipped).
    QRect item_rect(int row) const;
    /// The point of a row's icon and name, scrolled into view first (what a click or a drag press uses).
    QPoint center_of(int row);
    /// The row at a point of the widget, or -1 for empty space.
    int index_at(const QPoint& pos) const;
    /// The picture a row shows instead of its type icon, or null.
    const QImage* thumbnail(int row) const;
    /// The size of the items in view: first and last slot of the rows drawn.
    QScrollBar* scroll_bar() const { return bar_; }
    /// The row ranges that were in view so far (a test hook: "only items in view were decoded").
    const std::vector<std::pair<long, long>>& seen_ranges() const { return seen_; }

    // ---- the selection box, drops, the context menu ----
    bool marquee_active() const { return band_active_; }
    QRect marquee_rect() const;
    /// The folder item a drag is over (the drop would go into it), or -1.
    int drop_index() const { return drop_index_; }
    using DropSink = FileTable::DropSink;
    void set_drop_handling(std::function<std::filesystem::path()> folder, DropSink sink);
    using MenuProvider = std::function<QMenu*()>;
    void set_menu_provider(MenuProvider provider) { menu_provider_ = std::move(provider); }
    QMenu* context_menu() const { return context_menu_; }
    void open_context_menu(std::optional<QPoint> pos);
    /// What a right click does with the selection: on a selected item nothing, on another item that one alone, on
    /// empty space nothing selected.
    void right_press(const QPoint& pos);
    QPoint focused_item_point() const;

signals:
    void open_requested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    int count() const { return model_.rowCount(); }
    double offset() const { return bar_->value(); }
    bool columns() const { return layout_.columns(); }
    void items_changed();
    void relayout();
    void rebuild_icons();
    void want_thumbnails();
    double measure_list_column() const;
    void paint_item(QPainter& p, int row, const QRect& cell);
    QPointF to_content(const QPoint& pos) const;
    void select(int row, bool range, bool toggle);
    void begin_drag();
    void band_move(const QPoint& pos);
    void band_update();
    void band_step();
    void band_end();
    void set_drop_index(int row);
    int folder_at(const QPoint& pos) const;

    FileTable& table_;
    FileListModel& model_;
    Thumbnails& thumbnails_;
    QScrollBar* bar_ = nullptr;
    view::Mode mode_ = view::Mode::LargeIcons;
    double steps_ = 0;
    grid::Layout layout_;
    /// List's column width, measured once per change of the items (-1: stale).
    double list_col_ = -1;
    QPixmap dir_icon_;
    QPixmap file_icon_;
    std::vector<std::pair<long, long>> seen_;
    std::pair<long, long> wanted_{0, -1};

    // mouse state
    int anchor_ = -1;
    int pressed_ = -1;
    bool deferred_select_ = false;
    bool drag_armed_ = false;
    bool drag_started_ = false;
    bool band_armed_ = false;
    bool band_active_ = false;
    bool band_toggle_ = false;
    QPoint press_pos_;
    QPoint mouse_pos_;
    QPointF band_anchor_;  // content coordinates
    std::vector<bool> band_base_;
    /// What band_base_ holds, by path: a refresh during the box rebuilds the rows from it.
    std::vector<std::filesystem::path> band_base_paths_;
    std::vector<std::size_t> band_hits_;
    bool band_hits_valid_ = false;
    QTimer autoscroll_;

    std::function<std::filesystem::path()> drop_folder_;
    DropSink drop_sink_;
    int drop_index_ = -1;
    MenuProvider menu_provider_;
    QPointer<QMenu> context_menu_;
};

}  // namespace fileem::ui
