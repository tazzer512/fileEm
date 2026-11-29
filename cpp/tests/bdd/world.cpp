#include "world.h"

#include <QString>
#include <atomic>
#include <cstdlib>
#include <system_error>

#include "driver.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace fileem::bdd {

namespace {

void set_env(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    ::setenv(name, value.c_str(), 1);
#endif
}

void restore_env(const char* name, const std::optional<std::string>& value) {
#ifdef _WIN32
    _putenv_s(name, value ? value->c_str() : "");
#else
    if (value) {
        ::setenv(name, value->c_str(), 1);
    } else {
        ::unsetenv(name);
    }
#endif
}

long process_id() {
#ifdef _WIN32
    return static_cast<long>(_getpid());
#else
    return static_cast<long>(::getpid());
#endif
}

}  // namespace

World::World() {
    static std::atomic<int> counter{0};
    namespace fs = std::filesystem;
    tmp_ = fs::temp_directory_path() / ("fileem-bdd-" + std::to_string(process_id()) + "-" + std::to_string(++counter));
    fs::remove_all(tmp_);
    fs::create_directories(tmp_);
    tmp_ = fs::canonical(tmp_);  // macOS-style /var links and Windows 8.3 names don't leak into comparisons
    // next to <tmp>, not in it: the folder under test must hold only what the scenario puts there
    config_ = tmp_.parent_path() / (tmp_.filename().string() + "-config");
    fs::remove_all(config_);
    fs::create_directories(config_);
    home_ = config_ / "home";
    fs::create_directories(home_);
    for (const char* name : {"HOME", "USERPROFILE"}) {
        // Qt's: MSVC deprecates std::getenv (C4996)
        (std::string(name) == "HOME" ? saved_home_ : saved_profile_) =
            qEnvironmentVariableIsSet(name) ? std::optional<std::string>(qEnvironmentVariable(name).toStdString())
                                            : std::nullopt;
    }
    set_env("HOME", home_.string());
    set_env("USERPROFILE", home_.string());
    set_env("FILEEM_CONFIG_DIR", config_.string());
    set_env("FILEEM_NO_LAUNCH", "1");
}

World::~World() {
    driver_.reset();
    restore_env("HOME", saved_home_);
    restore_env("USERPROFILE", saved_profile_);
    state_.clear();  // step state may still write (a queued save) or hold threads: before the folder goes
    std::error_code ec;
    std::filesystem::remove_all(tmp_, ec);
    std::filesystem::remove_all(config_, ec);
}

std::filesystem::path World::path(const std::string& relative) const {
    std::filesystem::path p = tmp_;
    std::size_t start = 0;
    while (start <= relative.size()) {
        const auto slash = relative.find('/', start);
        const auto part = relative.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (!part.empty()) {
            p /= std::filesystem::path(part);
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    return p;
}

Driver& World::app() {
    if (!driver_) {
        driver_ = std::make_unique<Driver>();
        driver_->start_main_window();
    }
    return *driver_;
}

void hide_dot_names(const std::filesystem::path& p) {
#ifdef _WIN32
    for (std::filesystem::path q = p; q.has_relative_path() && q.has_filename(); q = q.parent_path()) {
        const std::wstring name = q.filename().native();
        if (!name.empty() && name[0] == L'.' && name != L"." && name != L"..") {
            const DWORD attributes = ::GetFileAttributesW(q.c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES) {
                ::SetFileAttributesW(q.c_str(), attributes | FILE_ATTRIBUTE_HIDDEN);
            }
        }
    }
#else
    (void)p;
#endif
}

}  // namespace fileem::bdd
