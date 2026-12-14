// fileEm's title bar on Wayland (Linux): a Qt Wayland decoration plugin, built into the executable as a static plugin
// (Q_IMPORT_PLUGIN in ui/app_setup) and chosen with QT_WAYLAND_DECORATION=fileem (ui/app_setup). GNOME draws no title
// bars for Wayland apps, so Qt draws them itself. While the macOS theme is on (the qApp property of ui/mac_titlebar) it
// draws macOS's (ui/mac_titlebar); with any other theme it hands everything to Qt's own Adwaita decoration, which it
// keeps inside, so the theme can change while the windows are open. Both have the same margins, so changing the theme
// never resizes a window. Built only when Qt's WaylandClient (with its private headers) is there.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QGuiApplication>
#include <QPainter>
#include <QPalette>
#include <QStyleHints>
#include <QtWaylandClient/private/qwaylandabstractdecoration_p.h>
#include <QtWaylandClient/private/qwaylanddecorationfactory_p.h>
#include <QtWaylandClient/private/qwaylanddecorationplugin_p.h>
#include <QtWaylandClient/private/qwaylandshellsurface_p.h>
#include <QtWaylandClient/private/qwaylandwindow_p.h>
#include <qpa/qwindowsysteminterface.h>

#include "ui/mac_titlebar.h"

namespace fileem::ui {

namespace {

namespace mt = mac_titlebar;
using QtWaylandClient::QWaylandAbstractDecoration;
using QtWaylandClient::QWaylandInputDevice;
using QtWaylandClient::QWaylandWindow;

// Adwaita's sizes (Qt's plugin): used only when that plugin is missing, so the margins are the same either way.
constexpr int kShadow = 10;
constexpr int kBorder = 1;
constexpr int kTitle = 38;

class FileemDecoration final : public QWaylandAbstractDecoration {
public:
    FileemDecoration() { qApp->installEventFilter(this); }

    QMargins margins(MarginsType type = Full) const override {
        if (QWaylandAbstractDecoration* a = adwaita()) {
            return a->margins(type);
        }
        if (waylandWindow()->windowStates() & Qt::WindowMaximized) {
            return {0, type == ShadowsOnly ? 0 : kTitle, 0, 0};
        }
        const int side = type == ShadowsOnly ? kShadow : type == ShadowsExcluded ? kBorder : kShadow + kBorder;
        const int top = type == ShadowsOnly ? kShadow : type == ShadowsExcluded ? kTitle + kBorder
                                                                                : kTitle + kBorder + kShadow;
        return {side, top, side, side};
    }

    bool handleMouse(QWaylandInputDevice* device, const QPointF& local, const QPointF& global, Qt::MouseButtons b,
                     Qt::KeyboardModifiers mods) override {
        if (!mt::wanted()) {
            QWaylandAbstractDecoration* a = adwaita();
            return a != nullptr && a->handleMouse(device, local, global, b, mods);
        }
        handle_mac_mouse(device, local, b);
        setMouseButtons(b);
        return false;
    }

    bool handleTouch(QWaylandInputDevice* device, const QPointF& local, const QPointF& global, QEventPoint::State state,
                     Qt::KeyboardModifiers mods) override {
        if (!mt::wanted()) {
            QWaylandAbstractDecoration* a = adwaita();
            return a != nullptr && a->handleTouch(device, local, global, state, mods);
        }
        if (state != QEventPoint::Pressed) {
            return false;
        }
        const mt::Button hit = mt::button_at(bar(), local);
        if (hit != mt::Button::None) {
            press(hit);
            return true;
        }
        if (bar().contains(local)) {
            waylandWindow()->shellSurface()->move(device);
            return true;
        }
        return false;
    }

protected:
    void paint(QPaintDevice* device) override {
        if (!mt::wanted()) {
            if (QWaylandAbstractDecoration* a = adwaita()) {
                a->update();  // its own repaint requests mark this decoration dirty, not itself
                QPainter p(device);
                p.drawImage(QPointF(0, 0), a->contentImage());
            }
            return;
        }
        const QWaylandWindow* w = waylandWindow();
        const QPalette pal = QGuiApplication::palette();
        mt::Look look;
        look.title = w->windowTitle();
        look.font = QGuiApplication::font();
        look.active = (w->windowStates() & Qt::WindowActive) != 0;
        look.background = pal.color(QPalette::Window);
        look.dark = look.background.lightness() < 128;
        look.text = pal.color(QPalette::WindowText);
        look.border = pal.color(QPalette::Mid);
        look.hovered = hovered_;
        look.pressed = pressed_;
        look.rounded = !(w->windowStates() & Qt::WindowMaximized) &&
                       w->toplevelWindowTilingStates() == QWaylandWindow::WindowNoState;
        QPainter p(device);
        const QMargins shadow = margins(ShadowsOnly);
        mt::paint(p, frame(), margins().top() - shadow.top(), shadow.left(), look);
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        // the theme changed (the property, the palette): draw the other title bar, or the same one in other colours
        if (watched == qApp && waylandWindow() != nullptr &&
            (event->type() == QEvent::DynamicPropertyChange || event->type() == QEvent::ApplicationPaletteChange)) {
            repaint();
        }
        return false;
    }

private:
    /// Qt's Adwaita decoration, drawing for this window while the macOS theme is off; null without that plugin.
    QWaylandAbstractDecoration* adwaita() const {
        if (adwaita_ == nullptr && !adwaita_missing_ && waylandWindow() != nullptr) {
            if (QtWaylandClient::QWaylandDecorationFactory::keys().contains(QStringLiteral("adwaita"))) {
                adwaita_ = QtWaylandClient::QWaylandDecorationFactory::create(QStringLiteral("adwaita"), {});
            }
            if (adwaita_ == nullptr) {
                adwaita_missing_ = true;
                return nullptr;
            }
            adwaita_->setParent(const_cast<FileemDecoration*>(this));
            adwaita_->setWaylandWindow(waylandWindow());
        }
        return adwaita_;
    }

