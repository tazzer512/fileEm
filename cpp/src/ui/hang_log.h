#pragma once
// Writes down where fileEm is stuck when its window doesn't respond, so a hang leaves evidence ("the app hung just now",
// 2026-12-22, left none). A timer on the UI thread says that it lives; a thread of this class's own notices when it stops
// and writes the UI thread's call stack, what it was doing and which threads use the processor to a file. The file
// stays on the computer: nothing is ever sent.

#include <QTimer>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

namespace fileem::ui {

class HangLog {
public:
    /// Made and destroyed on the UI thread, at most one at a time. `file` is added to; past MAX_BYTES it starts again,
    /// the old one kept as "<file>.old". `after`: how long without a sign of life is a hang.
    explicit HangLog(std::filesystem::path file, std::chrono::milliseconds after = std::chrono::seconds(3));
    ~HangLog();
    HangLog(const HangLog&) = delete;
    HangLog& operator=(const HangLog&) = delete;

    static constexpr std::uintmax_t MAX_BYTES = 256 * 1024;

    /// What the app is busy with from now on ("preview /home/me/x.7z"), for the log. Any thread; cheap.
    static void doing(std::string what);

private:
    struct State;
    std::shared_ptr<State> state_;  // shared with the thread, which may still be writing when this is gone
    QTimer beat_;
};

}  // namespace fileem::ui
