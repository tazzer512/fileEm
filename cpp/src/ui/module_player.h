#pragma once
// Plays music that is rendered here (img/music_source: tracker modules through libopenmpt, C64 SID tunes through
// libsidplayfp) for the preview's music view. A thread of its own renders
// the module a little ahead (never on the UI thread: a module with many channels can take a while), and a timer on the
// UI thread hands what is rendered to a QAudioSink (push mode). What the sink has played is the position, and the
// samples heard are handed to the visualiser (take_heard) when they are heard, not when they are rendered.
//
// Silent (tests, or no sound device): no sink; a clock consumes the samples in real time instead, so the player still
// plays in time and the visualiser still gets them.

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <chrono>
#include <memory>
#include <span>
#include <vector>

class QAudioSink;
class QIODevice;

namespace fileem::music {
class Source;
}

namespace fileem::ui {

class ModulePlayer : public QObject {
    Q_OBJECT

public:
    /// The rate modules are rendered at, stereo.
    static constexpr int RATE = 48000;

    /// `silent`: no sound device is used (see above).
    explicit ModulePlayer(bool silent, QObject* parent = nullptr);
    ~ModulePlayer() override;

    /// Plays `source` from its start, paused; the player owns it now (its render thread uses it). `duration_ms`: its
    /// length (0: not known).
    void open(std::unique_ptr<music::Source> source, qint64 duration_ms);
    /// Stops and forgets the module.
    void close();
    bool is_open() const { return state_ != nullptr; }

    void play();
    void pause();
    bool playing() const { return playing_; }
    /// The module played to its end (play() starts it again).
    bool at_end() const { return at_end_; }
    /// Moves to `ms` from the start; only a source that can seek moves. Done by the render thread: this never waits for
    /// it, and position() is what was asked for until it answers.
    void seek(qint64 ms);
    bool can_seek() const { return can_seek_; }
    /// The songs (subtunes) in it, and which one plays (0-based); select_song starts another from its start, playing
    /// on when it was playing.
    int songs() const { return songs_; }
    int song() const { return song_; }
    /// The render thread starts it, too; false when there is no such song.
    bool select_song(int index);
    qint64 position() const;
    qint64 duration() const { return duration_ms_; }
    void set_muted(bool muted);
    /// True when a sound device plays the module (false: silent).
    bool audible() const { return sink_ != nullptr; }

    /// Whether no render thread runs any more, waiting for up to `wait`: a closed player's goes on until the piece it
    /// renders is done. The app's end waits for it (at most 2 s), closing a player never does.
    static bool settled(std::chrono::milliseconds wait);

    /// The samples heard since the last call (stereo frames, interleaved, at RATE), for the visualiser.
    std::span<const float> take_heard();

    /// Its channels apart (a module's tracks, a SID's voices): kept only while wanted. channels_heard: the newest
    /// `samples` heard of each, at RATE / music::Source::CHANNEL_STEP; empty when the source can't give them.
    void set_channels_wanted(bool on);
    std::vector<std::vector<float>> channels_heard(std::size_t samples) const;

signals:
    /// position() moved (while playing, a few times a second).
    void position_changed();
    /// Playing, paused or at the end.
    void state_changed();
    /// It played to its end (after state_changed()).
    void finished();
    /// Samples went out (while playing, every few milliseconds): take_heard() may have some.
    void ticked();

private:
    struct State;
    void tick();
    void stop_sink();
    /// What was rendered ahead and written is dropped: the source goes on from `ms`, once the render thread is there.
    void restart_from(qint64 ms);
    void take_answer();
    void finish();
    qint64 heard_frames() const;

    bool silent_;
    std::shared_ptr<State> state_;  // shared with the render thread, which may outlive this player for a moment
    QAudioSink* sink_ = nullptr;
    QIODevice* io_ = nullptr;  // the sink's, while it is started
    QTimer timer_;
    QTimer answer_timer_;  // runs while the render thread owes an answer to a seek or a song change
    QElapsedTimer clock_;  // silent: how long it has played since `clock_base_`
    qint64 clock_base_ = 0;
    bool playing_ = false;
    bool at_end_ = false;
    bool muted_ = false;
    bool channels_wanted_ = false;
    qint64 duration_ms_ = 0;
    bool can_seek_ = false;
    int songs_ = 1;
    int song_ = 0;
    qint64 origin_ms_ = 0;     // where the last open or seek put the module
    qint64 written_ = 0;       // frames handed to the sink (or the clock) since then
    qint64 sink_base_ = 0;     // written_ when the sink was last started
    qint64 last_emitted_ = -1;
    std::vector<float> unheard_;  // written but not yet taken by take_heard
    std::vector<float> heard_;    // what take_heard returned last
    qint64 taken_ = 0;            // frames taken by take_heard since the origin
};

}  // namespace fileem::ui
