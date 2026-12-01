#include "ui/mac_keys.h"

#include <QKeyEvent>
#include <atomic>

#include "core/os.h"

namespace fileem::ui::mac_keys {

namespace {
std::atomic<int> g_forced{-1};  // -1: the OS decides
}  // namespace

bool on() {
    const int forced = g_forced.load();
    return forced >= 0 ? forced == 1 : os::is_mac();
}

void set_for_tests(std::optional<bool> enabled) {
    g_forced = enabled ? (*enabled ? 1 : 0) : -1;
}

bool is_explorer_ctrl(const QKeyEvent& event) {
    const auto mods = event.modifiers();
    if (!on() || !(mods & Qt::MetaModifier) || (mods & (Qt::ControlModifier | Qt::AltModifier))) {
        return false;
    }
    switch (event.key()) {
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_PageUp:
        case Qt::Key_PageDown:
        case Qt::Key_Home:
        case Qt::Key_End:
        case Qt::Key_Space:
            return true;
        default:
            return false;
    }
}

Qt::KeyboardModifiers as_explorer(Qt::KeyboardModifiers mods) {
    return (mods & ~Qt::KeyboardModifiers(Qt::MetaModifier)) | Qt::ControlModifier;
}

}  // namespace fileem::ui::mac_keys
