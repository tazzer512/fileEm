#include "ui/model_view.h"

#include <QCoreApplication>
#include <QFile>
#include <QGuiApplication>
#include <QMatrix4x4>
#include <QMouseEvent>
#include <QOffscreenSurface>
#include <QPalette>
#include <QPlatformSurfaceEvent>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWindow>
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
/// Smooth edges, where the card offers it.
constexpr int SAMPLES = 4;

QShader load_shader(const QString& name) {
    QFile f(name);
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

QMatrix4x4 to_qt(const orbit::Mat4& m) {
    QMatrix4x4 q;
    std::copy(m.begin(), m.end(), q.data());  // both column-major
    return q;
}

#if !defined(_WIN32) && !defined(__APPLE__)
/// OpenGL: the window's own depth buffer and multisampling come from its format.
QSurfaceFormat gl_format() {
    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    format.setDepthBufferSize(24);
    format.setStencilBufferSize(8);
    format.setSamples(SAMPLES);
    return format;
}
#endif

}  // namespace

/// The native child window the view draws into. It takes no focus (the keys keep driving the file list) and hands
/// the mouse to the view, so the view's handlers serve both the real window and tests that send events to it.
class ModelSurface : public QWindow {
public:
    explicit ModelSurface(ModelView* view) : view_(view) {
        setFlag(Qt::WindowDoesNotAcceptFocus, true);
#if defined(_WIN32)
        setSurfaceType(QSurface::Direct3DSurface);
#elif defined(__APPLE__)
        setSurfaceType(QSurface::MetalSurface);
#else
        setSurfaceType(QSurface::OpenGLSurface);
        setFormat(gl_format());
#endif
    }
    /// The view is going: no more calls into it.
    void detach() { view_ = nullptr; }

protected:
    void exposeEvent(QExposeEvent*) override {
        if (view_ != nullptr && isExposed()) {
            view_->render_frame();
        }
    }

    bool event(QEvent* e) override {
        switch (e->type()) {
            case QEvent::UpdateRequest:
                if (view_ != nullptr) {
                    view_->render_frame();
                }
                return true;
            case QEvent::PlatformSurface:
                // the swap chain must go before its native surface does (hidden for good, another top-level)
                if (view_ != nullptr && static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType() ==
                                            QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
                    view_->release_swapchain();
                }
                break;
            case QEvent::MouseButtonPress:
            case QEvent::MouseButtonRelease:
            case QEvent::MouseButtonDblClick:
            case QEvent::MouseMove:
            case QEvent::Wheel:
                if (view_ != nullptr) {
                    // the window fills the view from its corner: the same local positions
                    const std::unique_ptr<QEvent> copy(e->clone());
                    QCoreApplication::sendEvent(view_, copy.get());
                    e->setAccepted(copy->isAccepted());
                    return true;
                }
                break;
            default:
                break;
        }
        return QWindow::event(e);
    }

private:
    ModelView* view_;
};

ModelView::ModelView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("preview-model"));
    setFocusPolicy(Qt::NoFocus);  // the keys keep driving the file list
    setCursor(Qt::OpenHandCursor);
    setToolTip(QStringLiteral("Drag to turn, wheel to zoom, right-drag or Shift+drag to pan, double-click to fit"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
}

ModelView::~ModelView() {
    release_rhi();
    if (surface_ != nullptr) {
        surface_->detach();
        surface_ = nullptr;
    }
    delete container_;  // and the window in it, while this view is still whole
    container_ = nullptr;
}

bool ModelView::gpu_failed() {
    return g_gpu_failed.load();
}

void ModelView::set_headless_for_tests(bool on) {
    g_headless.store(on);
    g_gpu_failed.store(false);
}

QWindow* ModelView::surface_window() const {
    return surface_;
}

void ModelView::set_scene(std::shared_ptr<const model3mf::Scene> scene) {
    scene_ = std::move(scene);
    chunks_.clear();
    uploaded_ = false;
    drawn_triangles_ = 0;
    camera_ = orbit::fitted(scene_ ? scene_->radius : 1);
    changed();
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
    if (surface_ != nullptr) {
        surface_->requestUpdate();
    }
    emit view_changed();
}

void ModelView::fail() {
    if (failed_ || g_headless.load()) {
        return;
    }
    failed_ = true;
    g_gpu_failed.store(true);
    // not inside a frame: the preview replaces this view
    QMetaObject::invokeMethod(this, [this] { emit failed(); }, Qt::QueuedConnection);
}

void ModelView::set_drag_cursor(Qt::CursorShape shape) {
    setCursor(shape);
    if (surface_ != nullptr) {
        surface_->setCursor(shape);
    }
}

// ---- the child window and the graphics card ----

void ModelView::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (ensure_surface() && surface_->isExposed()) {
        surface_->requestUpdate();
    }
}

