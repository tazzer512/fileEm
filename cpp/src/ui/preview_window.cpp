#include "ui/preview_window.h"
#include <span>
#include <QByteArray>
#include <system_error>
#include <cerrno>
#include <stdexcept>

#include <QBuffer>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QMoveEvent>
#include <QResizeEvent>
#include <QScreen>
#include <QUrl>
#include <QWindow>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <limits>
#include <mutex>
#include <utility>

#include "core/formats.h"
#include <charconv>
#include "core/fs_util.h"
#include "core/iwork.h"
#include "ui/hang_log.h"
#include "core/java_decompiler.h"
#include "core/mesh_files.h"
#include "core/model3mf.h"
#include "core/x509.h"
#include "core/archive_tree.h"
#include "core/file_types.h"
#include "core/office_docs.h"
#include "core/os.h"
#include "core/outlook_msg.h"
#include "core/text.h"
#include "ops/archive_formats.h"
#include "ops/archive_listing.h"
#include "ops/zip_entries.h"
#include "core/preview_lines.h"
#include "core/docx.h"
#include "core/syntax.h"
#include "core/preview_zoom.h"
#include "img/decode.h"
#include "img/info.h"
#include "img/qt_rotate.h"
#include "img/sid.h"
#include "img/tracker.h"
#include "ops/io_error.h"
#include "ops/rewrite.h"
#include "ui/archive_view.h"
#include "ui/dialogs.h"
#include "ui/icon_label.h"
#include "ui/keep_above.h"
#include "ui/operation_ui.h"
#include "ui/qt_text.h"
#include "ui/model_view.h"
#include "ui/audio_view.h"
#include "ui/video_view.h"

namespace fileem::ui {

namespace fs = std::filesystem;
namespace pv = fileem::preview_view;

namespace {

std::mutex g_hook_mutex;
PreviewWindow::Loader g_hook;
std::atomic<bool> g_record_loads{false};
std::atomic<std::size_t> g_piece_bytes{0};  // 0: preview::TEXT_PIECE_BYTES
std::atomic<std::size_t> g_whole_bytes{0};  // 0: preview::MAX_WHOLE_TEXT_BYTES
std::atomic<bool> g_hold_pieces{false};
std::atomic<std::uint64_t> g_free_memory{0};  // 0: what the system says

std::size_t piece_bytes() {
    const std::size_t n = g_piece_bytes.load();
    return n != 0 ? n : preview::TEXT_PIECE_BYTES;
}

std::size_t whole_bytes() {
    const std::size_t n = g_whole_bytes.load();
    return n != 0 ? n : preview::MAX_WHOLE_TEXT_BYTES;
}

/// What a load hands back: a picture, or the start of a text file; either may be missing.
struct Loaded {
    QImage image;
    std::optional<preview::Text> text;
    img::info::Info info;  // pictures: the summary and the popup's rows
    QByteArray pdf;        // a PDF's bytes
    std::string why_not;   // a 3D model or document that can't be shown: why
    std::shared_ptr<const model3mf::Scene> scene;  // a 3D model for the graphics card's view
    std::string html;      // a Word, PowerPoint, Excel, Pages or Numbers document's rich text (its plain text is `text`)
    bool certificate = false;  // `html` is a certificate's details
    bool java = false;         // `text` is a compiled class as Java source
    std::unique_ptr<tracker::Module> module;  // a tracker module, parsed; why_not says why not
    std::unique_ptr<sid::Tune> tune;          // a C64 SID tune, parsed; why_not says why not
    std::shared_ptr<const archive_tree::Tree> archive;  // an archive's folders and files (its text is `text`)
};

/// A file inside an archive, read for the preview below the archive's tree.
struct EntryLoaded {
    QImage image;
    std::optional<std::string> text;
    std::string message;  // when neither: why it shows no content
    bool offer = false;   // it can still be shown as text or raw
};

/// The most of an archive entry read to preview it.
constexpr std::size_t kMaxEntryBytes = 32u * 1024 * 1024;
/// A picture in an archive is shown at most this many pixels wide or high.
constexpr int kEntryPictureSide = 2048;
/// How long an entry's job waits for the stopped one before it. That one ends in no time, unless it is stuck in the
/// kernel (a dead mount): the next entry, maybe of another archive, doesn't wait for that.
constexpr std::chrono::milliseconds kEntryTurnWait{2000};
/// After this an entry still being read says how far it is, with a button to stop it.
constexpr std::chrono::milliseconds kEntryProgressAfter{700};

/// What a document is called in messages: "A Word document", "A PowerPoint presentation", "A Pages document", ...
std::string office_name(const std::string& extension) {
    return office_docs::is_pptx(extension)   ? "A PowerPoint presentation"
           : office_docs::is_xlsx(extension) ? "An Excel workbook"
           : iwork::is_pages(extension)      ? "A Pages document"
           : iwork::is_numbers(extension)    ? "A Numbers spreadsheet"
                                             : "A Word document";
}

/// The most of a certificate file that is read to decode it; a bigger one shows as text.
constexpr std::size_t kMaxCertificateBytes = 8u * 1024 * 1024;

/// The compiled class `bytes` as Java source: `text`, or `why_not` says what is wrong with it. `sibling` reads another
/// class file next to it.
std::optional<std::string> java_source(std::span<const std::uint8_t> bytes, const std::string& name,
                                       std::function<std::optional<std::vector<std::uint8_t>>(const std::string&)> sibling,
                                       const std::stop_token& stop, std::string& why_not) {
    java::Options options;
    options.file_name = name;
    options.sibling = std::move(sibling);
    options.stop = [stop] { return stop.stop_requested(); };
    std::string why;
    if (auto source = java::decompile(bytes, options, why)) {
        return std::move(source->text);
    }
    why_not = "This compiled Java class can't be read: " + why + ".";
    return std::nullopt;
}

/// A PDF or an Outlook message is read whole, whatever its size, as long as it fits in the memory that is free: what
/// reads it needs up to twice as much on top, and without the memory the whole computer comes to a stop.
std::size_t whole_document_limit() {
    const std::uint64_t set = g_free_memory.load();
    const auto free = set != 0 ? std::optional(set) : os::available_memory();
    return free ? static_cast<std::size_t>(*free / 3) : std::numeric_limits<std::size_t>::max();
}

std::string no_memory_for(const std::string& what) {
    return what + " is too big to preview with the memory that is free now.";
}

/// A whole file, up to `limit` bytes; nullopt when it is bigger. Throws when it can't be read.
std::optional<QByteArray> read_whole(const fs::path& path, std::size_t limit, const std::stop_token& stop) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error(std::error_code(errno, std::generic_category()).message());
    }
    QByteArray data;
    in.seekg(0, std::ios::end);
    if (const auto size = static_cast<std::streamoff>(in.tellg()); size > 0) {
        if (static_cast<std::uint64_t>(size) > limit) {
            return std::nullopt;  // known before reading any of it
        }
        // grown in one step: a big file isn't copied over and over (a file that grows meanwhile still reads whole)
        data.reserve(static_cast<qsizetype>(size));
    }
    in.clear();
    in.seekg(0, std::ios::beg);
    char chunk[1 << 16];
    while (in && !stop.stop_requested()) {
        in.read(chunk, sizeof chunk);
        const auto got = in.gcount();
        if (got <= 0) {
            break;
        }
        if (static_cast<std::size_t>(data.size()) + static_cast<std::size_t>(got) > limit) {
            return std::nullopt;
        }
        data.append(chunk, static_cast<qsizetype>(got));
    }
    if (in.bad()) {
        throw std::runtime_error("read error");
    }
    return data;
}

