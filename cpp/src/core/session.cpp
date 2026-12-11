#include "core/session.h"
#include "core/chars.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <system_error>

#include "core/fs_util.h"
#include "core/os.h"
#include "core/text.h"

namespace fileem {

namespace fs = std::filesystem;

std::string session_double_string(double value) {
    if (std::isnan(value)) {
        return "NaN";
    }
    if (std::isinf(value)) {
        return value < 0 ? "-Infinity" : "Infinity";
    }
    if (value == 0) {
        return std::signbit(value) ? "-0.0" : "0.0";
    }
    const double magnitude = std::fabs(value);
    char buffer[64];
    if (magnitude >= 1e-3 && magnitude < 1e7) {
        const auto r = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed);
        std::string s(buffer, r.ptr);
        if (s.find('.') == std::string::npos) {
            s += ".0";
        }
        return s;
    }
    // computerized scientific notation: d.dddE<exp>
    const auto r = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::scientific);
    std::string s(buffer, r.ptr);
    const auto e = s.find('e');
    std::string mantissa = s.substr(0, e);
    int exponent = std::stoi(s.substr(e + 1));
    if (mantissa.find('.') == std::string::npos) {
        mantissa += ".0";
    }
    return mantissa + "E" + std::to_string(exponent);
}

std::unique_ptr<Session> Session::load() {
    return load(os::config_dir() / "session.properties");
}

std::unique_ptr<Session> Session::load(const fs::path& file) {
    std::unique_ptr<Session> session(new Session(file));
    std::error_code ec;
    if (fs::is_regular_file(file, ec)) {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        if (!in && !in.eof()) {
            std::cerr << "Could not read session: " << fs_util::to_utf8(file) << "\n";
        } else {
            auto parsed = properties::parse(buffer.str());
            if (!parsed.ok()) {
                std::cerr << "Could not read session: " << parsed.error << "\n";
            }
            session->props_ = std::move(parsed.entries);
        }
    }
    return session;
}

Session::~Session() {
    writer_.request_stop();
    writer_wake_.notify_all();
    // the jthread joins after running what is queued
}

std::optional<Session::Snapshot> Session::changed_snapshot() {
    const std::lock_guard lock(mutex_);
    if (last_saved_ && *last_saved_ == props_) {
        return std::nullopt;
    }
    last_saved_ = props_;
    return Snapshot{props_, ++number_};
}

void Session::write(const Snapshot& snapshot) {
    const std::lock_guard io(io_mutex_);
    {
        const std::lock_guard lock(mutex_);
        if (snapshot.number != number_) {
            return;  // a newer snapshot was taken (and is or was written): don't overwrite it
        }
    }
    fs::path tmp;
    try {
        const std::string content =
            properties::store(snapshot.entries, "fileEm session", false, properties::properties_date_now());
        const fs::path parent = file_.parent_path();
        std::error_code ec;
        if (!parent.empty()) {
            fs::create_directories(parent, ec);
            if (ec) {
                throw std::runtime_error("cannot create " + fs_util::to_utf8(parent) + ": " + ec.message());
            }
        }
        std::random_device random;
        for (int attempt = 0; attempt < 100; ++attempt) {
            char name[40];
            std::snprintf(name, sizeof name, ".session-%08x%08x.tmp", random(), random());
            const fs::path candidate = parent / name;
            if (!fs::exists(candidate, ec)) {
                tmp = candidate;
                break;
            }
        }
        if (tmp.empty()) {
            throw std::runtime_error("no free temp name");
        }
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
            out.flush();
            if (!out) {
                throw std::runtime_error("cannot write " + fs_util::to_utf8(tmp));
            }
        }
        fs::rename(tmp, file_);  // atomic replace on POSIX; MoveFileEx(REPLACE_EXISTING) on Windows
        tmp.clear();
    } catch (const std::exception& e) {
        {
            const std::lock_guard lock(mutex_);
            if (snapshot.number == number_) {
                last_saved_.reset();  // try again next time
            }
        }
        std::cerr << "Could not save session: " << e.what() << "\n";
    }
    if (!tmp.empty()) {
        std::error_code ignored;
        fs::remove(tmp, ignored);
    }
}

void Session::save() {
    if (const auto snapshot = changed_snapshot()) {
        write(*snapshot);
    }
}

