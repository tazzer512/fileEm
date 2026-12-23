#pragma once
// The preview's video player: Qt Multimedia's player decodes the file (FFmpeg) into a video sink, and each
// frame goes to the pane as a QImage, so the pane draws it on its picture canvas (fit, zoom and drag work as for a
// picture; no QVideoWidget, which needs a native window the offscreen platform lacks). This widget is the bar under
// the picture: play / pause, the position slider, the time, mute and (while paused) saving the frame as a picture.

#include <QImage>
#include <QLabel>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QWidget>

#include "img/info.h"

class QAudioOutput;
class QMediaPlayer;
class QVideoSink;

namespace fileem::ui {

class VideoView : public QWidget {
    Q_OBJECT

public:
    explicit VideoView(QWidget* parent = nullptr);
    ~VideoView() override;

    /// Opens `file` and shows its first frame, paused.
    void open(const QUrl& file);
    /// Stops and forgets the file (nothing plays or decodes any more).
    void close();
    bool is_open() const { return !source_.isEmpty(); }

    void play();
    void pause();
    void toggle_play();
    bool playing() const;
    void seek(qint64 ms);
    qint64 position() const;
    qint64 duration() const;
    void set_muted(bool muted);
    bool muted() const;

    /// The frame on screen (null before the first one).
    QImage current_frame() const { return frame_; }
    /// While a frame is being saved its button is off.
    void set_saving(bool saving);
    /// Shows `text` (e.g. "Saved as …") next to the time for a few seconds.
    void show_note(const QString& text);
    QString note() const;

    /// What the player knows about the open video (size, length, codecs).
    img::info::VideoFacts facts() const;
    QMediaPlayer* player() const { return player_; }

signals:
    /// A new frame to show.
    void frame(const QImage& image);
    /// facts() changed (the file's metadata arrived).
    void facts_changed();
    /// The camera button: save the paused frame as a picture.
    void save_frame_clicked();
    /// The file can't be played; `error` says why.
    void failed(const QString& error);

private:
    void make_player();
    void update_controls();

    QMediaPlayer* player_ = nullptr;
    QAudioOutput* audio_ = nullptr;
    QVideoSink* sink_ = nullptr;
    QToolButton* play_ = nullptr;
    QSlider* position_ = nullptr;
    QLabel* time_ = nullptr;
    QToolButton* mute_ = nullptr;
    QToolButton* snapshot_ = nullptr;
    QLabel* note_ = nullptr;
    QTimer* note_timer_ = nullptr;
    QImage frame_;
    bool saving_ = false;
    QUrl source_;
    QSize frame_size_;
};

}  // namespace fileem::ui