/// The start of the file, for its EXIF (empty when it can't be read: the information just has less in it).
std::vector<std::uint8_t> head_of(const fs::path& path) {
    std::vector<std::uint8_t> head(img::info::HEAD_BYTES);
    std::ifstream in(path, std::ios::binary);
    in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
    head.resize(in ? head.size() : static_cast<std::size_t>(std::max<std::streamsize>(0, in.gcount())));
    return head;
}

std::vector<std::pair<QString, QString>> qt_rows(const img::info::Info& info) {
    std::vector<std::pair<QString, QString>> rows;
    for (const auto& r : info.rows) {
        rows.emplace_back(QString::fromStdString(r.label), QString::fromStdString(r.value));
    }
    return rows;
}

/// The summary and the popup's rows for a 3D model: placed objects, triangles, size, and its metadata.
img::info::Info model_info(const model3mf::Model& m) {
    img::info::Info info;
    const std::size_t objects = m.instances.size();
    const std::string count = formats::count(static_cast<std::int64_t>(objects)) + (objects == 1 ? " object" : " objects");
    const std::string triangles = formats::count(static_cast<std::int64_t>(m.triangles())) + " triangles";
    info.rows.push_back({"Objects", formats::count(static_cast<std::int64_t>(objects))});
    info.rows.push_back({"Triangles", formats::count(static_cast<std::int64_t>(m.triangles()))});
    std::string size_text;
    const std::string unit = m.unit.empty() ? "" : " mm";  // STL and OBJ files don't say what a unit is
    if (const auto size = m.size_mm()) {
        const auto mm = [](double v) {
            char buf[32];
            const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, 1);
            return std::string(buf, r.ptr);
        };
        size_text = mm((*size)[0]) + " \xC3\x97 " + mm((*size)[1]) + " \xC3\x97 " + mm((*size)[2]) + unit;
        info.rows.push_back({"Size", size_text});
    }
    if (!m.unit.empty() && m.unit != "millimeter") {
        info.rows.push_back({"Unit", m.unit});
    }
    for (const char* key : {"Title", "Designer", "Description", "Copyright", "LicenseTerms", "CreationDate", "Application"}) {
        const auto it = m.metadata.find(key);
        if (it != m.metadata.end() && !text::is_blank(it->second)) {
            info.rows.push_back({key, std::string(text::trim(it->second))});
        }
    }
    info.summary = size_text.empty() ? count + " \xC2\xB7 " + triangles : count + " \xC2\xB7 " + size_text;
    return info;
}

/// A model ready for the 3D view (`gpu`) or drawn shaded, with its facts; false when it holds nothing to show (or the
/// work was stopped).
bool show_model3d(const model3mf::Model& model, bool gpu, const std::stop_token& stop, Loaded& out) {
    if (gpu) {
        auto scene = std::make_shared<model3mf::Scene>(model3mf::bake(model, model3mf::CHUNK_TRIANGLES, stop));
        if (!scene->chunks.empty()) {
            out.scene = std::move(scene);
            out.info = model_info(model);
            return true;
        }
        if (stop.stop_requested()) {
            return false;
        }
    }
    const auto pic = model3mf::render(model, pv::MODEL_SIDE, stop);
    if (pic.width <= 0 || pic.height <= 0) {
        return false;
    }
    const QImage view(pic.rgba.data(), pic.width, pic.height, pic.width * 4, QImage::Format_RGBA8888);
    out.image = view.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    out.info = model_info(model);
    // says why it can't be turned: no 3D view without a usable graphics card
    out.info.summary += " · picture only (no 3D graphics)";
    out.info.rows.push_back({"View", "A still picture: the graphics card can't be used for the 3D view"});
    return true;
}

/// A Pages or Numbers document: its text and tables, else the pages or the picture it carries of itself; else `why_not`.
void load_iwork(const fs::path& path, bool numbers, const std::stop_token& stop, Loaded& out) {
    const auto parts = ops::zip_entries::read_all(path, iwork::wanted, iwork::MAX_PART_BYTES, iwork::MAX_ALL_BYTES, stop);
    if (stop.stop_requested()) {
        return;
    }
    auto result = iwork::read(parts.value_or(iwork::Parts()), numbers);
    if (result.document) {
        out.text = preview::Text{std::move(result.document->text), result.document->truncated};
        out.html = std::move(result.document->html);
        return;
    }
    if (!result.pdf.empty()) {
        out.pdf = QByteArray(reinterpret_cast<const char*>(result.pdf.data()), static_cast<qsizetype>(result.pdf.size()));
        return;
    }
    if (!result.picture.empty()) {
        QImage image;
        if (image.loadFromData(result.picture.data(), static_cast<int>(result.picture.size()))) {
            out.image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            out.info.summary = "The file's own preview picture";
            return;
        }
        result.why_not = "There is nothing in it that can be shown.";
    }
    out.why_not = std::string("Cannot show this ") + (numbers ? "spreadsheet. " : "document. ") + result.why_not;
}

/// An STL or OBJ file's model; `why_not` says why there is none.
void load_mesh_file(const fs::path& path, const std::string& extension, bool gpu, const std::stop_token& stop, Loaded& out) {
    const auto file = read_whole(path, mesh_files::MAX_FILE_BYTES, stop);
    if (!file) {
        out.why_not = "This 3D model is too big to show (more than " +
                      formats::size(static_cast<std::int64_t>(mesh_files::MAX_FILE_BYTES)) + ").";
        return;
    }
    try {
        const auto size = static_cast<std::size_t>(file->size());
        const auto model =
            mesh_files::is_stl(extension)
                ? mesh_files::read_stl(std::span(reinterpret_cast<const std::uint8_t*>(file->constData()), size), stop)
                : mesh_files::read_obj(std::string_view(file->constData(), size), stop);
        if (!model || !show_model3d(*model, gpu, stop, out)) {
            out.why_not = "There is no 3D model in this file.";
        }
    } catch (const std::runtime_error& e) {
        out.why_not = std::string("Cannot show this 3D model: ") + e.what() + ".";
    }
}

/// A 3MF package's model (see show_model3d); else the package's own thumbnail; else `why_not` says why.
void load_model3d(const fs::path& path, bool gpu, const std::stop_token& stop, Loaded& out) {
    const model3mf::ReadPart read_part = [&path](const std::string& name) {
        return ops::zip_entries::read(path, name, model3mf::MAX_PART_BYTES);
    };
    try {
        const auto model = model3mf::read(read_part, stop);
        if (model && show_model3d(*model, gpu, stop, out)) {
            return;
        }
        out.why_not = "There is no 3D model in this file.";
    } catch (const std::runtime_error& e) {
        out.why_not = std::string("Cannot show this 3D model: ") + e.what() + ".";
    }
    if (stop.stop_requested()) {
        return;
    }
    // the slicer's picture of it (Metadata/thumbnail.png, Bambu's Metadata/plate_1.png)
    const auto names = ops::zip_entries::names(path);
    if (!names) {
        out.why_not = "This 3MF file is damaged (it is not a readable ZIP package).";
        return;
    }
    std::string best;
    for (const std::string& n : *names) {
        const std::string lower = text::to_lower(n);
        const bool picture = lower.ends_with(".png") || lower.ends_with(".jpg") || lower.ends_with(".jpeg");
        if (picture && lower.starts_with("metadata/") && (best.empty() || lower.find("thumbnail") != std::string::npos)) {
            best = n;
        }
    }
    if (!best.empty()) {
        if (const auto bytes = ops::zip_entries::read(path, best, 32 * 1024 * 1024)) {
            QImage thumb;
            if (thumb.loadFromData(bytes->data(), static_cast<int>(bytes->size()))) {
                out.image = thumb.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                out.info.summary = "The file's own preview picture";
            }
        }
    }
}

bool is_picture(preview::Kind kind) {
    return kind == preview::Kind::Image || kind == preview::Kind::Psd || kind == preview::Kind::Raw ||
           kind == preview::Kind::ImageIo;
}

}  // namespace

