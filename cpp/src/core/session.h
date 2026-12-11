#pragma once
// The persisted settings: window layout, tabs, theme ... in one .properties file
// (`session.properties` in the config folder). Writes go to a
// temp file renamed into place, unchanged contents are not written again, and an older background
// write never replaces a newer save. Unknown keys are kept as they are.

#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "core/properties.h"

namespace fileem {

class Session {
public:
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    /// The user's session: `<config dir>/session.properties`.
    static std::unique_ptr<Session> load();
    /// Loads (or starts empty) a session stored at `file`. An unreadable or corrupt file starts
    /// with what could be read (nothing, usually) and reports on stderr.
    static std::unique_ptr<Session> load(const std::filesystem::path& file);

    const std::filesystem::path& file() const { return file_; }

    /// Writes the session now when it changed since the last save (or the last save failed).
    /// Never throws: a failure is reported on stderr and retried at the next save.
    void save();
    /// The same on a background thread, in order with other background saves. The returned future
    /// is valid() only when something was queued; wait on it for the write to finish.
    std::future<void> save_in_background();

    std::optional<std::string> get(std::string_view key) const;
    std::string get(std::string_view key, std::string_view def) const;
    int get_int(std::string_view key, int def) const;
    double get_double(std::string_view key, double def) const;
    bool get_bool(std::string_view key, bool def) const;

    void put(std::string_view key, std::string_view value);
    void put_int(std::string_view key, long long value);
    /// Written as "0.25", "1.0", "1.0E10" (see session_double_string).
    void put_double(std::string_view key, double value);
    void put_bool(std::string_view key, bool value);
    void remove_prefix(std::string_view prefix);

    /// Test seam: called on the writer thread before each background write is applied (to hold it).
    void set_before_background_write(std::function<void()> hook);

private:
    explicit Session(std::filesystem::path file) : file_(std::move(file)) {}

    struct Snapshot {
        properties::Entries entries;
        std::uint64_t number = 0;
    };
    std::optional<Snapshot> changed_snapshot();
    void write(const Snapshot& snapshot);
    void enqueue(std::packaged_task<void()> task);

    std::filesystem::path file_;

    mutable std::mutex mutex_;  // props_, last_saved_, number_
    properties::Entries props_;
    /// The contents last handed to a write; nullopt before the first save and after a failed one.
    std::optional<properties::Entries> last_saved_;
    std::uint64_t number_ = 0;

    std::mutex io_mutex_;  // one file write at a time

    std::mutex hook_mutex_;
    std::function<void()> before_background_write_;

    std::mutex writer_mutex_;  // the queue of background writes
    std::condition_variable_any writer_wake_;
    std::deque<std::packaged_task<void()>> writer_queue_;
    std::jthread writer_;  // declared last: stopped and joined first
};

/// A double as the session writes it: the shortest digits that read back the same, always with a fraction
/// ("1.0"), scientific ("1.0E7", "1.0E-4") outside 10^-3 .. 10^7.
std::string session_double_string(double value);

}  // namespace fileem
