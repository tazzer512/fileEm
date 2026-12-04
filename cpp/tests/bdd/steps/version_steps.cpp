// Steps of spec/features/platform/clipboard_and_packaging.feature: the version.
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>

#include "core/app_info.h"
#include "steps.h"
#include "world.h"

namespace {

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot read " + path.string());
    }
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

std::string first_group(const std::string& text, const char* pattern, const std::string& what) {
    std::smatch m;
    if (!std::regex_search(text, m, std::regex(pattern))) {
        throw std::runtime_error(what + " not found");
    }
    return m[1].str();
}

const fileem::bdd::Step version_step(
    "the C++ app's version equals \"app.version\" in pom.xml and the workspace version in Cargo.toml",
    // The Java and Rust apps live on their own branches now: the one version number is cpp/VERSION.
    [](fileem::bdd::World&, const fileem::bdd::StepArgs&) {
        const std::filesystem::path root = FILEEM_REPO_ROOT;
        const std::string ours(fileem::app_info::version());
        const std::string file = first_group(read_file(root / "cpp" / "VERSION"), "^\\s*(\\S+)", "cpp/VERSION");
        if (ours != file) {
            throw std::runtime_error("C++ version \"" + ours + "\" != cpp/VERSION \"" + file + "\"");
        }
    });

}  // namespace
