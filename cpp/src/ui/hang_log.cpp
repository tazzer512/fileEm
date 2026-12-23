#include "ui/hang_log.h"

#include <execinfo.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "core/app_info.h"

namespace fileem::ui {

namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

/// Asks the UI thread for its stack. Nothing else uses it, and a program that doesn't know it ignores it.
constexpr int kSignal = SIGURG;

std::mutex g_doing_mutex;
std::string g_doing;

// What the signal handler fills in: plain memory, nothing is allocated there.
std::array<void*, 100> g_frames{};
std::atomic<int> g_frame_count{0};
std::atomic<bool> g_wanted{false};

extern "C" void take_stack(int) {
    const int saved = errno;
    if (g_wanted.exchange(false)) {
        g_frame_count.store(::backtrace(g_frames.data(), static_cast<int>(g_frames.size())));
    }
    errno = saved;
}

std::string time_text() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&now, &tm);
    std::array<char, 32> buffer{};
    const std::size_t n = std::strftime(buffer.data(), buffer.size(), "%Y-%m-%d %H:%M:%S", &tm);
    return {buffer.data(), n};
}

std::string seconds_text(Clock::duration d) {
    const auto tenths = std::chrono::duration_cast<milliseconds>(d).count() / 100;
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " s";
}

/// The UI thread's call stack, one frame a line. Empty when it doesn't answer: stuck inside the kernel (a drive).
std::vector<std::string> stack_of(pthread_t thread) {
    g_frame_count.store(0);
    g_wanted.store(true);
    if (::pthread_kill(thread, kSignal) != 0) {
        g_wanted.store(false);
        return {};
    }
    for (int i = 0; i < 100 && g_frame_count.load() == 0; ++i) {
        std::this_thread::sleep_for(milliseconds(10));
    }
    g_wanted.store(false);
    const int n = g_frame_count.load();
    if (n <= 0) {
        return {};
    }
    char** names = ::backtrace_symbols(g_frames.data(), n);
    std::vector<std::string> out;
    if (names != nullptr) {
        out.assign(names, names + n);
        std::free(names);  // NOLINT: backtrace_symbols allocates it with malloc
    }
    return out;
}

/// Linux: each thread's name, state (R runs, D waits for a drive) and the processor time it has used.
std::vector<std::string> threads() {
    std::vector<std::string> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it("/proc/self/task", ec), end; !ec && it != end; it.increment(ec)) {
        std::ifstream in(it->path() / "stat");
        std::string line;
        std::getline(in, line);
        const auto open = line.find('(');
        const auto close = line.rfind(')');
        if (open == std::string::npos || close == std::string::npos || close < open) {
            continue;
        }
        std::istringstream rest(line.substr(close + 1));
        std::vector<std::string> fields{std::istream_iterator<std::string>(rest), {}};
        if (fields.size() < 13) {
            continue;
        }
        const long ticks = std::strtol(fields[11].c_str(), nullptr, 10) + std::strtol(fields[12].c_str(), nullptr, 10);
        out.push_back(line.substr(open + 1, close - open - 1) + " " + fields[0] + " " +
                      std::to_string(static_cast<double>(ticks) / static_cast<double>(::sysconf(_SC_CLK_TCK))) + " s");
    }
    return out;
}

}  // namespace

struct HangLog::State {
    std::filesystem::path file;
    milliseconds after{};
    pthread_t ui{};
    std::atomic<Clock::rep> beat{0};

    std::mutex mutex;
    std::condition_variable wake;
    bool quit = false;

    void add(const std::string& text) const {
        std::error_code ec;
        if (std::filesystem::file_size(file, ec) > MAX_BYTES && !ec) {
            std::filesystem::path old = file;
            old += ".old";
            std::filesystem::rename(file, old, ec);
        }
        std::ofstream(file, std::ios::app) << text << std::flush;
    }

    void report(Clock::duration silent) const {
        std::string text = "\n" + time_text() + "  fileEm " + std::string(app_info::version()) +
                           ": the window hasn't responded for " + seconds_text(silent) + "\n";
        {
            const std::lock_guard lock(g_doing_mutex);
            text += "last: " + (g_doing.empty() ? std::string("-") : g_doing) + "\n";
        }
        const auto frames = stack_of(ui);
        text += frames.empty() ? "stack: no answer (stuck in the system, waiting for a drive?)\n" : "stack:\n";
        for (const auto& f : frames) {
            text += "  " + f + "\n";
        }
        const auto all = threads();
        if (!all.empty()) {
            text += "threads (state, processor time):\n";
            for (const auto& t : all) {
                text += "  " + t + "\n";
            }
        }
        add(text);
    }

    void run() {
        const milliseconds step = std::max(milliseconds(10), after / 6);
        bool stuck = false;
        Clock::rep stuck_beat = 0;
        auto looked = Clock::now();
        std::unique_lock lock(mutex);
        while (!wake.wait_for(lock, step, [this] { return quit; })) {
            lock.unlock();
            const auto now = Clock::now();
            const bool slept = now - looked > step + after / 2;  // this thread stood still too: the whole computer did
            looked = now;
            const Clock::rep last = beat.load();
            const auto silent = now - Clock::time_point(Clock::duration(last));
            if (stuck && last != stuck_beat) {
                add(time_text() + "  the window responds again\n");
                stuck = false;
            } else if (!stuck && !slept && silent > after) {
                stuck = true;
                stuck_beat = last;
                report(silent);
            }
            lock.lock();
        }
    }
};

HangLog::HangLog(std::filesystem::path file, milliseconds after) : state_(std::make_shared<State>()) {
    state_->file = std::move(file);
    state_->after = after;
    state_->ui = ::pthread_self();
    state_->beat = Clock::now().time_since_epoch().count();

    std::array<void*, 4> warm{};
    ::backtrace(warm.data(), static_cast<int>(warm.size()));  // its first call loads a library: not in the handler
    struct sigaction action {};
    action.sa_handler = take_stack;
    action.sa_flags = SA_RESTART;  // whatever it interrupts goes on
    sigemptyset(&action.sa_mask);  // no "::": a macro in Apple's headers
    ::sigaction(kSignal, &action, nullptr);

    beat_.setInterval(std::max(milliseconds(10), after / 3));
    QObject::connect(&beat_, &QTimer::timeout, [state = state_.get()] {
        state->beat = Clock::now().time_since_epoch().count();
    });
    beat_.start();
    // detached: ending the app never waits for a log on a drive that doesn't answer
    std::thread([state = state_] { state->run(); }).detach();
}

HangLog::~HangLog() {
    {
        const std::lock_guard lock(state_->mutex);
        state_->quit = true;
    }
    state_->wake.notify_all();
}

void HangLog::doing(std::string what) {
    const std::lock_guard lock(g_doing_mutex);
    g_doing = std::move(what);
}

}  // namespace fileem::ui
