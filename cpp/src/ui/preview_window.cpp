#include "ui/preview_window.h"

#include <QCloseEvent>
#include <QKeyEvent>
#include <QMoveEvent>
#include <QResizeEvent>
#include <QScreen>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "core/docx.h"
#include "core/file_types.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "core/iwork.h"
#include "core/java_decompiler.h"
#include "core/model3mf.h"
#include "core/outlook_msg.h"
#include "core/preview_lines.h"
#include "core/preview_zoom.h"
#include "core/syntax.h"
#include "core/text.h"
#include "core/x509.h"
#include "img/decode.h"
#include "img/info.h"
#include "img/qt_rotate.h"
#include "img/tracker.h"
#include "ops/archive_formats.h"
#include "ops/archive_listing.h"
#include "ops/zip_entries.h"
#include "ui/archive_view.h"
#include "ui/audio_view.h"
#include "ui/dialogs.h"
#include "ui/hang_log.h"
#include "ui/keep_above.h"
#include "ui/model_view.h"
#include "ui/preview_load.h"
#include "ui/spectrum_view.h"
#include "ui/video_view.h"
#include "ui/qt_text.h"
#include "core/image_extensions.h"

namespace fileem::ui {

namespace fs = std::filesystem;
namespace pv = fileem::preview_view;

using preview_load::Loaded;
using preview_load::is_picture;
using preview_load::office_name;

namespace {

std::mutex g_hook_mutex;
PreviewWindow::Loader g_hook;
std::atomic<bool> g_record_loads{false};
std::atomic<std::size_t> g_piece_bytes{0};  // 0: preview::TEXT_PIECE_BYTES
std::atomic<std::size_t> g_whole_bytes{0};  // 0: preview::MAX_WHOLE_TEXT_BYTES
std::atomic<bool> g_hold_pieces{false};

/// After this an entry still being read says how far it is, with a button to stop it.
constexpr std::chrono::milliseconds kEntryProgressAfter{700};

std::size_t piece_bytes() {
    const std::size_t n = g_piece_bytes.load();
    return n != 0 ? n : preview::TEXT_PIECE_BYTES;
}

std::size_t whole_bytes() {
    const std::size_t n = g_whole_bytes.load();
    return n != 0 ? n : preview::MAX_WHOLE_TEXT_BYTES;
}

std::vector<std::pair<QString, QString>> qt_rows(const img::info::Info& info) {
    std::vector<std::pair<QString, QString>> rows;
    for (const auto& r : info.rows) {
        rows.emplace_back(QString::fromStdString(r.label), QString::fromStdString(r.value));
    }
    return rows;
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
    preview_load::set_free_memory_for_tests(bytes);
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

PreviewWindow::Loader PreviewWindow::load_hook() {
    const std::lock_guard lock(g_hook_mutex);
    return g_hook;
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
    // the music visualiser: what it shows and in which colours, for every file and the next time the app starts
    // (preview.visualiser: from when it was only on or off)
    const auto visual = s.get("preview.visual");
    pane_->audio()->set_visual(visual                                   ? visual_of(qstr(*visual))
                               : s.get_bool("preview.visualiser", true) ? Visual::Bars
                                                                        : Visual::Off);
    for (int i = 0; i < VISUALS; ++i) {
        const auto v = static_cast<Visual>(i);
        pane_->audio()->spectrum()->set_colours(v, s.get_int("preview.colours." + utf8(visual_id(v)), 0));
    }
    connect(pane_, &PreviewPane::visual_changed, this, [this] {
        const AudioView& audio = *pane_->audio();
        services_.session->put("preview.visual", utf8(visual_id(audio.visual())));
        services_.session->put_int("preview.colours." + utf8(visual_id(audio.visual())),
                                   audio.spectrum()->colours(audio.visual()));
    });
    pane_->audio()->set_repeat(s.get_bool("preview.repeat_song", false));
    connect(pane_->audio(), &AudioView::repeat_changed, this,
            [this](bool on) { services_.session->put_bool("preview.repeat_song", on); });
    connect(pane_->audio(), &AudioView::tune_finished, this, &PreviewWindow::play_next_tune);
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
    if (e.path() != play_when_shown_) {
        play_when_shown_.clear();  // something else was selected
    }
    const preview::ViewAs view = view_as_;
    if (g_record_loads.load()) {
        loads_.push_back(e.path());
    }
    pane_->set_title(qstr(e.name()));
    setWindowTitle(qstr(e.name()) + QStringLiteral(" — Preview"));
    const preview::Kind kind = preview_load::kind_for(e, view);
    kind_ = kind;
    if (kind == preview::Kind::Folder) {
        summarise_folder(e, gen);
        return;
    }
    const bool video = kind == preview::Kind::Video;
    const bool audio = kind == preview::Kind::Audio;
    pane_->show_message(QStringLiteral("Loading…"));
    HangLog::doing("preview " + fs_util::to_utf8(e.path()));
    loading_ = true;
    Loader hook = load_hook();
    // The job copies what it needs: it never reads this window (a late decode must not touch a closed one).
    const bool picture = is_picture(kind);
    const bool pdf = kind == preview::Kind::Pdf;
    const bool mail = kind == preview::Kind::Mail;
    const bool model3d = kind == preview::Kind::Model3d;
    const bool word = kind == preview::Kind::Office;  // Word, PowerPoint, Excel, Pages or Numbers
    const bool archive = kind == preview::Kind::Archive;
    const bool module = kind == preview::Kind::Module;
    const bool c64_tune = kind == preview::Kind::Sid;
    const bool gpu = !ModelView::gpu_failed();  // read here: the job never reads UI state
    const int side = pv::decode_side(kind);
    load_ = services_.jobs.io(
        [request = preview_load::Request{e, kind, view, gpu, side}, hook = std::move(hook)](std::stop_token stop) {
            if (hook) {
                hook(request.entry.path(), stop);
            }
            fs_util::require_regular_file(request.entry.path());  // no reader may open a pipe: it would wait forever
            return preview_load::load(request, stop);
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
                    if (play_when_shown_ == e.path()) {
                        play_when_shown_.clear();
                        pane_->audio()->play();
                    }
                } else {
                    show_info(e, "Cannot play this SID tune: " + loaded.why_not + ".");
                    if (play_when_shown_ == e.path()) {
                        play_next_tune();  // past the ones that don't play
                    }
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
            } else if (picture && !loaded.text) {
                if (loaded.image.isNull()) {
                    show_info(e, pv::no_picture_reason(kind));
                } else {
                    if (loaded.moving.isEmpty()) {
                        pane_->show_image(loaded.image);
                    } else {
                        pane_->show_moving_image(loaded.image, loaded.moving);
                    }
                    if (image_ext::is_drawing(e.extension())) {
                        pane_->set_view_as(view, true);  // it is text, too
                    }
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

void PreviewWindow::show_video_info() {
    if (!shown_ || kind_ != preview::Kind::Video || pane_->content() != PreviewPane::Content::Video) {
        return;
    }
    const img::info::Info info = img::info::describe_video(*shown_, pane_->video()->facts());
    pane_->set_info(qstr(info.summary), qt_rows(info));
}

void PreviewWindow::play_next_tune() {
    play_when_shown_.clear();
    if (shown_ && enabled_ && host_.next_tune) {
        play_when_shown_ = host_.next_tune(shown_->path());
    }
}

void PreviewWindow::show_audio_info() {
    if (!shown_ || (kind_ != preview::Kind::Audio && kind_ != preview::Kind::Module && kind_ != preview::Kind::Sid) ||
        pane_->content() != PreviewPane::Content::Audio) {
        return;
    }
    const img::info::Info info = img::info::describe_audio(*shown_, pane_->audio()->facts());
    pane_->set_info(qstr(info.summary), qt_rows(info));
}

}  // namespace fileem::ui
