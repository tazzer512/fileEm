// Files that never answer (a pipe stands in for a dead mount): the preview must neither wait for them on the UI thread nor
// keep a job waiting. A pipe opened without a writer blocks forever, so every test that could hang without its fix lets the
// pipe go after a few seconds (Unblock) and fails on the time it took.
#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QMediaPlayer>
#include <QTest>
#include <QTextDocument>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <functional>
#include <memory>
#include <thread>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../fixtures/fixtures_qt.h"
#include "img/decode.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/audio_view.h"
#include "ui/media_player.h"
#include "ui/rendered_view.h"
#include "ui/video_view.h"

using namespace fileem;
using fileem::testing::TempDir;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

bool wait_for(const std::function<bool()>& condition, int ms = 10000) {
    QElapsedTimer t;
    t.start();
    while (!condition()) {
        if (t.elapsed() > ms) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

/// A pipe nobody writes to; whoever opens it waits. Lets every reader go after 3 s, or when `release` is called.
class Unblock {
public:
    explicit Unblock(fs::path pipe) : pipe_(std::move(pipe)) {
        REQUIRE(::mkfifo(pipe_.c_str(), 0600) == 0);
        thread_ = std::thread([this] {
            for (int i = 0; i < 300 && !release_; ++i) {
                std::this_thread::sleep_for(10ms);
            }
            while (!done_) {
                if (const int fd = ::open(pipe_.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC); fd >= 0) {
                    ::close(fd);
                }
                std::this_thread::sleep_for(5ms);
            }
        });
    }
    ~Unblock() {
        release_ = true;
        ui::media::settled(5s);
        done_ = true;
        thread_.join();
    }
    void release() { release_ = true; }
    QUrl url() const { return QUrl::fromLocalFile(QString::fromStdString(pipe_.string())); }
    QString path() const { return QString::fromStdString(pipe_.string()); }

private:
    fs::path pipe_;
    std::atomic<bool> release_{false};
    std::atomic<bool> done_{false};
    std::thread thread_;
};

void write_bytes(const fs::path& p, const fixtures::Bytes& b) {
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

/// How long `action` keeps the UI thread.
qint64 ms_of(const std::function<void()>& action) {
    QElapsedTimer t;
    t.start();
    action();
    return t.elapsed();
}

constexpr qint64 kAtOnce = 1500;

int red_pixels(const QImage& image) {
    int n = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            n += c.red() > 180 && c.green() < 60 && c.blue() < 60 ? 1 : 0;
        }
    }
    return n;
}

}  // namespace

TEST_CASE("a video or song that never opens doesn't hold up the next file", "[ui][qt][preview][hang]") {
    testing::qt_app();
    TempDir tmp;
    REQUIRE(wait_for([] { return ui::media::retired() == 0; }));
    write_bytes(tmp.path() / "clip.avi", fixtures::mjpeg_avi(32, 24, 10, std::vector<std::uint32_t>(10, 0xff0000u)));
    write_bytes(tmp.path() / "tone.wav", fixtures::wav(22050, 1, 1.0, 440));
    const auto url = [&](const char* name) { return QUrl::fromLocalFile(QString::fromStdString((tmp.path() / name).string())); };
    ui::AudioView::set_silent_for_tests(true);

    SECTION("video") {
        Unblock pipe(tmp.path() / "pipe.mp4");
        ui::VideoView view;
        view.open(pipe.url());
        REQUIRE(ui::media::opening(*view.player()));
        CHECK_FALSE(ui::media::settled(20ms));  // the backend's thread is in it: the app's exit asks this
        CHECK(ms_of([&] { view.open(url("clip.avi")); }) < kAtOnce);
        REQUIRE(wait_for([&] { return !view.current_frame().isNull(); }, 2500));  // and it plays
        CHECK(ui::media::retired() == 1);
        pipe.release();
        CHECK(wait_for([] { return ui::media::retired() == 0; }));
        CHECK(view.is_open());  // the late failure of the file left behind says nothing here
        CHECK(ui::media::settled(5s));
    }
    SECTION("audio") {
        Unblock pipe(tmp.path() / "pipe.mp3");
        ui::AudioView view;
        view.open(pipe.url(), QStringLiteral("pipe.mp3"));
        REQUIRE(ui::media::opening(*view.player()));
        CHECK(ms_of([&] { view.close(); }) < kAtOnce);
        CHECK(ms_of([&] { view.open(url("tone.wav"), QStringLiteral("tone.wav")); }) < kAtOnce);
        CHECK(wait_for([&] { return view.duration() > 900; }, 2500));
        pipe.release();
        CHECK(wait_for([] { return ui::media::retired() == 0; }));
    }
    SECTION("closing the app's window") {
        Unblock pipe(tmp.path() / "pipe.ogg");
        auto audio = std::make_unique<ui::AudioView>();
        audio->open(pipe.url(), QStringLiteral("pipe.ogg"));
        CHECK(ms_of([&] { audio.reset(); }) < kAtOnce);
        pipe.release();
        CHECK(wait_for([] { return ui::media::retired() == 0; }));
    }
}

