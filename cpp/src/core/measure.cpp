#include "core/measure.h"

#include <chrono>

#include "core/fs_util.h"

namespace fileem::measure {

namespace fs = std::filesystem;

Totals totals(const std::vector<fs::path>& paths, std::stop_token stop,
              const std::function<void(const Totals&)>& report) {
    Totals t;
    auto last = std::chrono::steady_clock::now();
    for (const fs::path& root : paths) {
        std::vector<fs::path> stack{root};
        while (!stack.empty()) {
            if (stop.stop_requested()) {
                return t;
            }
            const fs::path p = std::move(stack.back());
            stack.pop_back();
            std::error_code ec;
            const fs::file_status st = fs::symlink_status(p, ec);
            if (ec || st.type() == fs::file_type::not_found) {
                continue;
            }
            if (st.type() != fs::file_type::directory) {
                ++t.files;
                if (st.type() == fs::file_type::regular) {
                    const auto size = fs::file_size(p, ec);
                    if (!ec) {
                        t.bytes += size;
                    }
                }
            } else {
                if (p != root || paths.size() > 1) {
                    ++t.folders;
                }
                if (!fs_util::is_junction(p)) {
                    for (fs::directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end;
                         !ec && it != end; it.increment(ec)) {
                        stack.push_back(it->path());
                    }
                }
            }
            if (report && std::chrono::steady_clock::now() - last >= kReportEvery) {
                last = std::chrono::steady_clock::now();
                report(t);
            }
        }
    }
    return t;
}

}  // namespace fileem::measure
