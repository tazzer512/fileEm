#include "ui/mdi.h"

#include <QApplication>
#include <QFile>
#include <QGlyphRun>
#include <QRawFont>
#include <QIconEngine>
#include <QImageReader>
#include <QPainter>
#include <QPalette>
#include <QPixmapCache>
#include <algorithm>
#include <array>
#include <map>
#include <string>

#include "core/theme.h"
#include "core/toolbar_icons.h"
#include "ui/system_icons.h"
#include "ui/themes.h"

namespace fileem::ui::mdi {

namespace {

/// The default class colours, for themes whose sheets don't retint a class, and Primer's for the
/// muted, accent and danger colours of Classic.
struct Default {
    std::string_view cls;
    std::string_view light;
    std::string_view dark;
};
constexpr std::array kDefaults{
    Default{"icon-folder", "#d9a02b", "#d9a02b"},   Default{"icon-image", "#3fa66a", "#3fa66a"},
    Default{"icon-audio", "#b356c4", "#b356c4"},    Default{"icon-video", "#d4524a", "#d4524a"},
    Default{"icon-archive", "#a07a46", "#a07a46"},  Default{"icon-pdf", "#d93a35", "#d93a35"},
    Default{"icon-word", "#2f6fd1", "#2f6fd1"},     Default{"icon-excel", "#1f8f4e", "#1f8f4e"},
    Default{"icon-ppt", "#d0632d", "#d0632d"},      Default{"icon-code", "#3a8fd9", "#3a8fd9"},
    Default{"icon-exe", "#6a6fd8", "#6a6fd8"},      Default{"icon-bookmark", "#d6457a", "#d6457a"},
    Default{"muted", "#656d76", "#8b949e"},         Default{"accent-text", "#0969da", "#58a6ff"},
    Default{"danger", "#d1242f", "#f85149"},
    // the text preview's log colours: errors red, warnings yellow, debug green; dark enough to read on a
    // light background, light enough on a dark one. A theme retints them with tokens of the same names.
    Default{"log-error", "#c62828", "#ff7b72"},     Default{"log-warning", "#946200", "#e3b341"},
    Default{"log-debug", "#1a7f37", "#56d364"},
    // the text preview's syntax colours (core/syntax kinds), after GitHub's light and dark schemes
    Default{"syntax-comment", "#59636e", "#8b949e"},   Default{"syntax-string", "#0a3069", "#a5d6ff"},
    Default{"syntax-number", "#0550ae", "#79c0ff"},    Default{"syntax-keyword", "#cf222e", "#ff7b72"},
    Default{"syntax-literal", "#0550ae", "#79c0ff"},   Default{"syntax-key", "#116329", "#7ee787"},
    Default{"syntax-tag", "#116329", "#7ee787"},       Default{"syntax-attribute", "#6639ba", "#d2a8ff"},
    Default{"syntax-section", "#953800", "#ffa657"},   Default{"syntax-meta", "#6639ba", "#d2a8ff"},
};

/// The token a colour class takes its colour from when the theme has no token of the class's own name.
std::string_view fallback_token(std::string_view cls) {
    if (cls == "icon-text" || cls == "icon-file" || cls == "icon-volume" || cls == "icon-header") {
        return "muted";
    }
    if (cls == "icon-quick") {
        return "accent-text";
    }
    if (cls == "icon-missing") {
        return "danger";
    }
    if (cls == "icon-checked") {
        return "accent-text";
    }
    return {};
}

std::optional<QColor> token_color(std::string_view token) {
    const auto& colors = themes::current_colors();
    const auto it = colors.find(std::string(token));
    if (it != colors.end()) {
        if (const auto c = theme::parse_color(it->second)) {
            return QColor(c->r, c->g, c->b, static_cast<int>(c->a * 255 + 0.5));
        }
    }
    for (const Default& d : kDefaults) {
        if (d.cls == token) {
            const std::string_view hex = themes::dark() ? d.dark : d.light;
            return QColor(QString::fromLatin1(hex.data(), static_cast<qsizetype>(hex.size())));
        }
    }
    return std::nullopt;
}

QColor text_color(QPalette::ColorGroup group, QPalette::ColorRole role) {
    return QApplication::palette().color(group, role);
}

QColor class_color(std::string_view cls) {
    if (cls.empty()) {
        return text_color(QPalette::Active, QPalette::ButtonText);
    }
    if (cls == "toolbar") {  // Aurora tints the toolbar's icons
        return token_color("toolbar-icon").value_or(text_color(QPalette::Active, QPalette::ButtonText));
    }
    if (const auto own = token_color(cls)) {
        return *own;
    }
    if (const auto fallback = fallback_token(cls); !fallback.empty()) {
        if (const auto c = token_color(fallback)) {
            return *c;
        }
    }
    return text_color(QPalette::Active, QPalette::ButtonText);
}

/// The subset font's bytes (on the heap and never freed, like the other statics of the icons).
const QByteArray& font_data() {
    static const QByteArray* data = [] {
        QFile f(QStringLiteral(":/mdi/materialdesignicons-subset.ttf"));
        return new QByteArray(f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray());
    }();
    return *data;
}

/// The icon font at `pixels`. A QRawFont, never `QFontDatabase::addApplicationFont`: a font in the database can be
/// chosen for ordinary text (Windows' offscreen platform made every widget draw text in it: zero-width letters).
QRawFont raw_font(qreal pixels) {
    return QRawFont(font_data(), pixels, QFont::PreferDefaultHinting);
}

QPixmap render(char32_t code, std::string_view cls, QIcon::Mode mode, QSize size, qreal dpr) {
    const QColor c = color(cls, mode);
    const QSize device(qRound(size.width() * dpr), qRound(size.height() * dpr));
    if (device.isEmpty()) {
        return {};
    }
    const QString key = QStringLiteral("fileem-mdi:%1:%2:%3x%4").arg(static_cast<uint>(code), 0, 16).arg(c.rgba(), 0, 16)
                            .arg(device.width()).arg(device.height());
    QPixmap pm;
    if (QPixmapCache::find(key, &pm)) {
        pm.setDevicePixelRatio(dpr);
        return pm;
    }
    pm = QPixmap(device);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setRenderHint(QPainter::Antialiasing);
    const int side = std::min(device.width(), device.height());
    const QRawFont font = raw_font(side);
    if (font.isValid()) {
        const char32_t text[] = {code};
        QGlyphRun run;
        run.setRawFont(font);
        run.setGlyphIndexes(font.glyphIndexesForString(QString::fromUcs4(text, 1)));
        run.setPositions({QPointF(0, 0)});
        // the glyphs fill the em square: centre the square, not the font's line box
        const QRectF square((device.width() - side) / 2.0, (device.height() - side) / 2.0, side, side);
        const double baseline = square.top() + (side + font.ascent() - font.descent()) / 2.0;
        p.setPen(c);
        p.drawGlyphRun(QPointF(square.left(), baseline), run);
    }
    p.end();
    QPixmapCache::insert(key, pm);
    pm.setDevicePixelRatio(dpr);
    return pm;
}

/// A system icon's file (a monochrome "-symbolic" one) in the colour `c`: its shape, filled with the colour; cached.
QPixmap render_symbolic(const QString& file, const QColor& c, QSize size, qreal dpr) {
    const QSize device(qRound(size.width() * dpr), qRound(size.height() * dpr));
    if (device.isEmpty()) {
        return {};
    }
    const QString key = QStringLiteral("fileem-symbolic:%1:%2:%3x%4").arg(file).arg(c.rgba(), 0, 16)
                            .arg(device.width()).arg(device.height());
    QPixmap pm;
    if (QPixmapCache::find(key, &pm)) {
        pm.setDevicePixelRatio(dpr);
        return pm;
    }
    QImageReader reader(file);
    const int side = std::min(device.width(), device.height());
    reader.setScaledSize(QSize(side, side));
    QImage shape = reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QImage image(device, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    if (!shape.isNull()) {
        QPainter p(&image);
        p.drawImage(QPoint((device.width() - side) / 2, (device.height() - side) / 2), shape);
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(image.rect(), c);
    }
    pm = QPixmap::fromImage(image);
    QPixmapCache::insert(key, pm);
    pm.setDevicePixelRatio(dpr);
    return pm;
}

/// Draws the glyph when it is painted, in the colour of the theme at that moment. A toolbar icon (`symbolic` set)
/// is drawn from the system's icon theme instead while the macOS theme is on and the theme has it (ui/system_icons).
class GlyphEngine final : public QIconEngine {
public:
    GlyphEngine(char32_t code, std::string cls, QString symbolic = {})
        : code_(code), cls_(std::move(cls)), symbolic_(std::move(symbolic)) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal dpr = painter->device() != nullptr ? painter->device()->devicePixelRatioF() : 1.0;
        const QPixmap pm = draw(mode, state, rect.size(), dpr);
        painter->drawPixmap(rect, pm);
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        return draw(mode, state, size, 1.0);
    }
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        return draw(mode, state, size, scale);
    }
    QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override {
        const int side = std::min(size.width(), size.height());
        return {side, side};
    }
    QIconEngine* clone() const override { return new GlyphEngine(code_, cls_, symbolic_); }
    QString key() const override { return QStringLiteral("fileem-mdi"); }
    QString iconName() override {
        if (!system_file().isEmpty()) {
            return symbolic_;
        }
        for (const Entry& e : kIcons) {
            if (e.code == code_) {
                return QString::fromLatin1(e.name.data(), static_cast<qsizetype>(e.name.size()));
            }
        }
        return {};
    }
    bool isNull() override { return false; }

private:
    /// A checked item (the current view in a menu, a toolbar toggle that is on) is drawn in the accent colour:
    /// with an icon, menus show no check mark of their own in every style.
    std::string_view tint(QIcon::State state) const {
        return state == QIcon::On && (cls_.empty() || cls_ == "toolbar") ? std::string_view("icon-checked")
                                                                         : std::string_view(cls_);
    }

