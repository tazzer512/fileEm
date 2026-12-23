#include "ui/module_player.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QMediaDevices>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include "img/music_source.h"

namespace fileem::ui {

namespace {

constexpr std::size_t kChunk = 1024;                    // frames rendered at a time
constexpr std::size_t kAhead = ModulePlayer::RATE / 2;  // frames rendered ahead at most: half a second
constexpr int kTickMs = 15;
constexpr qint64 kSinkBufferMs = 250;
constexpr qint64 kEmitEveryMs = 100;  // position_changed while playing

/// The render threads that still run. Never freed: a thread may still wake its waiter while the app ends.
struct Running {
    std::mutex mutex;
    std::condition_variable none;
    int threads = 0;
};

Running& running() {
    static auto* r = new Running;
    return *r;
}

/// Runs when the app ends, before the tables the music libraries render with are freed (those of a source were made
/// before it was opened, and what was registered last runs first).
extern "C" void wait_for_renderers() {
    ModulePlayer::settled(std::chrono::seconds(2));
}

}  // namespace

/// What the player shares with its render thread. Never destroyed while the thread may still wake: the thread holds a
/// reference too.
struct ModulePlayer::State {
    std::atomic<bool> hurry{false};         // a newer request or the end waits: a long seek is left on the way
    std::unique_ptr<music::Source> module;  // the render thread's alone: it renders, seeks and changes songs

    std::mutex mutex;  // the rest; never held while the source works
    std::condition_variable wake;
    std::vector<float> ahead;  // rendered, not yet written: stereo frames, interleaved
    bool channels_wanted = false;
    int channels = 0;           // how many the source gives apart...
    std::vector<float> apart;   // ...their samples, interleaved, since the last request...
    std::size_t apart_from = 0;  // ...from this one on
    std::size_t rendered = 0;    // frames since the last request
    bool ended = false;        // the module rendered its last frame
    bool quit = false;
    std::optional<int> song_wanted;  // first this, then the seek
    std::optional<double> seek_wanted;
    unsigned generation = 0;  // each request makes what was rendered before it worthless
    bool answered = false;    // the last request was carried out: where it went
    double answer_seconds = 0;
    int answer_song = 0;

    /// UI thread: asks for a song or a place, in place of a request not carried out yet.
    void ask(std::optional<int> song, std::optional<double> seek) {
        {
            const std::lock_guard lock(mutex);
            if (song) {
                song_wanted = song;
            }
            seek_wanted = seek;
            ++generation;
            answered = false;
            ahead.clear();
            ended = false;
            hurry = true;
            forget_channels();
        }
        wake.notify_all();
    }

    /// Locked: what was kept of the channels belongs to what played before.
    void forget_channels() {
        apart.clear();
        apart_from = 0;
        rendered = 0;
    }

    /// Locked: `samples` of the channels were rendered with the last `frames` frames.
    void keep_channels(std::span<const float> samples, std::size_t frames) {
        constexpr std::size_t kMost = 4 * ModulePlayer::RATE / music::Source::CHANNEL_STEP;
        if (channels > 0) {
            const auto each = static_cast<std::size_t>(channels);
            if (apart.empty()) {
                apart_from = rendered / music::Source::CHANNEL_STEP;
            }
            apart.insert(apart.end(), samples.begin(), samples.end());
            if (apart.size() / each > 2 * kMost) {
                const std::size_t drop = apart.size() / each - kMost;
                apart.erase(apart.begin(), apart.begin() + static_cast<std::ptrdiff_t>(drop * each));
                apart_from += drop;
            }
        }
        rendered += frames;
    }

