#pragma once
// `fileem --snapshot <out.png>`: renders the main window offscreen, once with a light and once with
// a dark palette (`<out>-light.png`, `<out>-dark.png`), the visual check of every UI milestone.
// The palettes here are plain Fusion ones; the theme families come with M15.

#include <QString>

namespace fileem::ui {

class MainWindow;

/// Lets the window finish its first listing and drives, grabs it in both palettes and saves the
/// pictures. Returns the process exit code (0 when both were written).
int render_snapshots(MainWindow& window, const QString& out_png);

}  // namespace fileem::ui
