#include "core/toolbar_icons.h"

#include <array>
#include <utility>

namespace fileem::toolbar_icons {

namespace {
// The toolbar's buttons (ui/main_window build_toolbar, update_bookmark_button), each with the freedesktop name the
// WhiteSur theme (and most others) has a symbolic icon for.
constexpr std::array<std::pair<std::string_view, std::string_view>, 22> kSymbolic{{
    {"mdi2a-arrow-left", "go-previous-symbolic"},
    {"mdi2a-arrow-right", "go-next-symbolic"},
    {"mdi2a-arrow-up", "go-up-symbolic"},
    {"mdi2r-refresh", "view-refresh-symbolic"},
    {"mdi2f-folder-plus", "folder-new-symbolic"},
    {"mdi2c-content-cut", "edit-cut-symbolic"},
    {"mdi2c-content-copy", "edit-copy-symbolic"},
    {"mdi2c-content-paste", "edit-paste-symbolic"},
    {"mdi2r-rename-box", "document-edit-symbolic"},
    {"mdi2d-delete", "user-trash-symbolic"},
    {"mdi2i-information-outline", "document-properties-symbolic"},
    {"mdi2t-tab-plus", "tab-new-symbolic"},
    {"mdi2b-bookmark-outline", "non-starred-symbolic"},
    {"mdi2b-bookmark", "starred-symbolic"},
    {"mdi2v-view-grid-outline", "view-grid-symbolic"},
    {"mdi2f-file-eye-outline", "view-reveal-symbolic"},
    {"mdi2e-eye", "view-conceal-symbolic"},
    {"mdi2v-view-split-vertical", "view-dual-symbolic"},
    {"mdi2t-tools", "preferences-other-symbolic"},
    {"mdi2p-palette-outline", "preferences-desktop-appearance-symbolic"},
    {"mdi2t-theme-light-dark", "weather-clear-night-symbolic"},
    {"mdi2i-information-variant", "help-about-symbolic"},
}};
}  // namespace

std::string_view symbolic(std::string_view mdi_name) {
    for (const auto& [mdi, name] : kSymbolic) {
        if (mdi == mdi_name) {
            return name;
        }
    }
    return {};
}

}  // namespace fileem::toolbar_icons
