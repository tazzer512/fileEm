#include "ui/dnd.h"

#include <QApplication>
#include <QDrag>
#include <QFontMetrics>
#include <QLoggingCategory>
#include <QPainter>
#include <QPointer>
#include <QStyle>
#include <QUrl>
#include <QWidget>

#include "core/dnd.h"
#include "core/fs_util.h"
#include "ui/qt_text.h"
#include "ui/mdi.h"

namespace fileem::ui {

namespace fs = std::filesystem;

// Diagnosing drops that don't land (Wayland compositors negotiate the action):
//   QT_LOGGING_RULES="fileem.dnd=true;qt.qpa.wayland.*=true" fileem
Q_LOGGING_CATEGORY(lc_dnd, "fileem.dnd", QtWarningMsg)

void DragGesture::finish() {
    if (!finished_) {
        finished_ = true;
        emit done();
    }
}

namespace drag {

namespace {
QPointer<DragGesture> g_current;
Executor g_executor;
}

QMimeData* make_mime(const std::vector<fs::path>& paths) {
    QList<QUrl> urls;
    for (const fs::path& p : paths) {
        // the raw name: not every Linux name is UTF-8
#ifdef _WIN32
        urls.push_back(QUrl::fromLocalFile(QString::fromStdWString(p.native())));
#else
        // percent-encoded bytes, so a name that is not UTF-8 survives (QFile::decodeName would lose it)
        urls.push_back(QUrl::fromEncoded(QByteArray("file://") + QByteArray::fromStdString(p.native()).toPercentEncoding("/")));
#endif
    }
    auto* mime = new QMimeData;
    mime->setUrls(urls);
    return mime;
}

std::vector<fs::path> files(const QMimeData* mime) {
    std::vector<fs::path> out;
    if (mime == nullptr || !mime->hasUrls()) {
        return out;
    }
    for (const QUrl& u : mime->urls()) {
        if (u.isLocalFile()) {
#ifdef _WIN32
            out.push_back(fileem::dnd::clean(u.toLocalFile().toStdWString()));
#else
            // file://otherhost/path names a file on another machine, not our /path (Windows makes it a UNC path)
            const QString host = u.host();
            if (!host.isEmpty() && host.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) != 0) {
                continue;
            }
            out.push_back(fileem::dnd::clean(QByteArray::fromPercentEncoding(u.path(QUrl::FullyEncoded).toLatin1()).toStdString()));
#endif
        }
    }
    return out;
}

bool can_drop(const QMimeData* mime, const fs::path& target) {
    return fileem::dnd::can_drop(files(mime), target);
}

bool accept(QDropEvent* event, const fs::path& target) {
    if (!can_drop(event->mimeData(), target)) {
        qCDebug(lc_dnd) << "refused" << event->type() << "into" << qstr(fs_util::to_utf8(target))
                        << "files" << event->mimeData()->urls().size();
        return false;
    }
    Qt::DropAction action = Qt::MoveAction;
    if (g_current == nullptr) {  // another application's drag
        const Qt::DropActions offered = event->possibleActions();
        if (!(offered & Qt::CopyAction)) {
            return false;  // a source that only moves would delete its originals before our copy ran
        }
        action = Qt::CopyAction;
    }
    event->setDropAction(action);
    event->accept();
    qCDebug(lc_dnd) << "accepted" << event->type() << "into" << qstr(fs_util::to_utf8(target)) << "as" << action
                    << "offered" << event->possibleActions() << (g_current != nullptr ? "(our drag)" : "(another app)");
    return true;
}

void set_executor(Executor executor) {
    g_executor = std::move(executor);
}

DragGesture* current() {
    return g_current;
}

QPixmap image(const std::vector<Item>& items) {
    constexpr int kRows = 5;
    constexpr int kRow = 22;
    const QFont font = QApplication::font();
    const QFontMetrics fm(font);
    const int shown = static_cast<int>(std::min<std::size_t>(items.size(), kRows));
    const bool more = items.size() > static_cast<std::size_t>(kRows);
    QStringList names;
    int width = 120;
    for (int i = 0; i < shown; ++i) {
        names << qstr(fs_util::display_name(items[static_cast<std::size_t>(i)].path));
        width = std::max(width, 28 + fm.horizontalAdvance(names.back()));
    }
    if (more) {
        names << QStringLiteral("+ %1 more").arg(items.size() - kRows);
    }
    width = std::min(width, 320);
    const qreal ratio = 1.0;
    QPixmap pm(QSize(width + 8, static_cast<int>(names.size()) * kRow + 4) * ratio);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setOpacity(0.7);  // faded: what is dragged along shows what is under it
    p.fillRect(pm.rect(), QApplication::palette().color(QPalette::Base));
    p.setPen(QApplication::palette().color(QPalette::Highlight));
    p.drawRect(pm.rect().adjusted(0, 0, -1, -1));
    p.setPen(QApplication::palette().color(QPalette::Text));
    for (int i = 0; i < names.size(); ++i) {
        const int y = 2 + i * kRow;
        if (i < shown) {
            const bool dir = items[static_cast<std::size_t>(i)].directory;
            mdi::for_category(dir ? file_types::Category::Folder : file_types::Category::File).paint(&p, 4, y + 3, 16, 16);
        }
        p.drawText(QRect(24, y, width - 20, kRow), Qt::AlignVCenter | Qt::AlignLeft,
                   fm.elidedText(names[i], Qt::ElideMiddle, width - 24));
    }
    return pm;
}

void start(QWidget* source, const std::vector<Item>& items) {
    if (items.empty() || g_current != nullptr || source == nullptr) {
        return;
    }
    auto* gesture = new DragGesture;
    g_current = gesture;
    auto* d = new QDrag(source);
    std::vector<fs::path> paths;
    for (const Item& i : items) {
        paths.push_back(i.path);
    }
    d->setMimeData(make_mime(paths));
    d->setPixmap(image(items));
    d->setHotSpot(QPoint(12, 10));
    qCDebug(lc_dnd) << "drag starts with" << paths.size() << "items from" << source->objectName();
    if (g_executor) {
        g_executor(d);
    } else {
        const Qt::DropAction result = d->exec(Qt::CopyAction | Qt::MoveAction, Qt::MoveAction);
        qCDebug(lc_dnd) << "drag ended:" << result << "(IgnoreAction: no drop was accepted)";
    }
    g_current = nullptr;
    gesture->finish();
    gesture->deleteLater();
}

}  // namespace drag
}  // namespace fileem::ui
