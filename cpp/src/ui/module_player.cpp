#include "ui/module_player.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QMediaDevices>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

#include "img/music_source.h"

namespace fileem::ui {

namespace {

constexpr std::size_t kChunk = 1024;                    // frames rendered at a time
constexpr std::size_t kAhead = ModulePlayer::RATE / 2;  // frames rendered ahead at most: half a second
constexpr int kTickMs = 15;
constexpr qint64 kSinkBufferMs = 250;
constexpr qint64 kEmitEveryMs = 100;  // position_changed while playing

}  // namespace

/// What the player shares with its render thread. Never destroyed while the thread may still wake: the thread holds a
/// reference too.
struct ModulePlayer::State {
    std::unique_ptr<music::Source> module;
    std::mutex module_mutex;  // the source: rendering, seeking and changing songs
    std::atomic<unsigned> generation{0};  // a seek makes what was rendered before it worthless

    std::mutex mutex;  // the rest
    std::condition_variable wake;
    std::vector<float> ahead;  // rendered, not yet written: stereo frames, interleaved
    bool ended = false;        // the module rendered its last frame
    bool quit = false;

    void run() {
        std::vector<float> chunk(kChunk * 2);
        for (;;) {
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [this] { return quit || (!ended && ahead.size() < kAhead * 2); });
                if (quit) {
                    return;
                }
            }
            std::size_t n = 0;
            unsigned rendered_for = 0;
            {
                const std::lock_guard lock(module_mutex);
                rendered_for = generation.load();
                n = module->render(ModulePlayer::RATE, chunk.data(), kChunk);
            }
            const std::lock_guard lock(mutex);
            if (rendered_for != generation.load()) {
                continue;  // a seek came in between
            }
            ahead.insert(ahead.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(n * 2));
            if (n < kChunk) {
                ended = true;
            }
        }
    }
};

ModulePlayer::ModulePlayer(bool silent, QObject* parent) : QObject(parent), silent_(silent) {
    timer_.setInterval(kTickMs);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &ModulePlayer::tick);
}

ModulePlayer::~ModulePlayer() {
    close();
}

void ModulePlayer::open(std::unique_ptr<music::Source> module, qint64 duration_ms) {
    close();
    if (!module) {
        return;
    }
    duration_ms_ = std::max<qint64>(0, duration_ms);
    can_seek_ = module->can_seek();
    songs_ = std::max(1, module->songs());
    song_ = module->song();
    state_ = std::make_shared<State>();
    state_->module = std::move(module);
    // the thread keeps the state alive; closing tells it to quit and never waits for it (a slow render must not hold
    // up the UI)
    std::thread([state = state_] { state->run(); }).detach();

    if (!silent_) {
        const QAudioDevice device = QMediaDevices::defaultAudioOutput();
        QAudioFormat format;
        format.setSampleRate(RATE);
        format.setChannelCount(2);
        format.setSampleFormat(QAudioFormat::Float);
        if (!device.isNull() && device.isFormatSupported(format)) {
            sink_ = new QAudioSink(device, format, this);
            sink_->setBufferSize(static_cast<qsizetype>(RATE * kSinkBufferMs / 1000 * 2 * sizeof(float)));
            sink_->setVolume(muted_ ? 0.0 : 1.0);
        }
        // no device, or one that takes no float samples: it plays silent, in time
    }
    emit state_changed();
    emit position_changed();
}

void ModulePlayer::close() {
    timer_.stop();
    stop_sink();
    if (state_) {
        {
            const std::lock_guard lock(state_->mutex);
            state_->quit = true;
        }
        state_->wake.notify_all();
        state_.reset();
    }
    playing_ = false;
    at_end_ = false;
    duration_ms_ = 0;
    can_seek_ = false;
    songs_ = 1;
    song_ = 0;
    origin_ms_ = 0;
    written_ = 0;
    sink_base_ = 0;
    clock_base_ = 0;
    taken_ = 0;
    last_emitted_ = -1;
    unheard_.clear();
    heard_.clear();
}

