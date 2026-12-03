// C++ only (asked for 2026-12-02): recent files for the tree's Recent files section, fileEm's own and the desktop's.
#include "core/recent_files.h"

#include <catch2/catch_test_macros.hpp>

#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;
using Paths = std::vector<fs::path>;

TEST_CASE("recent files: newest first, no duplicates, the last ten, kept in the session", "[recent]") {
    TempDir dir;
    const fs::path a = dir.path() / "a.txt", b = dir.path() / "b.txt";
    auto session = Session::load(dir / "s.properties");
    {
        RecentFiles r(*session);
        CHECK(r.items().empty());
        r.add(a, 100);
        r.add(b, 200);
        r.add(a, 300);           // moves up
        r.add("relative.txt", 400);  // ignored
        CHECK(r.items() == Paths{a, b});
        for (int i = 0; i < 12; ++i) {
            r.add(dir.path() / ("f" + std::to_string(i)), 1000 + i);
        }
        CHECK(r.items().size() == RecentFiles::kMax);
        CHECK(r.items().front() == dir.path() / "f11");
        CHECK(r.items().back() == dir.path() / "f2");
    }
    RecentFiles again(*session);  // read back from the session, times too
    CHECK(again.items().size() == RecentFiles::kMax);
    CHECK(again.merged({{a, 1005}}).at(7) == a);  // f11..f6 are newer; f5 has the same time and fileEm's own win a tie
    again.remove(dir.path() / "f11");
    CHECK(again.items().front() == dir.path() / "f10");
    CHECK(RecentFiles(*session).items().size() == RecentFiles::kMax - 1);
    again.clear(5000);
    CHECK(again.items().empty());
    CHECK(RecentFiles(*session).items().empty());
}

TEST_CASE("the section merges the desktop's recent files by time; removed and cleared ones stay out", "[recent]") {
    TempDir dir;
    auto session = Session::load(dir / "s.properties");
    RecentFiles r(*session);
    const fs::path mine = dir.path() / "mine.txt", theirs = dir.path() / "theirs.odt", old = dir.path() / "old.pdf";
    r.add(mine, 200);
    const std::vector<RecentEntry> desktop{{theirs, 300}, {old, 100}, {mine, 150}};
    CHECK(r.merged(desktop) == Paths{theirs, mine, old});  // newest first, each file once
    r.remove(theirs);  // a desktop entry: hidden, the desktop's list untouched
    CHECK(r.merged(desktop) == Paths{mine, old});
    CHECK(RecentFiles(*session).merged(desktop) == Paths{mine, old});  // remembered
    r.add(theirs, 400);  // opened again here: back
    CHECK(r.merged(desktop) == Paths{theirs, mine, old});
    r.clear(350);  // the desktop's entries up to then go too; newer ones come
    CHECK(r.merged(desktop).empty());
    CHECK(r.merged({{old, 360}}) == Paths{old});
    std::vector<RecentEntry> many;
    for (int i = 0; i < 40; ++i) {
        many.push_back({dir.path() / ("d" + std::to_string(i)), 1000 + i});
    }
    CHECK(r.merged(many).size() == RecentFiles::kShown);
    CHECK(r.merged(many).front() == dir.path() / "d39");
}

#ifndef _WIN32  // the desktop list is freedesktop's; its paths are POSIX ones
TEST_CASE("a desktop bookmark file gives its local files with their newest time", "[recent]") {
    const std::string xbel = R"(<?xml version="1.0" encoding="UTF-8"?>
<xbel version="1.0" xmlns:bookmark="http://www.freedesktop.org/standards/desktop-bookmarks">
  <bookmark href="file:///home/u/My%20Report%20%C3%A9.docx" added="2026-11-30T10:00:00.123456Z"
            modified="2026-12-01T08:30:15Z" visited="2026-11-30T10:00:00Z">
    <info><metadata owner="http://freedesktop.org"><bookmark:applications>
      <bookmark:application name="LibreOffice" exec="&apos;soffice %u&apos;" modified="2027-01-01T00:00:00Z" count="1"/>
    </bookmark:applications></metadata></info>
  </bookmark>
  <bookmark href="https://example.org/page" added="2026-12-01T00:00:00Z"/>
  <bookmark href="file://otherhost/share/x.txt" added="2026-12-01T00:00:00Z"/>
  <bookmark href="file://localhost/tmp/a&amp;b.txt" visited="1970-01-02T00:00:01Z"/>
  <bookmark href="file:///no/time"/>
  <bookmark href="file:///cut)";
    const auto entries = recent::parse_xbel(xbel);
    REQUIRE(entries.size() == 3);
    CHECK(entries[0].path == fs::path("/home/u/My Report é.docx"));
    CHECK(entries[0].time == recent::parse_time("2026-12-01T08:30:15Z"));  // the newest of its own times
    CHECK(entries[1].path == fs::path("/tmp/a&b.txt"));
    CHECK(entries[1].time == 86401);
    CHECK(entries[2].path == fs::path("/no/time"));
    CHECK(entries[2].time == 0);
    CHECK(recent::parse_time("1970-01-01T00:00:00Z") == 0);
    CHECK(recent::parse_time("2000-03-01T00:00:00Z") == 951868800);
    CHECK(recent::parse_time("garbage") == 0);
    CHECK(recent::parse_time("2026-13-01T00:00:00Z") == 0);
    CHECK(recent::parse_xbel("").empty());
    CHECK(recent::parse_xbel("<bookmark href='file:///x%00y'>").empty());  // a NUL is no name
}
#endif
