#pragma once
// The preview: previews the active tab's selected file in a window of its own or,
// docked, in a pane on the right of the main window. It owns the pane, the settle timer and the background
// loading: a selection change waits 120 ms (arrow keys through a folder load only the last item), every load
// bumps a generation and cancels the one before, and what a decoder gives is shown only if it is still wanted.
// Switching it off (F3, the toolbar, Escape, closing the window, the docked close button) stops the loading.

#include <QKeyEvent>
#include <QPointer>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "core/file_entry.h"
#include "core/jobs.h"
#include "core/preview_text.h"
#include "core/session.h"
#include "ui/preview_pane.h"
#include "ui/services.h"

namespace fileem::ui {

class PreviewWindow : public QWidget {
    Q_OBJECT

public:
    /// Where the docked preview goes: the main window shows or removes the pane (the pane stays a child of
    /// whoever has it; this window takes it back when the host lets go).
    struct DockHost {
        std::function<void(QWidget* pane)> show_docked;
        std::function<void(QWidget* pane)> hide_docked;
        /// The preview was shown as a window: the main window gets the focus back so the keys keep driving the list.
        std::function<void()> focus_main;
        /// A key pressed in the preview window that isn't the preview's own: the file list gets it. True when taken.
        std::function<bool(QKeyEvent*)> forward_key;
        /// Extract these entries (paths in the archive) of `archive` into the folder `target`, with progress.
        std::function<void(const std::filesystem::path& archive, const std::vector<std::string>& entries,
                           const std::filesystem::path& target)>
            extract_entries;
        /// The SID tune `file` played to its end: selects the next one after it in the file list, unless something else is
        /// selected by now. Its path; empty when there is none.
        std::function<std::filesystem::path(const std::filesystem::path& file)> next_tune;
    };

    /// `owner` is only looked at (its icon, where the window first opens); the window is a top-level one of its
    /// own, so a dialog on the main window never blocks it.
    PreviewWindow(Services& services, QWidget* owner, DockHost host);
    ~PreviewWindow() override;

    bool enabled() const { return enabled_; }
    void set_enabled(bool on);
    bool docked() const { return docked_; }
    void set_docked(bool docked);
    PreviewPane& pane() { return *pane_; }

    /// The selection changed: preview `entry` (nullopt: nothing selected) once the selection settles.
    void select(const std::optional<FileEntry>& entry);
    /// Session keys preview.*: on/off, docked, size and position of the window.
    void save(Session& session);
    /// The main window closes: hides the window without switching the preview off (the session says it is on).
    void hide_for_exit();
    /// A text file is being edited in the preview with changes not saved yet. While there are, the
    /// preview keeps showing that file whatever is selected, and switching it off asks first.
    bool has_unsaved_edits() const { return pane_->has_unsaved_edits(); }

