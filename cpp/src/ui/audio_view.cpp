#include "ui/audio_view.h"

#include <QAudioBuffer>
#include <QAudioBufferOutput>
#include <QAudioOutput>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QMediaFormat>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QVBoxLayout>
#include <algorithm>
#include <climits>

#include "ui/mdi.h"
#include "ui/media_player.h"
#include "ui/module_player.h"
#include "ui/qt_text.h"
#include "ui/spectrum_view.h"
#include "ui/seek_slider.h"

namespace fileem::ui {

namespace {

bool g_silent = false;

constexpr int kCoverSide = 96;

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

QString meta_text(const QMediaMetaData& meta, QMediaMetaData::Key key) {
    const QVariant v = meta.value(key);
    if (v.canConvert<QStringList>() && v.typeId() == QMetaType::QStringList) {
        return v.toStringList().join(QStringLiteral(", ")).trimmed();
    }
    return v.toString().trimmed();
}

/// The year in a tag's date: a full date, or text that starts with one ("1992", "1992-05").
int meta_year(const QMediaMetaData& meta) {
    const QVariant v = meta.value(QMediaMetaData::Date);
    const QDateTime when = v.toDateTime();
    if (when.isValid()) {
        return when.date().year();
    }
    const QString text = v.toString().trimmed();
    bool ok = false;
    const int year = text.left(4).toInt(&ok);
    return ok && year > 0 ? year : 0;
}

}  // namespace

void AudioView::set_silent_for_tests(bool silent) {
    g_silent = silent;
}

AudioView::AudioView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("preview-audio"));
    if (!g_silent) {
        audio_ = new QAudioOutput(this);
    }
    module_ = new ModulePlayer(g_silent, this);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    // what the file says it is
    auto* about = new QWidget(this);
    auto* about_row = new QHBoxLayout(about);
    about_row->setContentsMargins(12, 12, 12, 8);
    about_row->setSpacing(12);
    cover_label_ = new QLabel(about);
    cover_label_->setObjectName(QStringLiteral("preview-audio-cover"));
    cover_label_->setFixedSize(kCoverSide, kCoverSide);
    cover_label_->setAlignment(Qt::AlignCenter);
    cover_label_->hide();
    auto* texts = new QVBoxLayout;
    texts->setSpacing(2);
    heading_ = new QLabel(about);
    heading_->setObjectName(QStringLiteral("preview-audio-title"));
    heading_->setTextFormat(Qt::PlainText);
    heading_->setWordWrap(true);
    heading_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);  // a long title never widens the pane
    QFont big = heading_->font();
    big.setBold(true);
    big.setPointSizeF(big.pointSizeF() * 1.25);
    heading_->setFont(big);
    subheading_ = new QLabel(about);
    subheading_->setObjectName(QStringLiteral("preview-audio-subtitle"));
    subheading_->setTextFormat(Qt::PlainText);
    subheading_->setWordWrap(true);
    subheading_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    subheading_->setForegroundRole(QPalette::PlaceholderText);
    texts->addWidget(heading_);
    texts->addWidget(subheading_);
    texts->addStretch(1);
    about_row->addWidget(cover_label_, 0, Qt::AlignTop);
    about_row->addLayout(texts, 1);
    column->addWidget(about);

    spectrum_ = new SpectrumView(this);
    column->addWidget(spectrum_, 1);
    column->addStretch(0);  // takes the room while the visualiser is off

    auto* line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Plain);
    line->setForegroundRole(QPalette::Mid);
    column->addWidget(line);

    // the player's bar
    auto* bar = new QWidget(this);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 2, 6, 2);
    row->setSpacing(4);
    play_ = tool(bar, "mdi2p-play", QStringLiteral("Play"), QStringLiteral("preview-audio-play"));
    position_ = new SeekSlider(Qt::Horizontal, bar);
    position_->setObjectName(QStringLiteral("preview-audio-position"));
    position_->setAccessibleName(QStringLiteral("Position"));
    position_->setFocusPolicy(Qt::NoFocus);
    position_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);  // never widens a narrow docked pane
    time_ = new QLabel(bar);
    time_->setObjectName(QStringLiteral("preview-audio-time"));
    time_->setForegroundRole(QPalette::PlaceholderText);
    mute_ = tool(bar, "mdi2v-volume-high", QStringLiteral("Mute"), QStringLiteral("preview-audio-mute"));
    visualiser_button_ = tool(bar, "mdi2e-equalizer", QString(),
                              QStringLiteral("preview-audio-visualiser"));
    visualiser_button_->setCheckable(true);
    // a file with more songs (a SID tune's subtunes): the previous and next one, and which plays
    previous_song_ = tool(bar, "mdi2s-skip-previous", QStringLiteral("Previous song"),
                          QStringLiteral("preview-audio-previous-song"));
    song_label_ = new QLabel(bar);
    song_label_->setObjectName(QStringLiteral("preview-audio-song"));
    song_label_->setForegroundRole(QPalette::PlaceholderText);
    next_song_ = tool(bar, "mdi2s-skip-next", QStringLiteral("Next song"), QStringLiteral("preview-audio-next-song"));
    repeat_button_ = tool(bar, "mdi2r-repeat", QString(), QStringLiteral("preview-audio-repeat"));
    repeat_button_->setCheckable(true);
    set_repeat(false);
    row->addWidget(play_);
    row->addWidget(previous_song_);
    row->addWidget(song_label_);
    row->addWidget(next_song_);
    row->addWidget(repeat_button_);
    row->addWidget(position_, 1);
    row->addWidget(time_);
    row->addWidget(mute_);
    row->addWidget(visualiser_button_);
    column->addWidget(bar);

    connect(play_, &QToolButton::clicked, this, &AudioView::toggle_play);
    connect(previous_song_, &QToolButton::clicked, this, &AudioView::previous_song);
    connect(next_song_, &QToolButton::clicked, this, &AudioView::next_song);
    connect(repeat_button_, &QToolButton::toggled, this, [this](bool on) {
        set_repeat(on);
        emit repeat_changed(on);
    });
    connect(module_, &ModulePlayer::finished, this, &AudioView::song_finished);
    connect(mute_, &QToolButton::clicked, this, [this] { set_muted(!muted()); });
    connect(visualiser_button_, &QToolButton::clicked, this, [this] {
        set_visual(static_cast<Visual>((static_cast<int>(visual_) + 1) % VISUALS));
        emit visual_changed();
    });
    connect(spectrum_, &SpectrumView::colours_changed, this, &AudioView::visual_changed);
    // dragging the slider seeks as it goes, and so does a click beside its handle
    connect(position_, &QSlider::sliderMoved, this, [this](int ms) { seek(ms); });
    connect(position_, &QSlider::actionTriggered, this, [this](int action) {
        if (action != QAbstractSlider::SliderMove && action != QAbstractSlider::SliderNoAction) {
            seek(position_->sliderPosition());
        }
    });
    connect(module_, &ModulePlayer::position_changed, this, [this] { update_controls(); });
    connect(module_, &ModulePlayer::state_changed, this, [this] {
        if (!playing()) {
            spectrum_->silence();
        }
        update_controls();
    });
    connect(module_, &ModulePlayer::ticked, this, [this] {
        if (visualiser() && rendered_ != Rendered::None) {
            show_channels();
            const std::span<const float> heard = module_->take_heard();
            if (!heard.empty()) {
                spectrum_->push(heard, 2, ModulePlayer::RATE);
            }
        }
    });
    set_visual(Visual::Bars);
    make_player();
    update_controls();
}

