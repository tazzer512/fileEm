#pragma once
// Letting go of a QMediaPlayer without waiting. Qt's FFmpeg backend opens a file on a thread of the global thread pool,
// and setSource, stop and the destructor all wait for that thread: on the UI thread they hang the app for as long as the
// file takes to open, forever on a dead mount.

#include <chrono>

class QMediaPlayer;

namespace fileem::ui::media {

/// Whether `player` still opens its file: setting another source or deleting it now would wait.
bool opening(const QMediaPlayer& player);

/// Takes `player`, which is still opening, from its owner: silent, no output, no signals to anybody else. A
/// QAudioBufferOutput it has must be its child, and goes with it. It is deleted once its file has opened or failed, and never when that doesn't happen.
void retire(QMediaPlayer* player);

/// How many retired players still wait for their file.
int retired();

/// Whether no file is being opened any more, waiting for up to `wait`. False when the app ends: leave without the
/// destructors (QCoreApplication's waits for the thread pool without a limit).
bool settled(std::chrono::milliseconds wait);

}  // namespace fileem::ui::media
