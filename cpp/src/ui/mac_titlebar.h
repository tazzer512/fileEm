#pragma once
// The macOS theme's title bar on Linux: traffic-light buttons (close, minimize, zoom) on the left, the title in the
// middle, rounded top corners and a soft shadow. Wayland leaves the title bar to the app; fileEm's decoration plugin
// (ui/wayland_decoration) draws it with this while the macOS theme is on and Qt's Adwaita one otherwise. On X11 and
// macOS the window manager draws the title bar. The layout and the drawing are here, without Wayland, so they are tested
// on the offscreen platform.

#include <QColor>
#include <QFont>
#include <QPointF>
#include <QRectF>
#include <QString>

class QPainter;

namespace fileem::ui::mac_titlebar {

/// The application property (on qApp) that says which title bar the decoration draws: kMac while the macOS theme is
/// on (ui/themes sets it), anything else for Qt's Adwaita one.
inline constexpr char kProperty[] = "fileem-titlebar";
inline constexpr char kMac[] = "macos";

/// Whether the application asks for the macOS title bar now.
bool wanted();

enum class Button { None, Close, Minimize, Zoom };

/// The buttons' circles: 12 px, 8 px apart, the first 12 px from the frame's left edge, centred in the bar.
inline constexpr qreal kButtonSize = 12;
inline constexpr qreal kButtonGap = 8;
inline constexpr qreal kButtonInset = 12;
/// The top corners' radius.
inline constexpr qreal kCornerRadius = 10;

/// A button's circle in the title bar `bar` (in surface coordinates).
QRectF button_rect(const QRectF& bar, Button b);
/// The button under `pos`: its circle and 3 px around it (the gaps between the circles count for neither); None
/// elsewhere.
Button button_at(const QRectF& bar, QPointF pos);
/// The area of the three buttons together: hovering it shows the symbols on all three, as on macOS.
QRectF buttons_area(const QRectF& bar);

/// What the title bar shows.
struct Look {
    QString title;
    QFont font;
    bool active = true;        // the window has the focus: coloured buttons, else grey
    bool dark = false;         // dark mode: the theme's palette decides
    bool hovered = false;      // the pointer is over the buttons: they show their symbols
    Button pressed = Button::None;
    bool rounded = true;       // false while maximized or tiled: square corners, no shadow
    QColor background;         // the bar (the theme's window colour)
    QColor text;               // the title
    QColor border;             // the line around the window
};

/// A button's fill colour (macOS's: red, yellow, green; grey without the focus unless hovered).
QColor button_color(Button b, const Look& look);

/// Draws the frame `frame` (the window with its title bar, in surface coordinates, shadow outside it) with a title bar
/// `title_height` pixels high: the shadow in `shadow` pixels around it (when rounded), the bar, the buttons, the title
/// and the border line.
void paint(QPainter& p, const QRectF& frame, qreal title_height, qreal shadow, const Look& look);

}  // namespace fileem::ui::mac_titlebar
