// Port of FileSearchTest (same test names).
#include <catch2/catch_test_macros.hpp>

#ifndef _WIN32
#include <unistd.h>
#endif

#include <algorithm>
#include <fstream>

#include "core/file_search.h"
#include "core/fs_util.h"
#include "temp_dir.h"

using namespace fileem;
using namespace fileem::file_search;
using fileem::testing::TempDir;
namespace fs = std::filesystem;

namespace {

struct Result {
    std::vector<std::string> found;
    std::vector<std::string> failed;
    bool complete = false;
};

std::string rel(const fs::path& root, const fs::path& p) {
    std::string r = fs_util::to_utf8(p.lexically_relative(root));
    std::replace(r.begin(), r.end(), '\\', '/');  // Windows: written the way the tests spell them
    return r;
}

class Collect final : public Listener {
public:
    explicit Collect(fs::path root) : root_(std::move(root)) {}
    void found(const FileEntry& e) override { found_.push_back(rel(root_, e.path())); }
    void failed(const fs::path& p) override { failed_.push_back(rel(root_, p)); }
    std::vector<std::string> found_, failed_;

private:
    fs::path root_;
};

Result search_in(const fs::path& root, const std::string& pattern, bool hidden) {
    Collect c(root);
    const auto m = matcher(pattern);
    REQUIRE(m.has_value());
    Result r;
    r.complete = search(root, *m, hidden, c);
    r.found = c.found_;
    r.failed = c.failed_;
    std::sort(r.found.begin(), r.found.end());
    std::sort(r.failed.begin(), r.failed.end());
    return r;
}

void tree(const fs::path& dir, std::initializer_list<const char*> paths) {
    for (const std::string p : paths) {
        const fs::path f = dir / p;
        if (p.back() == '/') {
            fs::create_directories(f);
        } else {
            fs::create_directories(f.parent_path());
            std::ofstream(f) << p;
        }
    }
}

using V = std::vector<std::string>;

}  // namespace

TEST_CASE("FileSearchTest.wildcardsAndPlainText", "[search]") {
    const auto jpg = *matcher("*.jpg");
    CHECK(jpg("a.jpg"));
    CHECK(jpg("PHOTO.JPG"));   // case doesn't matter
    CHECK(!jpg("a.jpg.txt"));  // the whole name has to match
    CHECK(!jpg("ajpg"));

    const auto img = *matcher("IMG_????.*");
    CHECK(img("img_1234.cr2"));
    CHECK(!img("IMG_123.cr2"));  // ? is exactly one character

    const auto plain = *matcher("report");
    CHECK(plain("Annual Report 2024.pdf"));  // no wildcards: anywhere in the name
    CHECK(!plain("repo.txt"));

    const auto several = *matcher(" *.png ; *.gif ;");
    CHECK(several("x.png"));
    CHECK(several("y.GIF"));
    CHECK(!several("z.jpg"));

    const auto special = *matcher("\"a+b (1)[x].txt\"");
    CHECK(special("a+b (1)[x].txt"));  // regex characters are plain text
    CHECK(!special("aab (1)x.txt"));

    CHECK((*matcher("*"))("anything"));
    CHECK(!matcher(""));
    CHECK(!matcher("  ;  "));
    CHECK((*matcher("*.jpg"))("\xc3\x84.jpg"));      // non-ASCII names are fine
    CHECK((*matcher("\xc3\xa4*"))("\xc3\x84rger"));  // and fold their case
}

