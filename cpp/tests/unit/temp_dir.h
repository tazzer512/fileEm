#pragma once
// A fresh temp folder for a test (the JUnit @TempDir): removed again when it goes out of scope.

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <unistd.h>

namespace fileem::testing {

class TempDir {
public:
    TempDir() {
        static std::atomic<int> counter{0};
        const long pid = static_cast<long>(::getpid());
        path_ = std::filesystem::temp_directory_path() /
                ("fileem-unit-" + std::to_string(pid) + "-" + std::to_string(++counter));
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
        path_ = std::filesystem::canonical(path_);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const { return path_; }
    std::filesystem::path operator/(const std::string& name) const { return path_ / name; }

private:
    std::filesystem::path path_;
};

inline void write_file(const std::filesystem::path& p, const std::string& content = "") {
    std::ofstream out(p, std::ios::binary);
    out << content;
}

/// Creates a symbolic link; false when the OS refuses (Windows without the privilege).
inline bool make_symlink(const std::filesystem::path& target, const std::filesystem::path& link) {
    std::error_code ec;
    if (std::filesystem::is_directory(target, ec)) {
        std::filesystem::create_directory_symlink(target, link, ec);  // Windows: a folder link is its own kind
    } else {
        std::filesystem::create_symlink(target, link, ec);
    }
    return !ec;
}

}  // namespace fileem::testing
