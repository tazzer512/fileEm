#include "ui/model_view.h"

#include <QFile>
#include <QMatrix4x4>
#include <QMouseEvent>
#include <QPalette>
#include <QWheelEvent>
#include <atomic>
#include <cmath>
#include <cstring>
#include <rhi/qrhi.h>

#include "core/preview_zoom.h"

namespace fileem::ui {

namespace {

std::atomic<bool> g_gpu_failed{false};
std::atomic<bool> g_headless{false};

/// The uniform block of shaders/model.vert and .frag (std140): two matrices and two vectors.
constexpr quint32 UNIFORM_BYTES = 64 + 64 + 16 + 16;

QShader load_shader(const QString& name) {
    QFile f(name);
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

QMatrix4x4 to_qt(const orbit::Mat4& m) {
    QMatrix4x4 q;
    std::copy(m.begin(), m.end(), q.data());  // both column-major
    return q;
}

}  // namespace

ModelView::ModelView(QWidget* parent) : QRhiWidget(parent) {
    setObjectName(QStringLiteral("preview-model"));
    setFocusPolicy(Qt::NoFocus);  // the keys keep driving the file list
    setCursor(Qt::OpenHandCursor);
    setSampleCount(4);  // smooth edges
    setToolTip(QStringLiteral("Drag to turn, wheel to zoom, right-drag or Shift+drag to pan, double-click to fit"));
    connect(this, &QRhiWidget::renderFailed, this, [this] { fail(); });
}

ModelView::~ModelView() = default;

bool ModelView::gpu_failed() {
    return g_gpu_failed.load();
}

void ModelView::set_headless_for_tests(bool on) {
    g_headless.store(on);
    g_gpu_failed.store(false);
}

void ModelView::set_scene(std::shared_ptr<const model3mf::Scene> scene) {
    scene_ = std::move(scene);
    chunks_.clear();
    uploaded_ = false;
    drawn_triangles_ = 0;
    camera_ = orbit::fitted(scene_ ? scene_->radius : 1);
    update();
}

void ModelView::clear() {
    set_scene(nullptr);
}

void ModelView::reset_view() {
    camera_ = orbit::fitted(scene_ ? scene_->radius : 1);
    changed();
}

void ModelView::zoom_by(double factor) {
    orbit::zoom_at(camera_, factor, width() / 2.0, height() / 2.0, std::max(1, width()), std::max(1, height()));
    changed();
}

void ModelView::turn(double degrees) {
    orbit::turn(camera_, degrees);
    changed();
}

void ModelView::tilt(double degrees) {
    orbit::tilt(camera_, degrees);
    changed();
}

void ModelView::pan_by(double x_part, double y_part) {
    const double w = std::max(1, width()), h = std::max(1, height());
    orbit::pan(camera_, x_part * w, y_part * h, w, h);
    changed();
}

void ModelView::look_from(orbit::View view) {
    orbit::look_from(camera_, view);
    changed();
}

void ModelView::changed() {
    update();
    emit view_changed();
}

void ModelView::fail() {
    if (failed_ || g_headless.load()) {
        return;
    }
    failed_ = true;
    g_gpu_failed.store(true);
    // not inside the widget's own rendering: the preview replaces this view
    QMetaObject::invokeMethod(this, [this] { emit failed(); }, Qt::QueuedConnection);
}

void ModelView::release_gpu() {
    chunks_.clear();
    pipeline_.reset();
    bindings_.reset();
    uniforms_.reset();
    uploaded_ = false;
}

void ModelView::releaseResources() {
    // another top-level window (docking) or the graphics device was lost: everything is made again for the new one
    release_gpu();
    rhi_ = nullptr;
}

void ModelView::initialize(QRhiCommandBuffer*) {
    if (rhi_ != rhi()) {
        release_gpu();
        rhi_ = rhi();
    }
    if (pipeline_ || rhi_ == nullptr) {
        return;
    }
    uniforms_.reset(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, UNIFORM_BYTES));
    if (!uniforms_->create()) {
        fail();
        return;
    }
    bindings_.reset(rhi_->newShaderResourceBindings());
    bindings_->setBindings({QRhiShaderResourceBinding::uniformBuffer(
        0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, uniforms_.get())});
    if (!bindings_->create()) {
        fail();
        return;
    }
    const QShader vs = load_shader(QStringLiteral(":/shaders/model.vert.qsb"));
    const QShader fs = load_shader(QStringLiteral(":/shaders/model.frag.qsb"));
    if (!vs.isValid() || !fs.isValid()) {
        fail();
        return;
    }
    pipeline_.reset(rhi_->newGraphicsPipeline());
    pipeline_->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, fs}});
    QRhiVertexInputLayout layout;
    layout.setBindings({{3 * sizeof(float)}});
    layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0}});
    pipeline_->setVertexInputLayout(layout);
    pipeline_->setTopology(QRhiGraphicsPipeline::Triangles);
    pipeline_->setCullMode(QRhiGraphicsPipeline::None);  // windings differ between files
    pipeline_->setDepthTest(true);
    pipeline_->setDepthWrite(true);
    pipeline_->setDepthOp(QRhiGraphicsPipeline::Less);
    pipeline_->setSampleCount(renderTarget()->sampleCount());
    pipeline_->setShaderResourceBindings(bindings_.get());
    pipeline_->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
    if (!pipeline_->create()) {
        pipeline_.reset();
        fail();
    }
}

