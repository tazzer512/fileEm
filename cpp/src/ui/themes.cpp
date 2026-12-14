#include "ui/themes.h"

#include <QApplication>
#include <QColor>
#include <QFile>
#include <QStyle>

#include "core/os.h"
#include "ui/mac_titlebar.h"

namespace fileem::ui::themes {

namespace {

struct State {
    theme::Family family = theme::Family::Classic;
    bool dark = false;
    bool applied = false;
    bool have_system = false;
    QPalette system;  // the palette before the first theme: Classic light gives it back
    std::map<std::string, std::string> colors;  // the current theme's tokens
    int generation = 0;
};

State& state() {
    static State s;
    return s;
}

QColor qcolor(const theme::Rgba& c) {
    return QColor(c.r, c.g, c.b);
}

/// A token as an opaque colour: translucent ones over `under`.
theme::Rgba token(const std::map<std::string, std::string>& colors, const std::string& name, const theme::Rgba& under) {
    const auto it = colors.find(name);
    const auto c = it == colors.end() ? std::nullopt : theme::parse_color(it->second);
    return c ? theme::over(*c, under) : under;
}

/// Classic's dark mode: Primer Dark's colours.
std::map<std::string, std::string> classic_dark() {
    return {{"window", "#0d1117"},     {"base", "#0d1117"},       {"toolbar", "#161b22"},
            {"field", "#0d1117"},      {"text", "#c9d1d9"},       {"muted", "#8b949e"},
            {"subtle", "#6e7681"},     {"border", "#30363d"},     {"divider", "#21262d"},
            {"accent", "#1f6feb"},     {"accent-text", "#58a6ff"}, {"selection", "#21262d"},
            {"selection-focused", "#1f4b8f"}, {"selection-text", "#e6edf3"}};
}

}  // namespace

theme::Family family() {
    return state().family;
}

bool dark() {
    return state().dark;
}

void apply(theme::Family f, bool use_dark) {
    State& s = state();
    if (s.applied && s.family == f && s.dark == use_dark) {
        return;
    }
    if (!s.have_system) {
        s.system = QApplication::palette();
        s.have_system = true;
    }
    s.applied = true;
    s.family = f;
    s.dark = use_dark;
    s.colors = f == theme::Family::Classic ? (use_dark ? classic_dark() : std::map<std::string, std::string>{})
                                           : colors(f, use_dark);
    ++s.generation;
    // the Wayland title bar (ui/wayland_decoration) is macOS's under the macOS theme, before the palette changes so that
    // one repaint has both
    qApp->setProperty(mac_titlebar::kProperty,
                      QLatin1String(f == theme::Family::MacOs ? mac_titlebar::kMac : "adwaita"));
    QApplication::setPalette(palette(f, use_dark));
    qApp->setStyleSheet(style_sheet(f, use_dark));  // restyles every window, the open ones too
}

const std::map<std::string, std::string>& current_colors() {
    return state().colors;
}

int generation() {
    return state().generation;
}

void apply(theme::Family f) {
    apply(f, state().dark);
}

void apply(bool use_dark) {
    apply(state().family, use_dark);
}

void toggle() {
    apply(!state().dark);
}

QString resource(const std::string& name) {
    QFile f(QStringLiteral(":/themes/") + QString::fromStdString(name));
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(f.readAll());
}

QString app_sheet() {
    return resource("app.qss");
}

std::map<std::string, std::string> colors(theme::Family f, bool use_dark) {
    const auto names = theme::sheets(f, use_dark);
    if (names.size() < 2) {
        return {};
    }
    return theme::parse_colors(resource(names[1]).toStdString());
}

QString style_sheet(theme::Family f, bool use_dark, std::set<std::string>* missing) {
    QString sheet = app_sheet();
    const auto names = theme::sheets(f, use_dark);
    if (names.size() >= 2) {
        const std::string shapes = resource(names[0]).toStdString();
        sheet += QLatin1Char('\n') + QString::fromStdString(theme::fill(shapes, colors(f, use_dark), missing));
    }
    return sheet;
}

std::vector<std::string> applied_sheets() {
    return theme::sheets(state().family, state().dark);
}

QPalette palette(theme::Family f, bool use_dark) {
    State& s = state();
    if (f == theme::Family::Classic && !use_dark) {
        return s.have_system ? s.system : QApplication::style()->standardPalette();
    }
    const auto c = f == theme::Family::Classic ? classic_dark() : colors(f, use_dark);
    const theme::Rgba paper = use_dark ? theme::Rgba{0, 0, 0, 1.0} : theme::Rgba{255, 255, 255, 1.0};
    const theme::Rgba window = token(c, "window", paper);
    const theme::Rgba base = token(c, "base", paper);
    const theme::Rgba text = token(c, "text", base);
    const theme::Rgba subtle = token(c, "subtle", base);
    const theme::Rgba border = token(c, "border", window);
    QPalette p;
    p.setColor(QPalette::Window, qcolor(window));
    p.setColor(QPalette::WindowText, qcolor(text));
    p.setColor(QPalette::Base, qcolor(base));
    p.setColor(QPalette::AlternateBase, qcolor(token(c, "toolbar", window)));
    p.setColor(QPalette::Text, qcolor(text));
    p.setColor(QPalette::Button, qcolor(token(c, "field", window)));
    p.setColor(QPalette::ButtonText, qcolor(text));
    p.setColor(QPalette::BrightText, qcolor(paper));
    p.setColor(QPalette::ToolTipBase, qcolor(base));
    p.setColor(QPalette::ToolTipText, qcolor(text));
    p.setColor(QPalette::PlaceholderText, qcolor(subtle));
    p.setColor(QPalette::Link, qcolor(token(c, "accent-text", base)));
    p.setColor(QPalette::Accent, qcolor(token(c, "accent", base)));
    p.setColor(QPalette::Light, qcolor(token(c, "field", window)));
    p.setColor(QPalette::Midlight, qcolor(border));
    p.setColor(QPalette::Mid, qcolor(border));
    p.setColor(QPalette::Dark, qcolor(token(c, "subtle", window)));
    p.setColor(QPalette::Shadow, qcolor(token(c, "subtle", window)));
    p.setColor(QPalette::Highlight, qcolor(token(c, "selection-focused", base)));
    p.setColor(QPalette::HighlightedText, qcolor(token(c, "selection-text", base)));
    // without the focus the selection is the quiet one, with the normal text colour on it
    p.setColor(QPalette::Inactive, QPalette::Highlight, qcolor(token(c, "selection", base)));
    p.setColor(QPalette::Inactive, QPalette::HighlightedText, qcolor(text));
    for (QPalette::ColorRole role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        p.setColor(QPalette::Disabled, role, qcolor(subtle));
    }
    return p;
}

namespace {
int icon_loads = 0;
}

const QIcon& app_icon() {
    // never destroyed: a static QIcon would be freed after the QApplication, which crashes the exit
    static const QIcon* icon = [] {
        ++icon_loads;
        auto* i = new QIcon;
        for (int size : {16, 24, 32, 48, 64, 128, 256, 512}) {
            i->addFile(QStringLiteral(":/icons/fileem-%1.png").arg(size), QSize(size, size));
        }
        return i;
    }();
    return *icon;
}

void set_application_icon() {
    if (!os::is_mac()) {
        QApplication::setWindowIcon(app_icon());
    }
}

int app_icon_loads() {
    return icon_loads;
}

}  // namespace fileem::ui::themes
