#include "ui/media_player.h"

#include <QAudioOutput>
#include <QMediaPlayer>
#include <QThreadPool>
#include <QVideoSink>

namespace fileem::ui::media {

namespace {
int g_retired = 0;  // UI thread only
}

bool opening(const QMediaPlayer& player) {
    return player.mediaStatus() == QMediaPlayer::LoadingMedia;
}

void retire(QMediaPlayer* player) {
    player->disconnect();
    player->setParent(nullptr);
    player->setAudioOutput(nullptr);
    player->setVideoSink(nullptr);
    // its QAudioBufferOutput stays: one that was taken off a player goes on pointing at it (Qt 6.8), and crashes when it
    // is deleted after that player
    ++g_retired;
    QObject::connect(player, &QMediaPlayer::mediaStatusChanged, player, [player](QMediaPlayer::MediaStatus status) {
        if (status != QMediaPlayer::LoadingMedia) {
            player->disconnect();
            player->deleteLater();
            --g_retired;
        }
    });
}

int retired() {
    return g_retired;
}

bool settled(std::chrono::milliseconds wait) {
    return QThreadPool::globalInstance()->waitForDone(static_cast<int>(wait.count()));
}

}  // namespace fileem::ui::media