    /// The window and its title bar, without the shadow, in surface coordinates.
    QRectF frame() const { return waylandWindow()->windowContentGeometry(); }

    QRectF bar() const {
        const QRectF f = frame();
        return {f.left(), f.top(), f.width(), static_cast<qreal>(margins().top() - margins(ShadowsOnly).top())};
    }

    void repaint() {
        update();
        waylandWindow()->window()->requestUpdate();
    }

    /// The edges `local` resizes: the shadow around the frame and its border line, none inside.
    Qt::Edges edges_at(QPointF local) const {
        const QRectF f = frame();
        const qreal grip = kBorder;
        Qt::Edges e;
        if (local.x() < f.left() + grip) {
            e |= Qt::LeftEdge;
        }
        if (local.x() > f.right() - grip) {
            e |= Qt::RightEdge;
        }
        if (local.y() < f.top() + grip) {
            e |= Qt::TopEdge;
        }
        if (local.y() > f.bottom() - grip) {
            e |= Qt::BottomEdge;
        }
        return e;
    }

    static Qt::CursorShape cursor_for(Qt::Edges e) {
        if (e == (Qt::TopEdge | Qt::LeftEdge) || e == (Qt::BottomEdge | Qt::RightEdge)) {
            return Qt::SizeFDiagCursor;
        }
        if (e == (Qt::TopEdge | Qt::RightEdge) || e == (Qt::BottomEdge | Qt::LeftEdge)) {
            return Qt::SizeBDiagCursor;
        }
        return (e & (Qt::LeftEdge | Qt::RightEdge)) ? Qt::SizeHorCursor : Qt::SizeVerCursor;
    }

    void set_hover(bool hovered) {
        if (hovered != hovered_) {
            hovered_ = hovered;
            repaint();
        }
    }

    void press(mt::Button b) {
        switch (b) {
            case mt::Button::Close:
                QWindowSystemInterface::handleCloseEvent(window());
                break;
            case mt::Button::Minimize:
                window()->setWindowState(Qt::WindowMinimized);
                break;
            case mt::Button::Zoom:
                window()->setWindowStates(window()->windowStates() ^ Qt::WindowMaximized);
                break;
            case mt::Button::None:
                break;
        }
    }

    void handle_mac_mouse(QWaylandInputDevice* device, const QPointF& local, Qt::MouseButtons b) {
        const bool maximized = (waylandWindow()->windowStates() & Qt::WindowMaximized) != 0;
        const Qt::Edges edges = maximized ? Qt::Edges() : edges_at(local);
        const QRectF title = bar();
        if (edges != Qt::Edges()) {
            set_hover(false);
#if QT_CONFIG(cursor)
            waylandWindow()->setMouseCursor(device, cursor_for(edges));
#endif
            startResize(device, edges, b);
        } else if (title.contains(local)) {
#if QT_CONFIG(cursor)
            waylandWindow()->restoreMouseCursor(device);
#endif
            const mt::Button hit = mt::button_at(title, local);
            set_hover(mt::buttons_area(title).contains(local));
            if (hit != mt::Button::None) {
                if (isLeftClicked(b)) {
                    pressed_ = hit;
                    repaint();
                } else if (isLeftReleased(b)) {
                    if (pressed_ == hit) {
                        press(hit);
                    }
                    pressed_ = mt::Button::None;
                    repaint();
                }
                return;
            }
            if (isRightClicked(b)) {
                waylandWindow()->shellSurface()->showWindowMenu(device);
            } else if (isLeftClicked(b) && double_click(local)) {
                window()->setWindowStates(window()->windowStates() ^ Qt::WindowMaximized);
            } else {
                startMove(device, b);
            }
        } else {
            set_hover(false);
#if QT_CONFIG(cursor)
            waylandWindow()->restoreMouseCursor(device);
#endif
        }
        if (isLeftReleased(b) && pressed_ != mt::Button::None) {
            pressed_ = mt::Button::None;
            repaint();
        }
    }

    /// A second left click on the bar soon after the first, near it (a third starts over).
    bool double_click(QPointF local) {
        const bool twice = last_click_.isValid() &&
                           last_click_.elapsed() <= QGuiApplication::styleHints()->mouseDoubleClickInterval() &&
                           (local - last_click_pos_).manhattanLength() <= 10;
        if (twice) {
            last_click_.invalidate();
        } else {
            last_click_.start();
        }
        last_click_pos_ = local;
        return twice;
    }

    mutable QWaylandAbstractDecoration* adwaita_ = nullptr;
    mutable bool adwaita_missing_ = false;
    bool hovered_ = false;
    mt::Button pressed_ = mt::Button::None;
    QElapsedTimer last_click_;
    QPointF last_click_pos_;
};

}  // namespace

class FileemDecorationPlugin final : public QtWaylandClient::QWaylandDecorationPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QWaylandDecorationFactoryInterface_iid FILE "wayland_decoration.json")
public:
    QWaylandAbstractDecoration* create(const QString& key, const QStringList&) override {
        return key.compare(QStringLiteral("fileem"), Qt::CaseInsensitive) == 0 ? new FileemDecoration : nullptr;
    }
};

}  // namespace fileem::ui

#include "wayland_decoration.moc"