AudioView::~AudioView() {
    source_.clear();
    rendered_ = Rendered::None;
    if (media::opening(*player_)) {
        media::retire(player_);  // else it would be waited for
    } else {
        player_->stop();
    }
    module_->close();
}

/// A player with nothing open, in place of one that is gone or still opening a file.
void AudioView::make_player() {
    player_ = new QMediaPlayer(this);
    if (audio_ != nullptr) {
        player_->setAudioOutput(audio_);
    }
    // the stream's own format: its rate and channels are facts too. The player's child: the two are never separated (see
    // media::retire)
    auto* samples = new QAudioBufferOutput(player_);
    player_->setAudioBufferOutput(samples);
    connect(samples, &QAudioBufferOutput::audioBufferReceived, this, [this, player = player_](const QAudioBuffer& buffer) {
        if (player == player_) {
            take_buffer(buffer);
        }
    });
    connect(player_, &QMediaPlayer::positionChanged, this, [this] { update_controls(); });
    connect(player_, &QMediaPlayer::durationChanged, this, [this] {
        update_controls();
        emit facts_changed();
    });
    connect(player_, &QMediaPlayer::playbackStateChanged, this, [this] {
        if (!playing()) {
            spectrum_->silence();  // paused or at the end: the bars fall back
        }
        update_controls();
    });
    connect(player_, &QMediaPlayer::metaDataChanged, this, [this] {
        const QMediaMetaData meta = player_->metaData();
        QImage cover = meta.value(QMediaMetaData::CoverArtImage).value<QImage>();
        if (cover.isNull()) {
            cover = meta.value(QMediaMetaData::ThumbnailImage).value<QImage>();
        }
        cover_ = cover;
        if (cover.isNull()) {
            cover_label_->clear();
            cover_label_->hide();
        } else {
            const qreal dpr = devicePixelRatioF();
            QPixmap shown = QPixmap::fromImage(cover.scaled(QSize(kCoverSide, kCoverSide) * dpr, Qt::KeepAspectRatio,
                                                            Qt::SmoothTransformation));
            shown.setDevicePixelRatio(dpr);
            cover_label_->setPixmap(shown);
            cover_label_->show();
        }
        update_heading();
        emit facts_changed();
    });
    connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::InvalidMedia) {
            emit failed(player_->errorString().isEmpty() ? QStringLiteral("not a file this player knows")
                                                         : player_->errorString());
        }
        update_controls();
    });
    connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error error, const QString& text) {
        if (error != QMediaPlayer::NoError && is_open()) {
            emit failed(text.isEmpty() ? QStringLiteral("the file can't be played") : text);
        }
    });
}