    /// The system icon drawn instead of the glyph now, empty for the glyph.
    QString system_file() const {
        if (symbolic_.isEmpty() || themes::family() != theme::Family::MacOs) {
            return {};
        }
        return system_icons::find(symbolic_, system_icons::mac_themes());
    }

    QPixmap draw(QIcon::Mode mode, QIcon::State state, QSize size, qreal dpr) const {
        const QString file = system_file();
        if (!file.isEmpty()) {
            return render_symbolic(file, color(tint(state), mode), size, dpr);
        }
        return render(code_, tint(state), mode, size, dpr);
    }

    char32_t code_;
    std::string cls_;
    QString symbolic_;
};

QIcon make(char32_t code, std::string_view cls) {
    return QIcon(new GlyphEngine(code, std::string(cls)));
}

}  // namespace

QString family() {
    const QRawFont font = raw_font(16);
    return font.isValid() ? font.familyName() : QString();
}

QColor color(std::string_view style_class, QIcon::Mode mode) {
    if (mode == QIcon::Disabled) {
        if (style_class.empty() || style_class == "toolbar") {
            return text_color(QPalette::Disabled, QPalette::ButtonText);
        }
        QColor c = class_color(style_class);
        c.setAlphaF(c.alphaF() * 0.45f);
        return c;
    }
    if (mode == QIcon::Selected && (style_class.empty() || style_class == "icon-checked")) {
        return text_color(QPalette::Active, QPalette::HighlightedText);
    }
    return class_color(style_class);
}

