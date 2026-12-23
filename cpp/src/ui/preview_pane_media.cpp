// PreviewPane's videos, music, PDF pages and 3D models, and the zoom of everything it shows.
#include "ui/preview_pane.h"

#include <QBuffer>
#include <QHideEvent>
#include <QPdfDocument>
#include <QPdfView>
#include <algorithm>
#include <utility>
#include <QTransform>

#include "core/preview_lines.h"
#include "core/preview_zoom.h"
#include "core/syntax.h"
#include "core/text_check.h"
#include "ui/audio_view.h"
#include "ui/image_canvas.h"
#include "ui/model_view.h"
#include "ui/rendered_view.h"
#include "ui/video_view.h"
#include "ui/moving_picture.h"

namespace fileem::ui {

namespace pv = fileem::preview_view;

void PreviewPane::show_video(const QUrl& file) {
    markdown_ = false;
    reset_text_file();
    stop_media();
    release_pdf();
    release_model();
    content_ = Content::Video;
    image_ = QImage();
    original_ = QImage();
    rotation_ = 0;
    text_->clear();
    canvas_->set_image(QImage());
    stack_->setCurrentWidget(scroll_);
    set_info({}, {});
    set_tools_enabled(true);
    fitting_ = true;
    video_->show();
    video_->open(file);
}

void PreviewPane::show_audio(const QUrl& file, const QString& name) {
    show_audio_page();
    audio_->open(file, name);
}

void PreviewPane::show_module(std::unique_ptr<tracker::Module> module, const QString& name) {
    show_audio_page();
    audio_->open_module(std::move(module), name);
}

void PreviewPane::show_sid(std::unique_ptr<sid::Tune> tune, const QString& name) {
    show_audio_page();
    audio_->open_sid(std::move(tune), name);
}

void PreviewPane::show_audio_page() {
    markdown_ = false;
    reset_text_file();
    stop_media();
    release_pdf();
    release_model();
    content_ = Content::Audio;
    image_ = QImage();
    original_ = QImage();
    rotation_ = 0;
    text_->clear();
    canvas_->set_image(QImage());
    stack_->setCurrentWidget(audio_);
    set_info({}, {});
    set_tools_enabled(false);  // nothing to zoom; the information button stays
}

void PreviewPane::release_pdf() {
    if (pdf_data_ == nullptr) {
        return;
    }
    pdf_->close();
    delete pdf_data_;
    pdf_data_ = nullptr;
}

int PreviewPane::pdf_pages() const {
    return content_ == Content::Pdf && pdf_->status() == QPdfDocument::Status::Ready ? pdf_->pageCount() : 0;
}

double PreviewPane::pdf_fit_zoom() const {
    if (pdf_->status() != QPdfDocument::Status::Ready || pdf_->pageCount() == 0) {
        return 1;
    }
    const double page_px = pdf_->pagePointSize(0).width() * pdf_view_->logicalDpiX() / 72.0;
    const QMargins m = pdf_view_->documentMargins();
    const int room = pdf_view_->viewport()->width() - m.left() - m.right();
    return page_px > 0 && room > 0 ? pv::clamp_zoom(room / page_px) : 1;
}

void PreviewPane::show_pdf(const QByteArray& bytes) {
    markdown_ = false;
    reset_text_file();
    stop_media();
    release_pdf();
    release_model();
    content_ = Content::Pdf;
    image_ = QImage();
    canvas_->set_image(QImage());
    text_->clear();
    original_ = QImage();
    rotation_ = 0;
    set_info({}, {});
    stack_->setCurrentWidget(pdf_view_);
    set_tools_enabled(true);
    fitting_ = true;
    pdf_data_ = new QBuffer(this);
    pdf_data_->setData(bytes);
    pdf_data_->open(QIODevice::ReadOnly);
    pdf_->load(pdf_data_);  // statusChanged: Ready fills in the facts and fits, Error shows a message
}

void PreviewPane::show_model(std::shared_ptr<const model3mf::Scene> scene) {
    markdown_ = false;
    reset_text_file();
    stop_media();
    release_pdf();
    if (model_view_ == nullptr) {
        // made on first use (it draws through the graphics card in a native child window of its own)
        model_view_ = new ModelView(stack_);
        stack_->addWidget(model_view_);
        connect(model_view_, &ModelView::failed, this, [this] {
            if (content_ == Content::Model3d) {
                emit model_failed();
            }
        });
    }
    content_ = Content::Model3d;
    image_ = QImage();
    original_ = QImage();
    rotation_ = 0;
    text_->clear();
    canvas_->set_image(QImage());
    set_info({}, {});
    model_view_->set_scene(std::move(scene));
    stack_->setCurrentWidget(model_view_);
    set_tools_enabled(true);
    fitting_ = true;
    zoom_ = 1;
}

void PreviewPane::release_model() {
    if (model_view_ != nullptr && model_view_->has_scene()) {
        model_view_->clear();  // its buffers on the card go too
    }
}

void PreviewPane::stop_media() {
    moving_->stop();
    if (video_->is_open()) {
        video_->close();
    }
    video_->hide();
    if (audio_->is_open()) {
        audio_->close();
    }
}

void PreviewPane::hideEvent(QHideEvent* event) {
    video_->pause();  // a hidden preview (switched off, the window closed) plays nothing
    audio_->pause();
    QWidget::hideEvent(event);
}

double PreviewPane::text_point_size() const {
    return text_->font().pointSizeF();
}

QScrollBar* PreviewPane::h_bar() const {
    if (content_ == Content::Markdown) {
        return markdown_view_->horizontalScrollBar();
    }
    if (content_ == Content::Pdf) {
        return pdf_view_->horizontalScrollBar();
    }
    return content_ == Content::Text ? text_->horizontalScrollBar() : scroll_->horizontalScrollBar();
}

QScrollBar* PreviewPane::v_bar() const {
    if (content_ == Content::Markdown) {
        return markdown_view_->verticalScrollBar();
    }
    if (content_ == Content::Pdf) {
        return pdf_view_->verticalScrollBar();
    }
    return content_ == Content::Text ? text_->verticalScrollBar() : scroll_->verticalScrollBar();
}

QWidget* PreviewPane::image_viewport() const {
    if (content_ == Content::Model3d && model_view_ != nullptr) {
        return model_view_;
    }
    return scroll_->viewport();
}

QSize PreviewPane::canvas_size() const {
    return canvas_->size();
}

void PreviewPane::zoom_by(double factor) {
    if (content_ == Content::Model3d && model_view_ != nullptr) {
        model_view_->zoom_by(factor);
        fitting_ = false;
        zoom_ = model_view_->camera().zoom;
        return;
    }
    set_zoom(zoom_ * factor);
}

void PreviewPane::set_zoom(double zoom) {
    if (content_ == Content::Model3d && model_view_ != nullptr) {
        zoom_by(zoom / std::max(1e-9, model_view_->camera().zoom));
        return;
    }
    fitting_ = false;
    zoom_ = pv::clamp_zoom(zoom);
    apply_zoom();
}

void PreviewPane::fit_to_window() {
    if (content_ == Content::Markdown) {
        set_zoom(1);
        return;
    }
    if (content_ == Content::Model3d && model_view_ != nullptr) {
        model_view_->reset_view();  // the whole model from the starting view
        fitting_ = true;
        zoom_ = 1;
        return;
    }
    if (content_ == Content::Text) {
        set_zoom(1);
        return;
    }
    fitting_ = true;
    apply_zoom();
}

void PreviewPane::apply_zoom() {
    if (shows_picture() && !image_.isNull()) {
        if (fitting_) {
            const QSize vp = scroll_->viewport()->size();
            zoom_ = pv::fit_zoom(image_.width(), image_.height(), vp.width(), vp.height());
        }
        canvas_->set_zoom(zoom_, fitting_);
    } else if (content_ == Content::Pdf) {
        if (fitting_) {
            zoom_ = pdf_fit_zoom();
        }
        pdf_view_->setZoomFactor(zoom_);
    } else if (content_ == Content::Markdown) {
        text_zoom_ = zoom_;
        QFont f = markdown_view_->document()->defaultFont();
        f.setPointSizeF(pv::TEXT_POINTS * zoom_);  // the headings keep their sizes relative to it
        markdown_view_->document()->setDefaultFont(f);
    } else if (content_ == Content::Text) {
        text_zoom_ = zoom_;
        QFont f = text_->font();
        f.setPointSizeF(pv::TEXT_POINTS * zoom_);
        text_->setFont(f);
    }
}

// ---- a moving picture ----

void PreviewPane::show_moving_image(const QImage& first, const QByteArray& file) {
    show_image(first);
    if (jobs_ != nullptr) {
        moving_->start(*jobs_, file, first.size());
    }
    update_image_tools();
}

void PreviewPane::show_frame(const QImage& image) {
    if (content_ != Content::Image) {
        return;
    }
    original_ = image;
    image_ = rotation_ == 0 ? original_ : original_.transformed(QTransform().rotate(90.0 * rotation_));
    canvas_->set_image(image_);
}

}  // namespace fileem::ui
