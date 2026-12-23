#include "ui/video_view.h"

#include <QAudioOutput>
#include <QHBoxLayout>
#include <QMediaFormat>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QVideoFrame>
#include <QVideoSink>
#include <algorithm>
#include <climits>

#include "ui/mdi.h"
#include "ui/media_player.h"
#include "ui/qt_text.h"
#include "ui/seek_slider.h"

namespace fileem::ui {

namespace {

QToolButton* tool(QWidget* parent, mdi::Name icon, const QString& tip, const QString& id) {
    auto* b = new QToolButton(parent);
    b->setIcon(mdi::icon(icon));
    b->setText(tip);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    b->setObjectName(id);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);  // the keys keep driving the file list
    return b;
}

}  // namespace

VideoView::VideoView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("preview-video"));
    audio_ = new QAudioOutput(this);
    sink_ = new QVideoSink(this);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(6, 2, 6, 0);
    row->setSpacing(4);
    play_ = tool(this, "mdi2p-play", QStringLiteral("Play"), QStringLiteral("preview-video-play"));
    position_ = new SeekSlider(Qt::Horizontal, this);
    position_->setObjectName(QStringLiteral("preview-video-position"));
    position_->setAccessibleName(QStringLiteral("Position"));
    position_->setFocusPolicy(Qt::NoFocus);
    position_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);  // never widens a narrow docked pane
    time_ = new QLabel(this);
    time_->setObjectName(QStringLiteral("preview-video-time"));
    time_->setForegroundRole(QPalette::PlaceholderText);
    mute_ = tool(this, "mdi2v-volume-high", QStringLiteral("Mute"), QStringLiteral("preview-video-mute"));
    snapshot_ = tool(this, "mdi2c-camera", QStringLiteral("Save this frame as a picture"),
                     QStringLiteral("preview-video-snapshot"));
    note_ = new QLabel(this);
    note_->setObjectName(QStringLiteral("preview-video-note"));
    note_->setForegroundRole(QPalette::PlaceholderText);
    note_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);  // a long name never widens the pane
    note_->hide();
    note_timer_ = new QTimer(this);
    note_timer_->setSingleShot(true);
    note_timer_->setInterval(4000);
    connect(note_timer_, &QTimer::timeout, note_, &QLabel::hide);
    row->addWidget(play_);
    row->addWidget(position_, 1);
    row->addWidget(note_, 1);
    row->addWidget(time_);
    row->addWidget(snapshot_);
    row->addWidget(mute_);

    connect(play_, &QToolButton::clicked, this, &VideoView::toggle_play);
    connect(snapshot_, &QToolButton::clicked, this, [this] {
        if (snapshot_->isEnabled()) {
            emit save_frame_clicked();
        }
    });
    connect(mute_, &QToolButton::clicked, this, [this] { set_muted(!muted()); });
    // dragging the slider seeks as it goes, and so does a click beside its handle
    connect(position_, &QSlider::sliderMoved, this, [this](int ms) { seek(ms); });
    connect(position_, &QSlider::actionTriggered, this, [this](int action) {
        if (action != QAbstractSlider::SliderMove && action != QAbstractSlider::SliderNoAction) {
            seek(position_->sliderPosition());
        }
    });
    connect(sink_, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame& f) {
        if (!is_open() || !f.isValid()) {
            return;
        }
        const QImage image = f.toImage();
        if (image.isNull()) {
            return;
        }
        const bool first = frame_.isNull();
        frame_size_ = image.size();
        frame_ = image;
        emit frame(image);
        if (first) {
            emit facts_changed();  // the size, also when the file's metadata has none
            update_controls();
        }
    });
    make_player();
    update_controls();
}

VideoView::~VideoView() {
    source_.clear();
    if (media::opening(*player_)) {
        media::retire(player_);  // else it would be waited for
    } else {
        player_->stop();
    }
}

/// A player with nothing open, in place of one that is gone or still opening a file.
void VideoView::make_player() {
    player_ = new QMediaPlayer(this);
    player_->setAudioOutput(audio_);
    player_->setVideoSink(sink_);
    connect(player_, &QMediaPlayer::positionChanged, this, [this] { update_controls(); });
    connect(player_, &QMediaPlayer::durationChanged, this, [this] {
        update_controls();
        emit facts_changed();
    });
    connect(player_, &QMediaPlayer::playbackStateChanged, this, [this] { update_controls(); });
    connect(player_, &QMediaPlayer::metaDataChanged, this, &VideoView::facts_changed);
    connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::LoadedMedia && player_->playbackState() == QMediaPlayer::StoppedState) {
            player_->pause();  // shows the first frame, ready to play
        } else if (status == QMediaPlayer::InvalidMedia) {
            emit failed(player_->errorString().isEmpty() ? QStringLiteral("not a video this player knows")
                                                         : player_->errorString());
        }
        update_controls();
    });
    connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error error, const QString& text) {
        if (error != QMediaPlayer::NoError && is_open()) {
            emit failed(text.isEmpty() ? QStringLiteral("the video can't be played") : text);
        }
    });
}

