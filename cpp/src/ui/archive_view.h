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

class QLabel;
class QMenu;
class QPlainTextEdit;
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
    void show_entry_message(const QString& message);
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

private:
    void fill();
    void selection_changed();
    void show_image_scaled();
    bool eventFilter(QObject* watched, QEvent* event) override;

    std::shared_ptr<const archive_tree::Tree> tree_data_;
    QString text_;
    QString extract_why_not_;
    QLabel* summary_ = nullptr;
    QSplitter* split_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QStackedWidget* entry_stack_ = nullptr;
    QLabel* entry_message_ = nullptr;
    QPlainTextEdit* entry_text_ = nullptr;
    QLabel* entry_image_ = nullptr;
    QImage image_;
};

}  // namespace fileem::ui