void ModulePlayer::stop_sink() {
    if (sink_ != nullptr) {
        sink_->stop();
        delete sink_;
        sink_ = nullptr;
    }
    io_ = nullptr;
}

void ModulePlayer::play() {
    if (!state_ || playing_) {
        return;
    }
    if (at_end_) {
        // again from the start
        if (can_seek_) {
            seek(0);
        } else {
            select_song(song_);
        }
    }
    playing_ = true;
    if (sink_ != nullptr) {
        if (io_ != nullptr && sink_->state() == QAudio::SuspendedState) {
            sink_->resume();
        } else {
            if (sink_->state() != QAudio::StoppedState) {
                sink_->stop();
            }
            io_ = sink_->start();
            sink_base_ = written_;
        }
    } else {
        clock_base_ = written_;
        clock_.start();
    }
    timer_.start();
    tick();
    emit state_changed();
}

void ModulePlayer::pause() {
    if (!playing_) {
        return;
    }
    tick();  // what is due is played first
    playing_ = false;
    timer_.stop();
    if (sink_ != nullptr && io_ != nullptr) {
        sink_->suspend();
    }
    emit state_changed();
    emit position_changed();
}

void ModulePlayer::seek(qint64 ms) {
    if (!state_ || !can_seek_) {
        return;
    }
    double went = 0;
    {
        const std::lock_guard lock(state_->module_mutex);
        went = state_->module->seek(static_cast<double>(std::max<qint64>(0, ms)) / 1000.0);
        state_->generation.fetch_add(1);
    }
    restart_from(went);
}

bool ModulePlayer::select_song(int index) {
    if (!state_ || index < 0 || index >= songs_) {
        return false;
    }
    bool started = false;
    {
        const std::lock_guard lock(state_->module_mutex);
        started = state_->module->select_song(index);
        state_->generation.fetch_add(1);
    }
    if (started) {
        song_ = index;
    }
    restart_from(0);  // even when it didn't start: what was rendered ahead is gone
    emit state_changed();
    return started;
}

void ModulePlayer::restart_from(double seconds) {
    const double went = seconds;
    {
        const std::lock_guard lock(state_->mutex);
        state_->ahead.clear();
        state_->ended = false;
    }
    state_->wake.notify_all();
    origin_ms_ = static_cast<qint64>(went * 1000.0 + 0.5);
    written_ = 0;
    taken_ = 0;
    unheard_.clear();
    at_end_ = false;
    if (sink_ != nullptr && io_ != nullptr) {
        // what the sink holds is from before: dropped; playing, it starts again on what comes now (paused: on play)
        sink_->stop();
        io_ = nullptr;
        if (playing_) {
            io_ = sink_->start();
        }
    }
    sink_base_ = 0;
    clock_base_ = 0;
    if (playing_ && sink_ == nullptr) {
        clock_.start();
    }
    emit position_changed();
}

qint64 ModulePlayer::heard_frames() const {
    if (sink_ == nullptr) {
        return written_;  // silent: written by the clock when due, so heard when written
    }
    if (io_ == nullptr) {
        return sink_base_;
    }
    const qint64 played = sink_base_ + sink_->processedUSecs() * RATE / 1'000'000;
    return std::min(played, written_);
}

qint64 ModulePlayer::position() const {
    if (!state_) {
        return 0;
    }
    const qint64 ms = origin_ms_ + heard_frames() * 1000 / RATE;
    return duration_ms_ > 0 ? std::min(ms, duration_ms_) : ms;
}

void ModulePlayer::set_muted(bool muted) {
    muted_ = muted;
    if (sink_ != nullptr) {
        sink_->setVolume(muted ? 0.0 : 1.0);
    }
}