void VideoView::open(const QUrl& file) {
    close();
    source_ = file;
    player_->setSource(file);
    update_controls();
}

void VideoView::close() {
    source_.clear();
    frame_size_ = QSize();
    frame_ = QImage();
    note_timer_->stop();
    note_->hide();
    if (media::opening(*player_)) {
        media::retire(player_);  // setSource would wait until it has opened
        make_player();
    } else {
        player_->stop();
        player_->setSource(QUrl());
    }
    update_controls();
}

void VideoView::play() {
    if (!is_open()) {
        return;
    }
    if (player_->mediaStatus() == QMediaPlayer::EndOfMedia) {
        player_->setPosition(0);  // play again from the start
    }
    player_->play();
}

void VideoView::pause() {
    if (playing()) {
        player_->pause();
    }
}

void VideoView::toggle_play() {
    if (playing()) {
        pause();
    } else {
        play();
    }
}

bool VideoView::playing() const {
    return player_->playbackState() == QMediaPlayer::PlayingState;
}

void VideoView::seek(qint64 ms) {
    if (is_open()) {
        player_->setPosition(std::max<qint64>(0, ms));
    }
}

qint64 VideoView::position() const {
    return player_->position();
}

qint64 VideoView::duration() const {
    return player_->duration();
}

void VideoView::set_muted(bool muted) {
    audio_->setMuted(muted);
    update_controls();
}

bool VideoView::muted() const {
    return audio_->isMuted();
}

void VideoView::set_saving(bool saving) {
    saving_ = saving;
    update_controls();
}

void VideoView::show_note(const QString& text) {
    note_->setText(text);
    note_->setToolTip(text);
    note_->show();
    note_timer_->start();
}

QString VideoView::note() const {
    return note_->isVisible() ? note_->text() : QString();
}

img::info::VideoFacts VideoView::facts() const {
    img::info::VideoFacts f;
    const QMediaMetaData meta = player_->metaData();
    QSize size = meta.value(QMediaMetaData::Resolution).toSize();
    if (size.isEmpty()) {
        size = frame_size_;
    }
    f.width = size.width();
    f.height = size.height();
    f.duration_ms = player_->duration();
    f.frame_rate = meta.value(QMediaMetaData::VideoFrameRate).toDouble();
    const QVariant video = meta.value(QMediaMetaData::VideoCodec);
    if (video.isValid() && video.value<QMediaFormat::VideoCodec>() != QMediaFormat::VideoCodec::Unspecified) {
        f.video_codec = utf8(QMediaFormat::videoCodecDescription(video.value<QMediaFormat::VideoCodec>()));
    }
    const QVariant audio = meta.value(QMediaMetaData::AudioCodec);
    if (audio.isValid() && audio.value<QMediaFormat::AudioCodec>() != QMediaFormat::AudioCodec::Unspecified) {
        f.audio_codec = utf8(QMediaFormat::audioCodecDescription(audio.value<QMediaFormat::AudioCodec>()));
    }
    return f;
}

void VideoView::update_controls() {
    const bool open = is_open();
    const bool on = playing();
    play_->setEnabled(open);
    play_->setIcon(on ? mdi::icon("mdi2p-pause") : mdi::icon("mdi2p-play"));
    play_->setToolTip(on ? QStringLiteral("Pause") : QStringLiteral("Play"));
    play_->setText(play_->toolTip());
    const qint64 length = std::max<qint64>(0, player_->duration());
    position_->setEnabled(open && length > 0);
    position_->setRange(0, static_cast<int>(std::min<qint64>(length, INT_MAX)));
    if (!position_->isSliderDown()) {
        position_->setValue(static_cast<int>(std::min<qint64>(player_->position(), INT_MAX)));
    }
    position_->setPageStep(static_cast<int>(std::max<qint64>(1000, length / 10)));
    time_->setText(open ? qstr(img::info::clock(player_->position()) + " / " + img::info::clock(length)) : QString());
    // a frame is saved while paused: a playing video's frame is gone before the click lands
    snapshot_->setEnabled(open && !on && !frame_.isNull() && !saving_);
    mute_->setEnabled(open);
    mute_->setIcon(muted() ? mdi::icon("mdi2v-volume-off") : mdi::icon("mdi2v-volume-high"));
    mute_->setToolTip(muted() ? QStringLiteral("Unmute") : QStringLiteral("Mute"));
    mute_->setText(mute_->toolTip());
}

}  // namespace fileem::ui
