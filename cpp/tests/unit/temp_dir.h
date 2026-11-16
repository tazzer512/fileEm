#pragma once
// A fresh temp folder for a test (the JUnit @TempDir): removed again when it goes out of scope.

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace fileem::testing {

class TempDir {
public:
    TempDir() {
        static std::atomic<int> counter{0};
#ifdef _WIN32
        const long pid = static_cast<long>(_getpid());
#else
        const long pid = static_cast<long>(::getpid());
#endif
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
    std::filesystem::create_symlink(target, link, ec);
    return !ec;
}

}  // namespace fileem::testing