TEST_CASE("FileSearchTest.spacesSeparateTermsAndAnExclamationMarkExcludes", "[search]") {
    const auto m = *matcher("a*.* !*.mp3");
    CHECK(m("abc.txt"));
    CHECK(m("Album.FLAC"));
    CHECK(!m("anthem.mp3"));  // excluded
    CHECK(!m("ANTHEM.MP3"));  // excluding ignores case too
    CHECK(!m("b.txt"));       // not included

    const auto any = *matcher("*.jpg   *.png");
    CHECK(any("x.jpg"));
    CHECK(any("y.png"));  // plain terms: any of them
    CHECK(!any("z.gif"));

    const auto only_exclude = *matcher("!*.tmp !~*");
    CHECK(only_exclude("report.doc"));  // only exclusions: everything else
    CHECK(!only_exclude("x.TMP"));
    CHECK(!only_exclude("~lock"));

    const auto both = *matcher("*.txt;!old* *.md");
    CHECK(both("new.txt"));
    CHECK(both("notes.md"));
    CHECK(!both("old.txt"));  // ; and spaces mix

    const auto quoted = *matcher("\"my file*\" !\"my file copy*\"");
    CHECK(quoted("my file.txt"));  // quotes keep the space
    CHECK(!quoted("my file copy.txt"));
    CHECK(!quoted("file.txt"));  // not split into "my" and "file*"

    const auto plain = *matcher("report !draft");
    CHECK(plain("Report final.pdf"));
    CHECK(!plain("report draft.pdf"));  // plain text excludes anywhere in the name too

    CHECK(!matcher("!"));  // a lone ! has nothing to look for
    CHECK(!matcher("  \"\" "));
}

TEST_CASE("FileSearchTest.exclusionsApplyInEveryFolder", "[search]") {
    TempDir dir;
    tree(dir.path(), {"a1.txt", "a2.mp3", "b.mp3", "sub/a3.MP3", "sub/a4.jpg"});
    CHECK(search_in(dir.path(), "a*.* !*.mp3", false).found == V{"a1.txt", "sub/a4.jpg"});
}

TEST_CASE("FileSearchTest.searchesEveryFolderBelowAndFindsFoldersToo", "[search]") {
    TempDir dir;
    tree(dir.path(),
         {"top.jpg", "notes.txt", "a/b/c/deep.JPG", "a/b/other.png", "photos.jpg/", "photos.jpg/inside.txt"});
    const auto r = search_in(dir.path(), "*.jpg", false);
    CHECK(r.found == V{"a/b/c/deep.JPG", "photos.jpg", "top.jpg"});
    CHECK(r.complete);
    CHECK(r.failed.empty());
    CHECK(search_in(dir.path(), "*.doc", false).found.empty());
    CHECK(search_in(dir.path() / "a", "deep", false).found == V{"b/c/deep.JPG"});  // only below the folder searched
}

TEST_CASE("FileSearchTest.theFolderSearchedIsNotAResultItself", "[search]") {
    TempDir dir;
    tree(dir.path(), {"match/", "match/match.txt"});
    CHECK(search_in(dir.path() / "match", "match", false).found == V{"match.txt"});
}

TEST_CASE("FileSearchTest.hiddenItemsAndEverythingInHiddenFoldersOnlyWhenAsked", "[search]") {
#ifdef _WIN32
    SKIP("dot names are hidden on POSIX only, as the Java test (assumeTrue isPosix)");
#endif
    TempDir dir;
    tree(dir.path(), {"a.txt", ".b.txt", ".cache/c.txt", "sub/.d.txt"});
    CHECK(search_in(dir.path(), "*.txt", false).found == V{"a.txt"});
    CHECK(search_in(dir.path(), "*.txt", true).found == V{".b.txt", ".cache/c.txt", "a.txt", "sub/.d.txt"});
    CHECK(search_in(dir.path() / ".cache", "*.txt", false).found == V{"c.txt"});  // inside a hidden folder itself works
}

TEST_CASE("FileSearchTest.linksAreFoundButNotFollowed", "[search]") {
    TempDir dir;
    tree(dir.path(), {"real/inside.txt", "elsewhere/far.txt"});
    fs::create_directory_symlink(dir.path() / "elsewhere", dir.path() / "real/link");
    fs::create_directory_symlink(dir.path() / "real", dir.path() / "real/loop");
    const auto r = search_in(dir.path() / "real", "*", false);
    CHECK(r.found == V{"inside.txt", "link", "loop"});  // no far.txt, and the loop ends
    CHECK(r.complete);
}