    // ---- test hooks ----
    std::optional<preview::Kind> kind() const { return kind_; }
    const std::optional<FileEntry>& shown() const { return shown_; }
    /// The files a load was started for, in order (a selection that never settled is not in it). Recorded only
    /// while record_loads_for_tests is on (the app would keep every file it ever previewed).
    const std::vector<std::filesystem::path>& loads() const { return loads_; }
    static void record_loads_for_tests(bool on);
    /// The rest of a long text is read in pieces of `piece` bytes up to `whole` in all (0, 0: the real ones, preview::TEXT_PIECE_BYTES and
    /// MAX_WHOLE_TEXT_BYTES). Tests make them small instead of writing 64 MB.
    static void set_whole_text_limits_for_tests(std::size_t piece, std::size_t whole);
    /// The memory that counts as free for a PDF or an Outlook message (0: what the system says).
    static void set_free_memory_for_tests(std::uint64_t bytes);
    /// Holds the next piece of a long text until resume_pieces_for_tests (tests act between pieces).
    static void hold_pieces_for_tests(bool hold);
    void resume_pieces_for_tests();
    /// Whether the wanted file's content is still on its way (a load started and nothing was shown for it yet).
    bool loading() const { return loading_; }
    /// Replaces the decoding of text and pictures (tests make a load wait or fail).
    using Loader = std::function<void(const std::filesystem::path&, const std::stop_token&)>;
    /// Called first in a load's job (on its thread) with the file; tests block in it to hold the load.
    static void set_load_hook(Loader hook);
    static Loader load_hook();
    bool settling() const { return settle_.isActive(); }
    /// Whether a turned picture is being saved.
    bool saving() const { return saving_; }
    /// Whether the selected entry of a shown archive is still being read.
    bool loading_entry() const { return entry_loading_; }

signals:
    void enabled_changed(bool on);
    void docked_changed(bool docked);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void place();
    void place_next_to_owner();
    void remember_geometry();
    void load(const std::optional<FileEntry>& entry);
    /// Shows the shown file (or the archive entry shown below its archive's tree) as `view` until another is selected.
    void show_as(preview::ViewAs view);
    void show_entry_as(preview::ViewAs view);
    void stop_loading();
    /// A folder: what is in it, counted in a job.
    void summarise_folder(const FileEntry& folder, std::uint64_t gen);
    /// The rest of a long text, read piece by piece after its start shows and added as it comes.
    void read_next_piece(std::uint64_t gen);
    void show_info(const FileEntry& e, const std::string& reason);
    /// Saves the shown picture turned `quarters` clockwise, in a job; errors in a dialog.
    void save_rotation(int quarters);
    /// Saves the quick edit of the shown text file (in an I/O job, replacing the file in one step).
    void save_text(const QString& edited);
    /// Asks whether to drop the unsaved edit; `then` runs once it is dropped.
    QDialog* ask_discard(std::function<void()> then);
    /// The question asked when the selection moved off an edited file (one at a time).
    QPointer<QDialog> selection_question_;
    /// The shown video's information, from what its player knows so far.
    void show_video_info();
    void show_audio_info();
    /// After the shown SID tune: the next one in the file list, playing.
    void play_next_tune();
    void save_frame();
    /// Previews the archive entry `node` of the shown archive's tree below it (nullopt: nothing selected).
    void load_entry(std::optional<std::size_t> node, preview::ViewAs view = preview::ViewAs::Auto);
    std::string entry_name() const;
    void show_entry_progress();
    /// The Cancel button of a slow entry.
    void stop_entry();
    /// Extracts the shown archive's `paths` next to it, or (`choose`) into a folder asked for.
    void extract_entries(const std::vector<std::string>& paths, bool choose);
    static bool same(const std::optional<FileEntry>& a, const std::optional<FileEntry>& b);

    Services& services_;
    QPointer<QWidget> owner_;
    DockHost host_;
    PreviewPane* pane_ = nullptr;
    QVBoxLayout* layout_ = nullptr;
    QTimer settle_;
    bool enabled_ = false;
    bool docked_ = false;
    bool placed_ = false;
    bool exiting_ = false;
    bool loading_ = false;
    bool saving_ = false;
    std::filesystem::path play_when_shown_;  // the next tune: plays as soon as it shows
    QSize last_size_;
    QPoint last_pos_;

    std::optional<FileEntry> wanted_;
    std::optional<FileEntry> shown_;
    std::optional<preview::Kind> kind_;
    preview::ViewAs view_as_ = preview::ViewAs::Auto;  // the user's choice for view_as_path_
    std::filesystem::path view_as_path_;
    std::optional<std::size_t> entry_node_;  // the archive entry shown
    Generation generation_;
    JobHandle load_;
    JobHandle save_;
    JobHandle save_frame_;
    JobHandle save_text_;
    std::string loaded_text_;  // the shown text file's text as read (what a quick edit must find on disk)
    JobHandle more_;            // the next piece of a long text
    JobHandle entry_load_;      // the archive entry previewed below the archive's tree
    Generation entry_generation_;
    bool entry_loading_ = false;
    QTimer entry_progress_;                       // says how far a slow entry is
    std::shared_ptr<std::atomic<std::uint64_t>> entry_read_;  // what was read of the archive for it, counted by its job
    // held by the job that reads an entry: a stopped one ends before the next begins
    std::shared_ptr<std::timed_mutex> entry_turn_ = std::make_shared<std::timed_mutex>();
    JobHandle target_job_;      // "Extract to…": the folder checked (and made) off the UI thread
    std::uint64_t more_from_ = 0;  // where the file goes on after loaded_text_
    bool more_latin1_ = false;
    bool more_lossy_ = false;      // a piece had bytes that aren't UTF-8
    qsizetype more_drop_ = 0;      // the note at the end of the shown text, replaced by the next piece
    std::optional<std::uint64_t> held_piece_;  // a piece held for a test: its generation
    std::vector<std::filesystem::path> loads_;
};

}  // namespace fileem::ui
