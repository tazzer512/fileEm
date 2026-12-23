// Extract of 7z and RAR archives: libarchive behind the same checks as ZIP extraction (names that leave
// the target, duplicates, the declared size, temp folder then rename). 7z archives are written here through
// libarchive's 7z writer; the RAR files and a few 7-Zip-made 7z files are in tests/data (see their README.md).
#include <archive.h>
#include <archive_entry.h>
#include <catch2/catch_test_macros.hpp>
#include <clocale>
#include <cstdlib>
#include <future>
#include <set>
#include <thread>

#include <fcntl.h>
#include <sys/stat.h>

#include "ops/archive_formats.h"
#include "ops/archive_listing.h"
#include "ops_support.h"
#include "zip_fixtures.h"

using namespace fileem;
using namespace fileem::testing;
namespace af = fileem::ops::archive_formats;

namespace {

/// FNV-1a 64 of a file's bytes (the expected values come from `unrar x` / `7z x` of the test files).
std::uint64_t fnv(const std::string& bytes) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (const unsigned char c : bytes) {
        h = (h ^ c) * 0x100000001b3ULL;
    }
    return h;
}

fs::path data(const std::string& name) {
    return fs::path(FILEEM_TEST_DATA) / name;
}

/// A test file from tests/data, copied into `dir` (as `as`, or its own name).
fs::path copy_in(const std::string& name, const fs::path& dir, const std::string& as = {}) {
    const fs::path to = dir / (as.empty() ? fs::path(name).filename() : fs_util::from_utf8(as));
    fs::copy_file(data(name), to);
    return to;
}

struct SevenZipEntry {
    std::string name;
    std::string data;
    enum class Type { File, Folder, Link } type = Type::File;
    std::string link;            // a link's target
    std::int64_t mtime = 1'600'000'000;
    unsigned perm = 0644;        // a file's mode
};

