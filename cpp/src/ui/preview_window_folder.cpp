// PreviewWindow: what a folder holds (core/folder_summary), counted in a job and shown as it goes.
#include "ui/preview_window.h"

#include <QPointer>
#include <string>
#include <utility>

#include "core/folder_summary.h"
#include "ui/hang_log.h"
#include "ui/preview_pane.h"
#include "ui/qt_text.h"

namespace fileem::ui {

void PreviewWindow::summarise_folder(const FileEntry& folder, std::uint64_t gen) {
    const std::string name = folder.name();
    pane_->show_message(qstr(name + "\nFolder"));
    const auto show = [self = QPointer<PreviewWindow>(this), gen, name](const folder_summary::Summary& s) {
        if (self && self->generation_.is_current(gen)) {
            self->pane_->show_message(qstr(folder_summary::to_text(name, s)));
        }
    };
    load_ = services_.jobs.io(
        [path = folder.path(), show, ui = services_.jobs.dispatcher()](std::stop_token stop) {
            return folder_summary::summarise(path, stop, [&](const folder_summary::Summary& so_far) {
                if (!stop.stop_requested()) {
                    ui->post([show, so_far] { show(so_far); });
                }
            });
        },
        [show](const folder_summary::Summary& s) { show(s); },
        [this, gen, folder](const std::string& error) {
            if (generation_.is_current(gen)) {
                show_info(folder, "Cannot read this folder: " + error);
            }
        });
}

}  // namespace fileem::ui
