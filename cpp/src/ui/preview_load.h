#pragma once
// Reading and decoding a file for the preview: what PreviewWindow's load jobs do, on their threads. It knows no window and
// no pane; a new kind of file gets its own function (and, when it is more than a few lines, a source file of its own, like
// preview_load_models.cpp).

#include <QByteArray>
#include <QImage>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "core/archive_tree.h"
#include "core/file_entry.h"
#include "core/model3mf.h"
#include "core/preview_text.h"
#include "img/info.h"
#include "img/sid.h"
#include "img/tracker.h"

namespace fileem::ui::preview_load {

/// What a load hands back: a picture, or the start of a text file; either may be missing.
struct Loaded {
    QImage image;
    QByteArray moving;     // a moving picture's file (`image` is its first frame)
    std::optional<preview::Text> text;
    img::info::Info info;  // pictures: the summary and the popup's rows
    QByteArray pdf;        // a PDF's bytes
    std::string why_not;   // a 3D model or document that can't be shown: why
    std::shared_ptr<const model3mf::Scene> scene;  // a 3D model for the graphics card's view
    std::string html;      // a Word, PowerPoint, Excel, Pages or Numbers document's rich text (its plain text is `text`)
    bool certificate = false;  // `html` is a certificate's details
    bool java = false;         // `text` is a compiled class as Java source
    std::unique_ptr<tracker::Module> module;  // a tracker module, parsed; why_not says why not
    std::unique_ptr<sid::Tune> tune;          // a C64 SID tune, parsed; why_not says why not
    std::shared_ptr<const archive_tree::Tree> archive;  // an archive's folders and files (its text is `text`)
};

/// What to load. Copied into the job: it reads nothing of the window.
struct Request {
    FileEntry entry;
    preview::Kind kind = preview::Kind::Other;
    preview::ViewAs view = preview::ViewAs::Auto;
    bool gpu = false;  // whether a 3D model can be drawn by the graphics card
    int side = 0;      // the most pixels of a picture's side
};

/// How `e` is shown: by its name, or as `view` when that was chosen.
preview::Kind kind_for(const FileEntry& e, preview::ViewAs view);
bool is_picture(preview::Kind kind);
/// Reads the file. What it can't show has a `why_not` or nothing at all; throws when the file can't be read.
Loaded load(const Request& r, const std::stop_token& stop);

/// A file inside an archive, read for the preview below the archive's tree.
struct EntryLoaded {
    QImage image;
    std::optional<std::string> text;
    std::string message;  // when neither: why it shows no content
    bool offer = false;   // it can still be shown as text or raw
};

/// The most of an archive entry read to preview it.
inline constexpr std::size_t kMaxEntryBytes = 32u * 1024 * 1024;
/// A picture in an archive is shown at most this many pixels wide or high.
inline constexpr int kEntryPictureSide = 2048;
/// The same for the preview picture a document or model carries.
inline constexpr int kOwnPictureSide = 4096;
/// Shows the bytes of the entry `entry` of `archive`, as `view`.
EntryLoaded load_entry(const std::filesystem::path& archive, const std::string& entry, std::span<const std::uint8_t> data,
                       preview::ViewAs view, const std::stop_token& stop);

/// "A Word document", "A Pages document", ...
std::string office_name(const std::string& extension);
/// The memory that counts as free for a PDF or an Outlook message (0: what the system says).
void set_free_memory_for_tests(std::uint64_t bytes);

// ---- for the source files that load ----
std::optional<QByteArray> read_whole(const std::filesystem::path& path, std::size_t limit, const std::stop_token& stop);
/// A 3MF, STL or OBJ file (preview_load_models.cpp).
void load_model(const Request& r, const std::stop_token& stop, Loaded& out);

}  // namespace fileem::ui::preview_load
