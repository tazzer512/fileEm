#include "ui/snapshot.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QMenu>
#include <QPalette>
#include <QImage>
#include <QLinearGradient>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QStyleFactory>
#include <QTemporaryDir>
#include <fstream>
#include <cstdio>

#include "ui/file_table.h"
#include "ui/folder_tree.h"
#include "ui/main_window.h"
#include "ui/preview_window.h"
#include "ui/bookmarks_window.h"
#include "ui/search_window.h"
#include "ui/themes.h"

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

/// The file menu of the first row (or the empty-space menu when the folder is empty), grabbed as a picture.
/// Every view of the active tab in the current palette: `<stem>-view-<id>-<mode>.png`.
bool save_views(MainWindow& w, const QString& stem, const QString& mode) {
    bool ok = true;
    FileTab* tab = w.tab();
    const view::Mode before = tab->view_mode();
    for (view::Mode m : view::kAll) {
        tab->set_view_mode(m);
        QElapsedTimer timer;
        timer.start();
        // thumbnails come from the decoder threads
        auto& thumbs = w.services().thumbnails;
        while (timer.elapsed() < 5000 && (thumbs.running() > 0 || thumbs.waiting() > 0 || timer.elapsed() < 300)) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        ok = save(w, stem + QStringLiteral("-view-") + QString::fromLatin1(view::info(m).id) + QLatin1Char('-') + mode +
                         QStringLiteral(".png")) &&
             ok;
    }
    tab->set_view_mode(before);
    return ok;
}

/// A picture and a text in a folder of their own, for the preview's snapshots.
bool make_preview_samples(const QString& dir) {
    QImage img(1200, 800, QImage::Format_RGB32);
    QPainter p(&img);
    QLinearGradient g(0, 0, 1200, 800);
    g.setColorAt(0, QColor(0x2f, 0x6f, 0xd6));
    g.setColorAt(1, QColor(0xf0, 0xa0, 0x30));
    p.fillRect(img.rect(), g);
    p.setPen(Qt::white);
    p.drawEllipse(QPoint(600, 400), 300, 300);
    p.end();
    if (!img.save(dir + QStringLiteral("/photo.png"))) {
        return false;
    }
    std::ofstream text((dir + QStringLiteral("/notes.txt")).toStdString());
    for (int i = 1; i <= 40; ++i) {
        text << "line " << i << ": the preview shows text in a monospace font\n";
    }
    return text.good();
}

void wait_preview(MainWindow& w) {
    QElapsedTimer timer;
    timer.start();
    PreviewWindow& pw = w.preview();
    while (timer.elapsed() < 5000 && (pw.settling() || pw.loading() || timer.elapsed() < 400)) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
}

void select_by_name(MainWindow& w, const std::string& name) {
    FileTab* tab = w.tab();
    const int row = tab->list_model().row_of(tab->current_dir() / name);
    if (row >= 0) {
        tab->table()->select_only(row);
    }
}

/// The preview floating (its window alone) and docked, with a picture and with text: `<stem>-preview-<what>-<mode>.png`.
bool save_preview(MainWindow& w, const QString& stem, const QString& mode, const QString& samples) {
    bool ok = true;
    FileTab* tab = w.tab();
    const std::filesystem::path before = tab->current_dir();
    tab->navigate_to(std::filesystem::path(samples.toStdString()));
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 5000 && (w.busy() || timer.elapsed() < 300)) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    PreviewWindow& pw = w.preview();
    pw.set_docked(false);
    pw.set_enabled(true);
    pw.resize(560, 480);
    select_by_name(w, "photo.png");
    wait_preview(w);
    ok = pw.grab().save(stem + QStringLiteral("-preview-floating-") + mode + QStringLiteral(".png"), "PNG") && ok;
    select_by_name(w, "notes.txt");
    wait_preview(w);
    ok = pw.grab().save(stem + QStringLiteral("-preview-floating-text-") + mode + QStringLiteral(".png"), "PNG") && ok;
    pw.set_docked(true);
    select_by_name(w, "photo.png");
    wait_preview(w);
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    ok = save(w, stem + QStringLiteral("-preview-docked-") + mode + QStringLiteral(".png")) && ok;
    pw.set_enabled(false);
    pw.set_docked(false);
    tab->navigate_to(before);
    timer.restart();
    while (timer.elapsed() < 5000 && (w.busy() || timer.elapsed() < 300)) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return ok;
}

/// A search window over the samples folder after a search for "*": `<stem>-search-<mode>.png`.
bool save_search(MainWindow& w, const QString& stem, const QString& mode, const QString& samples) {
    SearchWindow* sw = w.search(std::filesystem::path(samples.toStdString()));
    if (sw == nullptr) {
        return false;
    }
    sw->resize(900, 360);
    sw->pattern_box()->lineEdit()->setText(QStringLiteral("*"));
    sw->start();
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 5000 && (sw->running() || timer.elapsed() < 300)) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    if (!sw->shown_paths().empty()) {
        sw->select_rows({0});
    }
    const bool ok = sw->grab().save(stem + QStringLiteral("-search-") + mode + QStringLiteral(".png"), "PNG");
    delete sw;
    return ok;
}