QIcon icon(Name name, std::string_view style_class) {
    return make(name.code(), style_class);
}

QIcon toolbar_icon(Name name) {
    const std::string_view symbolic = toolbar_icons::symbolic(name.name());
    return QIcon(new GlyphEngine(name.code(), "toolbar",
                                 QString::fromLatin1(symbolic.data(), static_cast<qsizetype>(symbolic.size()))));
}

QIcon icon_named(std::string_view name, std::string_view style_class) {
    const auto code = find(name);
    return code ? make(*code, style_class) : QIcon();
}

namespace {
std::string_view category_icon(file_types::Category category, bool linked_folder) {
    return linked_folder && category == file_types::Category::Folder ? std::string_view("mdi2f-folder-move")
                                                                     : file_types::info(category).icon;
}
}  // namespace

QIcon for_category(file_types::Category category, bool linked_folder) {
    // one QIcon per type (they draw in the theme's colours when painted, so they never go stale); on the heap and
    // never freed: a static QIcon would outlive the QApplication
    constexpr int kCount = static_cast<int>(file_types::Category::Link) + 2;  // + the linked folder
    static auto* cache = new std::array<QIcon, kCount>();
    const int slot = linked_folder && category == file_types::Category::Folder ? kCount - 1 : static_cast<int>(category);
    QIcon& icon = (*cache)[static_cast<std::size_t>(slot)];
    if (icon.isNull()) {
        icon = icon_named(category_icon(category, linked_folder), file_types::info(category).style_class);
    }
    return icon;
}

QPixmap pixmap(file_types::Category category, bool linked_folder, int px, qreal dpr) {
    const auto code = find(category_icon(category, linked_folder));
    return code ? render(*code, file_types::info(category).style_class, QIcon::Normal, QSize(px, px), dpr) : QPixmap();
}

}  // namespace fileem::ui::mdi
