#pragma once
// The preview's interactive 3D view of a 3MF model (C++ only): drawn on the graphics card through Qt's RHI
// (Direct3D 11 on Windows, Metal on macOS, OpenGL on Linux) in a QRhiWidget. Drag to turn, wheel to zoom towards
// the cursor, right / middle drag (or Shift + drag) to pan, double-click to see it whole again. The camera is
// core/orbit_camera; the geometry is model3mf::Scene, baked off the UI thread. When the graphics card can't be
// used (no driver, a buffer it refuses) the view says so through failed() and the preview falls back to the
// shaded picture; gpu_failed() then stays true for the session.

#include <QPoint>
#include <QRhiWidget>
#include <memory>
#include <vector>

#include "core/model3mf.h"
#include "core/orbit_camera.h"

class QRhi;
class QRhiBuffer;
class QRhiGraphicsPipeline;
class QRhiShaderResourceBindings;

namespace fileem::ui {

class ModelView : public QRhiWidget {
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

signals:
    /// The graphics card can't draw the model (gpu_failed() is now true).
    void failed();
    /// The camera moved (a drag, the wheel, a button).
    void view_changed();

protected:
    void initialize(QRhiCommandBuffer* cb) override;
    void render(QRhiCommandBuffer* cb) override;
    void releaseResources() override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    struct GpuChunk {
        std::unique_ptr<QRhiBuffer> vertices;
        std::unique_ptr<QRhiBuffer> indices;
        quint32 index_count = 0;
    };
    void release_gpu();
    void fail();
    void changed();

    std::shared_ptr<const model3mf::Scene> scene_;
    orbit::Camera camera_;
    QRhi* rhi_ = nullptr;
    std::unique_ptr<QRhiBuffer> uniforms_;
    std::unique_ptr<QRhiShaderResourceBindings> bindings_;
    std::unique_ptr<QRhiGraphicsPipeline> pipeline_;
    std::vector<GpuChunk> chunks_;
    bool uploaded_ = false;  // the scene's chunks are on the card
    bool failed_ = false;
    int frames_ = 0;
    std::size_t drawn_triangles_ = 0;

    enum class Drag { None, Turn, Pan };
    Drag drag_ = Drag::None;
    QPointF last_;
};

}  // namespace fileem::ui
