#include "ui/visuals.h"

#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPolygonF>
#include <algorithm>
#include <array>
#include <cmath>

namespace fileem::ui {

namespace {

struct Known {
    Visual visual;
    const char* id;
    const char* name;
};
constexpr std::array<Known, VISUALS> kKnown{{{Visual::Bars, "bars", "Bars"},
                                             {Visual::Waves, "waves", "Waves per channel"},
                                             {Visual::Levels, "levels", "Coloured levels"},
                                             {Visual::Demo, "demo", "Demo scene"},
                                             {Visual::Off, "off", "Off"}}};

const Known& known(Visual v) {
    return kKnown.at(static_cast<std::size_t>(v));
}

double unit(float v) {
    return std::clamp(static_cast<double>(v), 0.0, 1.0);
}

struct Stop {
    double at;
    QRgb colour;
};

}  // namespace

QString visual_id(Visual v) {
    return QString::fromLatin1(known(v).id);
}

QString visual_name(Visual v) {
    return QString::fromLatin1(known(v).name);
}

Visual visual_of(const QString& id) {
    const auto it = std::find_if(kKnown.begin(), kKnown.end(), [&](const Known& k) { return id == QLatin1String(k.id); });
    return it != kKnown.end() ? it->visual : Visual::Bars;
}

namespace visuals {

void paint_bars(QPainter& p, const QRectF& area, const spectrum::Analyzer& a, const QPalette& palette, int colours) {
    const auto& levels = a.levels();
    const auto& peaks = a.peaks();
    const int n = static_cast<int>(levels.size());
    if (n == 0 || area.width() < n || area.height() < 4) {
        return;
    }
    const double gap = area.width() / n >= 6 ? 2.0 : 0.0;
    const double bar = (area.width() - gap * (n - 1)) / n;
    const double cap = std::max(2.0, area.height() / 60);
    // as on an equaliser the colour belongs to the height, not to the bar: only a loud one reaches the red
    QLinearGradient lit(area.bottomLeft(), area.topLeft());
    QLinearGradient faint = lit;
    constexpr int kStops = 20;
    for (int i = 0; i <= kStops; ++i) {
        const double height = static_cast<double>(i) / kStops;
        QColor colour = level_colour(height, colours);
        lit.setColorAt(height, colour);
        colour.setAlphaF(0.12F);
        faint.setColorAt(height, colour);
    }
    QColor peak_colour = palette.color(QPalette::WindowText);
    peak_colour.setAlphaF(0.7F);
    for (int i = 0; i < n; ++i) {
        const double x = area.left() + i * (bar + gap);
        p.fillRect(QRectF(x, area.top(), bar, area.height()), faint);  // the empty bar, so the layout always shows
        const double h = unit(levels[static_cast<std::size_t>(i)]) * area.height();
        if (h > 0.5) {
            p.fillRect(QRectF(x, area.bottom() - h, bar, h), lit);
        }
        const double ph = unit(peaks[static_cast<std::size_t>(i)]) * area.height();
        if (ph > 0.5) {
            p.fillRect(QRectF(x, std::max(area.top(), area.bottom() - ph - cap), bar, cap), peak_colour);
        }
    }
}

QColor level_colour(double height, int colours) {
    static constexpr std::array<std::array<Stop, 5>, COLOURS> kStops{{
        {{{0.0, 0xff18a548}, {0.45, 0xff8bd12b}, {0.65, 0xffffe02e}, {0.82, 0xffff8c1a}, {0.96, 0xfff01818}}},  // traffic
        {{{0.0, 0xff2b2f9e}, {0.35, 0xff7a35d8}, {0.6, 0xffd03bc8}, {0.8, 0xffff5f9e}, {0.96, 0xffffd0e0}}},   // neon
        {{{0.0, 0xff0b3d66}, {0.35, 0xff1478b8}, {0.6, 0xff28b8e0}, {0.8, 0xff8fe8f4}, {0.96, 0xffffffff}}},   // ice
    }};
    const auto& stops = kStops.at(static_cast<std::size_t>(std::clamp(colours, 0, COLOURS - 1)));
    if (height >= stops.back().at) {
        return QColor(stops.back().colour);
    }
    for (std::size_t i = 1; i < stops.size(); ++i) {
        if (height < stops[i].at) {
            const double t = std::clamp((height - stops[i - 1].at) / (stops[i].at - stops[i - 1].at), 0.0, 1.0);
            const QColor from(stops[i - 1].colour);
            const QColor to(stops[i].colour);
            const auto mix = [t](int x, int y) { return static_cast<int>(std::lround(x + (y - x) * t)); };
            return {mix(from.red(), to.red()), mix(from.green(), to.green()), mix(from.blue(), to.blue())};
        }
    }
    return QColor(stops.front().colour);
}

void paint_levels(QPainter& p, const QRectF& area, const spectrum::Analyzer& a, int colours) {
    const auto& levels = a.levels();
    const auto& peaks = a.peaks();
    const int n = static_cast<int>(levels.size());
    const int blocks = std::clamp(static_cast<int>(area.height() / 6), 4, 40);
    if (n == 0 || area.width() < n || area.height() < 8) {
        return;
    }
    const double gap = area.width() / n >= 6 ? 2.0 : 0.0;
    const double bar = (area.width() - gap * (n - 1)) / n;
    const double block = area.height() / blocks;
    for (int b = 0; b < blocks; ++b) {
        const QColor lit = level_colour((b + 1.0) / blocks, colours);
        QColor dark = lit;
        dark.setAlphaF(0.13F);
        const double y = area.bottom() - (b + 1) * block;
        for (int i = 0; i < n; ++i) {
            const auto at = static_cast<std::size_t>(i);
            const bool on = unit(levels[at]) * blocks > b + 0.5;
            const bool peak = static_cast<int>(unit(peaks[at]) * blocks - 0.5) == b && peaks[at] > 0.02F;
            p.fillRect(QRectF(area.left() + i * (bar + gap), y + 1, bar, std::max(1.0, block - 1.5)), on || peak ? lit : dark);
        }
    }
}

void paint_waves(QPainter& p, const QRectF& area, const std::vector<Wave>& waves, int colours) {
    static constexpr std::array<QRgb, 8> kMany{0xffff5f5f, 0xff4fc3ff, 0xffffd24a, 0xff63e08a,
                                               0xffd08bff, 0xffff9d4a, 0xff52e0d0, 0xffff86c0};
    p.fillRect(area, colours == 0 ? QColor(0x12, 0x15, 0x1c) : colours == 1 ? QColor(0x04, 0x14, 0x08) : QColor(0x1a, 0x0f, 0x02));
    if (waves.empty() || area.height() < 8 || area.width() < 16) {
        return;
    }
    const int n = static_cast<int>(waves.size());
    const int columns = n > 12 ? 4 : n > 4 ? 2 : 1;
    const int rows = (n + columns - 1) / columns;
    const double w = area.width() / columns;
    const double h = area.height() / rows;
    QFont font = p.font();
    font.setPixelSize(10);
    p.setFont(font);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < n; ++i) {
        const Wave& wave = waves[static_cast<std::size_t>(i)];
        const QColor line = colours == 0 ? QColor(kMany[static_cast<std::size_t>(i) % kMany.size()])
                            : colours == 1 ? QColor(0x4d, 0xff, 0x7a)
                                           : QColor(0xff, 0xb0, 0x2e);
        const QRectF lane = QRectF(area.left() + (i % columns) * w, area.top() + (i / columns) * h, w, h).adjusted(4, 2, -4, -2);
        QColor faint = line;
        faint.setAlphaF(0.25F);
        p.setPen(QPen(faint, 1));
        p.drawLine(QPointF(lane.left(), lane.center().y()), QPointF(lane.right(), lane.center().y()));
        // half of the samples are shown, from where the wave rises through the middle: it stands still
        const std::size_t shown = wave.samples.size() / 2;
        if (shown > 1) {
            std::size_t from = 0;
            for (std::size_t k = 1; k < shown; ++k) {
                if (wave.samples[k - 1] < 0 && wave.samples[k] >= 0) {
                    from = k;
                    break;
                }
            }
            QPolygonF points;
            const std::size_t step = std::max<std::size_t>(1, shown / static_cast<std::size_t>(std::max(1.0, lane.width())));
            for (std::size_t k = 0; k < shown; k += step) {
                const double v = std::clamp(static_cast<double>(wave.samples[from + k]), -1.0, 1.0);
                points << QPointF(lane.left() + lane.width() * static_cast<double>(k) / static_cast<double>(shown - 1),
                                  lane.center().y() - v * lane.height() * 0.46);
            }
            p.setPen(QPen(line, 1.5));
            p.drawPolyline(points);
        }
        if (lane.height() >= 20) {
            p.setPen(line);
            p.drawText(lane, Qt::AlignLeft | Qt::AlignTop, wave.name);
        }
    }
}

}  // namespace visuals
}  // namespace fileem::ui
