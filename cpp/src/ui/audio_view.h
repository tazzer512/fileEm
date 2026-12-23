#pragma once
// The preview's music player: Qt Multimedia's player decodes the file (FFmpeg) on its own threads and plays
// it; the samples it plays also come here (QAudioBufferOutput) for the visualiser. The view shows what the file says it
// is (cover, title, artist, album), the visualiser (spectrum_view; the equaliser button goes through what it can show, and
// off; kept for the next file) and the player's bar: play / pause, the position slider, the time and mute. A file opens paused.
// A tracker module or a C64 SID tune plays through ui/module_player (libopenmpt, libsidplayfp) instead, in
// the same view: its samples come to the visualiser when they are heard, and its facts are its own (format, tracker,
// channels, patterns; a SID tune's release, chip and clock). A file with more than one song (a SID tune's subtunes) gets
// buttons for the previous and next song. A SID tune's song that ends is followed by the next one in the file, and after
// the last one tune_finished() lets the window go on to the next file; with the repeat button on, the song starts again.

#include <QImage>
#include <QLabel>
#include <QSlider>
#include <QToolButton>
#include <QUrl>
#include <QWidget>
#include <memory>
#include <vector>

#include "img/info.h"
#include "img/sid.h"
#include "img/tracker.h"
#include "ui/visuals.h"

class QAudioBuffer;
class QAudioOutput;
class QMediaPlayer;

namespace fileem::ui {

class ModulePlayer;
class SpectrumView;

class AudioView : public QWidget {
    Q_OBJECT

public:
    explicit AudioView(QWidget* parent = nullptr);
    ~AudioView() override;

    /// Opens `file`, paused at its start; `name` is the heading until the file's title is known.
    void open(const QUrl& file, const QString& name);
    /// Opens a tracker module (read and parsed by the preview's load job), paused at its start; `name` is the heading
    /// when the module has no title.
    void open_module(std::unique_ptr<tracker::Module> module, const QString& name);
    /// Opens a C64 SID tune the same way, paused at its start song.
    void open_sid(std::unique_ptr<sid::Tune> tune, const QString& name);
    /// Stops and forgets the file.
    void close();
    bool is_open() const { return !source_.isEmpty() || rendered_ != Rendered::None; }
    /// A tracker module is open (not a file Qt's player plays).
    bool is_module() const { return rendered_ == Rendered::Module; }
    /// A C64 SID tune is open.
    bool is_sid() const { return rendered_ == Rendered::Sid; }

    /// The songs in the open file (1 for most), which one plays (0-based), and the previous / next one (they wrap
    /// round; the song starts from its start, playing on when it was playing).
    int songs() const;
    int song() const;
    void previous_song();
    void next_song();

    /// The repeat button (SID tunes): the song that plays starts again at its end. Holds for the next file.
    void set_repeat(bool on);
    bool repeat() const { return repeat_; }

    void play();
    void pause();
    void toggle_play();
    bool playing() const;
    void seek(qint64 ms);
    qint64 position() const;
    qint64 duration() const;
    void set_muted(bool muted);
    bool muted() const { return muted_; }

    /// What the visualiser shows (the equaliser button goes to the next); the choice holds for the next file.
    void set_visual(Visual v);
    Visual visual() const { return visual_; }
    bool visualiser() const { return visual_ != Visual::Off; }
    SpectrumView* spectrum() const { return spectrum_; }

    /// What the player knows about the open file (tags, length, codec, format).
    img::info::AudioFacts facts() const;
    /// The cover picture in the file (null: none).
    QImage cover() const { return cover_; }
    /// The heading (the title, or the file's name) and the line under it (artist, album, year).
    QString heading() const { return heading_->text(); }
    QString subheading() const { return subheading_->text(); }
    QMediaPlayer* player() const { return player_; }
    ModulePlayer* module_player() const { return module_; }

    /// Tests: players made after this have no audio output (nothing is heard and no sound device is needed; the
    /// player still plays in time and the visualiser still gets the samples).
    static void set_silent_for_tests(bool silent);

signals:
    /// facts() changed (the file's tags or format arrived).
    void facts_changed();
    /// The file can't be played; `error` says why.
    void failed(const QString& error);
    /// The equaliser button chose what the visualiser shows, or a click its colours.
    void visual_changed();

    /// The repeat button was pressed.
    void repeat_changed(bool on);
    /// The last song of a SID tune played to its end.
    void tune_finished();

private:
    void song_finished();
    void show_channels();
    enum class Rendered { None, Module, Sid };
    void make_player();
    void update_controls();
    void open_rendered(std::unique_ptr<music::Source> source, Rendered kind, qint64 duration_ms, const QString& name);
    void update_heading();
    void take_buffer(const QAudioBuffer& buffer);

    QMediaPlayer* player_ = nullptr;
    ModulePlayer* module_ = nullptr;
    Rendered rendered_ = Rendered::None;  // what module_ plays
    img::info::AudioFacts rendered_facts_;  // its facts (the song playing is filled in by facts())
    QToolButton* previous_song_ = nullptr;
    QLabel* song_label_ = nullptr;
    QToolButton* next_song_ = nullptr;
    QToolButton* repeat_button_ = nullptr;
    bool repeat_ = false;
    QAudioOutput* audio_ = nullptr;  // null when silent (tests)
    QLabel* cover_label_ = nullptr;
    QLabel* heading_ = nullptr;
    QLabel* subheading_ = nullptr;
    SpectrumView* spectrum_ = nullptr;
    QToolButton* play_ = nullptr;
    QSlider* position_ = nullptr;
    QLabel* time_ = nullptr;
    QToolButton* mute_ = nullptr;
    QToolButton* visualiser_button_ = nullptr;
    QUrl source_;
    QString name_;
    QImage cover_;
    bool muted_ = false;
    Visual visual_ = Visual::Bars;
    int sample_rate_ = 0;  // from the samples played (the tags don't say)
    int channels_ = 0;
    std::vector<float> scratch_;  // a buffer's samples as floats
};

}  // namespace fileem::ui
