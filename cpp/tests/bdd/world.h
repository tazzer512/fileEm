#pragma once
// The per-scenario world: a fresh temp folder, a temp config folder, FILEEM_NO_LAUNCH, and (for
// @ui scenarios) the app started through the driver. Step definitions talk only to this.

#include <filesystem>
#include <map>
#include <memory>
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
    /// `<tmp>/.session`: FILEEM_CONFIG_DIR; the session file is `<config>/session.properties`.
    const std::filesystem::path& config_dir() const { return config_; }
    /// Resolves a step's relative path against `<tmp>` ('/' separates parts on every platform).
    std::filesystem::path path(const std::string& relative) const;

    /// The app driver; the first call starts the main window (offscreen when no platform is set).
    Driver& app();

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
    std::filesystem::path tmp_;
    std::filesystem::path config_;
    std::unique_ptr<Driver> driver_;
    std::map<std::type_index, std::shared_ptr<void>> state_;
};

/// A scenario that cannot run here (e.g. the OS refuses symlinks): thrown from a step, reported
/// as skipped with the message, not failed.
struct SkipScenario {
    std::string reason;
};

}  // namespace fileem::bdd