TEST_CASE("FileSearchTest.aLinkedFolderIsSearchedThroughItsTargetUnderItsOwnPath", "[search]") {
    TempDir dir;
    tree(dir.path(), {"target/sub/x.txt"});
    const fs::path link = dir.path() / "shortcut";
    fs::create_directory_symlink(dir.path() / "target", link);
    Collect c(link);
    search(link, *matcher("x.txt"), false, c);
    CHECK(c.found_ == V{"sub/x.txt"});
    // and the paths reported are under the link, not under the target
    struct Paths final : Listener {
        std::vector<fs::path> p;
        void found(const FileEntry& e) override { p.push_back(e.path()); }
    } paths;
    search(link, *matcher("x.txt"), false, paths);
    CHECK(paths.p == std::vector<fs::path>{link / "sub/x.txt"});
}

TEST_CASE("FileSearchTest.unreadableFoldersAreSkippedAndReported", "[search]") {
#ifdef _WIN32
    SKIP("POSIX permissions only, as the Java test (assumeTrue isPosix)");
#else
    if (::geteuid() == 0) {
        SKIP("running as root");
    }
#endif
    TempDir dir;
    tree(dir.path(), {"open/a.txt", "locked/b.txt"});
    const fs::path locked = dir.path() / "locked";
    fs::permissions(locked, fs::perms::none);
    const auto restore = [&] { fs::permissions(locked, fs::perms::owner_all); };
    try {
        const auto r = search_in(dir.path(), "*.txt", false);
        CHECK(r.found == V{"open/a.txt"});
        CHECK(r.failed == V{"locked"});
        CHECK(r.complete);  // the rest is still searched
    } catch (...) {
        restore();
        throw;
    }
    restore();
}

TEST_CASE("FileSearchTest.stopsWhenTheListenerHasEnoughOrTheThreadIsInterrupted", "[search]") {
    TempDir dir;
    for (int i = 0; i < 20; ++i) {
        tree(dir.path(), {("f" + std::to_string(i) + "/x" + std::to_string(i) + ".txt").c_str()});
    }
    struct Five final : Listener {
        int n = 0;
        void found(const FileEntry&) override { ++n; }
        bool wants_more() override { return n < 5; }
    } five;
    CHECK(!search(dir.path(), *matcher("*.txt"), false, five));
    CHECK(five.n == 5);

    struct Count final : Listener {
        int n = 0;
        void found(const FileEntry&) override { ++n; }
    } none;
    std::stop_source stop;
    stop.request_stop();
    CHECK(!search(dir.path(), *matcher("*"), false, none, stop.get_token()));
    CHECK(none.n == 0);

    // a stop requested after the first result ends the walk without reporting the rest
    struct StopAfterFirst final : Listener {
        explicit StopAfterFirst(std::stop_source& s) : source(s) {}
        std::stop_source& source;
        int n = 0;
        void found(const FileEntry&) override {
            ++n;
            source.request_stop();
        }
    };
    std::stop_source later;
    StopAfterFirst after(later);
    CHECK(!search(dir.path(), *matcher("*.txt"), false, after, later.get_token()));
    CHECK(after.n == 1);
}

TEST_CASE("FileSearchTest.aMissingFolderOrAFileIsAnError", "[search]") {
    TempDir dir;
    tree(dir.path(), {"file.txt"});
    struct Nothing final : Listener {
        void found(const FileEntry&) override {}
    } nothing;
    CHECK_THROWS_AS(search(dir.path() / "gone", *matcher("*"), false, nothing), std::runtime_error);
    CHECK_THROWS_AS(search(dir.path() / "file.txt", *matcher("*"), false, nothing), std::runtime_error);
}
