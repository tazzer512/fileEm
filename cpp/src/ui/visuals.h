#pragma once
// The pictures of the music visualiser (ui/spectrum_view): bars, a wave for every channel, and coloured levels. The demo
// scene is ui/demo_scene. Each draws in one of COLOURS colour schemes, the first one the default.

#include <QPainter>
#include <QPalette>
#include <QRectF>
#include <QString>
#include <vector>

#include "core/spectrum.h"

namespace fileem::ui {

/// What the visualiser shows; its button goes through them in this order.
enum class Visual { Bars, Waves, Levels, Demo, Off };
inline constexpr int VISUALS = 5;

/// "bars", ... (the session's word) and "Bars", ... (the button's).
QString visual_id(Visual v);
QString visual_name(Visual v);
Visual visual_of(const QString& id);

namespace visuals {

inline constexpr int COLOURS = 3;

/// One channel's newest samples (-1..1) and its name.
struct Wave {
    QString name;
    std::vector<float> samples;
};

/// Whole bars in a gradient by height, in the same colours as the levels: green at the foot to red at the top at first.
void paint_bars(QPainter& p, const QRectF& area, const spectrum::Analyzer& a, const QPalette& palette, int colours);
/// The bars in small blocks, coloured by height: in the first scheme red at the very top, then orange, yellow and green.
void paint_levels(QPainter& p, const QRectF& area, const spectrum::Analyzer& a, int colours);
/// The colour of a block at `height` (0 to 1).
QColor level_colour(double height, int colours);
/// A lane with its wave for every channel, held still at a place where the wave rises through the middle.
void paint_waves(QPainter& p, const QRectF& area, const std::vector<Wave>& waves, int colours);

}  // namespace visuals
}  // namespace fileem::ui