void PreviewWindow::record_loads_for_tests(bool on) {
    g_record_loads.store(on);
}

void PreviewWindow::set_whole_text_limits_for_tests(std::size_t piece, std::size_t whole) {
    g_piece_bytes.store(piece);
    g_whole_bytes.store(whole);
}

void PreviewWindow::set_free_memory_for_tests(std::uint64_t bytes) {
    g_free_memory.store(bytes);
}

void PreviewWindow::hold_pieces_for_tests(bool hold) {
    g_hold_pieces.store(hold);
}

void PreviewWindow::resume_pieces_for_tests() {
    if (const auto gen = std::exchange(held_piece_, std::nullopt)) {
        read_next_piece(*gen);
    }
}

void PreviewWindow::set_load_hook(Loader hook) {
    const std::lock_guard lock(g_hook_mutex);
    g_hook = std::move(hook);
}

PreviewWindow::PreviewWindow(Services& services, QWidget* owner, DockHost host)
    : QWidget(nullptr, Qt::Window), services_(services), owner_(owner), host_(std::move(host)) {
    setObjectName(QStringLiteral("preview-window-frame"));
    // A top-level window of its own, like Properties: a window-modal dialog on the main window must not block it,
    // and it never decides when the application quits.
    setAttribute(Qt::WA_QuitOnClose, false);
    setWindowTitle(QStringLiteral("Preview"));
    if (owner != nullptr) {
        setWindowIcon(owner->windowIcon());
    }
    setMinimumSize(260, 200);
    new KeepAbove(owner, this);  // stays above its owner
    Session& s = *services.session;
    resize(std::max(260, static_cast<int>(s.get_double("preview.width", 560))),
           std::max(200, static_cast<int>(s.get_double("preview.height", 480))));
    last_size_ = size();
    if (s.get("preview.x") && s.get("preview.y")) {
        last_pos_ = QPoint(static_cast<int>(s.get_double("preview.x", 0)), static_cast<int>(s.get_double("preview.y", 0)));
        move(last_pos_);
        placed_ = true;
    }
    layout_ = new QVBoxLayout(this);
    layout_->setContentsMargins(0, 0, 0, 0);
    pane_ = new PreviewPane(this);
    pane_->set_jobs(&services_.jobs);  // the text checks and formatting
    layout_->addWidget(pane_);
    pane_->hide();

    settle_.setSingleShot(true);
    settle_.setInterval(pv::SETTLE_MS);
    settle_.setTimerType(Qt::PreciseTimer);
    connect(&settle_, &QTimer::timeout, this, [this] { load(wanted_); });
    connect(pane_, &PreviewPane::dock_clicked, this, [this] { set_docked(!docked_); });
    connect(pane_, &PreviewPane::close_clicked, this, [this] { set_enabled(false); });
    connect(pane_, &PreviewPane::save_clicked, this, &PreviewWindow::save_rotation);
    connect(pane_, &PreviewPane::video_facts_changed, this, &PreviewWindow::show_video_info);
    connect(pane_, &PreviewPane::audio_facts_changed, this, &PreviewWindow::show_audio_info);
    // the music visualiser: on or off for every file, and the next time the app starts
    pane_->audio()->set_visualiser(s.get_bool("preview.visualiser", true));
    connect(pane_, &PreviewPane::visualiser_changed, this,
            [this](bool on) { services_.session->put_bool("preview.visualiser", on); });
    connect(pane_, &PreviewPane::save_frame_clicked, this, &PreviewWindow::save_frame);
    connect(pane_, &PreviewPane::text_save_clicked, this, &PreviewWindow::save_text);
    // an edit ended: follow the selection again (it may have moved while the edited file stayed)
    connect(pane_->archive_view(), &ArchiveView::entry_selected, this,
            [this](std::optional<std::size_t> node) { load_entry(node); });
    connect(pane_->archive_view(), &ArchiveView::entry_view_as_chosen, this, &PreviewWindow::show_entry_as);
    connect(pane_->archive_view(), &ArchiveView::entry_stop_requested, this, &PreviewWindow::stop_entry);
    entry_progress_.setInterval(kEntryProgressAfter);
    connect(&entry_progress_, &QTimer::timeout, this, &PreviewWindow::show_entry_progress);
    connect(pane_, &PreviewPane::view_as_chosen, this, &PreviewWindow::show_as);
    connect(pane_->archive_view(), &ArchiveView::extract_requested, this, &PreviewWindow::extract_entries);
    connect(pane_, &PreviewPane::edit_ended, this, [this] {
        if (enabled_ && !same(wanted_, shown_)) {
            settle_.start();
        }
    });
    // no graphics card for the 3D view: the same model again, drawn as a picture (ModelView::gpu_failed() now holds)
    connect(pane_, &PreviewPane::model_failed, this, [this] {
        if (shown_ && kind_ == preview::Kind::Model3d) {
            const std::optional<FileEntry> again = shown_;  // a copy: load() replaces shown_
            kind_.reset();                                    // else load() takes it as already shown
            load(again);
        }
    });
    connect(pane_, &PreviewPane::video_failed, this, [this](const QString& error) {
        if (shown_ && kind_ == preview::Kind::Video) {
            const FileEntry e = *shown_;
            show_info(e, "Cannot play this video: " + utf8(error));
        }
    });
    connect(pane_, &PreviewPane::audio_failed, this, [this](const QString& error) {
        if (shown_ && kind_ == preview::Kind::Audio) {
            const FileEntry e = *shown_;
            show_info(e, "Cannot play this file: " + utf8(error));
        }
    });

    docked_ = s.get_bool("preview.docked", false);
    pane_->set_docked(docked_);
}

PreviewWindow::~PreviewWindow() {
    load_.cancel();  // closing the app stops a decode in progress; its result is dropped
}

void PreviewWindow::set_enabled(bool on) {
    if (on == enabled_) {
        return;
    }
    if (!on && pane_->has_unsaved_edits() && !exiting_) {
        emit enabled_changed(true);  // the switches show it is still on until the edit is dropped
        ask_discard([this] { set_enabled(false); });
        return;
    }
    enabled_ = on;
    services_.session->put_bool("preview.enabled", on);  // like the other switches: the session knows at once
    place();
    if (on) {
        load(wanted_);
    } else {
        // a load stopped half way must not count as shown, or switching on again would keep "Loading..."
        if (loading_ || settle_.isActive()) {
            shown_.reset();
            kind_.reset();
        }
        settle_.stop();
        stop_loading();
    }
    emit enabled_changed(on);
}

void PreviewWindow::set_docked(bool docked) {
    if (docked == docked_) {
        return;
    }
    remember_geometry();  // the floating place survives a stay in the docked state
    docked_ = docked;
    services_.session->put_bool("preview.docked", docked);
    place();
    emit docked_changed(docked);
}

/// Puts the pane where enabled and docked say it belongs.
void PreviewWindow::place() {
    pane_->set_docked(docked_);
    const auto take_back = [this] {
        if (host_.hide_docked) {
            host_.hide_docked(pane_);
        }
        if (layout_->indexOf(pane_) < 0) {
            layout_->addWidget(pane_);  // reparents it from the main window's splitter
        }
    };
    remember_geometry();
    if (!enabled_) {
        hide();
        take_back();
        pane_->hide();
        return;
    }
    if (docked_) {
        hide();
        if (host_.show_docked) {
            host_.show_docked(pane_);
        }
        return;
    }
    take_back();
    if (!placed_) {
        place_next_to_owner();
    }
    pane_->show();
    show();
    // keep typing in the file list: arrow keys through files update the preview
    if (host_.focus_main) {
        QTimer::singleShot(0, this, [this] {
            if (enabled_ && !docked_) {
                host_.focus_main();
            }
        });
    }
}

