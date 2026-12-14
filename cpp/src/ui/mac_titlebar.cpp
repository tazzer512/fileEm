#include "ui/mac_titlebar.h"

#include <QCoreApplication>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QVariant>
#include <algorithm>
#include <array>

namespace fileem::ui::mac_titlebar {

namespace {

constexpr qreal kHitSlop = 3;

int index(Button b) {
    switch (b) {
        case Button::Close:
            return 0;
        case Button::Minimize:
            return 1;
        case Button::Zoom:
            return 2;
        case Button::None:
            break;
    }
    return -1;
}

/// The symbol a hovered button shows: x, -, + (zoom), in a dark translucent ink.
void paint_symbol(QPainter& p, Button b, const QRectF& circle) {
    const QPointF c = circle.center();
    const qreal r = circle.width() * 0.25;
    QPen pen(QColor(0, 0, 0, 150));
    pen.setWidthF(1.2);
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    switch (b) {
        case Button::Close:
            p.drawLine(QPointF(c.x() - r, c.y() - r), QPointF(c.x() + r, c.y() + r));
            p.drawLine(QPointF(c.x() - r, c.y() + r), QPointF(c.x() + r, c.y() - r));
            break;
        case Button::Minimize:
            p.drawLine(QPointF(c.x() - r * 1.2, c.y()), QPointF(c.x() + r * 1.2, c.y()));
            break;
        case Button::Zoom:
            p.drawLine(QPointF(c.x() - r * 1.2, c.y()), QPointF(c.x() + r * 1.2, c.y()));
            p.drawLine(QPointF(c.x(), c.y() - r * 1.2), QPointF(c.x(), c.y() + r * 1.2));
            break;
        case Button::None:
            break;
    }
}

}  // namespace

bool wanted() {
    const QCoreApplication* app = QCoreApplication::instance();
    return app != nullptr && app->property(kProperty).toString() == QLatin1String(kMac);
}

QRectF button_rect(const QRectF& bar, Button b) {
    const int i = index(b);
    if (i < 0) {
        return {};
    }
    const qreal x = bar.left() + kButtonInset + i * (kButtonSize + kButtonGap);
    const qreal y = bar.top() + (bar.height() - kButtonSize) / 2.0;
    return {x, y, kButtonSize, kButtonSize};
}

Button button_at(const QRectF& bar, QPointF pos) {
    for (Button b : {Button::Close, Button::Minimize, Button::Zoom}) {
        if (button_rect(bar, b).adjusted(-kHitSlop, -kHitSlop, kHitSlop, kHitSlop).contains(pos)) {
            return b;
        }
    }
    return Button::None;
}

QRectF buttons_area(const QRectF& bar) {
    return button_rect(bar, Button::Close)
        .united(button_rect(bar, Button::Zoom))
        .adjusted(-kHitSlop, -kHitSlop, kHitSlop, kHitSlop);
}

QColor button_color(Button b, const Look& look) {
    if (!look.active && !look.hovered) {
        return look.dark ? QColor(0x55, 0x55, 0x57) : QColor(0xd1, 0xd1, 0xd1);
    }
    QColor c;
    switch (b) {
        case Button::Close:
            c = QColor(0xff, 0x5f, 0x57);
            break;
        case Button::Minimize:
            c = QColor(0xfe, 0xbc, 0x2e);
            break;
        case Button::Zoom:
            c = QColor(0x28, 0xc8, 0x40);
            break;
        case Button::None:
            return {};
    }
    return look.pressed == b ? c.darker(125) : c;
}

void paint(QPainter& p, const QRectF& frame, qreal title_height, qreal shadow, const Look& look) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const qreal radius = look.rounded ? kCornerRadius : 0;

    // the shadow: rings around the frame, fading out
    if (look.rounded && shadow > 0) {
        p.setBrush(Qt::NoBrush);
        const int rings = static_cast<int>(shadow);
        const qreal strongest = look.active ? 0.16 : 0.08;
        for (int i = 1; i <= rings; ++i) {
            const qreal fade = 1.0 - static_cast<qreal>(i) / (rings + 1);
            p.setPen(QPen(QColor(0, 0, 0, qRound(255 * strongest * fade * fade)), 1.0));
            const QRectF ring = frame.adjusted(-i + 0.5, -i + 0.5, i - 0.5, i - 0.5);
            p.drawRoundedRect(ring, radius + i, radius + i);
        }
    }

    // the bar, its top corners rounded; the content covers the rest of the frame
    const QRectF bar(frame.left(), frame.top(), frame.width(), title_height);
    QPainterPath path;
    path.addRoundedRect(bar.adjusted(0, 0, 0, radius), radius, radius);
    path = path.intersected([&] {
        QPainterPath clip;
        clip.addRect(bar);
        return clip;
    }());
    p.fillPath(path, look.background);

    // the border around the window
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(look.border, 1.0));
    QPainterPath outline;
    outline.addRoundedRect(frame.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    if (look.rounded) {
        // the bottom corners stay square: the content is a rectangle
        QPainterPath bottom;
        bottom.addRect(frame.adjusted(0.5, title_height, -0.5, -0.5));
        outline = outline.united(bottom);
    }
    p.drawPath(outline);
    // the line under the bar
    QColor line = look.border;
    line.setAlpha(line.alpha() / 2);
    p.setPen(QPen(line, 1.0));
    p.drawLine(QPointF(bar.left() + 1, bar.bottom() - 0.5), QPointF(bar.right() - 1, bar.bottom() - 0.5));

    // the buttons
    for (Button b : {Button::Close, Button::Minimize, Button::Zoom}) {
        const QRectF circle = button_rect(bar, b);
        const QColor fill = button_color(b, look);
        p.setPen(QPen(fill.darker(115), 0.8));
        p.setBrush(fill);
        p.drawEllipse(circle.adjusted(0.4, 0.4, -0.4, -0.4));
        if (look.hovered) {
            paint_symbol(p, b, circle);
        }
    }

    // the title, centred in the bar, elided so it never runs into the buttons
    const qreal buttons_right = button_rect(bar, Button::Zoom).right() + kButtonInset;
    const qreal room = std::max<qreal>(0, bar.width() - 2 * (buttons_right - bar.left()));
    QFont font = look.font;
    font.setWeight(QFont::DemiBold);
    p.setFont(font);
    const QFontMetricsF fm(font);
    const QString title = fm.elidedText(look.title, Qt::ElideRight, room);
    QColor text = look.text;
    if (!look.active) {
        text.setAlphaF(text.alphaF() * 0.55f);
    }
    p.setPen(text);
    p.drawText(QRectF(bar.center().x() - room / 2, bar.top(), room, bar.height()), Qt::AlignCenter, title);
    p.restore();
}

}  // namespace fileem::ui::mac_titlebar