void AudioView::open(const QUrl& file, const QString& name) {
    close();
    source_ = file;
    name_ = name;
    update_heading();
    player_->setSource(file);
    update_controls();
}

void AudioView::open_module(std::unique_ptr<tracker::Module> module, const QString& name) {
    if (!module) {
        close();
        return;
    }
    const tracker::Facts& m = module->facts();
    img::info::AudioFacts f;
    f.title = m.title;
    f.artist = m.artist;
    bool ok = false;
    const int year = QString::fromStdString(m.date).left(4).toInt(&ok);
    f.year = ok && year > 0 ? year : 0;
    f.duration_ms = m.duration_ms;
    f.format = m.format;
    f.tracker = m.tracker;
    f.tracks = m.channels;
    f.patterns = m.patterns;
    f.instruments = m.instruments;
    f.samples = m.samples;
    f.subsongs = m.subsongs;
    const qint64 duration = m.duration_ms;
    open_rendered(std::move(module), Rendered::Module, duration, name);
    rendered_facts_ = f;
    update_heading();
    emit facts_changed();
}

void AudioView::open_sid(std::unique_ptr<sid::Tune> tune, const QString& name) {
    if (!tune) {
        close();
        return;
    }
    const sid::Facts& t = tune->facts();
    img::info::AudioFacts f;
    f.title = t.title;
    f.artist = t.author;
    f.released = t.released;
    bool ok = false;
    const int year = QString::fromStdString(t.released).left(4).toInt(&ok);  // "1986 Thalamus"
    f.year = ok && year > 1900 ? year : 0;
    f.format = t.format;
    f.chip = t.chip;
    f.clock = t.clock;
    f.subsongs = t.songs;
    open_rendered(std::move(tune), Rendered::Sid, sid::song_seconds() * 1000, name);  // the longest it plays
    rendered_facts_ = f;
    update_heading();
    update_controls();
    emit facts_changed();
}

void AudioView::open_rendered(std::unique_ptr<music::Source> source, Rendered kind, qint64 duration_ms,
                              const QString& name) {
    close();
    rendered_ = kind;
    name_ = name;
    module_->open(std::move(source), duration_ms);
    update_heading();
    update_controls();
}

int AudioView::songs() const {
    return rendered_ != Rendered::None ? module_->songs() : 1;
}

int AudioView::song() const {
    return rendered_ != Rendered::None ? module_->song() : 0;
}

void AudioView::previous_song() {
    if (songs() > 1) {
        module_->select_song((song() + songs() - 1) % songs());
        update_controls();
        emit facts_changed();
    }
}

void AudioView::next_song() {
    if (songs() > 1) {
        module_->select_song((song() + 1) % songs());
        update_controls();
        emit facts_changed();
    }
}

void AudioView::set_repeat(bool on) {
    repeat_ = on;
    {
        const QSignalBlocker quiet(repeat_button_);
        repeat_button_->setChecked(on);
    }
    const QString tip = on ? QStringLiteral("This song repeats. Click to go on to the next song at its end")
                           : QStringLiteral("Repeat this song");
    repeat_button_->setToolTip(tip);
    repeat_button_->setText(tip);
    repeat_button_->setAccessibleName(QStringLiteral("Repeat this song"));
}

