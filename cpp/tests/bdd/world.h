#pragma once
// The per-scenario world: a fresh temp folder, a temp config folder, FILEEM_NO_LAUNCH, and (for
// @ui scenarios) the app started through the driver. Step definitions talk only to this.

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <typeindex>

namespace fileem::bdd {

class Driver;

class World {
public:
    World();
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    /// `<tmp>`: a new empty folder for this scenario.
    const std::filesystem::path& tmp() const { return tmp_; }
    /// FILEEM_CONFIG_DIR: a folder next to `<tmp>` (`<tmp>-config`, so `<tmp>` holds only what a scenario puts in it);
    /// the session file is `<config>/session.properties`.
    const std::filesystem::path& config_dir() const { return config_; }
    /// Resolves a step's relative path against `<tmp>` ('/' separates parts on every platform).
    std::filesystem::path path(const std::string& relative) const;

    /// `<config>/home`: HOME (USERPROFILE) of every scenario, so nothing ever reads or lists the user's own home.
    const std::filesystem::path& home() const { return home_; }

    /// The highest @M tag of the scenario running (-1 without one): set by the runner.
    int scenario_milestone() const { return scenario_milestone_; }
    void set_scenario_milestone(int milestone) { scenario_milestone_ = milestone; }

    /// The app driver; the first call starts the main window (offscreen when no platform is set).
    Driver& app();
    /// Whether the app was started by a step already.
    bool app_running() const { return driver_ != nullptr; }

    /// Per-scenario state of a step file: one default-constructed `T` per scenario (not copied, so `T` may own threads
    /// and files), created on first use (e.g. the entry just read, the names just sorted). Gone with the world.
    template <class T>
    T& state() {
        auto& slot = state_[std::type_index(typeid(T))];
        if (!slot) {
            slot = std::make_shared<T>();  // shared_ptr<void>: T need not be copyable (jobs, sessions)
        }
        return *static_cast<T*>(slot.get());
    }

private:
    int scenario_milestone_ = -1;
    std::filesystem::path tmp_;
    std::filesystem::path config_;
    std::filesystem::path home_;
    std::optional<std::string> saved_home_;
    std::optional<std::string> saved_profile_;
    std::unique_ptr<Driver> driver_;
    std::map<std::type_index, std::shared_ptr<void>> state_;
};

/// A scenario that cannot run here (e.g. the OS refuses symlinks): thrown from a step, reported
/// as skipped with the message, not failed.
struct SkipScenario {
    std::string reason;
};

/// A step that stands in for work a later milestone defines: the scenario counts as having an
/// undefined step (pending in the report, failing when its milestone is finished).
struct UndefinedScenario {
    std::string reason;
};

/// Windows hides by attribute, POSIX by a leading dot: on Windows `p` and its parent folders whose names start with a dot
/// get the hidden attribute, so scenarios with ".hidden" names mean the same everywhere. Does nothing elsewhere.
void hide_dot_names(const std::filesystem::path& p);

}  // namespace fileem::bdd
