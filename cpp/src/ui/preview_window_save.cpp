// PreviewWindow: saving a turned picture, an edited text and a video's frame.
#include "ui/preview_window.h"

#include <QBuffer>
#include <QByteArray>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "core/docx.h"
#include "core/file_types.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "core/iwork.h"
#include "core/model3mf.h"
#include "core/outlook_msg.h"
#include "core/preview_lines.h"
#include "core/syntax.h"
#include "core/text.h"
#include "img/decode.h"
#include "img/info.h"
#include "img/qt_rotate.h"
#include "ops/archive_formats.h"
#include "ops/io_error.h"
#include "ops/rewrite.h"
#include "ops/zip_entries.h"
#include "ui/dialogs.h"
#include "ui/preview_load.h"
#include "ui/qt_text.h"
#include "ui/video_view.h"

namespace fileem::ui {

namespace fs = std::filesystem;

using preview_load::read_whole;

// ---- saving a turned picture ----

void PreviewWindow::save_rotation(int quarters) {
    if (!shown_ || saving_ || quarters % 4 == 0) {
        return;
    }
    const fs::path path = shown_->path();
    saving_ = true;
    pane_->set_saving(true);
    // the job copies what it needs; the file is replaced in one step (temp file + rename), or not at all
    save_ = services_.jobs.io(
        [path, quarters](std::stop_token) {
            const std::vector<std::uint8_t> bytes = img::rotated_file(path, quarters);
            ops::rewrite_file(path, bytes);
            return true;
        },
        [this, path](bool) {
            saving_ = false;
            pane_->set_saving(false);
            if (shown_ && shown_->path() == path) {
                pane_->accept_rotation();  // the file now is what shows (the folder's refresh reloads it too)
            }
        },
        [this, path](const std::string& error) {
            saving_ = false;
            pane_->set_saving(false);
            dialogs::error(pane_->window(), "Save", "Could not save " + fs_util::to_utf8(path.filename()) + ":\n" + error);
        });
}

// ---- the quick edit of a text file ----

void PreviewWindow::save_text(const QString& edited) {
    if (!shown_ || kind_ != preview::Kind::Text || !pane_->editing()) {
        return;
    }
    const fs::path path = shown_->path();
    const std::string loaded = loaded_text_;
    const std::string text = edited.toStdString();
    pane_->set_saving_text(true);
    // the job copies what it needs; the file is checked against what was opened, then replaced in one step
    // (temp sibling, flushed, renamed) or not at all
    save_text_ = services_.jobs.io(
        [path, loaded, text](std::stop_token stop) {
            // a file that grew past what the preview reads has changed: twice the limit is enough to tell
            const auto file = read_whole(path, 2 * preview::MAX_WHOLE_TEXT_BYTES, stop);
            if (!file) {
                throw std::runtime_error("The file changed since it was opened. Open it again to see the new version.");
            }
            const auto on_disk = std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                           static_cast<std::size_t>(file->size()));
            const std::vector<std::uint8_t> bytes = preview::encode_edit(on_disk, loaded, text);
            ops::rewrite_file(path, bytes);
            return preview::decode(bytes, false);  // what the file reads as now
        },
        [this, path](std::string saved) {
            pane_->set_saving_text(false);
            if (shown_ && shown_->path() == path && pane_->editing()) {
                loaded_text_ = saved;
                pane_->finish_edit(qstr(saved));
            }
        },
        [this, path](const std::string& error) {
            pane_->set_saving_text(false);  // still editing: nothing is lost
            dialogs::error(pane_->window(), "Save", "Could not save " + fs_util::to_utf8(path.filename()) + ":\n" + error);
        });
}

QDialog* PreviewWindow::ask_discard(std::function<void()> then) {
    const std::string name = shown_ ? shown_->name() : std::string("the file");
    return dialogs::confirm(pane_->window(), "Unsaved changes",
                     "Your changes to " + name + " in the preview are not saved.\n\nDiscard them?", "Discard",
                     [self = QPointer<PreviewWindow>(this), then = std::move(then)] {
                         if (self) {
                             self->pane_->discard_edit();
                             then();
                         }
                     });
}

// ---- saving a video's frame ----

void PreviewWindow::save_frame() {
    VideoView* video = pane_->video();
    const QImage frame = video->current_frame();
    if (!shown_ || kind_ != preview::Kind::Video || frame.isNull() || video->playing()) {
        return;
    }
    const fs::path video_path = shown_->path();
    const fs::path dir = video_path.parent_path();
    // "holiday.mp4" paused at 1:05 -> "holiday frame 1-05.png" (no colon: Windows refuses it), "(2)" when taken
    std::string when = img::info::clock(video->position());
    std::replace(when.begin(), when.end(), ':', '-');
    const std::string name = fs_util::to_utf8(shown_->path().stem()) + " frame " + when + ".png";
    video->set_saving(true);
    // the job copies the frame (QImage is shared, read only) and encodes it there; PNG keeps every pixel
    save_frame_ = services_.jobs.io(
        [frame, dir, name](std::stop_token) {
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            if (!frame.save(&buffer, "PNG")) {
                throw ops::IoError("The frame could not be encoded");
            }
            const auto* data = reinterpret_cast<const std::uint8_t*>(png.constData());
            return ops::write_new_file(dir, name, std::span<const std::uint8_t>(data, static_cast<std::size_t>(png.size())));
        },
        [this, video_path](const fs::path& saved) {
            pane_->video()->set_saving(false);
            if (shown_ && shown_->path() == video_path) {
                pane_->video()->show_note(qstr("Saved as " + fs_util::to_utf8(saved.filename())));
            }
        },
        [this, name](const std::string& error) {
            pane_->video()->set_saving(false);
            dialogs::error(pane_->window(), "Save frame", "Could not save " + name + ":\n" + error);
        });
}

}  // namespace fileem::ui
