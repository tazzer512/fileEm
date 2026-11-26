#pragma once
// Drag and drop between the lists, the trees and other applications (port of ui/Dnd). Files travel
// as `text/uri-list` (what every file manager and the other applications read). Which drops are
// allowed is core/dnd.h's `can_drop`; here is the part that knows Qt: reading and building the
// mime data, accepting a drag (`accept`, separate from the check `can_drop`), and starting a drag
// of our own, whose end is reported by a DragGesture.

#include <QDrag>
#include <QDropEvent>
#include <QMimeData>
#include <QObject>
#include <QPixmap>
#include <filesystem>
#include <functional>
#include <vector>

namespace fileem::ui {

/// One drag that started in this application. The drop event arrives while the drag's own event
/// loop still runs (it holds the mouse grab on Linux), so the question a drop asks must wait until
/// the source reports the end: `finish()`, called when `QDrag::exec` returned.
class DragGesture : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;
    /// The drag is over (once; later calls do nothing).
    void finish();
    bool finished() const { return finished_; }

signals:
    void done();

private:
    bool finished_ = false;
};

namespace drag {

/// The mime data of a drag of these paths (file URLs).
QMimeData* make_mime(const std::vector<std::filesystem::path>& paths);
/// The local files a drag carries (empty without any).
std::vector<std::filesystem::path> files(const QMimeData* mime);
/// Whether the dragged files may be dropped into `target` (core/dnd.h on the mime data).
bool can_drop(const QMimeData* mime, const std::filesystem::path& target);
/// Accepts the drag over `target` when that makes sense; returns whether it was accepted. Drags of
/// ours are accepted as Move (confirmed afterwards, with Copy as the alternative); drags from other
/// applications as Copy all the same: telling them "moved" could let them delete the originals
/// before our own move has copied them.
bool accept(QDropEvent* event, const std::filesystem::path& target);
/// The drag that started here and has not ended, or null (also for drags from other applications).
DragGesture* current();
/// What a drag carries: the path and whether it is a folder (known by the caller from its listing; the drag
/// never asks the file system, which may hang on a dead mount).
struct Item {
    std::filesystem::path path;
    bool directory = false;
};
/// The picture dragged along: the names of the first items, faded.
QPixmap image(const std::vector<Item>& items);
/// Replaces what runs a drag (`QDrag::exec`, the platform's own drag loop) with `executor`, which gets the
/// drag and delivers its drop events itself. For tests: the offscreen platform has no drag support, and a
/// test never drags to another program. Null restores the real thing.
using Executor = std::function<void(QDrag*)>;
void set_executor(Executor executor);
/// Runs a drag of `paths` from `source` (returns when it ended), then reports its end. Does
/// nothing without paths or while another drag runs.
void start(QWidget* source, const std::vector<Item>& items);

}  // namespace drag
}  // namespace fileem::ui