/// First opening: to the right of the main window, or inside it near its right edge.
void PreviewWindow::place_next_to_owner() {
    QWidget* o = owner_;
    if (o == nullptr || o->width() <= 0) {
        return;
    }
    const QScreen* screen = o->screen();
    const QRect bounds = screen != nullptr ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
    const QRect frame = o->frameGeometry();
    const int w = width();
    int x = frame.right() + 8;
    if (x + w > bounds.right()) {
        x = std::max(bounds.left(), frame.right() - w - 24);
    }
    move(x, frame.top() + 60);
    last_pos_ = pos();
    placed_ = true;
}

void PreviewWindow::save(Session& session) {
    remember_geometry();
    session.put_bool("preview.enabled", enabled_);
    session.put_bool("preview.docked", docked_);
    if (last_size_.isValid() && !last_size_.isEmpty()) {
        session.put_int("preview.width", last_size_.width());
        session.put_int("preview.height", last_size_.height());
    }
    if (placed_ || isVisible()) {
        session.put_int("preview.x", last_pos_.x());
        session.put_int("preview.y", last_pos_.y());
    }
}

void PreviewWindow::hide_for_exit() {
    remember_geometry();
    exiting_ = true;
    settle_.stop();
    stop_loading();
    hide();
}

void PreviewWindow::keyPressEvent(QKeyEvent* event) {
    const auto mods = event->modifiers() & ~Qt::KeypadModifier;
    if (mods == Qt::NoModifier && (event->key() == Qt::Key_Escape || event->key() == Qt::Key_F3)) {
        set_enabled(false);
        event->accept();
        return;
    }
    // any other key belongs to the file list: it drives it from here too
    if (host_.forward_key && host_.forward_key(event)) {
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void PreviewWindow::closeEvent(QCloseEvent* event) {
    if (!exiting_ && pane_->has_unsaved_edits()) {
        event->ignore();
        ask_discard([this] { set_enabled(false); });
        return;
    }
    if (!exiting_) {
        set_enabled(false);  // closing switches the preview off
    }
    event->accept();
}

void PreviewWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    remember_geometry();
}

/// The floating window's size and frame position, kept while it shows (`pos()` is the frame's: the space `move()` uses;
/// a QMoveEvent's position leaves the title bar and borders out, so the window would creep with every restart).
void PreviewWindow::remember_geometry() {
    if (isVisible() && !docked_) {
        last_size_ = size();
        last_pos_ = pos();
        placed_ = true;
    }
}

// ---- loading ----

bool PreviewWindow::same(const std::optional<FileEntry>& a, const std::optional<FileEntry>& b) {
    if (!a || !b) {
        return a.has_value() == b.has_value();
    }
    return a->path() == b->path() && a->size() == b->size() && a->modified() == b->modified();
}

void PreviewWindow::select(const std::optional<FileEntry>& entry) {
    if (same(entry, wanted_)) {
        return;
    }
    wanted_ = entry;
    if (enabled_) {
        settle_.start();
    }
}

void PreviewWindow::stop_loading() {
    load_.cancel();
    load_ = JobHandle();
    entry_load_.cancel();
    entry_load_ = JobHandle();
    entry_generation_.next();
    entry_loading_ = false;
    entry_progress_.stop();
    more_.cancel();
    more_ = JobHandle();
}

void PreviewWindow::read_next_piece(std::uint64_t gen) {
    if (!shown_ || !generation_.is_current(gen)) {
        return;
    }
    if (g_hold_pieces.load()) {
        held_piece_ = gen;
        return;
    }
    // the job copies what it needs; a piece for another file (or after a reload) is dropped
    const fs::path path = shown_->path();
    const std::uint64_t from = more_from_;
    const bool latin1 = more_latin1_;
    const std::uint64_t whole = whole_bytes();
    const auto size = static_cast<std::size_t>(std::min<std::uint64_t>(piece_bytes(), whole - std::min(from, whole)));
    more_ = services_.jobs.io(
        [path, from, size, latin1](std::stop_token) {
            if (size == 0) {
                preview::TextPiece none;
                none.next = from;
                return none;
            }
            return preview::read_more(path, from, size, latin1);
        },
        [this, gen, from, whole](preview::TextPiece piece) {
            if (!generation_.is_current(gen)) {
                return;
            }
            more_from_ = piece.next;
            more_lossy_ = more_lossy_ || piece.lossy;
            loaded_text_ += piece.content;
            // the whole file's limit reached with more to come (or, never, a piece that read nothing)
            const bool capped = !piece.end && (piece.next >= whole || piece.next <= from);
            QString add = qstr(piece.content);
            const QString note = capped      ? qstr(pv::truncated_note(static_cast<std::size_t>(whole)))
                                 : piece.end ? QString()
                                             : qstr(pv::reading_note());
            add += note;
            pane_->append_text(add, more_drop_);
            more_drop_ = note.size();
            if (!piece.end && !capped) {
                read_next_piece(gen);
                return;
            }
            if (piece.end) {
                // the whole file is here: the quick edit may take it (pieces that weren't UTF-8 couldn't be saved back)
                const auto refusal = more_lossy_ ? std::optional<std::string>(
                                                       "Parts of this file aren't valid UTF-8: it can't be edited here.")
                                                 : preview::edit_refusal(loaded_text_, false);
                pane_->set_editable(!refusal, refusal ? qstr(*refusal) : QString());
            }
        },
        [this, gen](const std::string& error) {
            if (generation_.is_current(gen)) {
                const QString note = qstr("\n\n\xE2\x80\xA6 (the rest can't be read: " + error + ")");
                pane_->append_text(note, more_drop_);
                more_drop_ = note.size();
            }
        });
}

void PreviewWindow::show_info(const FileEntry& e, const std::string& reason) {
    kind_ = preview::Kind::Other;
    pane_->show_message(qstr(pv::info_message(e.name(), e.type(), e.size(), e.is_directory(), reason)));
    pane_->set_view_as(view_as_, !e.is_directory() && e.size() > 0, java::is_class_file(e.extension()));  // it can still be read as text or raw
}

void PreviewWindow::show_as(preview::ViewAs view) {
    if (!shown_ || shown_->is_directory() || view == view_as_ || pane_->editing()) {
        return;
    }
    view_as_ = view;
    view_as_path_ = shown_->path();
    const std::optional<FileEntry> again = shown_;  // a copy: load() replaces shown_
    kind_.reset();                                    // else load() takes it as already shown
    load(again);
}

void PreviewWindow::show_entry_as(preview::ViewAs view) {
    load_entry(entry_node_, view);
}

void PreviewWindow::load(const std::optional<FileEntry>& entry) {
    settle_.stop();
    if (pane_->has_unsaved_edits() && !same(entry, shown_)) {
        // the edited file stays until its changes are saved or dropped: asked once (Discard: edit_ended loads what is
        // selected by then; Cancel keeps the edit shown)
        if (!selection_question_) {
            selection_question_ = ask_discard([] {});
        }
        return;
    }
    if (same(entry, shown_) && kind_) {
        return;
    }
    stop_loading();
    const auto gen = generation_.next();
    shown_ = entry;
    loading_ = false;
    if (!entry) {
        kind_.reset();
        pane_->set_title(QString());
        setWindowTitle(QStringLiteral("Preview"));
        pane_->show_message(QStringLiteral("Select a file to preview it."));
        return;
    }
    const FileEntry e = *entry;
    if (e.path() != view_as_path_) {
        view_as_ = preview::ViewAs::Auto;  // the choice was for the file shown before
        view_as_path_.clear();
    }
    const preview::ViewAs view = view_as_;
    if (g_record_loads.load()) {
        loads_.push_back(e.path());
    }
    pane_->set_title(qstr(e.name()));
    setWindowTitle(qstr(e.name()) + QStringLiteral(" — Preview"));
    preview::Kind kind = preview::kind_of(e.extension(), e.is_directory());
    if (!e.is_directory() && ops::archive_listing::listable(e.name())) {
        kind = preview::Kind::Archive;  // its folders and files
    }
    if (!e.is_directory() && x509::is_certificate_file(e.extension())) {
        kind = preview::Kind::Certificate;  // decoded when it holds a certificate
    }
    if (kind == preview::Kind::Other && !e.is_directory() && !file_types::module_prefix(e.name()).empty()) {
        kind = preview::Kind::Module;  // an Amiga-style name: "MOD.Klisje"
    }
    if (view != preview::ViewAs::Auto && kind != preview::Kind::Folder) {
        kind = view == preview::ViewAs::Java          ? preview::Kind::JavaClass
               : view == preview::ViewAs::Certificate ? preview::Kind::Certificate
                                                      : preview::Kind::Text;
    }
    kind_ = kind;
    if (kind == preview::Kind::Folder) {
        pane_->show_message(qstr(e.name() + "\nFolder"));
        return;
    }
    const bool video = kind == preview::Kind::Video;
    const bool audio = kind == preview::Kind::Audio;
    pane_->show_message(QStringLiteral("Loading…"));
    HangLog::doing("preview " + fs_util::to_utf8(e.path()));
    loading_ = true;
    Loader hook;
    {
        const std::lock_guard lock(g_hook_mutex);
        hook = g_hook;
    }
    // The job copies what it needs: it never reads this window (a late decode must not touch a closed one).
    const fs::path path = e.path();
    const bool picture = is_picture(kind);
    const bool pdf = kind == preview::Kind::Pdf;
    const bool mail = kind == preview::Kind::Mail;
    const bool model3d = kind == preview::Kind::Model3d;
    const bool word = kind == preview::Kind::Office;  // Word, PowerPoint, Excel, Pages or Numbers
    const bool archive = kind == preview::Kind::Archive;
    const bool certificate = kind == preview::Kind::Certificate;
    const bool java_class = kind == preview::Kind::JavaClass;
    const bool module = kind == preview::Kind::Module;
    const bool c64_tune = kind == preview::Kind::Sid;
    const bool gpu = !ModelView::gpu_failed();  // read here: the job never reads UI state
    const int side = pv::decode_side(kind);
    load_ = services_.jobs.io(
        [path, media = video || audio, picture, pdf, mail, model3d, word, archive, certificate, java_class, view, module,
         c64_tune, gpu, side, e, hook = std::move(hook)](std::stop_token stop) -> Loaded {
            if (hook) {
                hook(path, stop);
            }
            fs_util::require_regular_file(path);  // no reader below may open a pipe: it would wait forever
            Loaded out;
            if (media) {
                return out;  // the player opens and decodes the file on its own threads
            }
            if (module) {
                // read and parsed here, never on the UI thread; the pane's player renders it on a thread
                const auto file = read_whole(path, tracker::MAX_MODULE_BYTES, stop);
                if (!file) {
                    out.why_not = "the file is too big for a module";
                } else {
                    const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                                 static_cast<std::size_t>(file->size()));
                    out.module = tracker::Module::load(bytes, out.why_not);
                }
                return out;
            }
            if (c64_tune) {
                // like a module: read and parsed here; the C64 is emulated on the player's own thread
                const auto file = read_whole(path, sid::MAX_SID_BYTES, stop);
                if (!file) {
                    out.why_not = "the file is too big for a SID tune";
                } else {
                    const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                                 static_cast<std::size_t>(file->size()));
                    out.tune = sid::Tune::load(bytes, out.why_not);
                }
                return out;
            }
            if (certificate) {
                // a certificate's details, its text (PEM) a click away; what holds none shows as text
                if (const auto file = read_whole(path, kMaxCertificateBytes, stop)) {
                    const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                                 static_cast<std::size_t>(file->size()));
                    if (const auto decoded = x509::decode_file(bytes)) {
                        const std::int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
                                                     std::chrono::system_clock::now().time_since_epoch())
                                                     .count();
                        out.html = x509::to_html(*decoded, now);
                        out.certificate = true;
                        out.text = preview::Text{preview::looks_binary(bytes) ? x509::to_text(*decoded, now)
                                                                              : preview::decode(bytes, false),
                                                 false};
                        return out;
                    }
                }
                if (view == preview::ViewAs::Certificate) {
                    out.why_not = "There is no certificate in this file.";
                } else {
                    out.text = preview::read_text(path, preview::MAX_TEXT_BYTES);
                }
            } else if (java_class) {
                // decompiled; a file that only has the name (or the choice) of a class shows as what it is
                const auto file = read_whole(path, java::MAX_CLASS_BYTES, stop);
                const auto bytes = file ? std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                                    static_cast<std::size_t>(file->size()))
                                        : std::span<const std::uint8_t>();
                if (!java::looks_like_class(bytes)) {
                    if (view == preview::ViewAs::Java) {
                        out.why_not = "This is not a compiled Java class.";
                    } else {
                        out.text = preview::read_text(path, preview::MAX_TEXT_BYTES);
                    }
                    return out;
                }
                const fs::path folder = path.parent_path();
                const auto sibling = [folder, stop](const std::string& name) -> std::optional<std::vector<std::uint8_t>> {
                    constexpr std::size_t kMostOfSibling = 1024 * 1024;
                    const fs::path other = folder / fs_util::from_utf8(name);
                    std::error_code ec;
                    if (!fs::is_regular_file(other, ec)) {
                        return std::nullopt;
                    }
                    const auto data = read_whole(other, kMostOfSibling, stop);
                    if (!data) {
                        return std::nullopt;
                    }
                    return std::vector<std::uint8_t>(data->begin(), data->end());
                };
                if (auto source = java_source(bytes, e.name(), sibling, stop, out.why_not)) {
                    out.text = preview::Text{std::move(*source), false};
                    out.java = true;
                }
            } else if (view == preview::ViewAs::Raw) {
                out.text = preview::read_raw(path);
            } else if (view != preview::ViewAs::Auto) {
                out.text = preview::read_text(path, preview::MAX_TEXT_BYTES, true);
            } else if (archive) {
                const auto listing = ops::archive_listing::list(path, ops::archive_listing::MAX_ENTRIES, stop);
                out.text = preview::Text{archive_tree::to_text(listing), false};
                out.archive = std::make_shared<const archive_tree::Tree>(archive_tree::build(listing));
            } else if (model3d) {
                if (const std::string ext = e.extension(); mesh_files::is_stl(ext) || mesh_files::is_obj(ext)) {
                    load_mesh_file(path, ext, gpu, stop, out);
                } else {
                    load_model3d(path, gpu, stop, out);
                }
            } else if (word && (iwork::is_pages(e.extension()) || iwork::is_numbers(e.extension()))) {
                load_iwork(path, iwork::is_numbers(e.extension()), stop, out);
            } else if (word) {
                const docx::ReadPart read_part = [&path](const std::string& name) {
                    return ops::zip_entries::read(path, name, docx::MAX_PART_BYTES);
                };
                const std::string ext = e.extension();
                auto doc = office_docs::is_pptx(ext)   ? office_docs::read_pptx(read_part)
                           : office_docs::is_xlsx(ext) ? office_docs::read_xlsx(read_part)
                                                       : docx::read(read_part);
                if (doc) {
                    out.text = preview::Text{std::move(doc->text), doc->truncated};
                    out.html = std::move(doc->html);
                }
            } else if (mail) {
                const auto file = read_whole(path, whole_document_limit(), stop);
                if (!file) {
                    out.why_not = no_memory_for("This Outlook message");
                } else {
                    const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                                 static_cast<std::size_t>(file->size()));
                    if (const auto message = outlook_msg::read(bytes)) {
                        out.text = preview::Text{outlook_msg::to_text(*message), false};
                    }
                }
            } else if (pdf) {
                auto file = read_whole(path, whole_document_limit(), stop);  // PDFium reads it from memory
                if (!file) {
                    out.why_not = no_memory_for("This PDF");
                } else {
                    out.pdf = std::move(*file);
                }
            } else if (picture) {
                const auto decoded = img::decode(path, side, stop);
                if (decoded && decoded->width > 0 && decoded->height > 0) {
                    const QImage view(decoded->rgba.data(), decoded->width, decoded->height, decoded->width * 4,
                                      QImage::Format_RGBA8888);
                    out.image = view.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                    out.info = img::info::describe(e, decoded->full_width, decoded->full_height, head_of(path));
                }
            } else {
                out.text = preview::read_text(path, preview::MAX_TEXT_BYTES);
            }
            return out;
        },
        [this, gen, e, kind, view, video, audio, picture, pdf, mail, model3d, archive, module, c64_tune,
         word](Loaded loaded) {
            if (!generation_.is_current(gen)) {
                return;
            }
            loading_ = false;
            if (video) {
                pane_->show_video(QUrl::fromLocalFile(qstr(fs_util::to_utf8(e.path()))));
                show_video_info();  // the facts fill in as they arrive
            } else if (audio) {
                pane_->show_audio(QUrl::fromLocalFile(qstr(fs_util::to_utf8(e.path()))), qstr(e.name()));
                show_audio_info();
            } else if (module) {
                if (loaded.module) {
                    pane_->show_module(std::move(loaded.module), qstr(e.name()));
                    show_audio_info();
                } else {
                    show_info(e, "Cannot play this module: " + loaded.why_not + ".");
                }
            } else if (c64_tune) {
                if (loaded.tune) {
                    pane_->show_sid(std::move(loaded.tune), qstr(e.name()));
                    show_audio_info();
                } else {
                    show_info(e, "Cannot play this SID tune: " + loaded.why_not + ".");
                }
            } else if (model3d) {
                if (loaded.scene) {
                    pane_->show_model(loaded.scene);
                    pane_->set_info(qstr(loaded.info.summary), qt_rows(loaded.info));
                } else if (loaded.image.isNull()) {
                    show_info(e, loaded.why_not.empty() ? "Cannot show this 3D model." : loaded.why_not);
                } else {
                    pane_->show_image(loaded.image);
                    pane_->set_info(qstr(loaded.info.summary), qt_rows(loaded.info));
                    pane_->set_save_possible(false, QStringLiteral("A view of a 3D model can't be saved turned"));
                }
            } else if (archive && loaded.archive && loaded.text) {
                // the tree to walk through; a file selected in it previews below it, the menu extracts
                pane_->show_archive(loaded.archive, qstr(loaded.text->content),
                                    ops::archive_formats::extractable(e.path())
                                        ? QString()
                                        : QStringLiteral("Only ZIP, 7z and RAR archives can be extracted"));
            } else if (mail && !loaded.text) {
                show_info(e, loaded.why_not.empty() ? "Cannot read this Outlook message." : loaded.why_not);
            } else if (pdf && !loaded.why_not.empty()) {
                show_info(e, loaded.why_not);
            } else if (pdf || !loaded.pdf.isEmpty()) {
                pane_->show_pdf(loaded.pdf);  // also a Pages '09 document's own pages
            } else if (word && !loaded.image.isNull()) {
                pane_->show_image(loaded.image);  // a document without text: the picture of its first page
                pane_->set_info(qstr(loaded.info.summary), qt_rows(loaded.info));
                pane_->set_save_possible(false, qstr(office_name(e.extension()) + " can't be saved turned"));
            } else if (picture) {
                if (loaded.image.isNull()) {
                    show_info(e, pv::no_picture_reason(kind));
                } else {
                    pane_->show_image(loaded.image);
                    pane_->set_info(qstr(loaded.info.summary), qt_rows(loaded.info));
                    pane_->set_save_possible(img::can_save_rotation(e.extension()),
                                             QStringLiteral("Only JPEG, PNG and BMP pictures can be saved turned"));
                }
            } else if (!loaded.text) {
                show_info(e, loaded.why_not.empty() ? "No preview available." : loaded.why_not);
            } else {
                kind_ = preview::Kind::Text;
                loaded_text_ = loaded.text->content;
                std::string content = loaded.text->content;
                // a long text file: its start shows now, the rest is read after it
                const bool more = loaded.text->truncated && loaded.html.empty() && !mail && !archive && !loaded.text->utf16 &&
                                  !loaded.text->binary;
                // what the colours, the checks and the tools go by
                const std::string name = loaded.java ? "x.java" : preview::assumed_name(view, e.name());
                if (more) {
                    content += pv::reading_note();
                } else if (loaded.text->truncated) {
                    content += pv::truncated_note();
                }
                if (loaded.certificate) {
                    pane_->show_document(qstr(loaded.html), qstr(content), file_types::Category::File,
                                         "mdi2c-certificate-outline", QStringLiteral("Show the certificate's details"));
                } else if (!loaded.html.empty()) {
                    pane_->show_document(qstr(loaded.html), qstr(content),
                                         file_types::category(e.extension(), false));  // Word, PowerPoint, Excel, Pages, Numbers
                } else if (preview::is_markdown(file_types::extension(name, false))) {
                    pane_->show_markdown(qstr(content));  // rendered, with a button back to the text
                } else {
                    pane_->show_text(qstr(content));
                }
                pane_->set_log_file(preview::is_log(name));
                pane_->set_language(syntax::language_for(name));  // syntax colours
                pane_->set_view_as(view, !mail && !archive, java::is_class_file(e.extension()));
                if (view == preview::ViewAs::Markdown || view == preview::ViewAs::Certificate) {
                    pane_->set_markdown_rendered(true);  // asked for: not as text, as the last one may have been
                }
                // JSON, XML, YAML and .properties are checked (an Office document or a message isn't)
                pane_->set_check_kind(loaded.html.empty() && !mail && !archive ? text_check::kind_for(name)
                                                                                  : std::nullopt);
                // the quick edit: only a whole text file whose lines all end the same way; never an Outlook message
                const auto refusal = mail      ? std::optional<std::string>("An Outlook message can't be edited here.")
                                     : archive ? std::optional<std::string>("An archive's list of files can't be edited.")
                                     : loaded.java ? std::optional<std::string>("A decompiled class can't be edited here.")
                                     : loaded.text->binary
                                         ? std::optional<std::string>("This is not a text file: it can't be edited here.")
                                     : loaded.text->utf16
                                         ? std::optional<std::string>("This file is UTF-16 text: it can't be edited here.")
                                     : loaded.certificate
                                         ? std::optional<std::string>("A certificate is shown decoded; it can't be edited here.")
                                     : !loaded.html.empty()
                                         ? std::optional<std::string>(office_name(e.extension()) + " can't be edited here.")
                                         : preview::edit_refusal(loaded.text->content, loaded.text->truncated);
                if (more) {
                    pane_->set_editable(false, QStringLiteral("The file is still being read"));
                    more_from_ = loaded.text->next;
                    more_latin1_ = loaded.text->latin1;
                    more_lossy_ = false;
                    more_drop_ = qstr(pv::reading_note()).size();
                    held_piece_.reset();
                    read_next_piece(gen);
                } else {
                    pane_->set_editable(!refusal, refusal ? qstr(*refusal) : QString());
                }
            }
        },
        [this, gen, e](const std::string& error) {
            if (generation_.is_current(gen)) {
                loading_ = false;
                show_info(e, "Cannot read this file: " + error);
            }
        });
}

