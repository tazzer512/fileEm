#pragma once
// The toolbar's icons in the system's icon theme: the freedesktop "-symbolic" icon that stands for each toolbar icon
// (ui/mdi names). The macOS theme draws these from the WhiteSur icon theme when it is installed (ui/system_icons),
// recoloured in the toolbar's colour, so the toolbar looks like the rest of a macOS-styled desktop. Toolkit-free.

#include <string_view>

namespace fileem::toolbar_icons {

/// The symbolic icon name for a toolbar icon ("mdi2a-arrow-left" -> "go-previous-symbolic"); empty when there is none.
std::string_view symbolic(std::string_view mdi_name);

/// The icon theme the macOS theme looks in first; the system's own theme comes after it.
inline constexpr std::string_view kMacTheme = "WhiteSur";

}  // namespace fileem::toolbar_icons