SevenZipEntry file(std::string name, std::string content, std::int64_t mtime = 1'600'000'000) {
    return {std::move(name), std::move(content), SevenZipEntry::Type::File, {}, mtime};
}
SevenZipEntry folder(std::string name) {
    return {std::move(name), {}, SevenZipEntry::Type::Folder, {}, 1'600'000'000};
}
SevenZipEntry symlink_entry(std::string name, std::string target) {
    return {std::move(name), {}, SevenZipEntry::Type::Link, std::move(target), 1'600'000'000};
}

/// A 7z archive written by libarchive with `compression` ("lzma2", "lzma1", "ppmd", "deflate", "bzip2", "copy").
std::string seven_zip(const std::vector<SevenZipEntry>& entries, const char* compression = "lzma2") {
    std::size_t capacity = 1 << 16;
    for (const auto& e : entries) {
        capacity += e.data.size() * 2 + 512;
    }
    std::string buffer(capacity, '\0');
    std::size_t used = 0;
    archive* a = archive_write_new();
    REQUIRE(archive_write_set_format_7zip(a) == ARCHIVE_OK);
    REQUIRE(archive_write_set_format_option(a, "7zip", "compression", compression) == ARCHIVE_OK);
    REQUIRE(archive_write_open_memory(a, buffer.data(), buffer.size(), &used) == ARCHIVE_OK);
    for (const auto& e : entries) {
        archive_entry* entry = archive_entry_new();
        archive_entry_set_pathname_utf8(entry, e.name.c_str());
        archive_entry_set_mtime(entry, static_cast<time_t>(e.mtime), 0);
        switch (e.type) {
            case SevenZipEntry::Type::File:
                archive_entry_set_filetype(entry, AE_IFREG);
                archive_entry_set_perm(entry, e.perm);
                archive_entry_set_size(entry, static_cast<la_int64_t>(e.data.size()));
                break;
            case SevenZipEntry::Type::Folder:
                archive_entry_set_filetype(entry, AE_IFDIR);
                archive_entry_set_perm(entry, 0755);
                break;
            case SevenZipEntry::Type::Link:
                archive_entry_set_filetype(entry, AE_IFLNK);
                archive_entry_set_perm(entry, 0777);
                archive_entry_set_symlink_utf8(entry, e.link.c_str());
                break;
        }
        REQUIRE(archive_write_header(a, entry) == ARCHIVE_OK);
        if (e.type == SevenZipEntry::Type::File && !e.data.empty()) {
            REQUIRE(archive_write_data(a, e.data.data(), e.data.size()) == static_cast<la_ssize_t>(e.data.size()));
        }
        archive_entry_free(entry);
    }
    REQUIRE(archive_write_close(a) == ARCHIVE_OK);
    archive_write_free(a);
    buffer.resize(used);
    return buffer;
}

/// Whether `p` was last written at the same second as `reference` (std::chrono::clock_cast is missing on macOS).
bool same_time(const fs::path& p, const fs::path& reference) {
    const auto delta = fs::last_write_time(p) - fs::last_write_time(reference);
    return std::abs(std::chrono::duration_cast<std::chrono::milliseconds>(delta).count()) < 1000;
}

}  // namespace

// ---- which files, which volumes, which folder name ----

TEST_CASE("Extract knows zip, 7z and rar by their extension", "[ops][archives][7z-rar]") {
    CHECK(af::of("/x/a.zip") == af::Format::Zip);
    CHECK(af::of("/x/A.7Z") == af::Format::SevenZip);
    CHECK(af::of("/x/b.RaR") == af::Format::Rar);
    CHECK(af::of("/x/b.part2.rar") == af::Format::Rar);
    CHECK(af::of("/x/b.r00") == af::Format::Rar);  // old-style volumes
    CHECK(af::of("/x/b.R17") == af::Format::Rar);
    // .z01 is a split ZIP's volume, .s19 a Motorola S-record file: only as part of a set found from its .rar
    for (const char* other : {"/x/a.txt", "/x/a.tar.gz", "/x/7z", "/x/rar", "/x/a.zip.txt", "/x/a.z01", "/x/a.s19",
                              "/x/a.r0", "/x/a.r100", "/x/.r00x"}) {
        INFO(other);
        CHECK_FALSE(af::extractable(other));
    }
}

TEST_CASE("a RAR volume reads the whole set from part 1; the folder drops the extension and the part",
          "[ops][archives][7z-rar]") {
    const std::set<fs::path> present = {"/x/film.part1.rar", "/x/film.part2.rar", "/x/film.part3.rar",
                                        "/x/big.part01.rar", "/x/big.part02.rar", "/x/Mixed.PART1.RAR",
                                        "/x/Mixed.PART2.RAR"};
    const auto exists = [&](const fs::path& p) { return present.count(p) > 0; };
    const std::vector<fs::path> film = {"/x/film.part1.rar", "/x/film.part2.rar", "/x/film.part3.rar"};
    CHECK(af::volumes("/x/film.part2.rar", exists) == film);  // whichever volume was picked
    CHECK(af::volumes("/x/film.part1.rar", exists) == film);
    CHECK(af::volumes("/x/big.part02.rar", exists) == std::vector<fs::path>{"/x/big.part01.rar", "/x/big.part02.rar"});
    CHECK(af::volumes("/x/Mixed.PART2.RAR", exists) ==
          std::vector<fs::path>{"/x/Mixed.PART1.RAR", "/x/Mixed.PART2.RAR"});
    CHECK(af::volumes("/x/lone.part4.rar", exists) == std::vector<fs::path>{"/x/lone.part4.rar"});  // no part 1
    CHECK(af::volumes("/x/plain.rar", exists) == std::vector<fs::path>{"/x/plain.rar"});
    CHECK(af::volumes("/x/a.7z", exists) == std::vector<fs::path>{"/x/a.7z"});

    CHECK(af::base_name("/x/film.part2.rar") == "film");
    CHECK(af::base_name("/x/big.part01.rar") == "big");
    CHECK(af::base_name("/x/report.final.7z") == "report.final");
    CHECK(af::base_name("/x/plain.rar") == "plain");
    CHECK(af::base_name("/x/a.zip") == "a");
}

TEST_CASE("an old-style RAR set is name.rar, name.r00, name.r01 ...: read from name.rar whichever was picked",
          "[ops][archives][7z-rar]") {
    std::set<fs::path> present = {"/x/film.rar", "/x/film.r00", "/x/film.r01", "/x/film.r02", "/x/LOUD.RAR",
                                  "/x/LOUD.R00", "/x/lone.r03", "/x/single.rar", "/x/single.r01"};
    const auto exists = [&](const fs::path& p) { return present.count(p) > 0; };
    const std::vector<fs::path> film = {"/x/film.rar", "/x/film.r00", "/x/film.r01", "/x/film.r02"};
    CHECK(af::volumes("/x/film.rar", exists) == film);
    CHECK(af::volumes("/x/film.r01", exists) == film);
    CHECK(af::volumes("/x/film.r02", exists) == film);
    CHECK(af::volumes("/x/LOUD.R00", exists) == std::vector<fs::path>{"/x/LOUD.RAR", "/x/LOUD.R00"});
    CHECK(af::volumes("/x/LOUD.RAR", exists) == std::vector<fs::path>{"/x/LOUD.RAR", "/x/LOUD.R00"});
    CHECK(af::volumes("/x/lone.r03", exists) == std::vector<fs::path>{"/x/lone.r03"});  // no first volume
    CHECK(af::volumes("/x/single.rar", exists) == std::vector<fs::path>{"/x/single.rar"});  // no .r00: one archive
    // past .r99 WinRAR goes on with .s00
    for (int i = 0; i < 100; ++i) {
        present.insert("/x/big.r" + std::string(i < 10 ? "0" : "") + std::to_string(i));
    }
    present.insert("/x/big.rar");
    present.insert("/x/big.s00");
    present.insert("/x/big.s01");
    const auto big = af::volumes("/x/big.r42", exists);
    REQUIRE(big.size() == 103);
    CHECK(big.front() == fs::path("/x/big.rar"));
    CHECK(big[100] == fs::path("/x/big.r99"));
    CHECK(big.back() == fs::path("/x/big.s01"));
    CHECK(af::base_name("/x/film.r01") == "film");
    CHECK(af::base_name("/x/LOUD.R00") == "LOUD");
    CHECK(af::base_name("/x/film.rar") == "film");
}

// ---- 7z ----

TEST_CASE("a 7z archive is extracted with its folders, contents and times", "[ops][archives][7z-rar]") {
    OpFixture f;
    const std::string big = random_bytes(300'000, 11);
    for (const char* compression : {"lzma2", "lzma1", "ppmd", "deflate", "bzip2", "copy"}) {
        INFO(compression);
        const fs::path out_dir = f.make(std::string("out-") + compression);
        write_file(out_dir / "Pack.7z", seven_zip({folder("docs"), file("docs/readme.txt", "hello"), folder("docs/empty"),
                                                   file("data.bin", big), file("top.txt", "top", 1'500'000'000)},
                                                  compression));
        const Handle h = f.run(Kind::Extract, {out_dir / "Pack.7z"}, out_dir);
        CHECK(joined(h.errors()).empty());
        CHECK(h.state() == State::Succeeded);
        REQUIRE(h.result().has_value());
        CHECK(*h.result() == out_dir / "Pack");  // several top-level items: a folder named after the archive
        const fs::path out = out_dir / "Pack";
        CHECK(tree(out) == "data.bin,docs,docs/empty,docs/readme.txt,top.txt");
        CHECK(read_file(out / "docs/readme.txt") == "hello");
        CHECK(read_file(out / "data.bin") == big);
        write_file(out_dir / "reference", "");
        set_mtime(out_dir / "reference", 1'500'000'000'000LL);
        CHECK(same_time(out / "top.txt", out_dir / "reference"));
    }
    f.check_no_temp_files();
}

TEST_CASE("a 7z archive with one top-level item lands as that item; to a folder always nests; nothing is replaced",
          "[ops][archives][7z-rar]") {
    OpFixture f;
    write_file(f.dst / "project.7z", seven_zip({folder("project"), file("project/a.txt", "a")}));
    const Handle here = f.run(Kind::Extract, {f.dst / "project.7z"}, f.dst);
    REQUIRE(here.result().has_value());
    CHECK(*here.result() == f.dst / "project");
    CHECK(read_file(f.dst / "project/a.txt") == "a");

    const Handle again = f.run(Kind::Extract, {f.dst / "project.7z"}, f.dst);  // never into the existing folder
    REQUIRE(again.result().has_value());
    CHECK(*again.result() != f.dst / "project");
    CHECK(read_file(*again.result() / "a.txt") == "a");

    const Handle folder = f.run(Kind::ExtractToFolder, {f.dst / "project.7z"}, f.src);
    REQUIRE(folder.result().has_value());
    CHECK(*folder.result() == f.src / "project");
    CHECK(read_file(f.src / "project/project/a.txt") == "a");
    f.check_no_temp_files();
}

TEST_CASE("7z entries that would leave the target are skipped and reported", "[ops][archives][7z-rar]") {
    OpFixture f;
    write_file(f.dst / "evil.7z", seven_zip({file("../escaped.txt", "x"), file("a/../../escaped2.txt", "x"), file("ok.txt", "x")}));
    const Handle h = f.run(Kind::Extract, {f.dst / "evil.7z"}, f.dst);
    INFO(joined(h.errors()));
    CHECK(h.errors().size() == 2);
    CHECK(!fs::exists(f.base / "escaped.txt"));
    CHECK(!fs::exists(f.base / "escaped2.txt"));
    CHECK(read_file(f.dst / "ok.txt") == "x");
    f.check_no_temp_files();
}

TEST_CASE("links in a 7z archive are left out and reported, never created", "[ops][archives][7z-rar][links]") {
    OpFixture f;
    write_file(f.dst / "links.7z", seven_zip({file("a.txt", "a"), symlink_entry("to-a", "a.txt"), symlink_entry("to-root", "/")}));
    const Handle h = f.run(Kind::ExtractToFolder, {f.dst / "links.7z"}, f.dst);
    INFO(joined(h.errors()));
    REQUIRE(h.errors().size() == 2);
    CHECK(h.errors()[0].find("Skipped link \"to-a\"") != std::string::npos);
    CHECK(tree(f.dst / "links") == "a.txt");
    CHECK(!fs::is_symlink(f.dst / "links/to-a"));
    f.check_no_temp_files();
}

TEST_CASE("7z files made by 7-Zip: LZMA2, Deflate, BZip2 and the ARM64 filter", "[ops][archives][7z-rar]") {
    OpFixture f;
    copy_in("7z/lzma2.7z", f.dst);
    copy_in("7z/arm64-lzma2.7z", f.dst);
    const Handle lzma2 = f.run(Kind::Extract, {f.dst / "lzma2.7z"}, f.dst);
    CHECK(joined(lzma2.errors()).empty());
    REQUIRE(lzma2.result().has_value());
    CHECK(*lzma2.result() == f.dst / "file1");
    const std::string text = read_file(f.dst / "file1");
    CHECK(text.size() == 2844);
    CHECK(fnv(text) == 0x7c1396d4c2c38544ULL);
    const Handle arm = f.run(Kind::Extract, {f.dst / "arm64-lzma2.7z"}, f.dst);
    CHECK(joined(arm.errors()).empty());
    const std::string program = read_file(f.dst / "hw-arm64");
    CHECK(program.size() == 70368);
    CHECK(fnv(program) == 0xca988922c759d9aaULL);
    // the same file1, packed with Deflate and with BZip2 (libarchive needs zlib and bzip2 for them)
    for (const char* name : {"deflate", "bzip2"}) {
        INFO(name);
        const fs::path out_dir = f.make(name);
        copy_in(std::string("7z/") + name + ".7z", out_dir);
        const Handle h = f.run(Kind::Extract, {out_dir / (std::string(name) + ".7z")}, out_dir);
        CHECK(joined(h.errors()).empty());
        CHECK(h.state() == State::Succeeded);
        const std::string same = read_file(out_dir / "file1");
        CHECK(same.size() == 2844);
        CHECK(fnv(same) == 0x7c1396d4c2c38544ULL);
    }
    f.check_no_temp_files();
}

TEST_CASE("7z names that aren't ASCII are extracted also when the app runs in the C locale",
          "[ops][archives][7z-rar]") {
    // libarchive converts 7z names (UTF-16) through the thread's character set: in "C" (an app started from the macOS
    // Finder, or without LANG) every name failed and the entries were dropped while the extract "succeeded"
    OpFixture f;
    copy_in("7z/names.7z", f.dst);
    const std::string before = std::setlocale(LC_ALL, nullptr);
    std::setlocale(LC_ALL, "C");
    const Handle h = f.run(Kind::ExtractToFolder, {f.dst / "names.7z"}, f.dst);
    std::setlocale(LC_ALL, before.c_str());
    INFO(h.failure() << " / " << joined(h.errors()));
    CHECK(h.errors().empty());
    CHECK(h.state() == State::Succeeded);
    const fs::path out = f.dst / "names";
    CHECK(read_file(out / fs_util::from_utf8("Zomer \u2600\uFE0F/na\u00EFve.txt")) == "na\u00EFve\n");
    CHECK(read_file(out / fs_util::from_utf8("\u65E5\u672C\u8A9E.txt")) == "nihongo\n");
    f.check_no_temp_files();
}

TEST_CASE("encrypted archives are refused with a message and leave nothing behind", "[ops][archives][7z-rar]") {
    OpFixture f;
    for (const char* name : {"7z/encrypted.7z", "7z/encrypted-header.7z", "rar/rar5-encrypted.rar",
                             "rar/rar4-encrypted.rar"}) {
        INFO(name);
        const fs::path dir = f.make(fs_util::to_utf8(fs::path(name).stem()));
        const fs::path archive = copy_in(name, dir);
        const std::string before = read_file(archive);
        const Handle h = f.run(Kind::Extract, {archive}, dir);
        const std::string why = h.failure() + joined(h.errors());
        INFO(why);
        // like any archive that can't be extracted: an error of the operation (one bad archive doesn't stop others)
        CHECK(why.find("This archive is encrypted: fileEm can't extract password-protected archives.") !=
              std::string::npos);
        CHECK(!h.result().has_value());
        CHECK(tree(dir) == fs_util::to_utf8(archive.filename()));  // nothing half-extracted
        CHECK(read_file(archive) == before);
    }
    f.check_no_temp_files();
}

TEST_CASE("damaged and cut off 7z archives fail without leaving anything", "[ops][archives][7z-rar]") {
    OpFixture f;
    const std::string good = seven_zip({file("a.txt", random_bytes(50'000, 3)), file("b.txt", "b")});
    write_file(f.dst / "cut.7z", good.substr(0, good.size() / 2));
    write_file(f.dst / "garbage.7z", "7z\xBC\xAF\x27\x1C but not really");
    // no format recognised at all: reading the failure must not crash (libarchive's format pointer is then invalid)
    write_file(f.dst / "text.7z", "not an archive");
    write_file(f.dst / "text.rar", "not an archive either");
    for (const char* name : {"cut.7z", "garbage.7z", "text.7z", "text.rar"}) {
        INFO(name);
        const Handle h = f.run(Kind::Extract, {f.dst / name}, f.dst);
        INFO(h.failure() << " / " << joined(h.errors()));
        CHECK((h.state() == State::Failed || !h.errors().empty()));
        CHECK(!h.result().has_value());
    }
    CHECK(tree(f.dst) == "cut.7z,garbage.7z,text.7z,text.rar");
    f.check_no_temp_files();
}

TEST_CASE("the free space check counts what a 7z archive declares", "[ops][archives][7z-rar]") {
    OpFixture f;
    write_file(f.dst / "big.7z", seven_zip({file("zeros.bin", std::string(2'000'000, '\0'))}));
    FileOperation op(Kind::Extract, {f.dst / "big.7z"}, f.dst, f.fail);
    op.set_free_space([](const fs::path&) { return std::optional<std::uint64_t>(1'000'000); });
    op.run();
    INFO(op.handle().failure() << " / " << joined(op.handle().errors()));
    CHECK(op.handle().failure().find("Not enough free space") != std::string::npos);
    CHECK(tree(f.dst) == "big.7z");
    f.check_no_temp_files();
}

// ---- RAR ----

TEST_CASE("RAR 4: files and folders are extracted, the link is left out", "[ops][archives][7z-rar]") {
    OpFixture f;
    copy_in("rar/rar4.rar", f.dst);
    const Handle h = f.run(Kind::Extract, {f.dst / "rar4.rar"}, f.dst);
    INFO(joined(h.errors()));
    REQUIRE(h.errors().size() == 1);
    CHECK(h.errors()[0].find("Skipped link \"testlink\"") != std::string::npos);
    REQUIRE(h.result().has_value());
    CHECK(*h.result() == f.dst / "rar4");
    CHECK(tree(f.dst / "rar4") == "test.txt,testdir,testdir/test.txt,testemptydir");
    CHECK(read_file(f.dst / "rar4/test.txt") == "test text document\r\n");
    CHECK(read_file(f.dst / "rar4/testdir/test.txt") == "test text document\r\n");
    f.check_no_temp_files();
}

TEST_CASE("RAR 5: compressed and solid archives", "[ops][archives][7z-rar]") {
    OpFixture f;
    copy_in("rar/rar5.rar", f.dst);
    copy_in("rar/rar5-solid.rar", f.dst);
    const Handle one = f.run(Kind::Extract, {f.dst / "rar5.rar"}, f.dst);
    CHECK(joined(one.errors()).empty());
    const std::string bin = read_file(f.dst / "test.bin");
    CHECK(bin.size() == 1200);
    CHECK(fnv(bin) == 0x2cc1f16cf1e8e438ULL);

    const Handle solid = f.run(Kind::ExtractToFolder, {f.dst / "rar5-solid.rar"}, f.dst);
    CHECK(joined(solid.errors()).empty());
    const std::pair<const char*, std::uint64_t> files[] = {{"test1.bin", 0x990a8e413bc90e83ULL},
                                                           {"test2.bin", 0xd02db38efa4d5ce3ULL},
                                                           {"test3.bin", 0x998fc86554aa8d0bULL},
                                                           {"test4.bin", 0x65fcb6355daae8e3ULL}};
    for (const auto& [name, hash] : files) {
        INFO(name);
        const std::string content = read_file(f.dst / "rar5-solid" / name);
        CHECK(content.size() == 4096);
        CHECK(fnv(content) == hash);
    }
    f.check_no_temp_files();
}

TEST_CASE("RAR 5: symbolic links are left out, a hard link becomes a copy of its file",
          "[ops][archives][7z-rar][links]") {
    OpFixture f;
    copy_in("rar/rar5-symlink.rar", f.dst);
    const Handle links = f.run(Kind::Extract, {f.dst / "rar5-symlink.rar"}, f.dst);
    INFO(joined(links.errors()));
    CHECK(links.errors().size() == 2);  // symlink.txt and dirlink
    CHECK(tree(f.dst / "rar5-symlink") == "dir,file.txt");
    CHECK(read_file(f.dst / "rar5-symlink/file.txt") == "1234\n");

    copy_in("rar/rar5-hardlink.rar", f.dst);
    const Handle hard = f.run(Kind::Extract, {f.dst / "rar5-hardlink.rar"}, f.dst);
    INFO(joined(hard.errors()));
    CHECK(hard.errors().empty());
    const fs::path out = f.dst / "rar5-hardlink";
    CHECK(tree(out) == "file.txt,hardlink.txt");
    CHECK(read_file(out / "hardlink.txt") == read_file(out / "file.txt"));
    CHECK(fs::hard_link_count(out / "hardlink.txt") == 1);  // a copy, not a link into the archive's names
    f.check_no_temp_files();
}

TEST_CASE("an old-style RAR 4 set is extracted from name.rar, whichever volume was picked",
          "[ops][archives][7z-rar]") {
    OpFixture f;
    for (const char* name : {"old.rar", "old.r00", "old.r01"}) {
        copy_in(std::string("rar/") + name, f.src);
    }
    const Handle h = f.run(Kind::ExtractToFolder, {f.src / "old.r01"}, f.src);
    INFO(joined(h.errors()) << h.failure());
    CHECK(h.errors().empty());
    REQUIRE(h.result().has_value());
    CHECK(*h.result() == f.src / "old");
    const std::string page = read_file(f.src / "old" / "LibarchiveAddingTest.html");
    CHECK(page.size() == 20111);
    CHECK(fnv(page) == 0xa46dd6be00775a17ULL);
    // without its last volume the file can't be read through: nothing is left
    const fs::path cut = f.make("cut");
    copy_in("rar/old.rar", cut);
    copy_in("rar/old.r00", cut);
    const Handle part = f.run(Kind::Extract, {cut / "old.rar"}, cut);
    CHECK((part.state() == State::Failed || !part.errors().empty()));
    CHECK(tree(cut) == "old.r00,old.rar");
    f.check_no_temp_files();
}

TEST_CASE("a RAR archive in volumes is extracted from part 1, whichever part was picked", "[ops][archives][7z-rar]") {
    OpFixture f;
    for (int i = 1; i <= 8; ++i) {
        // the files' own names have one digit; real ones often have two: both are read
        copy_in("rar/volumes.part" + std::to_string(i) + ".rar", f.src);
        copy_in("rar/volumes.part" + std::to_string(i) + ".rar", f.dst, "film.part0" + std::to_string(i) + ".rar");
    }
    const auto check_out = [](const fs::path& bin) {
        const std::string cat = read_file(bin / "bsdcat_test");
        const std::string tar = read_file(bin / "bsdtar_test");
        CHECK(cat.size() == 144608);
        CHECK(fnv(cat) == 0x815d3902555f2827ULL);
        CHECK(tar.size() == 365672);
        CHECK(fnv(tar) == 0x4e095ae95772112bULL);
    };
    const Handle third = f.run(Kind::ExtractToFolder, {f.src / "volumes.part3.rar"}, f.src);
    INFO(joined(third.errors()) << third.failure());
    CHECK(third.errors().empty());
    REQUIRE(third.result().has_value());
    CHECK(*third.result() == f.src / "volumes");
    check_out(f.src / "volumes/home/antek/temp/build/unrar5/libarchive/bin");

    const Handle first = f.run(Kind::ExtractToFolder, {f.dst / "film.part01.rar"}, f.dst);
    CHECK(first.errors().empty());
    REQUIRE(first.result().has_value());
    CHECK(*first.result() == f.dst / "film");
    check_out(f.dst / "film/home/antek/temp/build/unrar5/libarchive/bin");

    // a volume missing in the middle: the archive can't be read through, and nothing is left
    const fs::path broken = f.make("broken");
    for (int i = 1; i <= 8; ++i) {
        if (i != 4) {
            copy_in("rar/volumes.part" + std::to_string(i) + ".rar", broken);
        }
    }
    const Handle gap = f.run(Kind::Extract, {broken / "volumes.part1.rar"}, broken);
    CHECK((gap.state() == State::Failed || !gap.errors().empty()));
    CHECK(!fs::exists(broken / "home"));
    CHECK(!fs::exists(broken / "volumes"));
    f.check_no_temp_files();
}

// ---- the executable flag ----

namespace {

unsigned mode_of(const fs::path& p) {
    return static_cast<unsigned>(fs::status(p).permissions()) & 07777u;
}

/// x exactly where r is (the umask decided r), and no setuid, setgid or sticky.
void check_runnable(const fs::path& p) {
    INFO(p.filename().string() << " " << std::oct << mode_of(p));
    const unsigned m = mode_of(p);
    CHECK((m & 0111u) != 0);
    CHECK((m & 0111u) == ((m & 0444u) >> 2));
    CHECK((m & 07000u) == 0);
}

void check_not_runnable(const fs::path& p) {
    INFO(p.filename().string() << " " << std::oct << mode_of(p));
    CHECK((mode_of(p) & 07111u) == 0);
}

}  // namespace

TEST_CASE("extracted programs stay runnable: x where the archive had it, never setuid",
          "[ops][archives][7z-rar][exec]") {
    OpFixture f;
    using fileem::testing::ZipEntrySpec;
    std::vector<ZipEntrySpec> zip(5);
    zip[0].name = "run.sh";
    zip[0].data = "#!/bin/sh\necho hi\n";
    zip[0].host = 3;
    zip[0].unix_mode = 0100755;
    zip[1].name = "plain.txt";
    zip[1].data = "text";
    zip[1].host = 3;
    zip[1].unix_mode = 0100644;
    zip[2].name = "suid";
    zip[2].data = "x";
    zip[2].host = 3;
    zip[2].unix_mode = 0106755;  // setuid and setgid: never extracted as such
    zip[3].name = "owner-only";
    zip[3].data = "x";
    zip[3].host = 3;
    zip[3].unix_mode = 0100700;  // x for the owner: the others get it too where they may read
    zip[4].name = "fat.exe";
    zip[4].data = "MZ";
    zip[4].host = 0;  // made on Windows: the high half means nothing
    zip[4].unix_mode = 0100755;
    write_file(f.src / "tools.zip", fileem::testing::build_zip(zip));
    const Handle z = f.run(Kind::ExtractToFolder, {f.src / "tools.zip"}, f.src);
    INFO(joined(z.errors()) << z.failure());
    REQUIRE(z.state() == State::Succeeded);
    check_runnable(f.src / "tools" / "run.sh");
    check_runnable(f.src / "tools" / "suid");
    check_runnable(f.src / "tools" / "owner-only");
    check_not_runnable(f.src / "tools" / "plain.txt");
    check_not_runnable(f.src / "tools" / "fat.exe");

    SevenZipEntry tool = file("bin/tool", "#!/bin/sh\n");
    tool.perm = 0755;
    write_file(f.dst / "kit.7z", seven_zip({folder("bin"), tool, file("bin/readme", "r")}));
    const Handle s = f.run(Kind::ExtractToFolder, {f.dst / "kit.7z"}, f.dst);
    REQUIRE(s.state() == State::Succeeded);
    check_runnable(f.dst / "kit" / "bin" / "tool");
    check_not_runnable(f.dst / "kit" / "bin" / "readme");
    f.check_no_temp_files();
}

TEST_CASE("a program zipped by Compress is runnable again after Extract", "[ops][archives][exec]") {
    OpFixture f;
    fs::create_directories(f.src / "app");
    write_file(f.src / "app" / "start.sh", "#!/bin/sh\n");
    write_file(f.src / "app" / "notes.txt", "n");
    fs::permissions(f.src / "app" / "start.sh", fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add);
    const Handle zipped = f.run(Kind::Compress, {f.src / "app"}, f.src);
    REQUIRE(zipped.state() == State::Succeeded);
    REQUIRE(zipped.result().has_value());
    const fs::path out = f.make("out");
    fs::rename(*zipped.result(), out / "app.zip");
    const Handle back = f.run(Kind::Extract, {out / "app.zip"}, out);
    REQUIRE(back.state() == State::Succeeded);
    check_runnable(out / "app" / "start.sh");
    check_not_runnable(out / "app" / "notes.txt");
}

// ---- the preview's listing (asked for 2026-12-08) ----

namespace {

namespace al = fileem::ops::archive_listing;

/// The listing's tree lines only (after the summary and the empty line), names and sizes without dates.
std::string tree_lines(const archive_tree::Listing& l) {
    archive_tree::Listing plain = l;
    for (auto& item : plain.items) {
        item.modified.reset();
    }
    const std::string text = archive_tree::to_text(plain);
    return text.substr(text.find("\n\n") + 2);
}

/// A tar archive compressed with gzip, written by libarchive.
std::string tar_gz(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string buffer(1 << 16, '\0');
    std::size_t used = 0;
    archive* a = archive_write_new();
    REQUIRE(archive_write_set_format_pax_restricted(a) == ARCHIVE_OK);
    REQUIRE(archive_write_add_filter_gzip(a) == ARCHIVE_OK);
    REQUIRE(archive_write_open_memory(a, buffer.data(), buffer.size(), &used) == ARCHIVE_OK);
    for (const auto& [name, content] : files) {
        archive_entry* entry = archive_entry_new();
        archive_entry_set_pathname_utf8(entry, name.c_str());
        archive_entry_set_filetype(entry, AE_IFREG);
        archive_entry_set_perm(entry, 0644);
        archive_entry_set_size(entry, static_cast<la_int64_t>(content.size()));
        REQUIRE(archive_write_header(a, entry) == ARCHIVE_OK);
        REQUIRE(archive_write_data(a, content.data(), content.size()) == static_cast<la_ssize_t>(content.size()));
        archive_entry_free(entry);
    }
    REQUIRE(archive_write_close(a) == ARCHIVE_OK);
    archive_write_free(a);
    buffer.resize(used);
    return buffer;
}

}  // namespace

TEST_CASE("the preview lists a 7z, ZIP, tar.gz and RAR archive's folders and files", "[ops][archives][listing]") {
    OpFixture f;
    const std::stop_token none;
    write_file(f.dst / "Pack.7z", seven_zip({folder("docs"), file("docs/readme.txt", "hello"), folder("docs/empty"),
                                             file("top.txt", "top"), symlink_entry("to-top", "top.txt")}));
    const auto seven = al::list(f.dst / "Pack.7z", al::MAX_ENTRIES, none);
    CHECK(seven.format == "7z");
    CHECK_FALSE(seven.truncated);
    CHECK(tree_lines(seven) == "docs/\n"
                               "  empty/\n"
                               "  readme.txt   5 bytes\n"
                               "to-top (link)\n"  // a link has no size of its own
                               "top.txt        3 bytes\n");
    const std::string text = archive_tree::to_text(seven);
    CHECK(text.starts_with("7z archive · 3 files, 2 folders · 8 bytes\n\n"));
    CHECK(text.find("readme.txt   5 bytes  ") != std::string::npos);  // with its date

    // ZIP: folders only implied by the names show too
    write_file(f.dst / "a.zip", build_zip({{"src/main.cpp", "int main"}, {"src/util/x.h", "x"}, {"b.txt", "bb"}}));
    const auto zip = al::list(f.dst / "a.zip", al::MAX_ENTRIES, none);
    CHECK(zip.format == "ZIP");
    CHECK(tree_lines(zip) == "src/\n"
                             "  util/\n"
                             "    x.h      1 byte\n"  // sizes are right-aligned
                             "  main.cpp  8 bytes\n"
                             "b.txt       2 bytes\n");

    write_file(f.dst / "c.tar.gz", tar_gz({{"one.txt", "1"}, {"d/two.txt", "22"}}));
    const auto tar = al::list(f.dst / "c.tar.gz", al::MAX_ENTRIES, none);
    CHECK(tar.format == "tar");
    CHECK(tree_lines(tar) == "d/\n  two.txt  2 bytes\none.txt     1 byte\n");

    copy_in("rar/rar4.rar", f.dst);
    const auto rar = al::list(f.dst / "rar4.rar", al::MAX_ENTRIES, none);
    CHECK(rar.format == "RAR");
    CHECK(tree_lines(rar).find("testdir/\n  test.txt") != std::string::npos);
    CHECK(tree_lines(rar).find("testlink (link)") != std::string::npos);

    // the second volume lists the whole set, from the first
    for (int i = 1; i <= 8; ++i) {
        copy_in("rar/volumes.part" + std::to_string(i) + ".rar", f.dst);
    }
    const auto volumes = al::list(f.dst / "volumes.part2.rar", al::MAX_ENTRIES, none);
    CHECK(tree_lines(volumes).find("bsdtar_test") != std::string::npos);
    CHECK(tree_lines(volumes).find("bsdcat_test") != std::string::npos);

    // bounded; and what isn't an archive says why
    const auto two = al::list(f.dst / "a.zip", 2, none);
    CHECK(two.truncated);
    CHECK(two.items.size() == 2);
    CHECK(archive_tree::to_text(two).find("(only the first 2 entries)") != std::string::npos);
    write_file(f.dst / "broken.7z", "not an archive");
    CHECK_THROWS_AS(al::list(f.dst / "broken.7z", al::MAX_ENTRIES, none), std::runtime_error);
    f.check_no_temp_files();
}

TEST_CASE("which archives the preview lists", "[ops][archives][listing]") {
    for (const char* name : {"a.zip", "A.ZIP", "b.7z", "c.rar", "c.r00", "d.jar", "e.tar", "f.tar.gz", "g.TGZ",
                             "h.tar.bz2", "i.tbz2", "j.tar.xz", "k.txz"}) {
        INFO(name);
        CHECK(al::listable(name));
    }
    for (const char* name : {"a.txt", "b.gz", "c.docx", "zip", "d.xz"}) {
        INFO(name);
        CHECK_FALSE(al::listable(name));
    }
}

// ---- the preview's archive browser: its tree, one entry read, chosen entries extracted (asked for 2026-12-11) ----

TEST_CASE("an archive's tree: paths, stored names, implied folders, folders first", "[ops][archives][listing]") {
    archive_tree::Listing l;
    l.format = "ZIP";
    l.items = {{"src/util/x.h", false, 1, {}, false, false},
               {"b.txt", false, 2, {}, false, false},
               {"src\\main.cpp", false, 8, {}, false, false},
               {"docs/", true, {}, {}, false, false},
               {"to-b", false, {}, {}, true, false}};
    const archive_tree::Tree t = archive_tree::build(l);
    CHECK(t.files == 4);
    CHECK(t.folders == 3);  // src, src/util (implied) and docs
    CHECK(t.summary == "ZIP archive · 4 files, 3 folders");  // the link has no size: no total
    // the rows in order, with their paths
    std::vector<std::string> rows;
    std::vector<std::size_t> order;
    for (std::size_t i = t.nodes[0].children.size(); i-- > 0;) {
        order.push_back(t.nodes[0].children[i]);
    }
    while (!order.empty()) {
        const auto n = order.back();
        order.pop_back();
        rows.push_back(t.nodes[n].path);
        for (std::size_t i = t.nodes[n].children.size(); i-- > 0;) {
            order.push_back(t.nodes[n].children[i]);
        }
    }
    CHECK(rows == std::vector<std::string>{"docs", "src", "src/util", "src/util/x.h", "src/main.cpp", "b.txt", "to-b"});
    const auto find = [&t](const std::string& path) -> const archive_tree::Node& {
        for (const auto& n : t.nodes) {
            if (n.path == path) {
                return n;
            }
        }
        FAIL("no node " << path);
        return t.nodes[0];
    };
    CHECK(find("src/main.cpp").entry == "src\\main.cpp");  // read by the name as stored
    CHECK(find("src/main.cpp").size == 8);
    CHECK(find("src/util").entry.empty());                  // implied by x.h only
    CHECK(find("src/util").directory);
    CHECK(find("docs").entry == "docs/");
    CHECK(find("to-b").link);
    CHECK(t.nodes[find("src/util/x.h").parent].path == "src/util");
}

TEST_CASE("one entry of a ZIP, 7z or tar.gz is read for the preview, bounded", "[ops][archives][listing]") {
    OpFixture f;
    const std::stop_token none;
    write_file(f.dst / "a.zip", build_zip({{"docs/readme.txt", "hello"}, {"docs/", ""}, {"big.bin", std::string(5000, 'x')}}));
    write_file(f.dst / "b.7z", seven_zip({folder("d"), file("d/one.txt", "one"), symlink_entry("link", "d/one.txt")}));
    write_file(f.dst / "c.tar.gz", tar_gz({{"t/two.txt", "22"}}));

    const auto text = [](const std::optional<std::vector<std::uint8_t>>& b) {
        REQUIRE(b.has_value());
        return std::string(b->begin(), b->end());
    };
    CHECK(text(al::read_entry(f.dst / "a.zip", "docs/readme.txt", 1000, none)) == "hello");
    CHECK(text(al::read_entry(f.dst / "b.7z", "d/one.txt", 1000, none)) == "one");
    CHECK(text(al::read_entry(f.dst / "c.tar.gz", "t/two.txt", 1000, none)) == "22");

    // never past the limit, whatever the header says
    CHECK_FALSE(al::read_entry(f.dst / "a.zip", "big.bin", 4999, none).has_value());
    CHECK(al::read_entry(f.dst / "a.zip", "big.bin", 5000, none)->size() == 5000);
    write_file(f.dst / "lies.zip", build_zip({{"small.txt", std::string(3000, 'y'), false, 0, 10}}));
    CHECK_FALSE(al::read_entry(f.dst / "lies.zip", "small.txt", 100, none).has_value());

    // what has no content of its own, or isn't there, says why
    CHECK_THROWS_AS(al::read_entry(f.dst / "a.zip", "docs/", 1000, none), std::runtime_error);
    CHECK_THROWS_AS(al::read_entry(f.dst / "a.zip", "missing.txt", 1000, none), std::runtime_error);
    CHECK_THROWS_AS(al::read_entry(f.dst / "b.7z", "link", 1000, none), std::runtime_error);
    CHECK_THROWS_AS(al::read_entry(f.dst / "b.7z", "d", 1000, none), std::runtime_error);
    write_file(f.dst / "junk.7z", "not an archive");
    CHECK_THROWS_AS(al::read_entry(f.dst / "junk.7z", "x", 1000, none), std::runtime_error);
    std::stop_source stopped;
    stopped.request_stop();
    CHECK_THROWS_AS(al::read_entry(f.dst / "a.zip", "docs/readme.txt", 1000, stopped.get_token()), std::runtime_error);
    f.check_no_temp_files();
}

TEST_CASE("chosen entries are extracted as themselves, without the folders above them", "[ops][archives][chosen]") {
    OpFixture f;
    write_file(f.src / "pack.zip", build_zip({{"proj/docs/readme.txt", "hello"},
                                              {"proj/docs/sub/a.txt", "a"},
                                              {"proj/top.txt", "top"},
                                              {"other.txt", "o"}}));
    write_file(f.src / "pack.7z", seven_zip({folder("proj"), folder("proj/docs"), file("proj/docs/readme.txt", "hello"),
                                             file("proj/docs/sub/a.txt", "a"), file("proj/top.txt", "top"),
                                             file("other.txt", "o")}));
    for (const char* name : {"pack.zip", "pack.7z"}) {
        INFO(name);
        const fs::path out = f.make(std::string("out-") + name);
        const auto run = [&](std::vector<std::string> entries, Kind kind = Kind::Extract) {
            FileOperation op(kind, {f.src / name}, out, f.fail);
            op.set_archive_entries(std::move(entries));
            op.run();
            return op.handle();
        };
        // a folder: it and everything in it
        const Handle folder = run({"proj/docs"});
        INFO(joined(folder.errors()) << folder.failure());
        CHECK(folder.state() == State::Succeeded);
        CHECK(folder.errors().empty());
        REQUIRE(folder.result().has_value());
        CHECK(*folder.result() == out / "docs");
        CHECK(tree(out) == "docs,docs/readme.txt,docs/sub,docs/sub/a.txt");
        CHECK(read_file(out / "docs/sub/a.txt") == "a");
        // a file deep down lands alone; a second one of the same name never replaces the first
        const Handle one = run({"proj/docs/sub/a.txt"});
        CHECK(one.state() == State::Succeeded);
        CHECK(*one.result() == out / "a.txt");
        const Handle again = run({"proj/docs/sub/a.txt"});
        REQUIRE(again.result().has_value());
        CHECK(*again.result() != out / "a.txt");
        CHECK(read_file(*again.result()) == "a");
        // several items, a file inside a chosen folder only once (in its folder)
        fs::remove_all(out);
        fs::create_directory(out);
        const Handle several = run({"proj/top.txt", "other.txt", "proj/docs", "proj/docs/readme.txt"});
        CHECK(several.errors().empty());
        CHECK(tree(out) == "docs,docs/readme.txt,docs/sub,docs/sub/a.txt,other.txt,top.txt");
        // to a folder named after the archive
        fs::remove_all(out);
        fs::create_directory(out);
        const Handle to_folder = run({"proj/top.txt"}, Kind::ExtractToFolder);
        CHECK(*to_folder.result() == out / "pack");
        CHECK(tree(out) == "pack,pack/top.txt");
    }
    f.check_no_temp_files();
    f.check_no_unexpected_conflict();
}

TEST_CASE("extracting chosen entries counts only them, and fails cleanly", "[ops][archives][chosen]") {
    OpFixture f;
    write_file(f.src / "pack.zip", build_zip({{"small.txt", "s"}, {"big.bin", std::string(2'000'000, 'b')}}));
    // the free space check: only the chosen entry's size counts
    {
        FileOperation op(Kind::Extract, {f.src / "pack.zip"}, f.dst, f.fail);
        op.set_archive_entries({"small.txt"});
        op.set_free_space([](const fs::path&) { return std::optional<std::uint64_t>(1'000'000); });
        op.run();
        CHECK(op.handle().state() == State::Succeeded);
        CHECK(op.handle().progress().items_total == 1);
        CHECK(tree(f.dst) == "small.txt");
    }
    // positive control: the big one doesn't fit
    {
        FileOperation op(Kind::Extract, {f.src / "pack.zip"}, f.dst, f.fail);
        op.set_archive_entries({"big.bin"});
        op.set_free_space([](const fs::path&) { return std::optional<std::uint64_t>(1'000'000); });
        op.run();
        CHECK(op.handle().failure().find("Not enough free space") != std::string::npos);
        CHECK(tree(f.dst) == "small.txt");
    }
    // nothing chosen is in the archive: reported, nothing left behind
    {
        FileOperation op(Kind::Extract, {f.src / "pack.zip"}, f.dst, f.fail);
        op.set_archive_entries({"missing.txt"});
        op.run();
        INFO(joined(op.handle().errors()));
        REQUIRE(op.handle().errors().size() == 1);
        CHECK(op.handle().errors()[0].find("not in this archive") != std::string::npos);
        CHECK_FALSE(op.handle().result().has_value());
    }
    // a damaged entry in the choice: nothing of the choice is placed, the archive stays
    write_file(f.src / "lies.zip", build_zip({{"d/ok.txt", "ok"}, {"d/bad.txt", std::string(3000, 'y'), false, 0, 10}}));
    {
        FileOperation op(Kind::Extract, {f.src / "lies.zip"}, f.dst, f.fail);
        op.set_archive_entries({"d"});
        op.run();
        CHECK(op.handle().errors().size() == 1);
        CHECK_FALSE(fs::exists(f.dst / "d"));
    }
    // an entry that leaves the target inside a chosen folder is skipped and reported, never written
    write_file(f.src / "evil.7z", seven_zip({file("d/ok.txt", "ok"), file("d/../../escaped.txt", "x")}));
    {
        FileOperation op(Kind::Extract, {f.src / "evil.7z"}, f.dst, f.fail);
        op.set_archive_entries({"d"});
        op.run();
        INFO(joined(op.handle().errors()));
        CHECK(op.handle().errors().size() == 1);
        CHECK(read_file(f.dst / "d/ok.txt") == "ok");
        CHECK_FALSE(fs::exists(f.base / "escaped.txt"));
        CHECK_FALSE(fs::exists(f.dst.parent_path() / "escaped.txt"));
    }
    CHECK(read_file(f.src / "pack.zip").size() > 0);
    f.check_no_temp_files();
}

TEST_CASE("a hard link among chosen RAR entries becomes a copy of its chosen file", "[ops][archives][chosen][links]") {
    OpFixture f;
    copy_in("rar/rar5-hardlink.rar", f.src);
    FileOperation op(Kind::Extract, {f.src / "rar5-hardlink.rar"}, f.dst, f.fail);
    op.set_archive_entries({"hardlink.txt", "file.txt"});
    op.run();
    INFO(joined(op.handle().errors()));
    CHECK(op.handle().errors().empty());
    CHECK(tree(f.dst) == "file.txt,hardlink.txt");
    CHECK(read_file(f.dst / "hardlink.txt") == read_file(f.dst / "file.txt"));
    // the link alone: its file isn't extracted, so it is reported
    const fs::path alone = f.make("alone");
    FileOperation op2(Kind::Extract, {f.src / "rar5-hardlink.rar"}, alone, f.fail);
    op2.set_archive_entries({"hardlink.txt"});
    op2.run();
    CHECK(op2.handle().errors().size() >= 1);
    CHECK_FALSE(fs::exists(alone / "hardlink.txt"));
    f.check_no_temp_files();
}

// ---- never stuck (the app "hung" on 2026-12-22 while files in a big solid 7z were previewed) ----

TEST_CASE("reading an entry of a solid 7z stops while it unpacks what lies before it", "[ops][archives][listing][hang]") {
    OpFixture f;
    constexpr std::size_t kBefore = 16u * 1024 * 1024;
    // "deflate": compressed files share one block, uncompressed ones ("copy") get one each
    write_file(f.dst / "solid.7z", seven_zip({file("before.bin", random_bytes(kBefore, 5)), file("last.txt", "last")}, "deflate"));
    std::atomic<std::uint64_t> all{0};
    const auto whole = al::read_entry(f.dst / "solid.7z", "last.txt", 1000, {}, &all);
    REQUIRE(whole.has_value());
    CHECK(std::string(whole->begin(), whole->end()) == "last");
    REQUIRE(all.load() > kBefore);  // it is one block: everything before the entry has to be read

    // the stop comes from another thread, so on a busy machine one may come too late: one in time is enough (without
    // the check inside the read none ever is)
    bool in_time = false;
    for (int attempt = 0; attempt < 10 && !in_time; ++attempt) {
        std::stop_source source;
        std::atomic<std::uint64_t> read{0};
        std::jthread stopper([&](const std::stop_token& ended) {
            while (read.load() < 256u * 1024 && !ended.stop_requested()) {
                std::this_thread::yield();
            }
            source.request_stop();
        });
        try {
            al::read_entry(f.dst / "solid.7z", "last.txt", 1000, source.get_token(), &read);
        } catch (const std::runtime_error&) {
            in_time = read.load() < kBefore / 2;
        }
    }
    CHECK(in_time);
}

TEST_CASE("cancelling Extract while a solid 7z unpacks leaves nothing and reports no damage", "[ops][archives][7z-rar][hang]") {
    OpFixture f;
    write_file(f.src / "solid.7z", seven_zip({file("before.bin", random_bytes(16u * 1024 * 1024, 6)), file("last.txt", "last")}, "deflate"));
    FileOperation op(Kind::Extract, {f.src / "solid.7z"}, f.dst, f.fail);
    op.set_archive_entries({"last.txt"});
    std::thread worker([&] { op.run(); });
    std::this_thread::sleep_for(5ms);
    op.handle().cancel();
    worker.join();
    // cancelled in time or just finished: never an error, never half an entry
    INFO(joined(op.handle().errors()) << op.handle().failure());
    CHECK(op.handle().errors().empty());
    CHECK(op.handle().failure().empty());
    CHECK((tree(f.dst).empty() || read_file(f.dst / "last.txt") == "last"));
    f.check_no_temp_files();
}

TEST_CASE("a pipe with the name of an archive is refused, never waited for", "[ops][archives][listing][hang]") {
    OpFixture f;
    for (const char* name : {"pipe.zip", "pipe.7z", "pipe.rar", "pipe.tar", "pipe.jar"}) {
        INFO(name);
        const fs::path pipe = f.dst / name;
        REQUIRE(::mkfifo(pipe.c_str(), 0600) == 0);
        auto listing = std::async(std::launch::async, [&] {
            try {
                al::list(pipe, 10, {});
                return false;
            } catch (const std::runtime_error&) {
                return true;
            }
        });
        const bool ended = listing.wait_for(5s) == std::future_status::ready;
        CHECK(ended);
        if (!ended) {
            ::close(::open(pipe.c_str(), O_WRONLY | O_NONBLOCK));  // lets the reader go
        }
        CHECK(listing.get());
    }
}
