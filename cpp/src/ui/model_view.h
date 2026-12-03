#pragma once
// The preview's interactive 3D view of a 3MF model (C++ only): drawn on the graphics card through Qt's RHI
// (Direct3D 11 on Windows, Metal on macOS, OpenGL on Linux). Drag to turn, wheel to zoom towards the cursor,
// right / middle drag (or Shift + drag) to pan, double-click to see it whole again. The camera is
// core/orbit_camera; the geometry is model3mf::Scene, baked off the UI thread. When the graphics card can't be
// used (no driver, a buffer it refuses) the view says so through failed() and the preview falls back to the
// shaded picture; gpu_failed() then stays true for the session.
//
// It draws into a native child window of its own (a QWindow in a window container), never as a QRhiWidget: a
// QRhiWidget turns its whole top-level window into one composited through the graphics card, and Qt does that to
// a window already shown by destroying and recreating it (the main window vanished and came back when a model was
// picked with the preview docked). Only this child window touches the graphics card.

#include <QImage>
#include <QPoint>
#include <QWidget>
#include <memory>
#include <vector>

#include "core/model3mf.h"
#include "core/orbit_camera.h"

class QRhi;
class QRhiBuffer;
class QRhiGraphicsPipeline;
class QRhiRenderBuffer;
class QRhiRenderPassDescriptor;
class QRhiShaderResourceBindings;
class QRhiSwapChain;
class QOffscreenSurface;

namespace fileem::ui {

class ModelSurface;

class ModelView : public QWidget {
    Q_OBJECT

public:
    explicit ModelView(QWidget* parent = nullptr);
    ~ModelView() override;

    /// Shows `scene` from the starting view; null shows nothing.
    void set_scene(std::shared_ptr<const model3mf::Scene> scene);
    /// Drops the scene and its buffers on the graphics card.
    void clear();
    bool has_scene() const { return scene_ != nullptr; }

    const orbit::Camera& camera() const { return camera_; }
    /// The whole model from the starting view again.
    void reset_view();
    /// Zooms around the middle of the view.
    void zoom_by(double factor);
    /// Turns the model about the vertical axis (positive: to the right).
    void turn(double degrees);
    /// Tilts it (positive: its top comes towards the viewer).
    void tilt(double degrees);
    /// Moves the view by a part of its width and height (positive: the model goes right and down).
    void pan_by(double x_part, double y_part);
    /// One of the standard views, the whole model in sight.
    void look_from(orbit::View view);

    /// Whether drawing on the graphics card failed in this process (the preview then draws pictures instead).
    static bool gpu_failed();
    /// Tests on the offscreen platform, which has no QRhi at all (not even the Null API): views stay up without
    /// drawing instead of failing, so the mouse and the buttons can be tested. Off again forgets earlier failures.
    static void set_headless_for_tests(bool on);
    /// The triangles of the shown scene (0: none).
    std::size_t scene_triangles() const { return scene_ ? scene_->triangles : 0; }
    /// How many frames were drawn and how many triangles the last one had (a real graphics card only).
    int frames() const { return frames_; }
    std::size_t drawn_triangles() const { return drawn_triangles_; }
    /// Draws a frame now and reads it back from the card (a real graphics card only; null when it can't).
    QImage grab_frame();
    /// The native window it draws into (null before it is first shown, and always in headless tests).
    QWindow* surface_window() const;

signals:
    /// The graphics card can't draw the model (gpu_failed() is now true).
    void failed();
    /// The camera moved (a drag, the wheel, a button).
    void view_changed();

protected:
    void showEvent(QShowEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    friend class ModelSurface;
    struct GpuChunk {
        std::unique_ptr<QRhiBuffer> vertices;
        std::unique_ptr<QRhiBuffer> indices;
        quint32 index_count = 0;
    };
    /// Makes the child window and the QRhi (once); false when the card can't be used (then failed()).
    bool ensure_surface();
    bool ensure_rhi();
    bool ensure_pipeline();
    /// Draws one frame into the child window when it is exposed; `grab` reads it back.
    void render_frame(QImage* grab = nullptr);
    /// The swap chain fits the window again (a resize, a new frame after it went out of date).
    bool resize_swapchain();
    /// The window's native surface goes (hidden for good, moved to another top-level): its swap chain goes first.
    void release_swapchain();
    /// Everything on the card, the QRhi too (a lost device, the end).
    void release_rhi();
    void release_buffers();
    void fail();
    void changed();
    void set_drag_cursor(Qt::CursorShape shape);

    std::shared_ptr<const model3mf::Scene> scene_;
    orbit::Camera camera_;
    ModelSurface* surface_ = nullptr;  // owned by its window container, a child of this widget
    QWidget* container_ = nullptr;
    std::unique_ptr<QOffscreenSurface> fallback_surface_;  // OpenGL: the QRhi's context needs one
    std::unique_ptr<QRhi> rhi_;
    std::unique_ptr<QRhiSwapChain> swapchain_;
    std::unique_ptr<QRhiRenderBuffer> depth_;
    std::unique_ptr<QRhiRenderPassDescriptor> pass_;
    std::unique_ptr<QRhiBuffer> uniforms_;
    std::unique_ptr<QRhiShaderResourceBindings> bindings_;
    std::unique_ptr<QRhiGraphicsPipeline> pipeline_;
    std::vector<GpuChunk> chunks_;
    bool swapchain_ready_ = false;
    bool uploaded_ = false;  // the scene's chunks are on the card
    bool failed_ = false;
    int frames_ = 0;
    std::size_t drawn_triangles_ = 0;

    enum class Drag { None, Turn, Pan };
    Drag drag_ = Drag::None;
    QPointF last_;
};

}  // namespace fileem::ui