// ---- an archive's entries ----

void PreviewWindow::load_entry(std::optional<std::size_t> node, preview::ViewAs view_as) {
    entry_node_ = node;
    entry_load_.cancel();
    entry_load_ = JobHandle();
    entry_loading_ = false;
    entry_progress_.stop();
    const auto gen = entry_generation_.next();
    ArchiveView* view = pane_->archive_view();
    const auto tree = view->tree();
    if (!node || !tree || *node >= tree->nodes.size() || !shown_ || kind_ != preview::Kind::Archive) {
        view->show_entry_message(QStringLiteral("Select a file to preview it."));
        return;
    }
    const archive_tree::Node& n = tree->nodes[*node];
    const std::string size = n.size ? formats::size(*n.size) : std::string();
    if (n.entry.empty() || n.directory) {
        const std::size_t count = n.children.size();
        view->show_entry_message(qstr(n.name + "\nFolder · " + formats::count(static_cast<std::int64_t>(count)) +
                                      (count == 1 ? " item" : " items")));
        return;
    }
    if (n.link) {
        view->show_entry_message(qstr(n.name + "\nA link: it has no content of its own to show."));
        return;
    }
    if (n.encrypted) {
        view->show_entry_message(qstr(n.name + "\nEncrypted: fileEm can't open password-protected entries."));
        return;
    }
    if (n.size && *n.size > static_cast<std::int64_t>(kMaxEntryBytes)) {
        view->show_entry_message(qstr(n.name + "\n" + size + ": too big to preview inside the archive."));
        return;
    }
    view->show_entry_message(QStringLiteral("Loading…"));
    entry_loading_ = true;
    entry_read_ = std::make_shared<std::atomic<std::uint64_t>>(0);
    entry_progress_.start();
    Loader hook;
    {
        const std::lock_guard lock(g_hook_mutex);
        hook = g_hook;
    }
    // the job copies what it needs: never this window
    const fs::path archive = shown_->path();
    const std::string entry = n.entry;
    HangLog::doing("preview " + fs_util::to_utf8(archive) + " : " + entry);
    const std::string name = n.name;
    const auto dot = name.rfind('.');
    const std::string extension = dot == std::string::npos || dot == 0 ? std::string() : text::to_lower(name.substr(dot + 1));
    entry_load_ = services_.jobs.io(
        [archive, entry, name, extension, view_as, count = entry_read_, turn = entry_turn_,
         hook = std::move(hook)](std::stop_token stop) -> EntryLoaded {
            EntryLoaded out;
            // one at a time: walking through a solid archive's files must not unpack it many times at once
            std::unique_lock mine(*turn, std::defer_lock);
            for (const auto until = std::chrono::steady_clock::now() + kEntryTurnWait;
                 !mine.try_lock_for(std::chrono::milliseconds(20)) && std::chrono::steady_clock::now() < until;) {
                check_cancelled(stop);
            }
            check_cancelled(stop);
            if (hook) {
                hook(archive / fs_util::from_utf8(entry), stop);
            }
            const auto bytes = ops::archive_listing::read_entry(archive, entry, kMaxEntryBytes, stop, count.get());
            if (!bytes) {
                out.message = name + "\nToo big to preview inside the archive.";
                return out;
            }
            const std::span<const std::uint8_t> data(*bytes);
            if (view_as == preview::ViewAs::Raw) {
                const bool part = data.size() > preview::MAX_RAW_BYTES;
                out.text = preview::hex_dump(data.first(std::min(data.size(), preview::MAX_RAW_BYTES))) +
                           (part ? pv::truncated_note() : std::string());
                return out;
            }
            const bool automatic = view_as == preview::ViewAs::Auto;
            if (automatic && preview::kind_of(extension, false) == preview::Kind::Image) {
                QImage image;
                if (image.loadFromData(bytes->data(), static_cast<int>(bytes->size()))) {
                    if (image.width() > kEntryPictureSide || image.height() > kEntryPictureSide) {
                        image = image.scaled(kEntryPictureSide, kEntryPictureSide, Qt::KeepAspectRatio,
                                             Qt::SmoothTransformation);
                    }
                    out.image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                    return out;
                }
            }
            if (automatic && java::is_class_file(extension) && java::looks_like_class(data)) {
                // the other classes it may need are read from the same folder of the archive
                const auto slash = entry.rfind('/');
                const std::string folder = slash == std::string::npos ? std::string() : entry.substr(0, slash + 1);
                const auto sibling = [archive, folder, stop](const std::string& other) -> std::optional<std::vector<std::uint8_t>> {
                    try {
                        return ops::archive_listing::read_entry(archive, folder + other, kMaxEntryBytes, stop);
                    } catch (const std::runtime_error&) {
                        return std::nullopt;  // not in the archive
                    }
                };
                if (auto source = java_source(data, name, sibling, stop, out.message)) {
                    out.text = std::move(*source);
                } else {
                    out.message = name + "\n" + out.message;
                    out.offer = true;
                }
                return out;
            }
            if (automatic && x509::is_certificate_file(extension)) {
                if (const auto decoded = x509::decode_file(data)) {
                    out.text = x509::to_text(*decoded, std::chrono::duration_cast<std::chrono::seconds>(
                                                           std::chrono::system_clock::now().time_since_epoch())
                                                           .count());
                    return out;
                }
            }
            const bool cut = data.size() > preview::MAX_TEXT_BYTES;
            const auto read = preview::text_of(data.first(std::min(data.size(), preview::MAX_TEXT_BYTES)), cut, !automatic);
            if (!read) {
                out.message = name + "\n" + formats::size(static_cast<std::int64_t>(bytes->size())) +
                              " · no preview for this kind of file.";
                out.offer = true;
                return out;
            }
            std::string text = read->content;
            if (cut) {
                text += pv::truncated_note();
            }
            out.text = std::move(text);
            return out;
        },
        [this, gen](EntryLoaded loaded) {
            if (!entry_generation_.is_current(gen)) {
                return;
            }
            entry_loading_ = false;
            entry_progress_.stop();
            ArchiveView* v = pane_->archive_view();
            if (!loaded.image.isNull()) {
                v->show_entry_image(loaded.image);
            } else if (loaded.text) {
                v->show_entry_text(qstr(*loaded.text));
            } else {
                v->show_entry_message(qstr(loaded.message), loaded.offer);
            }
        },
        [this, gen, name](const std::string& error) {
            if (entry_generation_.is_current(gen)) {
                entry_loading_ = false;
                entry_progress_.stop();
                pane_->archive_view()->show_entry_message(qstr(name + "\nCannot read it: " + error));
            }
        });
}