bool ModelView::ensure_surface() {
    if (g_headless.load() || failed_) {
        return false;
    }
    if (surface_ == nullptr) {
        // platforms without real windows (tests: offscreen) have nothing to present into: Direct3D and Metal still
        // make a device there, and a Metal swap chain on a window with no layer crashes
        const QString platform = QGuiApplication::platformName();
        if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal")) {
            fail();
            return false;
        }
        surface_ = new ModelSurface(this);
        surface_->setCursor(Qt::OpenHandCursor);
        container_ = QWidget::createWindowContainer(surface_, this);
        container_->setObjectName(QStringLiteral("preview-model-surface"));
        container_->setFocusPolicy(Qt::NoFocus);
        layout()->addWidget(container_);
    }
    if (!ensure_rhi()) {
        fail();
        return false;
    }
    return true;
}

bool ModelView::ensure_rhi() {
    if (rhi_) {
        return true;
    }
#if defined(_WIN32)
    QRhiD3D11InitParams params;
    rhi_.reset(QRhi::create(QRhi::D3D11, &params));
#elif defined(__APPLE__)
    QRhiMetalInitParams params;
    rhi_.reset(QRhi::create(QRhi::Metal, &params));
#else
    QRhiGles2InitParams params;
    params.format = gl_format();
    fallback_surface_.reset(QRhiGles2InitParams::newFallbackSurface(params.format));
    params.fallbackSurface = fallback_surface_.get();
    params.window = surface_;
    rhi_.reset(QRhi::create(QRhi::OpenGLES2, &params));
#endif
    return rhi_ != nullptr;
}

bool ModelView::resize_swapchain() {
    if (!swapchain_) {
        const QList<int> counts = rhi_->supportedSampleCounts();
        const int samples = counts.contains(SAMPLES) ? SAMPLES : 1;
        swapchain_.reset(rhi_->newSwapChain());
        depth_.reset(rhi_->newRenderBuffer(QRhiRenderBuffer::DepthStencil, QSize(), samples,
                                           QRhiRenderBuffer::UsedWithSwapChainOnly));
        swapchain_->setWindow(surface_);
        swapchain_->setDepthStencil(depth_.get());
        swapchain_->setSampleCount(samples);
        swapchain_->setFlags(QRhiSwapChain::UsedAsTransferSource);  // grab_frame reads it back
        pass_.reset(swapchain_->newCompatibleRenderPassDescriptor());
        swapchain_->setRenderPassDescriptor(pass_.get());
    }
    if (swapchain_->surfacePixelSize().isEmpty()) {
        swapchain_ready_ = false;
        return false;
    }
    swapchain_ready_ = swapchain_->createOrResize();
    return swapchain_ready_;
}

bool ModelView::ensure_pipeline() {
    if (pipeline_) {
        return true;
    }
    if (!uniforms_) {
        uniforms_.reset(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, UNIFORM_BYTES));
        if (!uniforms_->create()) {
            return false;
        }
        bindings_.reset(rhi_->newShaderResourceBindings());
        bindings_->setBindings({QRhiShaderResourceBinding::uniformBuffer(
            0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, uniforms_.get())});
        if (!bindings_->create()) {
            return false;
        }
    }
    const QShader vs = load_shader(QStringLiteral(":/shaders/model.vert.qsb"));
    const QShader fs = load_shader(QStringLiteral(":/shaders/model.frag.qsb"));
    if (!vs.isValid() || !fs.isValid()) {
        return false;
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
    pipeline_->setSampleCount(swapchain_->sampleCount());
    pipeline_->setShaderResourceBindings(bindings_.get());
    pipeline_->setRenderPassDescriptor(pass_.get());
    if (!pipeline_->create()) {
        pipeline_.reset();
        return false;
    }
    return true;
}

void ModelView::release_swapchain() {
    pipeline_.reset();  // made for the swap chain's render pass
    if (swapchain_) {
        swapchain_->destroy();
    }
    pass_.reset();
    depth_.reset();
    swapchain_.reset();
    swapchain_ready_ = false;
}

void ModelView::release_buffers() {
    chunks_.clear();
    uploaded_ = false;
    bindings_.reset();
    uniforms_.reset();
}

void ModelView::release_rhi() {
    release_swapchain();
    release_buffers();
    rhi_.reset();
    fallback_surface_.reset();
}

