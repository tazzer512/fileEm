#pragma once
// Helpers shared by the file operation tests (the private helpers of FileOperationTest.java).

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "core/file_entry.h"
#include "core/fs_util.h"
#include "core/os.h"
#include "ops/file_operation.h"
#include "ops/io_error.h"
#include "temp_dir.h"

#ifndef _WIN32
#include <unistd.h>
#endif

namespace fileem::testing {

namespace fs = std::filesystem;
using namespace fileem::ops;
using namespace std::chrono_literals;

/// Answers a conflict with Cancel and counts it: tests that expect none check `unexpected`.
class FailOnConflict final : public ConflictHandler {
public:
    Decision resolve(const fs::path&, const fs::path&, std::stop_token) override {
        ++count;
        return Decision{Resolution::Cancel, false};
    }
    std::atomic<int> count{0};
};

inline std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

inline std::string random_bytes(std::size_t size, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::string out(size, '\0');
    for (std::size_t i = 0; i < size; i += 8) {
        std::uint64_t v = rng();
        for (std::size_t k = 0; k < 8 && i + k < size; ++k) {
            out[i + k] = static_cast<char>(v & 0xFF);
            v >>= 8;
        }
    }
    return out;
}

/// "a,a/b,c": the relative names below `root` (UTF-8, '/' between folders), sorted, joined with commas.
inline std::string tree(const fs::path& root) {
    std::vector<std::string> names;
    for (const auto& e : fs::recursive_directory_iterator(root)) {
        // UTF-8, never .generic_string(): on Windows that goes through the ANSI code page and throws for other names
        std::string name = fileem::fs_util::to_utf8(fs::relative(e.path(), root));
#ifdef _WIN32
        std::replace(name.begin(), name.end(), '\\', '/');  // a separator there; a name's own character elsewhere
#endif
        names.push_back(std::move(name));
    }
    std::sort(names.begin(), names.end());
    std::string out;
    for (const auto& n : names) {
        out += out.empty() ? n : "," + n;
    }
    return out;
}

inline std::vector<fs::path> leftover_temp_files(const fs::path& root) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (fileem::fs_util::to_utf8(it->path().filename()).rfind(".fileem-", 0) == 0) {
            out.push_back(it->path());
        }
    }
    return out;
}

inline std::size_t count_files(const fs::path& root) {
    std::error_code ec;
    if (!fs::exists(root, ec)) {
        return 0;
    }
    std::size_t n = 0;
    for (const auto& e : fs::recursive_directory_iterator(root)) {
        if (e.is_regular_file()) {
            ++n;
        }
    }
    return n;
}

inline bool wait_for(const std::function<bool()>& condition, std::chrono::milliseconds timeout = 10s) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (!condition()) {
        if (std::chrono::steady_clock::now() > end) {
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

inline void set_mtime(const fs::path& p, std::int64_t unix_ms) {
    fs::last_write_time(p, fileem::file_time::to_file_clock(unix_ms));
}

/// A file's modification time in nanoseconds since its clock's epoch (Catch2 can't print libc++'s 128-bit one).
inline long long mtime_ns(const fs::path& p) {
    return static_cast<long long>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(fs::last_write_time(p).time_since_epoch()).count());
}

inline bool running_as_root() {
#ifdef _WIN32
    return false;
#else
    return ::geteuid() == 0;
#endif
}

/// The fixture of FileOperationTest: base/src and base/dst.
struct OpFixture {
    TempDir temp;
    fs::path base = temp.path();
    fs::path src = make("src");
    fs::path dst = make("dst");
    std::shared_ptr<FailOnConflict> fail = std::make_shared<FailOnConflict>();

    fs::path make(const std::string& name) {
        fs::create_directory(temp.path() / name);
        return temp.path() / name;
    }

    /// Creates a file over the fast-copy limit, so the chunked (cancellable, fsync-able) path is used.
    fs::path big_file(const fs::path& p, std::uint64_t seed) {
        fs::create_directories(p.parent_path());
        std::ofstream out(p, std::ios::binary);
        out << random_bytes(static_cast<std::size_t>(FileOperation::kFastCopyLimit) + 3 * 1024 * 1024 + 17, seed);
        return p;
    }

    Handle run(Kind kind, std::vector<fs::path> sources, const fs::path& target,
               std::shared_ptr<ConflictHandler> handler = nullptr) {
        FileOperation op(kind, std::move(sources), target, handler ? handler : fail);
        op.run();
        return op.handle();
    }

    void check_no_temp_files() {
        const auto left = leftover_temp_files(base);
        std::string names;
        for (const auto& p : left) {
            names += fileem::fs_util::to_utf8(p) + " ";
        }
        INFO("temp files left behind: " << names);
        CHECK(left.empty());
    }
    void check_no_unexpected_conflict() { CHECK(fail->count == 0); }
};

inline std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const auto& s : v) {
        out += out.empty() ? s : "; " + s;
    }
    return out;
}

}  // namespace fileem::testing