/// The name of the entry shown, or nothing.
std::string PreviewWindow::entry_name() const {
    const auto tree = pane_->archive_view()->tree();
    return tree && entry_node_ && *entry_node_ < tree->nodes.size() ? tree->nodes[*entry_node_].name : std::string();
}

void PreviewWindow::show_entry_progress() {
    if (!entry_loading_ || !entry_read_) {
        entry_progress_.stop();
        return;
    }
    const std::uint64_t read = entry_read_->load();
    std::string text = entry_name() + "\nLoading\xE2\x80\xA6";
    if (read > 0) {
        // everything packed together with it before it has to be unpacked first
        text += " (" + formats::size(static_cast<std::int64_t>(read)) + " of the archive read)";
    }
    pane_->archive_view()->show_entry_progress(qstr(text));
}

void PreviewWindow::stop_entry() {
    if (!entry_loading_) {
        return;
    }
    entry_load_.cancel();
    entry_load_ = JobHandle();
    entry_generation_.next();
    entry_loading_ = false;
    entry_progress_.stop();
    pane_->archive_view()->show_entry_stopped(qstr(entry_name() + "\nCancelled."));
}

void PreviewWindow::extract_entries(const std::vector<std::string>& paths, bool choose) {
    if (!shown_ || kind_ != preview::Kind::Archive || paths.empty() || !host_.extract_entries) {
        return;
    }
    const fs::path archive = shown_->path();
    if (!choose) {
        host_.extract_entries(archive, paths, archive.parent_path());
        return;
    }
    // the window the pane is in: the main window while docked (this window is hidden then)
    QWidget* owner = pane_->window();
    const std::string what = paths.size() == 1 ? "\"" + paths.front() + "\"" : std::to_string(paths.size()) + " items";
    QDialog* d = dialogs::ask_target(
        owner, "Extract", "Extract " + what + " to:", fs_util::to_utf8(archive.parent_path()),
        [this, owner = QPointer<QWidget>(owner), archive, paths](const std::string& typed) {
            const fs::path target = fs_util::from_utf8(typed);
            if (!target.is_absolute()) {
                dialogs::error(owner, "Extract", "Name the folder with its whole path:\n" + typed);
                return;
            }
            // checked, and made when it isn't there yet, in a job: the folder may be on a mount that hangs
            target_job_ = services_.jobs.io(
                [target](std::stop_token) {
                    std::error_code ec;
                    if (!fs::is_directory(target, ec)) {
                        fs::create_directories(target, ec);
                        if (ec) {
                            return ec.message();
                        }
                    }
                    return std::string();
                },
                [this, owner, archive, paths, target](const std::string& problem) {
                    if (!problem.empty()) {
                        dialogs::error(owner, "Extract",
                                       "Cannot make the folder " + fs_util::to_utf8(target) + ":\n" + problem);
                    } else if (host_.extract_entries) {
                        host_.extract_entries(archive, paths, target);
                    }
                },
                [owner, target](const std::string& error) {
                    dialogs::error(owner, "Extract", "Cannot open the folder " + fs_util::to_utf8(target) + ":\n" + error);
                });
        });
    set_dialog_icon(d, operation_icon(ops::Kind::Extract));
}

