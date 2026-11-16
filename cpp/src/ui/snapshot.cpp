#include "ui/snapshot.h"

#include <QApplication>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QPalette>
#include <QPixmap>
#include <QStyleFactory>
#include <cstdio>

#include "ui/main_window.h"

namespace fileem::ui {

namespace {

QPalette dark_palette() {
    QPalette p;
    const QColor base(0x1e, 0x1f, 0x22);
    const QColor window(0x2b, 0x2d, 0x31);
    const QColor text(0xe6, 0xe6, 0xe6);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, window);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, window);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::ToolTipBase, window);
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::PlaceholderText, QColor(0x90, 0x90, 0x90));
    p.setColor(QPalette::Highlight, QColor(0x2f, 0x6f, 0xd6));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Disabled, QPalette::Text, QColor(0x80, 0x80, 0x80));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x80, 0x80, 0x80));
    return p;
}

void settle(MainWindow& w) {
    QElapsedTimer timer;
    timer.start();
    // the first listing, the tree's reveal and the first poll of the drives
    while (timer.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (!w.busy() && !w.volume_monitor().current().empty() && timer.elapsed() > 300) {
            break;
        }
    }
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
}

bool save(MainWindow& w, const QString& path) {
    QApplication::processEvents();
    const QPixmap shot = w.grab();
    return shot.save(path, "PNG");
}

}  // namespace

int render_snapshots(MainWindow& window, const QString& out_png) {
    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    const QPalette light = QApplication::style()->standardPalette();
    const QString stem = out_png.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive) ? out_png.chopped(4) : out_png;
    window.resize(1100, 700);
    window.show();
    settle(window);
    bool ok = save(window, stem + QStringLiteral("-light.png"));
    QApplication::setPalette(dark_palette());
    settle(window);
    ok = save(window, stem + QStringLiteral("-dark.png")) && ok;
    QApplication::setPalette(light);
    if (!ok) {
        std::fputs("fileem: could not write the snapshots\n", stderr);
    }
    return ok ? 0 : 1;
}

}  // namespace fileem::ui
