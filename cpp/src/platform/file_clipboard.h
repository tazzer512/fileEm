#pragma once
// The file clipboard (port of ops/FileClipboard) over a ClipboardBackend: the OS clipboard through
// Qt (QtClipboard), or MemoryClipboard for tests and headless runs.

#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "platform/clipboard.h"

namespace fileem::platform {

class ClipboardBackend {
public:
    virtual ~ClipboardBackend() = default;
    /// Replaces the clipboard's content with exactly these formats.
    virtual void set(const clipboard::Formats& formats) = 0;
    /// The formats the clipboard offers that we know (see clipboard.h).
    virtual clipboard::Formats get() = 0;
    virtual void clear() = 0;
};

/// A clipboard inside the process (tests; it never touches the system clipboard).
class MemoryClipboard final : public ClipboardBackend {
public:
    void set(const clipboard::Formats& formats) override;
    clipboard::Formats get() override;
    void clear() override;

private:
    std::mutex mutex_;
    clipboard::Formats formats_;
};

/// The system clipboard through QClipboard (needs a QGuiApplication; use it on the GUI thread).
std::unique_ptr<ClipboardBackend> make_qt_clipboard();

class FileClipboard {
public:
    explicit FileClipboard(ClipboardBackend& backend, Os os = current_os()) : backend_(backend), os_(os) {}

    /// Puts the files (and their paths as text) on the clipboard; `cut` says a paste moves them.
    void put(const std::vector<std::filesystem::path>& paths, bool cut);
    /// Plain text ("Copy path"); replaces the files.
    void put_text(const std::string& text);
    bool has_files();
    /// The files on the clipboard, whoever put them there; empty when there are none.
    std::vector<std::filesystem::path> files();
    /// The files with their cut flag as the format says it (another file manager's cut included).
    std::optional<clipboard::ClipFiles> read();
    /// True when the clipboard still holds exactly the files we cut (a paste then moves them).
    bool is_cut();
    /// After a cut was pasted: nothing is left to paste.
    void clear_after_move();

private:
    ClipboardBackend& backend_;
    Os os_;
    std::vector<std::filesystem::path> cut_files_;
};

}  // namespace fileem::platform
