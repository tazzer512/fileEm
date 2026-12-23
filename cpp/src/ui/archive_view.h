#pragma once
// An archive in the preview (asked for 2026-12-11): its folders and files as a tree to walk through (Name, Size,
// Modified), the selected file previewed below it (text or a picture, read out of the archive by the window), and a
// context menu that extracts the selected files and folders next to the archive or into a folder asked for. The view
// only shows and asks: the window reads the entries (in jobs) and runs the extraction (through the main window).

#include <QImage>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/archive_tree.h"
#include "core/preview_text.h"

class QCheckBox;
class QLabel;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace fileem::ui {

class ArchiveView : public QWidget {
    Q_OBJECT

public:
    explicit ArchiveView(QWidget* parent = nullptr);

    /// Shows an archive's tree; `text` is its listing as text (what text() gives), `extract_why_not` empty when the
    /// archive can be extracted from (else why not: the menu's commands are disabled with it as their tip).
    void set_tree(std::shared_ptr<const archive_tree::Tree> tree, const QString& text, const QString& extract_why_not);
    void clear();
    /// The listing as text (the summary line, then the tree), as archive_tree::to_text gives it.
    const QString& text() const { return text_; }

    // ---- what shows below the tree for the selected entry ----
    /// `offer`: buttons under it show the entry as text or raw all the same (entry_view_as_chosen).
    void show_entry_message(const QString& message, bool offer = false);
    /// While an entry takes long to read: `message`, and a button to stop (entry_stop_requested).
    void show_entry_progress(const QString& message);
    /// Reading was stopped: `message`, and a button to read it after all (entry_view_as_chosen, Auto).
    void show_entry_stopped(const QString& message);
    void show_entry_text(const QString& text);
    void show_entry_image(const QImage& image);
    /// What the entry preview shows: its message, or its text; empty for a picture.
    QString entry_message() const;
    QString entry_text() const;
    /// Whether a picture shows below the tree, and its size as decoded.
    bool shows_entry_image() const;
    QSize entry_image_size() const;

    // ---- the tree ----
    QTreeWidget* tree_widget() const { return tree_; }
    /// The shown archive's tree (null: none).
    const std::shared_ptr<const archive_tree::Tree>& tree() const { return tree_data_; }
    /// The selected rows' entry paths ("docs/readme.txt", "docs"), as extraction takes them.
    std::vector<std::string> selected_paths() const;
    // ---- ticked rows (asked for 2026-12-22): every row has a box; a folder's stands for all that is in it ----
    /// Ticks or clears the row of `path`; false when the tree has none.
    bool set_ticked(const std::string& path, bool on);
    void tick_all(bool on);
    /// The ticked rows' entry paths; a folder ticked with everything in it is itself, not its files one by one.
    std::vector<std::string> ticked_paths() const;
    /// What the Extract buttons take: the ticked rows, else the selected ones.
    std::vector<std::string> chosen_paths() const;

    /// Selects the row of `path` (its folders opened), as a click would; false when the tree has none.
    bool select_path(const std::string& path);
    /// The context menu for the selected rows (tests trigger its actions; the view pops it up on a right-click).
    std::unique_ptr<QMenu> make_menu();
    /// The node of the one selected row (null: none, or several).
    const archive_tree::Node* current_node() const;

signals:
    /// A row was selected: preview it (`node` indexes the tree; nullopt: nothing, or several rows).
    void entry_selected(std::optional<std::size_t> node);
    /// Extract `paths` (entry paths) next to the archive, or (`choose`) into a folder the user names.
    void extract_requested(const std::vector<std::string>& paths, bool choose);
    /// Stop reading the selected entry.
    void entry_stop_requested();
    /// Show the selected entry, which has no preview of its own, as text or raw.
    void entry_view_as_chosen(preview::ViewAs view);

private:
    void fill();
    void selection_changed();
    /// The bar under the tree: how much is ticked, and what the buttons can do.
    void update_bar();
    void update_buttons();
    QTreeWidgetItem* item_of(const std::string& path) const;
    void show_image_scaled();
    bool eventFilter(QObject* watched, QEvent* event) override;

    std::shared_ptr<const archive_tree::Tree> tree_data_;
    QString text_;
    QString extract_why_not_;
    QLabel* summary_ = nullptr;
    QSplitter* split_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    std::size_t ticked_ = 0;     // files, not folders
    bool bar_waiting_ = false;   // ticking a folder changes every row in it: counted once, after the last
    QCheckBox* all_ = nullptr;
    QPushButton* here_ = nullptr;
    QPushButton* to_ = nullptr;
    QStackedWidget* entry_stack_ = nullptr;
    QWidget* entry_page_ = nullptr;  // the message and the buttons under it
    QWidget* entry_offer_ = nullptr;
    QPushButton* entry_stop_ = nullptr;
    QPushButton* entry_again_ = nullptr;
    QLabel* entry_message_ = nullptr;
    QPlainTextEdit* entry_text_ = nullptr;
    QLabel* entry_image_ = nullptr;
    QImage image_;
};

}  // namespace fileem::ui
