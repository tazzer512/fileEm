#pragma once
// The demo scene's dancer: a flat silhouette with the curves of a body, posed by how far the dance has gone (a pose a beat).
// Figure and moves are our own.

#include <QPolygonF>
#include <vector>

namespace fileem::ui::dancer {

/// The figure at `dance` beats, as shapes to fill with one colour: she is 1 high, stands at y = 0 (up is negative) and moves
/// about x = 0.
std::vector<QPolygonF> figure(double dance);

}  // namespace fileem::ui::dancer