void PreviewWindow::show_video_info() {
    if (!shown_ || kind_ != preview::Kind::Video || pane_->content() != PreviewPane::Content::Video) {
        return;
    }
    const img::info::Info info = img::info::describe_video(*shown_, pane_->video()->facts());
    pane_->set_info(qstr(info.summary), qt_rows(info));
}

void PreviewWindow::show_audio_info() {
    if (!shown_ || (kind_ != preview::Kind::Audio && kind_ != preview::Kind::Module && kind_ != preview::Kind::Sid) ||
        pane_->content() != PreviewPane::Content::Audio) {
        return;
    }
    const img::info::Info info = img::info::describe_audio(*shown_, pane_->audio()->facts());
    pane_->set_info(qstr(info.summary), qt_rows(info));
}

// ---- saving a turned picture ----

void PreviewWindow::save_rotation(int quarters) {
    if (!shown_ || saving_ || quarters % 4 == 0) {
        return;
    }
    const fs::path path = shown_->path();
    saving_ = true;
    pane_->set_saving(true);
    // the job copies what it needs; the file is replaced in one step (temp file + rename), or not at all
    save_ = services_.jobs.io(
        [path, quarters](std::stop_token) {
            const std::vector<std::uint8_t> bytes = img::rotated_file(path, quarters);
            ops::rewrite_file(path, bytes);
            return true;
        },
        [this, path](bool) {
            saving_ = false;
            pane_->set_saving(false);
            if (shown_ && shown_->path() == path) {
                pane_->accept_rotation();  // the file now is what shows (the folder's refresh reloads it too)
            }
        },
        [this, path](const std::string& error) {
            saving_ = false;
            pane_->set_saving(false);
            dialogs::error(pane_->window(), "Save", "Could not save " + fs_util::to_utf8(path.filename()) + ":\n" + error);
        });
}

