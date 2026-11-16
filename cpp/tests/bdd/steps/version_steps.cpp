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
    [](fileem::bdd::World&, const fileem::bdd::StepArgs&) {
        const std::filesystem::path root = FILEEM_REPO_ROOT;
        const std::string ours(fileem::app_info::version());
        const std::string pom =
            first_group(read_file(root / "pom.xml"), "<app.version>([^<]+)</app.version>", "app.version in pom.xml");
        const std::string cargo =
            first_group(read_file(root / "Cargo.toml"), "\nversion = \"([^\"]+)\"", "version in Cargo.toml");
        if (ours != pom) {
            throw std::runtime_error("C++ version \"" + ours + "\" != pom.xml app.version \"" + pom + "\"");
        }
        if (ours != cargo) {
            throw std::runtime_error("C++ version \"" + ours + "\" != Cargo.toml version \"" + cargo + "\"");
        }
    });

}  // namespace