void Session::enqueue(std::packaged_task<void()> task) {
    const std::lock_guard lock(writer_mutex_);
    writer_queue_.push_back(std::move(task));
    if (!writer_.joinable()) {
        writer_ = std::jthread([this](std::stop_token token) {
            for (;;) {
                std::packaged_task<void()> next;
                {
                    std::unique_lock lock(writer_mutex_);
                    writer_wake_.wait(lock, token, [this] { return !writer_queue_.empty(); });
                    if (writer_queue_.empty()) {
                        return;  // stopped and nothing left to write
                    }
                    next = std::move(writer_queue_.front());
                    writer_queue_.pop_front();
                }
                next();
            }
        });
    }
    writer_wake_.notify_one();
}

std::future<void> Session::save_in_background() {
    auto snapshot = changed_snapshot();
    if (!snapshot) {
        return {};
    }
    std::packaged_task<void()> task([this, snapshot = std::move(*snapshot)] {
        std::function<void()> hook;
        {
            const std::lock_guard lock(hook_mutex_);
            hook = before_background_write_;
        }
        if (hook) {
            hook();
        }
        write(snapshot);
    });
    auto future = task.get_future();
    enqueue(std::move(task));
    return future;
}

void Session::set_before_background_write(std::function<void()> hook) {
    const std::lock_guard lock(hook_mutex_);
    before_background_write_ = std::move(hook);
}

std::optional<std::string> Session::get(std::string_view key) const {
    const std::lock_guard lock(mutex_);
    const auto it = props_.find(std::string(key));
    if (it == props_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::string Session::get(std::string_view key, std::string_view def) const {
    auto value = get(key);
    return value ? std::move(*value) : std::string(def);
}

int Session::get_int(std::string_view key, int def) const {
    const auto value = get(key);
    if (!value) {
        return def;
    }
    // Integer.parseInt: optional sign, decimal digits only, 32 bits
    const char* begin = value->data();
    const char* end = begin + value->size();
    if (begin != end && *begin == '+') {
        ++begin;
        if (begin != end && *begin == '-') {
            return def;
        }
    }
    int result = 0;
    const auto r = std::from_chars(begin, end, result);
    return r.ec == std::errc() && r.ptr == end && begin != end ? result : def;
}

double Session::get_double(std::string_view key, double def) const {
    const auto value = get(key);
    if (!value) {
        return def;
    }
    // Double.parseDouble: surrounding whitespace is ignored; NaN and Infinity; a trailing d/f/D/F
    std::string s = text::trim(*value);
    if (!s.empty() && (s.back() == 'd' || s.back() == 'D' || s.back() == 'f' || s.back() == 'F') &&
        s.find_first_of("xXpP") == std::string::npos) {
        s.pop_back();
    }
    if (s == "NaN" || s == "+NaN" || s == "-NaN") {
        return std::nan("");
    }
    if (s == "Infinity" || s == "+Infinity") {
        return HUGE_VAL;
    }
    if (s == "-Infinity") {
        return -HUGE_VAL;
    }
    const char* begin = s.data();
    const char* end = begin + s.size();
    if (begin != end && *begin == '+') {
        ++begin;
        if (begin != end && *begin == '-') {
            return def;
        }
    }
    double result = 0;
    const auto r = fileem::chars::from_chars(begin, end, result);
    return r.ec == std::errc() && r.ptr == end && begin != end ? result : def;
}

bool Session::get_bool(std::string_view key, bool def) const {
    const auto value = get(key);
    if (!value) {
        return def;
    }
    return text::to_lower(*value) == "true";
}

void Session::put(std::string_view key, std::string_view value) {
    const std::lock_guard lock(mutex_);
    props_[std::string(key)] = std::string(value);
}

void Session::put_int(std::string_view key, long long value) {
    put(key, std::to_string(value));
}

void Session::put_double(std::string_view key, double value) {
    put(key, session_double_string(value));
}

void Session::put_bool(std::string_view key, bool value) {
    put(key, value ? "true" : "false");
}

void Session::remove_prefix(std::string_view prefix) {
    const std::lock_guard lock(mutex_);
    for (auto it = props_.begin(); it != props_.end();) {
        if (std::string_view(it->first).starts_with(prefix)) {
            it = props_.erase(it);
        } else {
            ++it;
        }
    }
}

}  // namespace fileem