void AudioView::song_finished() {
    if (rendered_ != Rendered::Sid) {
        return;
    }
    if (repeat_) {
        play();  // at its end: from the start
    } else if (song() + 1 < songs()) {
        next_song();
        play();
    } else {
        emit tune_finished();
    }
}

void AudioView::close() {
    rendered_ = Rendered::None;
    rendered_facts_ = {};
    module_->close();
    source_.clear();
    name_.clear();
    cover_ = QImage();
    cover_label_->clear();
    cover_label_->hide();
    sample_rate_ = 0;
    channels_ = 0;
    if (media::opening(*player_)) {
        media::retire(player_);  // setSource would wait until it has opened
        make_player();
    } else {
        player_->stop();
        player_->setSource(QUrl());
    }
    spectrum_->clear();
    update_heading();
    update_controls();
}

void AudioView::play() {
    if (!is_open()) {
        return;
    }
    if (rendered_ != Rendered::None) {
        module_->play();
        return;
    }
    if (player_->mediaStatus() == QMediaPlayer::EndOfMedia) {
        player_->setPosition(0);  // play again from the start
    }
    player_->play();
}

void AudioView::pause() {
    if (rendered_ != Rendered::None) {
        module_->pause();
    } else if (playing()) {
        player_->pause();
    }
}

void AudioView::toggle_play() {
    if (playing()) {
        pause();
    } else {
        play();
    }
}

bool AudioView::playing() const {
    return rendered_ != Rendered::None ? module_->playing() : player_->playbackState() == QMediaPlayer::PlayingState;
}

void AudioView::seek(qint64 ms) {
    if (rendered_ != Rendered::None) {
        module_->seek(ms);
    } else if (is_open()) {
        player_->setPosition(std::max<qint64>(0, ms));
    }
}

qint64 AudioView::position() const {
    return rendered_ != Rendered::None ? module_->position() : player_->position();
}

qint64 AudioView::duration() const {
    return rendered_ != Rendered::None ? module_->duration() : player_->duration();
}

void AudioView::set_muted(bool muted) {
    muted_ = muted;
    if (audio_ != nullptr) {
        audio_->setMuted(muted);
    }
    module_->set_muted(muted);
    update_controls();
}

void AudioView::set_visual(Visual v) {
    visual_ = v;
    const bool on = v != Visual::Off;
    visualiser_button_->setChecked(on);
    const Visual next = static_cast<Visual>((static_cast<int>(v) + 1) % VISUALS);
    const QString tip = QStringLiteral("Visualiser: %1. Click for: %2").arg(visual_name(v), visual_name(next));
    visualiser_button_->setToolTip(tip);
    visualiser_button_->setText(tip);
    visualiser_button_->setAccessibleName(tip);
    module_->set_channels_wanted(v == Visual::Waves);
    spectrum_->set_visual(v);
    spectrum_->setVisible(on);  // hidden, it analyses and draws nothing
}

void AudioView::show_channels() {
    if (visual_ != Visual::Waves) {
        return;
    }
    auto heard = module_->channels_heard(1024);
    std::vector<visuals::Wave> waves;
    for (std::size_t i = 0; i < heard.size(); ++i) {
        const QString name = rendered_ == Rendered::Sid ? QStringLiteral("Voice %1") : QStringLiteral("Channel %1");
        waves.push_back({name.arg(i + 1), std::move(heard[i])});
    }
    spectrum_->set_waves(std::move(waves));
}

img::info::AudioFacts AudioView::facts() const {
    img::info::AudioFacts f;
    if (rendered_ != Rendered::None) {
        f = rendered_facts_;
        if (rendered_ == Rendered::Sid) {
            f.song = module_->song() + 1;
        }
        return f;
    }
    const QMediaMetaData meta = player_->metaData();
    f.title = utf8(meta_text(meta, QMediaMetaData::Title));
    QString artist = meta_text(meta, QMediaMetaData::ContributingArtist);
    if (artist.isEmpty()) {
        artist = meta_text(meta, QMediaMetaData::AlbumArtist);
    }
    if (artist.isEmpty()) {
        artist = meta_text(meta, QMediaMetaData::Author);
    }
    f.artist = utf8(artist);
    f.album = utf8(meta_text(meta, QMediaMetaData::AlbumTitle));
    f.genre = utf8(meta_text(meta, QMediaMetaData::Genre));
    f.year = meta_year(meta);
    f.track = std::max(0, meta.value(QMediaMetaData::TrackNumber).toInt());
    f.duration_ms = std::max<qint64>(0, player_->duration());
    const QVariant codec = meta.value(QMediaMetaData::AudioCodec);
    if (codec.isValid() && codec.value<QMediaFormat::AudioCodec>() != QMediaFormat::AudioCodec::Unspecified) {
        f.codec = utf8(QMediaFormat::audioCodecDescription(codec.value<QMediaFormat::AudioCodec>()));
    }
    f.bit_rate = std::max(0, meta.value(QMediaMetaData::AudioBitRate).toInt());
    f.sample_rate = sample_rate_;
    f.channels = channels_;
    return f;
}