TEST_CASE("a document's pictures and style sheets are never opened", "[ui][qt][preview][hang][security]") {
    testing::qt_app();
    TempDir tmp;
    Unblock pipe(tmp.path() / "pipe.png");
    QImage red(40, 40, QImage::Format_RGB32);
    red.fill(QColor(255, 0, 0));
    const QString file = QString::fromStdString((tmp.path() / "red.png").string());
    REQUIRE(red.save(file));

    ui::RenderedView view;
    view.resize(400, 400);
    const auto shown = [&] {
        view.show();
        QCoreApplication::processEvents();
        return red_pixels(view.grab().toImage());
    };
    // a pipe, by its path and as an address, as Markdown and as HTML
    CHECK(ms_of([&] {
              view.document()->setMarkdown(QStringLiteral("a ![x](%1) ![y](file://%1)").arg(pipe.path()));
              shown();
              view.document()->setHtml(QStringLiteral("<link rel=stylesheet href='file://%1'><img src='%1'><img src='file://%1'>"
                                                      "<p style=\"background-image:url('%1')\">x</p>")
                                           .arg(pipe.path()));
              shown();
          }) < kAtOnce);
    // a picture on the disk doesn't show either
    view.document()->setMarkdown(QStringLiteral("a ![x](%1) ![y](file://%1)").arg(file));
    CHECK(shown() == 0);
    view.document()->setHtml(QStringLiteral("<img src='%1'><img src='file://%1'>").arg(file));
    CHECK(shown() == 0);
    CHECK_FALSE(view.loadResource(QTextDocument::ImageResource, QUrl::fromLocalFile(file)).isNull());
    CHECK_FALSE(view.loadResource(QTextDocument::StyleSheetResource, QUrl::fromLocalFile(file)).isNull());
    // Qt's own handler looks for "red@2x.png" next to it on a high-density screen: pictures are drawn by ours
    const QObject* handler = dynamic_cast<QObject*>(view.document()->documentLayout()->handlerForObject(QTextFormat::ImageObject));
    REQUIRE(handler != nullptr);
    CHECK(handler->parent() == &view);

    // the positive control: a picture written into the text itself shows, at its size
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    REQUIRE(red.save(&buffer, "PNG"));
    view.document()->setMarkdown(QStringLiteral("a ![x](data:image/png;base64,%1)").arg(QString::fromLatin1(png.toBase64())));
    const int n = shown();
    CHECK(n > 1500);
    CHECK(n < 1700);
}

TEST_CASE("a pipe named like a picture is refused, never waited for", "[img][hang]") {
    TempDir tmp;
    Unblock pipe(tmp.path() / "pipe.png");
    CHECK(ms_of([&] { CHECK_FALSE(img::decode(tmp.path() / "pipe.png", 100).has_value()); }) < kAtOnce);
}
