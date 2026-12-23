#pragma once
// What the tests of the preview share: a main window with its preview on a temp folder, and small files to show.
#include <QApplication>
#include <QBuffer>
#include <QCoreApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QMenu>
#include <QPlatformSurfaceEvent>
#include <QPushButton>
#include <QTest>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>

#include "../fixtures/fixtures_qt.h"
#include "core/preview_lines.h"
#include "core/preview_text.h"
#include "core/preview_zoom.h"
#include "core/session.h"
#include "img/sid.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/explorer_side.h"
#include "ui/main_window.h"
#include "ui/mdi.h"
#include "ui/model_view.h"
#include "ui/preview_window.h"

namespace fileem::preview_tests {

namespace fs = std::filesystem;
using namespace fileem::ui;
using fileem::testing::TempDir;

inline bool wait_for(const std::function<bool()>& done, int timeout_ms = 10000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < timeout_ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

inline void write(const fs::path& p, const std::string& content = "x") {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << content;
}

inline void write_bytes(const fs::path& p, const fixtures::Bytes& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

/// Puts the hook back when a test ends (the hook is process-wide).
struct HookGuard {
    ~HookGuard() { ui::PreviewWindow::set_load_hook(nullptr); }
};

/// A window on a temp session and a temp home (never the user's own).
struct Fixture {
    TempDir tmp;
    fs::path session_file = tmp.path() / "config" / "session.properties";
    fs::path dir = tmp.path() / "files";
    std::unique_ptr<ui::MainWindow> window;

    Fixture() {
        testing::qt_app();
        fs::create_directories(tmp.path() / "home");
        fs::create_directories(tmp.path() / "config");
        fs::create_directories(dir);
        qputenv("HOME", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("USERPROFILE", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("FILEEM_CONFIG_DIR", QByteArray::fromStdString((tmp.path() / "config").string()));
        qputenv("FILEEM_NO_LAUNCH", "1");
    }
    ~Fixture() {
        ui::PreviewWindow::set_load_hook(nullptr);
        sid::set_song_seconds_for_tests(0);
        ui::PreviewWindow::set_whole_text_limits_for_tests(0, 0);
        ui::PreviewWindow::hold_pieces_for_tests(false);
        ui::PreviewWindow::set_free_memory_for_tests(0);
        ui::PreviewWindow::record_loads_for_tests(false);
    }
    void start() {
        ui::PreviewWindow::record_loads_for_tests(true);
        window = std::make_unique<ui::MainWindow>(Session::load(session_file));
        window->resize(1000, 700);
        window->show();
        window->activateWindow();
        show(dir);
    }
    ui::FileTab* tab() { return window->tab(); }
    ui::PreviewWindow& preview() { return window->preview(); }
    PreviewPane& pane() { return preview().pane(); }
    void show(const fs::path& d) {
        tab()->navigate_to(d);
        REQUIRE(wait_for([&] { return tab()->current_dir() == d && !tab()->navigating(); }));
        wait_idle();
    }
    void wait_idle() {
        wait_for([&] { return !window->busy(); });
        for (int i = 0; i < 3; ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
    void select(const std::string& name) {
        for (int r = 0; r < tab()->list_model().rowCount(); ++r) {
            if (tab()->list_model().entry(r).name() == name) {
                tab()->table()->select_only(r);
                return;
            }
        }
        FAIL("no row " << name);
    }
    /// Waits until the settle passed and the content of the wanted file arrived.
    bool settled() {
        return wait_for([&] { return !preview().settling() && !preview().loading(); });
    }
    void on() {
        preview().set_enabled(true);
        REQUIRE(wait_for([&] { return preview().isVisible(); }));
    }
    void key(Qt::Key key, QWidget* in, Qt::KeyboardModifiers mods = {}) {
        QTest::keyClick(in->windowHandle(), key, mods);
        QCoreApplication::processEvents();
    }
};

inline fixtures::Bytes png(int w, int h) {
    QImage image(w, h, QImage::Format_RGB32);
    image.fill(Qt::red);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return fixtures::Bytes(bytes.begin(), bytes.end());
}

inline std::string read_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

/// A plain tar archive (ustar) holding one file.
inline fixtures::Bytes ustar(const std::string& name, const std::string& content) {
    fixtures::Bytes out(512, 0);
    const auto put = [&out](std::size_t at, const std::string& v) { std::copy(v.begin(), v.end(), out.begin() + at); };
    char octal[16];
    put(0, name);
    put(100, "0000644");
    put(108, "0000000");
    put(116, "0000000");
    std::snprintf(octal, sizeof octal, "%011o", static_cast<unsigned>(content.size()));
    put(124, octal);
    put(136, "14000000000");
    out[156] = '0';
    put(257, "ustar");
    put(263, "00");
    std::fill(out.begin() + 148, out.begin() + 156, ' ');
    unsigned sum = 0;
    for (const auto b : out) {
        sum += b;
    }
    std::snprintf(octal, sizeof octal, "%06o", sum);
    put(148, octal);
    out[154] = 0;
    fixtures::Bytes data(content.begin(), content.end());
    data.resize((content.size() + 511) / 512 * 512, 0);
    out.insert(out.end(), data.begin(), data.end());
    out.resize(out.size() + 1024, 0);
    return out;
}

inline QAction* menu_action(QMenu& menu, const char* id) {
    for (QAction* a : menu.actions()) {
        if (a->objectName() == QLatin1String(id)) {
            return a;
        }
    }
    return nullptr;
}

/// The open modal dialog's button ("dialog-ok", "dialog-cancel"), clicked; false when there is no such dialog.
inline bool answer_dialog(const char* button) {
    if (!wait_for([] { return QApplication::activeModalWidget() != nullptr; })) {
        return false;
    }
    auto* b = QApplication::activeModalWidget()->findChild<QPushButton*>(QString::fromLatin1(button));
    if (b == nullptr) {
        return false;
    }
    b->click();
    return wait_for([] { return QApplication::activeModalWidget() == nullptr; });
}

inline std::string read_all(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// A 2 x 1 PNG: red on the left, blue on the right (a turn shows where each went).
inline void write_two_pixels(const fs::path& p, const char* format) {
    QImage two(2, 1, QImage::Format_RGB32);
    two.setPixel(0, 0, qRgb(255, 0, 0));
    two.setPixel(1, 0, qRgb(0, 0, 255));
    REQUIRE(two.save(QString::fromStdString(p.string()), format));
}

inline std::size_t part_files(const fs::path& dir) {
    std::size_t n = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        n += e.path().filename().string().rfind(".fileem-", 0) == 0 ? 1 : 0;
    }
    return n;
}

inline QDialog* visible_dialog() {
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (auto* d = qobject_cast<QDialog*>(w); d != nullptr && d->isVisible()) {
            return d;
        }
    }
    return nullptr;
}

/// Whether the canvas's picture is mostly `colour` (0xRRGGBB; JPEG frames are a little off).
inline bool shows_colour(const PreviewPane& pane, std::uint32_t colour) {
    const QImage& img = pane.image();
    if (img.isNull()) {
        return false;
    }
    const QColor c = img.pixelColor(img.width() / 2, img.height() / 2);
    const auto near = [](int a, int b) { return std::abs(a - b) < 40; };
    return near(c.red(), static_cast<int>(colour >> 16 & 0xff)) && near(c.green(), static_cast<int>(colour >> 8 & 0xff)) &&
           near(c.blue(), static_cast<int>(colour & 0xff));
}

/// 3 s at 10 frames a second: a second red, a second green, a second blue.
inline fixtures::Bytes rgb_video() {
    std::vector<std::uint32_t> colours;
    for (const std::uint32_t c : {0xff0000u, 0x00ff00u, 0x0000ffu}) {
        colours.insert(colours.end(), 10, c);
    }
    return fixtures::mjpeg_avi(64, 48, 10, colours);
}

/// 3 s of a 1 kHz tone, stereo at 44.1 kHz, with tags.
inline fixtures::Bytes tagged_tone() {
    return fixtures::wav(44100, 2, 3.0, 1000,
                         {{"INAM", "Test Tone"}, {"IART", "Fixture Band"}, {"IPRD", "Signals"}, {"ICRD", "1987-05-01"}});  // a bare year Qt's player reads as no date
}

inline QString info_value(PreviewPane& pane, const QString& label) {
    for (const auto& [l, v] : pane.info_rows()) {
        if (l == label) {
            return v;
        }
    }
    return {};
}

/// Headless 3D views (they stay without drawing: offscreen has no graphics API) while it lives; earlier failures
/// of the graphics card are forgotten, before and after.
struct Headless3d {
    explicit Headless3d(bool on) { ui::ModelView::set_headless_for_tests(on); }
    ~Headless3d() { ui::ModelView::set_headless_for_tests(false); }
};

/// Counts the native surfaces a window loses (a window Qt destroys and makes again vanishes from the screen).
struct SurfaceCounter : QObject {
    int destroyed = 0;
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::PlatformSurface && static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType() ==
                                                        QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
            ++destroyed;
        }
        return false;
    }
};

/// Lines of text, `needle` in every 1000th, up to `bytes` (cut at a line end); `crlf` ends them with "\r\n".
inline std::string long_text(std::size_t bytes, bool crlf = false) {
    std::string text;
    for (int line = 0; text.size() < bytes; ++line) {
        text += "line " + std::to_string(line) + (line % 1000 == 0 ? " needle" : "") + " of the long text \xC3\xA9";
        text += crlf ? "\r\n" : "\n";
    }
    return text;
}

struct WholeTextLimits {
    WholeTextLimits(std::size_t piece, std::size_t whole) {
        ui::PreviewWindow::set_whole_text_limits_for_tests(piece, whole);
    }
    ~WholeTextLimits() {
        ui::PreviewWindow::set_whole_text_limits_for_tests(0, 0);
        ui::PreviewWindow::hold_pieces_for_tests(false);
    }
};

inline fixtures::Bytes test_data(const std::string& name) {
    std::ifstream in(fs::path(FILEEM_TEST_DATA) / name, std::ios::binary);
    REQUIRE(in);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// The "Show as" menu's entry for `view`, freshly made as a click on the button does.
inline QAction* view_action(PreviewPane& pane, preview::ViewAs view) {
    for (QAction* a : pane.view_as_menu()->actions()) {
        if (a->text() == QString::fromLatin1(preview::view_name(view))) {
            return a;
        }
    }
    return nullptr;
}

inline QPushButton* button(QWidget& in, const char* name) {
    auto* b = in.findChild<QPushButton*>(QString::fromLatin1(name));
    REQUIRE(b != nullptr);
    return b;
}

}  // namespace fileem::preview_tests