/// The tree with a Bookmarks section and a removable drive (its eject button), and the Manage bookmarks window:
/// `<stem>-bookmarks-<mode>.png` and `<stem>-bookmarks-window-<mode>.png`. The snapshot's session is a temporary one.
bool save_bookmarks(MainWindow& w, const QString& stem, const QString& mode, const QString& samples) {
    const std::filesystem::path dir(samples.toStdString());
    w.bookmarks().add(dir, "Samples");
    w.bookmarks().add(dir.parent_path());
    w.set_volume_lister([dir] {
        return std::vector<platform::Volume>{
            {dir.root_path(), "System", platform::VolumeKind::System, 52LL << 30, 500LL << 30, false},
            {dir, "USB STICK", platform::VolumeKind::Removable, 3LL << 30, 16LL << 30, true}};
    });
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 600) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    FolderTree& tree = w.left().tree();
    for (const auto& v : tree.tree_model().volumes_header()->children) {
        tree.set_node_expanded(v.get(), false);  // the sections on one screen
    }
    tree.scrollToTop();
    timer.restart();
    while (timer.elapsed() < 200) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    bool ok = w.grab().save(stem + QStringLiteral("-bookmarks-") + mode + QStringLiteral(".png"), "PNG");
    BookmarksWindow* bw = w.manage_bookmarks();
    bw->resize(640, 340);
    timer.restart();
    while (timer.elapsed() < 300) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    ok = bw->grab().save(stem + QStringLiteral("-bookmarks-window-") + mode + QStringLiteral(".png"), "PNG") && ok;
    delete bw;
    w.bookmarks().remove(dir);
    w.bookmarks().remove(dir.parent_path());
    w.set_volume_lister(nullptr);
    return ok;
}

bool save_menu(MainWindow& w, const QString& path);

/// Every family in both modes: `<stem>-theme-<id>-<mode>.png`, plus its file menu and the About box.
bool save_themes(MainWindow& w, const QString& stem) {
    bool ok = true;
    for (theme::Family f : theme::kFamilies) {
        for (const bool dark : {false, true}) {
            themes::apply(f, dark);
            settle(w);
            const QString look = QString::fromLatin1(theme::id(f).data(), static_cast<qsizetype>(theme::id(f).size())) +
                                 (dark ? QStringLiteral("-dark") : QStringLiteral("-light"));
            const QString base = stem + QStringLiteral("-theme-") + look;
            ok = save(w, base + QStringLiteral(".png")) && ok;
            ok = save_menu(w, base + QStringLiteral("-menu.png")) && ok;
            QDialog* about = w.show_about();
            QApplication::processEvents();
            ok = about->grab().save(base + QStringLiteral("-about.png"), "PNG") && ok;
            about->close();
        }
    }
    themes::apply(theme::Family::Classic, false);
    return ok;
}

bool save_menu(MainWindow& w, const QString& path) {
    FileTab* tab = w.tab();
    if (tab->list_model().rowCount() > 0) {
        tab->table()->select_only(0);
    }
    QMenu* menu = w.build_file_menu(tab);
    menu->ensurePolished();
    menu->adjustSize();
    const bool ok = menu->grab().save(path, "PNG");
    delete menu;
    return ok;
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
    ok = save_views(window, stem, QStringLiteral("dark")) && ok;
    QTemporaryDir samples;
    ok = samples.isValid() && make_preview_samples(samples.path()) && ok;
    ok = save_preview(window, stem, QStringLiteral("dark"), samples.path()) && ok;
    ok = save_search(window, stem, QStringLiteral("dark"), samples.path()) && ok;
    ok = save_bookmarks(window, stem, QStringLiteral("dark"), samples.path()) && ok;
    ok = save_menu(window, stem + QStringLiteral("-menu-dark.png")) && ok;
    QApplication::setPalette(light);
    ok = save_menu(window, stem + QStringLiteral("-menu-light.png")) && ok;
    ok = save_preview(window, stem, QStringLiteral("light"), samples.path()) && ok;
    ok = save_search(window, stem, QStringLiteral("light"), samples.path()) && ok;
    ok = save_bookmarks(window, stem, QStringLiteral("light"), samples.path()) && ok;
    ok = save_views(window, stem, QStringLiteral("light")) && ok;
    ok = save_themes(window, stem) && ok;
    if (!ok) {
        std::fputs("fileem: could not write the snapshots\n", stderr);
    }
    return ok ? 0 : 1;
}

}  // namespace fileem::ui
