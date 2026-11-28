#pragma once
// The look of the app (port of ui/Theme), toolkit-free: the five theme families, each in a light and a dark mode.
// A family other than Classic is a shape sheet (a Qt style sheet template, `themes/<id>.qss`) whose colours are
// `@token`s, and a colour sheet per mode (`themes/<id>-light.colors`, `-dark.colors`: `token: colour` lines) that
// defines them. Classic adds no sheets: it follows the system's palette. The colours are the Java themes' (the Rust
// port's `theme.rs` tables). Everything here works on text, so it is tested without Qt.

#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace fileem::theme {

enum class Family { Classic, Windows, MacOs, Adwaita, Aurora };

inline constexpr std::array<Family, 5> kFamilies{Family::Classic, Family::Windows, Family::MacOs, Family::Adwaita,
                                                 Family::Aurora};

/// The session's `theme.name` ("classic", "windows", "macos", "adwaita", "aurora"), shared with the Java app.
std::string_view id(Family f);
/// The menu label ("Windows 11", "Adwaita (GNOME)" ...).
std::string_view label(Family f);
/// The family with `id`; Classic for an unknown or missing one.
Family by_id(std::string_view id);

/// The style sheets a family adds in a mode, shapes first: none for Classic, else "<id>.qss" and "<id>-<mode>.colors".
std::vector<std::string> sheets(Family f, bool dark);

/// A colour as red, green, blue (0-255) and alpha (0-1).
struct Rgba {
    int r = 0;
    int g = 0;
    int b = 0;
    double a = 1.0;
    bool operator==(const Rgba&) const = default;
};

/// "#rgb", "#rrggbb", "rgb(r, g, b)" or "rgba(r, g, b, a)"; nullopt for anything else.
std::optional<Rgba> parse_color(std::string_view text);

/// A colour sheet's tokens: `name: value;` per line (a trailing ';' is optional), `/* ... */` and `//` comments and
/// blank lines skipped. `errors` gets a line for each line that is neither (and for a value that is not a colour).
std::map<std::string, std::string> parse_colors(std::string_view text, std::vector<std::string>* errors = nullptr);

/// The `@token`s a shape sheet uses (letters, digits and '-').
std::set<std::string> tokens_used(std::string_view sheet);

/// The shape sheet with each `@token` replaced by its colour; `missing` gets the tokens `colors` lacks (left as they
/// were, which Qt then refuses with a parse warning).
std::string fill(std::string_view sheet, const std::map<std::string, std::string>& colors,
                 std::set<std::string>* missing = nullptr);

/// `top` drawn over the opaque colour `under`.
Rgba over(const Rgba& top, const Rgba& under);
/// The WCAG contrast ratio of two opaque colours (1 to 21).
double contrast(const Rgba& a, const Rgba& b);

/// Where text is drawn on what, as (text token, background token): the pairs the contrast check covers. Every colour
/// sheet defines these tokens.
const std::vector<std::pair<std::string, std::string>>& text_pairs();

/// The text_pairs() of a colour sheet whose contrast is below `min`, as "text on base: 3.9" (a missing token counts
/// as a failure). Translucent colours are drawn over the window colour, that over white or black for the mode.
std::vector<std::string> low_contrast(const std::map<std::string, std::string>& colors, bool dark, double min);

}  // namespace fileem::theme