// ---- the quick edit of a text file ----

void PreviewWindow::save_text(const QString& edited) {
    if (!shown_ || kind_ != preview::Kind::Text || !pane_->editing()) {
        return;
    }
    const fs::path path = shown_->path();
    const std::string loaded = loaded_text_;
    const std::string text = edited.toStdString();
    pane_->set_saving_text(true);
    // the job copies what it needs; the file is checked against what was opened, then replaced in one step
    // (temp sibling, flushed, renamed) or not at all
    save_text_ = services_.jobs.io(
        [path, loaded, text](std::stop_token stop) {
            // a file that grew past what the preview reads has changed: twice the limit is enough to tell
            const auto file = read_whole(path, 2 * preview::MAX_WHOLE_TEXT_BYTES, stop);
            if (!file) {
                throw std::runtime_error("The file changed since it was opened. Open it again to see the new version.");
            }
            const auto on_disk = std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                           static_cast<std::size_t>(file->size()));
            const std::vector<std::uint8_t> bytes = preview::encode_edit(on_disk, loaded, text);
            ops::rewrite_file(path, bytes);
            return preview::decode(bytes, false);  // what the file reads as now
        },
        [this, path](std::string saved) {
            pane_->set_saving_text(false);
            if (shown_ && shown_->path() == path && pane_->editing()) {
                loaded_text_ = saved;
                pane_->finish_edit(qstr(saved));
            }
        },
        [this, path](const std::string& error) {
            pane_->set_saving_text(false);  // still editing: nothing is lost
            dialogs::error(pane_->window(), "Save", "Could not save " + fs_util::to_utf8(path.filename()) + ":\n" + error);
        });
}

QDialog* PreviewWindow::ask_discard(std::function<void()> then) {
    const std::string name = shown_ ? shown_->name() : std::string("the file");
    return dialogs::confirm(pane_->window(), "Unsaved changes",
                     "Your changes to " + name + " in the preview are not saved.\n\nDiscard them?", "Discard",
                     [self = QPointer<PreviewWindow>(this), then = std::move(then)] {
                         if (self) {
                             self->pane_->discard_edit();
                             then();
                         }
                     });
}

// ---- saving a video's frame ----

void PreviewWindow::save_frame() {
    VideoView* video = pane_->video();
    const QImage frame = video->current_frame();
    if (!shown_ || kind_ != preview::Kind::Video || frame.isNull() || video->playing()) {
        return;
    }
    const fs::path video_path = shown_->path();
    const fs::path dir = video_path.parent_path();
    // "holiday.mp4" paused at 1:05 -> "holiday frame 1-05.png" (no colon: Windows refuses it), "(2)" when taken
    std::string when = img::info::clock(video->position());
    std::replace(when.begin(), when.end(), ':', '-');
    const std::string name = fs_util::to_utf8(shown_->path().stem()) + " frame " + when + ".png";
    video->set_saving(true);
    // the job copies the frame (QImage is shared, read only) and encodes it there; PNG keeps every pixel
    save_frame_ = services_.jobs.io(
        [frame, dir, name](std::stop_token) {
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            if (!frame.save(&buffer, "PNG")) {
                throw ops::IoError("The frame could not be encoded");
            }
            const auto* data = reinterpret_cast<const std::uint8_t*>(png.constData());
            return ops::write_new_file(dir, name, std::span<const std::uint8_t>(data, static_cast<std::size_t>(png.size())));
        },
        [this, video_path](const fs::path& saved) {
            pane_->video()->set_saving(false);
            if (shown_ && shown_->path() == video_path) {
                pane_->video()->show_note(qstr("Saved as " + fs_util::to_utf8(saved.filename())));
            }
        },
        [this, name](const std::string& error) {
            pane_->video()->set_saving(false);
            dialogs::error(pane_->window(), "Save frame", "Could not save " + name + ":\n" + error);
        });
}

}  // namespace fileem::ui
