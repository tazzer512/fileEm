#pragma once
// How a tab shows its files (port of ViewMode): Explorer's eight views in Explorer's order, with the
// arithmetic of item sizes. Sizes are "steps": each whole step scales the view's own icon size by 1.25,
// clamped to 16-320 px; the size slider maps its two halves onto the range below and above the view's own
// size. The per-view steps of a tab are saved in the session as "large-icons:2,tiles:-0.5" (the Java
// format). Toolkit-free.

#include <array>
#include <map>
#include <string>
#include <string_view>

namespace fileem::view {

enum class Mode { ExtraLargeIcons, LargeIcons, MediumIcons, SmallIcons, List, Details, Tiles, Content };

inline constexpr int kModeCount = 8;
inline constexpr std::array<Mode, kModeCount> kAll = {Mode::ExtraLargeIcons, Mode::LargeIcons, Mode::MediumIcons,
                                                      Mode::SmallIcons,      Mode::List,       Mode::Details,
                                                      Mode::Tiles,           Mode::Content};

struct Info {
    const char* id;     // "xl-icons": the session's name
    const char* label;  // "Extra large icons"
    const char* icon;   // the Java icon literal ("mdi2v-view-agenda-outline"), the name drawn icons answer to
    int icon_size;      // the view's own icon size in px
};

const Info& info(Mode m);
inline int index(Mode m) {
    return static_cast<int>(m);
}

/// Icons at least this big show image thumbnails instead of a file type icon.
inline constexpr int kThumbnailMin = 48;
/// Item sizes are bounded so the smallest icons stay legible and the biggest fit a window.
inline constexpr int kMinIcon = 16;
inline constexpr int kMaxIcon = 320;
/// Each + / - step scales the icons by this factor.
inline constexpr double kSizeStep = 1.25;

/// List fills columns top to bottom and scrolls sideways; the other grid views fill rows.
bool flows_in_columns(Mode m);
/// Big icon views put the name under the icon; the others put text beside it.
bool text_below_icon(Mode m);
/// Views whose items can be made bigger or smaller: the icon views and Tiles.
bool resizable(Mode m);

/// The icon size after `steps` size steps (0: the view's own size), clamped to the limits.
int icon_size(Mode m, double steps);
/// The fewest steps allowed (negative, or 0 when the view is already at the smallest size).
double min_steps(Mode m);
double max_steps(Mode m);
double clamp_steps(Mode m, double steps);
/// Whether one more step in `direction` (+1 bigger, -1 smaller) changes anything.
bool can_resize(Mode m, double steps, int direction);
/// Size slider position (-1 ... 1, 0 in the middle is the view's own size) to size steps: each half covers the
/// range to its limit, so the middle always means the default size.
double steps_for_slider(Mode m, double position);
double slider_for_steps(Mode m, double steps);

/// The mode with `id`, or Details for unknown or missing ids.
Mode by_id(std::string_view id);
/// The next mode in Explorer's order, toward Content (+1) or Extra large icons (-1); stops at the ends.
Mode step(Mode m, int direction);

/// A tab's item sizes: steps per view, a view at its own size has none.
class SizeSteps {
public:
    double get(Mode m) const;
    /// Stores the steps (clamped); (nearly) 0 forgets the view.
    void set(Mode m, double steps);
    bool empty() const { return steps_.empty(); }
    /// "large-icons:2,tiles:-0.5": views in the order above, three decimals without trailing zeros.
    std::string state() const;
    /// Reads `state()` back; unknown views, views that cannot be sized and garbage are skipped, sizes
    /// beyond the limits are clamped.
    static SizeSteps restore(std::string_view state);

private:
    std::map<int, double> steps_;  // by index(Mode)
};

}  // namespace fileem::view
