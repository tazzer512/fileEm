#include "ui/view_icons.h"

#include <QPainter>
#include <functional>
#include <QPixmap>

namespace fileem::ui::icons {

namespace {

constexpr int kSize = 16;

QIcon draw(const QString& name, const QColor& color, const std::function<void(QPainter&)>& paint) {
    QIcon icon;
    for (const int scale : {1, 2, 3}) {
        QPixmap pm(kSize * scale, kSize * scale);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(scale);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(color, 1.2));
        p.setBrush(Qt::NoBrush);
        paint(p);
        p.end();
        icon.addPixmap(pm);
    }
    static_cast<void>(name);  // the buttons keep it as their "icon-id" property
    return icon;
}

void boxes(QPainter& p, int cols, int rows, double gap) {
    const double w = (14.0 - gap * (cols - 1)) / cols;
    const double h = (14.0 - gap * (rows - 1)) / rows;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            p.drawRect(QRectF(1 + c * (w + gap), 1 + r * (h + gap), w, h));
        }
    }
}

}  // namespace

QIcon view(view::Mode mode, const QColor& color) {
    return draw(QString::fromLatin1(view::info(mode).icon), color, [mode](QPainter& p) {
        switch (mode) {
            case view::Mode::ExtraLargeIcons:
                boxes(p, 1, 2, 2);
                break;
            case view::Mode::LargeIcons:
                boxes(p, 2, 2, 2);
                break;
            case view::Mode::MediumIcons:
                boxes(p, 3, 3, 1.5);
                break;
            case view::Mode::SmallIcons:
                boxes(p, 4, 4, 1);
                break;
            case view::Mode::List:
                for (int i = 0; i < 4; ++i) {
                    p.drawRect(QRectF(1, 1.5 + i * 3.6, 2, 2));
                    p.drawLine(QPointF(5, 2.5 + i * 3.6), QPointF(15, 2.5 + i * 3.6));
                }
                break;
            case view::Mode::Details:
                p.drawRect(QRectF(1, 2, 14, 12));
                p.drawLine(QPointF(1, 6), QPointF(15, 6));
                p.drawLine(QPointF(1, 10), QPointF(15, 10));
                p.drawLine(QPointF(6, 2), QPointF(6, 14));
                break;
            case view::Mode::Tiles:
                p.drawRect(QRectF(1, 1, 6, 6));
                p.drawRect(QRectF(9, 1, 6, 6));
                p.drawRect(QRectF(1, 9, 6, 6));
                p.drawLine(QPointF(9, 10), QPointF(15, 10));
                p.drawLine(QPointF(9, 13), QPointF(13, 13));
                break;
            case view::Mode::Content:
                for (int i = 0; i < 3; ++i) {
                    p.drawRect(QRectF(1, 1 + i * 5, 4, 4));
                    p.drawLine(QPointF(7, 2.5 + i * 5), QPointF(15, 2.5 + i * 5));
                    p.drawLine(QPointF(7, 4.5 + i * 5), QPointF(12, 4.5 + i * 5));
                }
                break;
        }
    });
}

QString sort_name(bool ascending) {
    return ascending ? QStringLiteral("mdi2s-sort-ascending") : QStringLiteral("mdi2s-sort-descending");
}

QIcon sort(bool ascending, const QColor& color) {
    return draw(sort_name(ascending), color, [ascending](QPainter& p) {
        p.drawLine(QPointF(3, 2), QPointF(3, 14));
        const double tip = ascending ? 2 : 14;
        const double away = ascending ? 5 : 11;
        p.drawLine(QPointF(3, tip), QPointF(0.8, away));
        p.drawLine(QPointF(3, tip), QPointF(5.2, away));
        for (int i = 0; i < 3; ++i) {
            const double len = ascending ? 3 + i * 3 : 9 - i * 3;
            p.drawLine(QPointF(8, 3 + i * 4), QPointF(8 + len, 3 + i * 4));
        }
    });
}

QString magnify_name(bool plus) {
    return plus ? QStringLiteral("mdi2m-magnify-plus-outline") : QStringLiteral("mdi2m-magnify-minus-outline");
}

QIcon magnify(bool plus, const QColor& color) {
    return draw(magnify_name(plus), color, [plus](QPainter& p) {
                    p.drawEllipse(QRectF(1.5, 1.5, 9, 9));
                    p.drawLine(QPointF(9, 9), QPointF(14.5, 14.5));
                    p.drawLine(QPointF(4, 6), QPointF(8, 6));
                    if (plus) {
                        p.drawLine(QPointF(6, 4), QPointF(6, 8));
                    }
                });
}

}  // namespace fileem::ui::icons