void AudioView::update_heading() {
    const img::info::AudioFacts f = is_open() ? facts() : img::info::AudioFacts{};
    heading_->setText(f.title.empty() ? name_ : qstr(f.title));
    QStringList parts;
    for (const std::string& s : {f.artist, f.album, f.format}) {
        if (!s.empty()) {
            parts << qstr(s);
        }
    }
    if (f.year > 0) {
        parts << QString::number(f.year);
    }
    spectrum_->set_title(heading_->text() + (f.artist.empty() ? QString() : QStringLiteral(" - ") + qstr(f.artist)));
    subheading_->setText(parts.join(QStringLiteral(" · ")));
    subheading_->setVisible(!parts.isEmpty());
}

void AudioView::take_buffer(const QAudioBuffer& buffer) {
    if (!is_open() || !buffer.isValid()) {
        return;
    }
    const QAudioFormat format = buffer.format();
    const int channels = format.channelCount();
    const int rate = format.sampleRate();
    if (channels < 1 || rate < 1) {
        return;
    }
    if (rate != sample_rate_ || channels != channels_) {
        sample_rate_ = rate;
        channels_ = channels;
        emit facts_changed();  // the sample rate and channels show in the information
    }
    if (!visualiser() || !playing()) {
        return;
    }
    const auto count = static_cast<std::size_t>(buffer.sampleCount());
    if (format.sampleFormat() == QAudioFormat::Float) {
        spectrum_->push(std::span(buffer.constData<float>(), count), channels, rate);
        return;
    }
    const int step = format.bytesPerSample();
    if (step < 1) {
        return;
    }
    scratch_.resize(count);
    const char* data = buffer.constData<char>();
    for (std::size_t i = 0; i < count; ++i) {
        scratch_[i] = format.normalizedSampleValue(data + i * static_cast<std::size_t>(step));
    }
    spectrum_->push(scratch_, channels, rate);
}

void AudioView::update_controls() {
    const bool open = is_open();
    const bool on = playing();
    play_->setEnabled(open);
    play_->setIcon(on ? mdi::icon("mdi2p-pause") : mdi::icon("mdi2p-play"));
    play_->setToolTip(on ? QStringLiteral("Pause") : QStringLiteral("Play"));
    play_->setText(play_->toolTip());
    const qint64 length = std::max<qint64>(0, duration());
    position_->setEnabled(open && length > 0);
    position_->setRange(0, static_cast<int>(std::min<qint64>(length, INT_MAX)));
    if (!position_->isSliderDown()) {
        position_->setValue(static_cast<int>(std::min<qint64>(position(), INT_MAX)));
    }
    position_->setPageStep(static_cast<int>(std::max<qint64>(1000, length / 10)));
    if (!open) {
        time_->setText(QString());
    } else {
        time_->setText(qstr(img::info::clock(position()) + " / " + img::info::clock(length)));
    }
    // the longest it plays: the file doesn't say when its music ends
    time_->setToolTip(rendered_ == Rendered::Sid ? QStringLiteral("SID files don't say how long a song is: it ends after "
                                                                  "3 minutes, or when it falls silent")
                                                 : QString());
    repeat_button_->setVisible(open && rendered_ == Rendered::Sid);
    const bool many = open && songs() > 1;
    previous_song_->setVisible(many);
    song_label_->setVisible(many);
    next_song_->setVisible(many);
    song_label_->setText(many ? QStringLiteral("%1 / %2").arg(song() + 1).arg(songs()) : QString());
    mute_->setEnabled(open);
    mute_->setIcon(muted() ? mdi::icon("mdi2v-volume-off") : mdi::icon("mdi2v-volume-high"));
    mute_->setToolTip(muted() ? QStringLiteral("Unmute") : QStringLiteral("Mute"));
    mute_->setText(mute_->toolTip());
}

}  // namespace fileem::ui