void ModelView::render_frame(QImage* grab) {
    // a hidden window can still say it is exposed for a moment (Wayland), with its surface already gone
    if (failed_ || surface_ == nullptr || !surface_->isVisible() || !surface_->isExposed() || !rhi_) {
        return;
    }
    if (!swapchain_ready_ || swapchain_->currentPixelSize() != swapchain_->surfacePixelSize()) {
        if (!resize_swapchain()) {
            return;  // no size yet: the next expose draws
        }
    }
    if (!ensure_pipeline()) {
        fail();
        return;
    }
    QRhi::FrameOpResult begun = rhi_->beginFrame(swapchain_.get());
    if (begun == QRhi::FrameOpSwapChainOutOfDate) {
        if (!resize_swapchain()) {
            return;
        }
        begun = rhi_->beginFrame(swapchain_.get());
    }
    if (begun == QRhi::FrameOpDeviceLost) {
        // a reset driver or a removed card: everything again on a new device, at the next frame
        release_rhi();
        if (ensure_rhi()) {
            surface_->requestUpdate();
        } else {
            fail();
        }
        return;
    }
    if (begun != QRhi::FrameOpSuccess) {
        if (begun == QRhi::FrameOpError) {
            fail();
        }
        return;
    }
    QRhiCommandBuffer* cb = swapchain_->currentFrameCommandBuffer();
    QRhiResourceUpdateBatch* updates = rhi_->nextResourceUpdateBatch();

    // the scene goes to the card once (and again after a lost device)
    if (!uploaded_ && scene_) {
        chunks_.clear();
        for (const model3mf::Chunk& c : scene_->chunks) {
            GpuChunk g;
            const auto vbytes = static_cast<quint32>(c.positions.size() * sizeof(float));
            const auto ibytes = static_cast<quint32>(c.indices.size() * sizeof(std::uint32_t));
            g.vertices.reset(rhi_->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, vbytes));
            g.indices.reset(rhi_->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::IndexBuffer, ibytes));
            if (!g.vertices->create() || !g.indices->create()) {
                updates->release();
                rhi_->endFrame(swapchain_.get());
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

    const QSize px = swapchain_->currentPixelSize();
    const double aspect = px.height() > 0 ? static_cast<double>(px.width()) / px.height() : 1;
    const QMatrix4x4 view = to_qt(orbit::view_matrix(camera_, aspect));
    const QMatrix4x4 mvp = rhi_->clipSpaceCorrMatrix() * to_qt(orbit::projection_matrix(camera_, aspect)) * view;
    // the software picture's blue-grey, and a light from the upper left, a little in front
    const float color[4] = {150 / 255.f, 172 / 255.f, 205 / 255.f, 1};
    QVector3D light(-0.45f, 0.55f, 0.70f);
    light.normalize();
    const float light4[4] = {light.x(), light.y(), light.z(), 0};
    updates->updateDynamicBuffer(uniforms_.get(), 0, 64, mvp.constData());
    updates->updateDynamicBuffer(uniforms_.get(), 64, 64, view.constData());
    updates->updateDynamicBuffer(uniforms_.get(), 128, 16, color);
    updates->updateDynamicBuffer(uniforms_.get(), 144, 16, light4);

    const QColor bg = palette().color(QPalette::Base);
    cb->beginPass(swapchain_->currentFrameRenderTarget(), bg, {1.0f, 0}, updates);
    drawn_triangles_ = 0;
    if (uploaded_) {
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
    QRhiReadbackResult readback;
    if (grab != nullptr) {
        QRhiResourceUpdateBatch* after = rhi_->nextResourceUpdateBatch();
        after->readBackTexture(QRhiReadbackDescription(), &readback);  // the swap chain's back buffer
        cb->endPass(after);
    } else {
        cb->endPass();
    }
    rhi_->endFrame(swapchain_.get());
    ++frames_;
    if (grab != nullptr) {
        rhi_->finish();
        const QImage::Format format =
            readback.format == QRhiTexture::BGRA8 ? QImage::Format_ARGB32 : QImage::Format_RGBA8888;
        const QImage wrapped(reinterpret_cast<const uchar*>(readback.data.constData()), readback.pixelSize.width(),
                             readback.pixelSize.height(), format);
        *grab = rhi_->isYUpInFramebuffer() ? wrapped.mirrored(false, true) : wrapped.copy();
    }
}

QImage ModelView::grab_frame() {
    QImage shot;
    render_frame(&shot);
    return shot;
}

// ---- the mouse ----

void ModelView::mousePressEvent(QMouseEvent* event) {
    const bool pan = event->button() == Qt::RightButton || event->button() == Qt::MiddleButton ||
                     (event->button() == Qt::LeftButton && (event->modifiers() & Qt::ShiftModifier));
    if (pan || event->button() == Qt::LeftButton) {
        drag_ = pan ? Drag::Pan : Drag::Turn;
        last_ = event->position();
        set_drag_cursor(pan ? Qt::SizeAllCursor : Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void ModelView::mouseMoveEvent(QMouseEvent* event) {
    if (drag_ == Drag::None) {
        QWidget::mouseMoveEvent(event);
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
        set_drag_cursor(Qt::OpenHandCursor);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void ModelView::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        reset_view();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void ModelView::wheelEvent(QWheelEvent* event) {
    const int dy = event->angleDelta().y();
    if (dy == 0) {
        QWidget::wheelEvent(event);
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
