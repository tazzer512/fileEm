// The clipboard formats (pure, so they are tested without a clipboard), URIs and the Qt glue on Qt's
// offscreen platform (its clipboard lives inside the process; the system clipboard is never used).
#include "platform/clipboard.h"

#include <catch2/catch_test_macros.hpp>

#include "core/fs_util.h"
#include "platform/file_clipboard.h"
#include "platform/uri.h"
#include "qt_app.h"

using namespace fileem;
using namespace fileem::platform;
using namespace fileem::platform::clipboard;
namespace fs = std::filesystem;

TEST_CASE("uris round trip paths with special characters", "[platform][clipboard]") {
    for (const char* p : {"/home/u/My Files/\xC3\xBC #1%.txt", "/a/b", "/x/[brackets] & 'quotes'"}) {
        const std::string uri = file_uri_text(p);
        CHECK(uri.rfind("file:///", 0) == 0);
        CHECK(uri.find(' ') == std::string::npos);
        CHECK(uri.find('#') == std::string::npos);
        CHECK(native_from_uri(uri) == std::string(p));
    }
    CHECK(file_uri_text("/a b") == "file:///a%20b");
    CHECK(native_from_uri("file://localhost/etc/hosts") == "/etc/hosts");
    CHECK(!native_from_uri("https://example.com/x"));
    CHECK(native_from_uri("file:///bad%2") == "/bad%2");  // a cut-off escape stays literal
    CHECK(native_from_uri("  file:///a\r") == "/a");
}

TEST_CASE("names that are not UTF-8 survive as percent-encoded bytes", "[platform][clipboard]") {
    const std::string name = "/tmp/bad-\xFF\xFE-name";
    const std::string uri = file_uri_text(name);
    CHECK(uri == "file:///tmp/bad-%FF%FE-name");
    CHECK(native_from_uri(uri) == name);
}

TEST_CASE("gnome payloads carry cut or copy", "[platform][clipboard]") {
    const std::vector<std::string> paths{"/a/one.txt", "/a/two words"};
    const std::string cut = gnome_payload(paths, true);
    CHECK(cut == "cut\nfile:///a/one.txt\nfile:///a/two%20words");
    const auto back = parse_gnome(cut);
    REQUIRE(back);
    CHECK(back->cut);
    CHECK(back->paths == paths);
    CHECK(!parse_gnome(gnome_payload(paths, false))->cut);
    CHECK(!parse_gnome("something else\nfile:///a"));
    CHECK(!parse_gnome("copy\n"));  // no files
}

TEST_CASE("uri lists skip comments and other uris", "[platform][clipboard]") {
    const std::vector<std::string> paths{"/a", "/b c"};
    CHECK(uri_list(paths) == "file:///a\r\nfile:///b%20c");
    CHECK(parse_uri_list("# comment\r\nfile:///a\r\nhttp://x/y\r\n\r\nfile:///b%20c\r\n") == paths);
}

TEST_CASE("Linux copy and cut are offered in every format file managers read", "[platform][clipboard]") {
    const auto f = encode(std::vector<std::string>{"/d/a.txt", "/d/b.txt"}, false);
    CHECK(f.at(kGnomeFiles) == "copy\nfile:///d/a.txt\nfile:///d/b.txt");
    CHECK(f.at(kUriList) == "file:///d/a.txt\r\nfile:///d/b.txt");
    CHECK(f.at(kText) == "/d/a.txt\n/d/b.txt");
    CHECK(f.at(kKdeCut) == "0");
    const auto c = encode(std::vector<std::string>{"/d/a.txt"}, true);
    CHECK(c.at(kGnomeFiles).rfind("cut", 0) == 0);
    CHECK(c.at(kKdeCut) == "1");
    CHECK(decode_native(c, Os::Linux)->cut);
}

TEST_CASE("Dolphin's cut marker makes a uri list a cut", "[platform][clipboard]") {
    Formats f;
    f[kUriList] = "file:///x/a.txt\r\n";
    CHECK(!decode_native(f, Os::Linux)->cut);
    f[kKdeCut] = "1";
    const auto d = decode_native(f, Os::Linux);
    REQUIRE(d);
    CHECK(d->cut);
    CHECK(d->paths == std::vector<std::string>{"/x/a.txt"});
}

TEST_CASE("nothing on the clipboard means no files", "[platform][clipboard]") {
    CHECK(!decode_native({}, Os::Linux));
    Formats text;
    text[kText] = "/just/text";
    CHECK(!decode_native(text, Os::Linux));
}

TEST_CASE("FileClipboard puts, reads, knows its own cut and clears", "[platform][clipboard]") {
    MemoryClipboard memory;
    FileClipboard clip(memory, Os::Linux);
    CHECK(!clip.has_files());
    clip.put({"/a/one", "/a/two"}, true);
    CHECK(clip.has_files());
    CHECK(clip.files() == std::vector<fs::path>{"/a/one", "/a/two"});
    CHECK(clip.is_cut());
    // someone else replaces it: still files, but not the ones we cut
    memory.set(encode(std::vector<std::string>{"/other"}, true));
    CHECK(!clip.is_cut());
    CHECK(clip.read()->cut);  // as the format says
    clip.put({"/a/one"}, false);
    CHECK(!clip.is_cut());
    clip.put_text("/just/text");
    CHECK(!clip.has_files());
    clip.put({"/a/x"}, true);
    clip.clear_after_move();
    CHECK(!clip.has_files());
    CHECK(!clip.is_cut());
}

TEST_CASE("a path with odd and non-UTF-8 characters comes back byte for byte", "[platform][clipboard]") {
    MemoryClipboard memory;
    FileClipboard clip(memory, Os::Linux);
    const fs::path odd = fs_util::from_utf8("/tmp/with space #hash %pct \xC3\xBCn\xC3\xAF \xFF.txt");
    clip.put({odd}, false);
    CHECK(clip.files() == std::vector<fs::path>{odd});
}

TEST_CASE("the Qt clipboard glue round trips on the offscreen platform", "[platform][clipboard][qt]") {
    testing::qt_app();  // offscreen: never the system clipboard
    REQUIRE(QGuiApplication::platformName() == "offscreen");
    auto backend = make_qt_clipboard();
    FileClipboard clip(*backend, Os::Linux);
    clip.put({"/a/one", "/a/two words"}, true);
    CHECK(clip.files() == std::vector<fs::path>{"/a/one", "/a/two words"});
    CHECK(clip.is_cut());
    const auto formats = backend->get();
    CHECK(formats.at(kGnomeFiles) == "cut\nfile:///a/one\nfile:///a/two%20words");
    clip.clear_after_move();
    CHECK(!clip.has_files());
}
