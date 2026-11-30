// Tests of the thumbnails' toolkit-free half (Java Thumbnails): which files get one, load sizes, the
// pixel-bounded LRU, and the decoder threads that only decode what is wanted right now.
#include "img/thumbs.h"

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <functional>
#include <mutex>
#include <thread>

#include "temp_dir.h"

using namespace fileem;
using namespace fileem::img::thumbs;
using fileem::testing::TempDir;
using namespace std::chrono_literals;

namespace {

FileEntry file(const TempDir& dir, const std::string& name, const std::string& content = "x") {
    const auto p = dir.path() / name;
    std::ofstream(p, std::ios::binary) << content;
    return FileEntry::read(p);
}

Key key(const std::string& name, int load = 96, std::int64_t size = 1) {
    return {name, size, 0, load};
}

bool wait_for(const std::function<bool()>& condition, std::chrono::milliseconds limit = 5s) {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (!condition()) {
        if (std::chrono::steady_clock::now() > end) {
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

img::Image picture(int w = 2, int h = 2) {
    return img::Image(std::vector<std::uint8_t>(static_cast<std::size_t>(w * h * 4), 255), w, h);
}

}  // namespace

TEST_CASE("thumbnails load at fixed sizes: the next multiple of 32, 48 to 320", "[thumbs]") {
    CHECK(load_size(16) == 48);
    CHECK(load_size(48) == 64);  // 48 + 31 = 79 -> 64: Java's (px + 31) / 32 * 32
    CHECK(load_size(32) == 48);
    CHECK(load_size(64) == 64);
    CHECK(load_size(77) == 96);
    CHECK(load_size(96) == 96);
    CHECK(load_size(120) == 128);
    CHECK(load_size(192) == 192);
    CHECK(load_size(300) == 320);
    CHECK(load_size(320) == 320);
    CHECK(load_size(100000) == 320);
    CHECK(load_size(-5) == 48);
}

TEST_CASE("only image files of a size worth decoding get a thumbnail", "[thumbs]") {
    TempDir dir;
    CHECK(supports(file(dir, "a.png")));
    CHECK(supports(file(dir, "a.JPG")));
    CHECK(supports(file(dir, "red.psd")));
    CHECK(supports(file(dir, "x.cr2")));
    CHECK(supports(file(dir, "x.jp2")));
    CHECK(supports(file(dir, "x.ppm")));
    CHECK_FALSE(supports(file(dir, "a.txt")));
    CHECK_FALSE(supports(file(dir, "noext")));
    CHECK_FALSE(supports(file(dir, "empty.png", "")));  // nothing to decode
    std::filesystem::create_directory(dir.path() / "folder.png");
    CHECK_FALSE(supports(FileEntry::read(dir.path() / "folder.png")));
}

TEST_CASE("a changed file or another load size is another thumbnail", "[thumbs]") {
    TempDir dir;
    const FileEntry a = file(dir, "a.png", "one");
    CHECK(key_of(a, 96) == key_of(a, 96));
    CHECK(key_of(a, 96) == key_of(a, 90));  // the same load size
    CHECK_FALSE(key_of(a, 96) == key_of(a, 100));
    std::ofstream(dir.path() / "a.png", std::ios::binary) << "longer content";
    CHECK_FALSE(key_of(FileEntry::read(dir.path() / "a.png"), 96) == key_of(a, 96));
    KeyHash hash;
    CHECK(hash(key_of(a, 96)) == hash(key_of(a, 96)));
    CHECK(hash(key_of(a, 96)) != hash(key_of(a, 200)));
}

TEST_CASE("the cache is bounded by pixels and drops the least recently used", "[thumbs]") {
    PixelLru<int> cache(1000);
    cache.put(key("a"), 1, 400);
    cache.put(key("b"), 2, 400);
    REQUIRE(cache.get(key("a")) != nullptr);  // a is now more recent than b
    cache.put(key("c"), 3, 400);              // over budget: b goes
    CHECK(cache.contains(key("a")));
    CHECK_FALSE(cache.contains(key("b")));
    CHECK(cache.contains(key("c")));
    CHECK(cache.pixels() == 800);
    CHECK(*cache.get(key("c")) == 3);
    CHECK(cache.get(key("b")) == nullptr);
    cache.put(key("a"), 10, 100);  // replaced: its old pixels no longer count
    CHECK(cache.pixels() == 500);
    CHECK(*cache.get(key("a")) == 10);
    cache.put(key("huge"), 5, 5000);  // bigger than the budget: it does not stay
    CHECK(cache.size() == 0);
    CHECK(cache.pixels() == 0);
}

TEST_CASE("the workers decode the wishes in order and report each result", "[thumbs]") {
    std::atomic<int> notified{0};
    std::mutex m;
    std::vector<std::string> order;
    Workers workers([&] { ++notified; },
                    [&](const std::filesystem::path& p, int, std::stop_token) {
                        const std::lock_guard lock(m);
                        order.push_back(p.string());
                        return p == "bad" ? std::optional<img::Image>() : std::optional(picture());
                    },
                    1);
    int owner = 0;
    workers.want(&owner, {{key("one")}, {key("bad")}, {key("three")}});
    REQUIRE(wait_for([&] { return notified.load() >= 3; }));
    const auto done = workers.take_done();
    REQUIRE(done.size() == 3);
    CHECK(order == std::vector<std::string>{"one", "bad", "three"});
    CHECK(done[0].image.has_value());
    CHECK_FALSE(done[1].image.has_value());  // a failure
    CHECK_FALSE(done[1].stopped);
    CHECK(workers.take_done().empty());
    CHECK(workers.started().size() == 3);
    CHECK(workers.started()[0].second == 96);
}

TEST_CASE("what is no longer wanted is never decoded and a running decode is stopped", "[thumbs]") {
    std::atomic<bool> release{false};
    std::atomic<bool> first_started{false};
    std::atomic<bool> saw_stop{false};
    std::mutex m;
    std::vector<std::string> decoded;
    Workers workers([] {},
                    [&](const std::filesystem::path& p, int, std::stop_token stop) -> std::optional<img::Image> {
                        {
                            const std::lock_guard lock(m);
                            decoded.push_back(p.string());
                        }
                        if (p == "first") {
                            first_started = true;
                            while (!release && !stop.stop_requested()) {
                                std::this_thread::sleep_for(1ms);
                            }
                            saw_stop = stop.stop_requested();
                            return std::nullopt;
                        }
                        return picture();
                    },
                    1);
    int owner = 0;
    std::vector<Wish> page;
    for (int i = 0; i < 50; ++i) {
        page.push_back({key(i == 0 ? "first" : "old" + std::to_string(i))});
    }
    workers.want(&owner, page);
    REQUIRE(wait_for([&] { return first_started.load(); }));
    // scrolled away: only "new" is wanted now
    workers.want(&owner, {{key("new")}});
    REQUIRE(wait_for([&] { return saw_stop.load(); }));
    std::size_t results = 0;
    REQUIRE(wait_for([&] {
        results += workers.take_done().size();
        return results >= 2 && workers.running() == 0 && workers.waiting() == 0;
    }));
    const std::lock_guard lock(m);
    CHECK(decoded == std::vector<std::string>{"first", "new"});  // none of the 49 old ones
}

TEST_CASE("a stopped decode is reported as stopped, not as a failure", "[thumbs]") {
    std::atomic<bool> started{false};
    Workers workers([] {},
                    [&](const std::filesystem::path&, int, std::stop_token stop) -> std::optional<img::Image> {
                        started = true;
                        while (!stop.stop_requested()) {
                            std::this_thread::sleep_for(1ms);
                        }
                        return std::nullopt;
                    },
                    1);
    int owner = 0;
    workers.want(&owner, {{key("slow")}});
    REQUIRE(wait_for([&] { return started.load(); }));
    workers.forget(&owner);
    std::vector<Workers::Done> done;
    REQUIRE(wait_for([&] {
        for (auto& d : workers.take_done()) {
            done.push_back(std::move(d));
        }
        return !done.empty();
    }));
    CHECK(done[0].stopped);
    CHECK_FALSE(done[0].image.has_value());
}

// Seen under load in "a file without a picture is not decoded again until it changes": a view wished the file again
// after its decode ended but before the window collected the result; once taken out of `done` that wish looked new and
// a worker decoded the file a second time.
TEST_CASE("a wish repeated before its result is taken is not decoded again", "[thumbs]") {
    std::atomic<int> notified{0};
    std::mutex m;
    std::vector<std::string> order;
    Workers workers([&] { ++notified; },
                    [&](const std::filesystem::path& p, int, std::stop_token) {
                        const std::lock_guard lock(m);
                        order.push_back(p.string());
                        return std::optional<img::Image>();  // no picture: a failure the window records
                    },
                    1);
    int owner = 0;
    workers.want(&owner, {{key("bad")}});
    REQUIRE(wait_for([&] { return notified.load() >= 1 && workers.running() == 0; }));
    workers.want(&owner, {{key("bad")}});  // a repaint before the window collected
    REQUIRE(workers.take_done().size() == 1);
    int other = 0;
    workers.want(&other, {{key("next")}});  // another view's want wakes the workers; this owner's list stays as it was
    REQUIRE(wait_for([&] { return notified.load() >= 2 && workers.running() == 0; }));
    const std::lock_guard lock(m);
    CHECK(order == std::vector<std::string>{"bad", "next"});
}

TEST_CASE("two owners keep their own wishes", "[thumbs]") {
    std::atomic<int> count{0};
    Workers workers([] {}, [&](const std::filesystem::path&, int, std::stop_token) {
        ++count;
        return std::optional(picture());
    }, 1);
    int left = 0;
    int right = 0;
    workers.want(&left, {{key("l1")}});
    workers.want(&right, {{key("r1")}});  // does not replace the left side's wish
    REQUIRE(wait_for([&] { return count.load() == 2; }));
    CHECK(workers.take_done().size() == 2);
}

TEST_CASE("a decoder that throws costs one thumbnail", "[thumbs]") {
    std::atomic<int> notified{0};
    Workers workers([&] { ++notified; }, [](const std::filesystem::path& p, int, std::stop_token) -> std::optional<img::Image> {
        if (p == "boom") {
            throw std::runtime_error("damaged");
        }
        return picture();
    }, 1);
    int owner = 0;
    workers.want(&owner, {{key("boom")}, {key("fine")}});
    REQUIRE(wait_for([&] { return notified.load() >= 2; }));
    const auto done = workers.take_done();
    REQUIRE(done.size() == 2);
    CHECK_FALSE(done[0].image.has_value());
    CHECK(done[1].image.has_value());
}

TEST_CASE("destroying the workers never waits for a decode stuck for good", "[thumbs]") {
    // the decoder outlives the test: it only touches state it owns
    const auto started = std::make_shared<std::atomic<bool>>(false);
    const auto release = std::make_shared<std::atomic<bool>>(false);
    const auto left = std::make_shared<std::atomic<bool>>(false);
    const auto begin = std::chrono::steady_clock::now();
    {
        Workers workers([] {}, [started, release, left](const std::filesystem::path&, int, std::stop_token) -> std::optional<img::Image> {
            *started = true;
            while (!*release) {  // ignores the stop request, like a read on a dead mount
                std::this_thread::sleep_for(1ms);
            }
            *left = true;
            return std::nullopt;
        }, 1);
        int owner = 0;
        workers.want(&owner, {{key("stuck")}});
        REQUIRE(wait_for([&] { return started->load(); }));
    }
    CHECK(std::chrono::steady_clock::now() - begin < 4s);
    *release = true;  // the detached thread ends on its own
    CHECK(wait_for([&] { return left->load(); }));
}