    void run() {
        bool keeps = false;  // whether the source was asked to keep its channels
        std::vector<float> chunk(kChunk * 2);
        std::unique_lock lock(mutex);
        for (;;) {
            wake.wait(lock, [this] {
                return quit || song_wanted || seek_wanted || (!ended && ahead.size() < kAhead * 2);
            });
            if (quit) {
                return;
            }
            const unsigned asked = generation;
            const auto song = std::exchange(song_wanted, std::nullopt);
            const auto seek = std::exchange(seek_wanted, std::nullopt);
            hurry = false;
            const bool wants = channels_wanted;
            lock.unlock();
            if (song || seek) {
                if (song) {
                    module->select_song(*song);  // when it doesn't start, the answer says which song it is
                }
                const double went = seek ? module->seek(*seek, [this] { return hurry.load(); }) : 0.0;
                const int now = module->song();
                lock.lock();
                if (asked == generation) {
                    answered = true;
                    answer_seconds = went;
                    answer_song = now;
                }
                continue;
            }
            if (wants != keeps) {
                keeps = wants;
                const int apart_now = module->want_channels(wants);
                lock.lock();
                channels = apart_now;
                apart.clear();
                continue;
            }
            const std::size_t n = module->render(ModulePlayer::RATE, chunk.data(), kChunk);
            lock.lock();
            if (asked != generation) {
                continue;  // a request came in between
            }
            keep_channels(module->channel_samples(), n);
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
    answer_timer_.setInterval(kTickMs);
    connect(&answer_timer_, &QTimer::timeout, this, &ModulePlayer::take_answer);
}

ModulePlayer::~ModulePlayer() {
    close();
}

bool ModulePlayer::settled(std::chrono::milliseconds wait) {
    std::unique_lock lock(running().mutex);
    return running().none.wait_for(lock, wait, [] { return running().threads == 0; });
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
    state_->channels_wanted = channels_wanted_;
    // the thread keeps the state alive; closing tells it to quit and never waits for it (a slow render must not hold
    // up the UI)
    std::atexit(wait_for_renderers);
    {
        const std::lock_guard lock(running().mutex);
        ++running().threads;
    }
    std::thread([state = state_]() mutable {
        state->run();
        state.reset();  // the source goes, too, before this thread counts as ended
        const std::lock_guard lock(running().mutex);
        if (--running().threads == 0) {
            running().none.notify_all();
        }
    }).detach();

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
    answer_timer_.stop();
    stop_sink();
    if (state_) {
        {
            const std::lock_guard lock(state_->mutex);
            state_->quit = true;
            state_->hurry = true;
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
    ms = std::max<qint64>(0, ms);
    state_->ask(std::nullopt, static_cast<double>(ms) / 1000.0);
    restart_from(ms);
}

bool ModulePlayer::select_song(int index) {
    if (!state_ || index < 0 || index >= songs_) {
        return false;
    }
    state_->ask(index, std::nullopt);
    song_ = index;
    restart_from(0);
    emit state_changed();
    return true;
}

/// The render thread carried out the last seek or song change: from now on it plays what follows it.
void ModulePlayer::take_answer() {
    if (!state_) {
        answer_timer_.stop();
        return;
    }
    double seconds = 0;
    int song = 0;
    {
        const std::lock_guard lock(state_->mutex);
        if (!state_->answered) {
            return;
        }
        state_->answered = false;
        seconds = state_->answer_seconds;
        song = state_->answer_song;
    }
    answer_timer_.stop();
    origin_ms_ = static_cast<qint64>(seconds * 1000.0 + 0.5);
    if (playing_ && sink_ == nullptr) {
        clock_base_ = written_;
        clock_.start();  // the wait doesn't count
    }
    if (song != song_) {
        song_ = song;  // the one asked for didn't start
        emit state_changed();
    }
    emit position_changed();
}

void ModulePlayer::restart_from(qint64 ms) {
    answer_timer_.start();
    origin_ms_ = duration_ms_ > 0 ? std::min(ms, duration_ms_) : ms;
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
    if (!state_ || !playing_ || answer_timer_.isActive()) {
        return;  // paused, or what plays next isn't known yet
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
    emit finished();
}

void ModulePlayer::set_channels_wanted(bool on) {
    channels_wanted_ = on;
    if (state_) {
        const std::lock_guard lock(state_->mutex);
        state_->channels_wanted = on;  // from the next piece rendered on
    }
}

std::vector<std::vector<float>> ModulePlayer::channels_heard(std::size_t samples) const {
    if (!state_ || answer_timer_.isActive()) {
        return {};
    }
    const auto heard = static_cast<std::size_t>(std::max<qint64>(0, heard_frames())) / music::Source::CHANNEL_STEP;
    const std::lock_guard lock(state_->mutex);
    const auto each = static_cast<std::size_t>(state_->channels);
    std::vector<std::vector<float>> out(each, std::vector<float>(samples, 0.0F));
    for (std::size_t i = 0; i < samples && each > 0; ++i) {
        const std::size_t back = samples - i;
        if (heard < back || heard - back < state_->apart_from) {
            continue;
        }
        const std::size_t at = (heard - back - state_->apart_from) * each;
        for (std::size_t c = 0; c < each && at + c < state_->apart.size(); ++c) {
            out[c][i] = state_->apart[at + c];
        }
    }
    return out;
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
