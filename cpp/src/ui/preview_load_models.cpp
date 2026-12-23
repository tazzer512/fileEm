// Loading 3D models for the preview: 3MF, STL and OBJ.
#include "ui/preview_load.h"

#include <cerrno>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "core/docx.h"
#include "core/file_types.h"
#include "core/formats.h"
#include "core/iwork.h"
#include "core/mesh_files.h"
#include "core/model3mf.h"
#include "core/outlook_msg.h"
#include "core/preview_lines.h"
#include "core/preview_zoom.h"
#include "core/syntax.h"
#include "core/text.h"
#include "img/info.h"
#include "ops/archive_formats.h"
#include "ops/zip_entries.h"
#include "ui/dialogs.h"

namespace fileem::ui::preview_load {

namespace fs = std::filesystem;
namespace pv = fileem::preview_view;

namespace {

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

}  // namespace

void load_model(const Request& r, const std::stop_token& stop, Loaded& out) {
    const std::string extension = r.entry.extension();
    if (mesh_files::is_stl(extension) || mesh_files::is_obj(extension)) {
        load_mesh_file(r.entry.path(), extension, r.gpu, stop, out);
    } else {
        load_model3d(r.entry.path(), r.gpu, stop, out);
    }
}

}  // namespace fileem::ui::preview_load
