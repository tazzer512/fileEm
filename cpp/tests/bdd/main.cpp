// fileem_bdd: runs the Gherkin features in spec/features against the app.
//   --features <dir>          the feature folder (required)
//   --milestone <n>           highest finished milestone (default 0)
//   --select finished|open|all
//   --report-only             always exit 0 for scenario results (parse errors still fail)
//   --feature <text>          only features whose path or name contains <text>
//   --scenario <text>         only scenarios whose name contains <text>
//   -v                        one line per scenario
#include <QApplication>

#include "platform/recent_system.h"
#include "ui/audio_view.h"
#include <cstdlib>
#include <iostream>
#include <string>

#include "runner.h"

int main(int argc, char* argv[]) {
    using fileem::bdd::Options;
    using fileem::bdd::Select;
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "missing value for " << a << "\n";
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--features") {
            options.features = value();
        } else if (a == "--milestone") {
            options.milestone = std::stoi(value());
        } else if (a == "--select") {
            const std::string v = value();
            options.select = v == "finished" ? Select::Finished : v == "open" ? Select::Open : Select::All;
        } else if (a == "--report-only") {
            options.report_only = true;
        } else if (a == "--feature") {
            options.feature_filter = value();
        } else if (a == "--scenario") {
            options.scenario_filter = value();
        } else if (a == "-v") {
            options.verbose = true;
        } else if (a == "--trace") {
            options.trace = true;
        } else {
            std::cerr << "unknown option " << a << "\n";
            return 2;
        }
    }
    if (!qEnvironmentVariableIsEmpty("FILEEM_BDD_TRACE")) {
        options.trace = true;  // CI turns it on where a scenario may crash the runner
    }
    if (options.features.empty()) {
        std::cerr << "usage: fileem_bdd --features <dir> [--milestone n] [--select finished|open|all] "
                     "[--report-only] [--feature text] [--scenario text] [-v]\n";
        return 2;
    }

    // @ui scenarios run headless unless a platform is chosen explicitly.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QApplication app(argc, argv);
    // the tree's Recent files (C++ only) never read the user's real desktop list
    fileem::platform::recent_system::set_reader_for_tests([] { return std::vector<fileem::RecentEntry>{}; });
    // the preview's music player makes no sound and needs no sound device (C++ only)
    fileem::ui::AudioView::set_silent_for_tests(true);
    return fileem::bdd::run(options);
}