void ModelView::render(QRhiCommandBuffer* cb) {
    QRhiResourceUpdateBatch* updates = rhi_ != nullptr ? rhi_->nextResourceUpdateBatch() : nullptr;
    if (updates == nullptr) {
        return;
    }
    // the scene goes to the card once (and again after a move to another window)
    if (!uploaded_ && scene_ && pipeline_) {
        chunks_.clear();
        for (const model3mf::Chunk& c : scene_->chunks) {
            GpuChunk g;
            const auto vbytes = static_cast<quint32>(c.positions.size() * sizeof(float));
            const auto ibytes = static_cast<quint32>(c.indices.size() * sizeof(std::uint32_t));
            g.vertices.reset(rhi_->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, vbytes));
            g.indices.reset(rhi_->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::IndexBuffer, ibytes));
            if (!g.vertices->create() || !g.indices->create()) {
                updates->release();
                chunks_.clear();
                fail();
                return;
            }
            updates->uploadStaticBuffer(g.vertices.get(), c.positions.data());
            updates->uploadStaticBuffer(g.indices.get(), c.indices.data());
            g.index_count = static_cast<quint32>(c.indices.size());
            chunks_.push_back(std::move(g));
        }
        uploaded_ = true;
    }

    const QSize px = renderTarget()->pixelSize();
    const double aspect = px.height() > 0 ? static_cast<double>(px.width()) / px.height() : 1;
    const QMatrix4x4 view = to_qt(orbit::view_matrix(camera_, aspect));
    const QMatrix4x4 mvp = rhi_->clipSpaceCorrMatrix() * to_qt(orbit::projection_matrix(camera_, aspect)) * view;
    // the software picture's blue-grey, and a light from the upper left, a little in front
    const float color[4] = {150 / 255.f, 172 / 255.f, 205 / 255.f, 1};
    QVector3D light(-0.45f, 0.55f, 0.70f);
    light.normalize();
    const float light4[4] = {light.x(), light.y(), light.z(), 0};
    if (uniforms_) {
        updates->updateDynamicBuffer(uniforms_.get(), 0, 64, mvp.constData());
        updates->updateDynamicBuffer(uniforms_.get(), 64, 64, view.constData());
        updates->updateDynamicBuffer(uniforms_.get(), 128, 16, color);
        updates->updateDynamicBuffer(uniforms_.get(), 144, 16, light4);
    }

    const QColor bg = palette().color(QPalette::Base);
    cb->beginPass(renderTarget(), bg, {1.0f, 0}, updates);
    drawn_triangles_ = 0;
    if (pipeline_ && uploaded_) {
        cb->setGraphicsPipeline(pipeline_.get());
        cb->setViewport({0, 0, static_cast<float>(px.width()), static_cast<float>(px.height())});
        cb->setShaderResources();
        for (const GpuChunk& g : chunks_) {
            const QRhiCommandBuffer::VertexInput input(g.vertices.get(), 0);
            cb->setVertexInput(0, 1, &input, g.indices.get(), 0, QRhiCommandBuffer::IndexUInt32);
            cb->drawIndexed(g.index_count);
            drawn_triangles_ += g.index_count / 3;
        }
    }
    cb->endPass();
    ++frames_;
}

// ---- the mouse ----

void ModelView::mousePressEvent(QMouseEvent* event) {
    const bool pan = event->button() == Qt::RightButton || event->button() == Qt::MiddleButton ||
                     (event->button() == Qt::LeftButton && (event->modifiers() & Qt::ShiftModifier));
    if (pan || event->button() == Qt::LeftButton) {
        drag_ = pan ? Drag::Pan : Drag::Turn;
        last_ = event->position();
        setCursor(pan ? Qt::SizeAllCursor : Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QRhiWidget::mousePressEvent(event);
}

void ModelView::mouseMoveEvent(QMouseEvent* event) {
    if (drag_ == Drag::None) {
        QRhiWidget::mouseMoveEvent(event);
        return;
    }
    const QPointF delta = event->position() - last_;
    last_ = event->position();
    if (drag_ == Drag::Turn) {
        orbit::rotate(camera_, delta.x(), delta.y());
    } else {
        orbit::pan(camera_, delta.x(), delta.y(), std::max(1, width()), std::max(1, height()));
    }
    changed();
    event->accept();
}

void ModelView::mouseReleaseEvent(QMouseEvent* event) {
    if (drag_ != Drag::None) {
        drag_ = Drag::None;
        setCursor(Qt::OpenHandCursor);
        event->accept();
        return;
    }
    QRhiWidget::mouseReleaseEvent(event);
}

void ModelView::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        reset_view();
        event->accept();
        return;
    }
    QRhiWidget::mouseDoubleClickEvent(event);
}

void ModelView::wheelEvent(QWheelEvent* event) {
    const int dy = event->angleDelta().y();
    if (dy == 0) {
        QRhiWidget::wheelEvent(event);
        return;
    }
    // a notch is one zoom step, as in the picture preview; smooth wheels give fractions of it
    const double factor = std::pow(preview_view::ZOOM_STEP, dy / 120.0);
    orbit::zoom_at(camera_, factor, event->position().x(), event->position().y(), std::max(1, width()),
                   std::max(1, height()));
    changed();
    event->accept();
}

}  // namespace fileem::ui