void ModulePlayer::tick() {
    if (!state_ || !playing_) {
        return;
    }
    // how many frames go out now: what the sink has room for, or what the clock says is due
    qint64 room = 0;
    if (sink_ != nullptr) {
        if (io_ == nullptr) {
            return;
        }
        room = sink_->bytesFree() / static_cast<qint64>(2 * sizeof(float));
    } else {
        room = clock_base_ + clock_.elapsed() * RATE / 1000 - written_;
    }
    std::vector<float> out;
    bool ended = false;
    {
        const std::lock_guard lock(state_->mutex);
        const auto n = static_cast<std::size_t>(std::clamp<qint64>(room, 0, static_cast<qint64>(state_->ahead.size() / 2)));
        out.assign(state_->ahead.begin(), state_->ahead.begin() + static_cast<std::ptrdiff_t>(n * 2));
        ended = state_->ended && state_->ahead.size() == n * 2;
    }
    qint64 frames = static_cast<qint64>(out.size() / 2);
    if (frames > 0 && io_ != nullptr) {
        const qint64 bytes = io_->write(reinterpret_cast<const char*>(out.data()), frames * 2 * qint64(sizeof(float)));
        frames = std::max<qint64>(0, bytes) / static_cast<qint64>(2 * sizeof(float));
        ended = ended && frames * 2 == static_cast<qint64>(out.size());
    }
    if (frames > 0) {
        {
            const std::lock_guard lock(state_->mutex);
            state_->ahead.erase(state_->ahead.begin(), state_->ahead.begin() + static_cast<std::ptrdiff_t>(frames * 2));
        }
        state_->wake.notify_all();
        unheard_.insert(unheard_.end(), out.begin(), out.begin() + static_cast<std::ptrdiff_t>(frames * 2));
        written_ += frames;
        // what nobody takes (the visualiser off) is not kept beyond a second
        const auto keep = static_cast<std::size_t>(RATE) * 2;
        if (unheard_.size() > keep) {
            const std::size_t drop = (unheard_.size() - keep) / 2 * 2;
            unheard_.erase(unheard_.begin(), unheard_.begin() + static_cast<std::ptrdiff_t>(drop));
            taken_ += static_cast<qint64>(drop / 2);
        }
    }
    // the end: all of it rendered and written, and (nearly: a sink's count of what it played lags a little) heard
    if (ended && (heard_frames() >= written_ - RATE / 50 ||
                  (sink_ != nullptr && sink_->state() == QAudio::IdleState))) {
        finish();
        return;
    }
    emit ticked();
    const qint64 now = position();
    if (last_emitted_ < 0 || std::abs(now - last_emitted_) >= kEmitEveryMs) {
        last_emitted_ = now;
        emit position_changed();
    }
}

void ModulePlayer::finish() {
    playing_ = false;
    at_end_ = true;
    timer_.stop();
    if (sink_ != nullptr && io_ != nullptr) {
        sink_->stop();
        io_ = nullptr;
    }
    origin_ms_ = duration_ms_ > 0 ? duration_ms_ : origin_ms_ + written_ * 1000 / RATE;
    written_ = 0;
    sink_base_ = 0;
    taken_ = 0;
    unheard_.clear();
    emit state_changed();
    emit position_changed();
}

std::span<const float> ModulePlayer::take_heard() {
    heard_.clear();
    const qint64 heard = heard_frames();
    if (heard <= taken_ || unheard_.empty()) {
        return heard_;
    }
    const auto frames = static_cast<std::size_t>(std::min<qint64>(heard - taken_, static_cast<qint64>(unheard_.size() / 2)));
    heard_.assign(unheard_.begin(), unheard_.begin() + static_cast<std::ptrdiff_t>(frames * 2));
    unheard_.erase(unheard_.begin(), unheard_.begin() + static_cast<std::ptrdiff_t>(frames * 2));
    taken_ += static_cast<qint64>(frames);
    return heard_;
}

}  // namespace fileem::ui
