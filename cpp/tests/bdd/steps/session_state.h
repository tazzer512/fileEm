#pragma once
// The per-scenario session, bookmarks and search history shared by the steps of
// core/session.feature and core/bookmarks_and_history.feature.
#include <condition_variable>
#include <filesystem>
#include <future>
#include <memory>
#include <mutex>

#include "core/bookmarks.h"
#include "core/search_history.h"
#include "core/session.h"
#include "world.h"

namespace fileem::bdd {

/// A latch the writer thread waits on (a held background save).
struct HeldWrite {
    std::mutex mutex;
    std::condition_variable cv;
    bool reached = false;
    bool released = false;

    void release() {
        {
            const std::lock_guard lock(mutex);
            released = true;
        }
        cv.notify_all();
    }
};

struct SessionWorld {
    std::filesystem::path file;  // empty until chosen: <tmp>/sess/session.properties
    std::unique_ptr<Session> session;
    std::unique_ptr<Bookmarks> bookmarks;
    std::unique_ptr<SearchHistory> history;
    std::future<void> pending;  // the last background save
    std::shared_ptr<HeldWrite> held;

    ~SessionWorld() {
        if (held) {
            held->release();  // never leave the writer thread blocked when a step failed
        }
    }

    std::filesystem::path session_file(World& w) {
        if (file.empty()) {
            file = w.path("sess/session.properties");
        }
        return file;
    }
    Session& get_session(World& w) {
        if (!session) {
            session = Session::load(session_file(w));
        }
        return *session;
    }
    /// Starts over from the file on disk (a restart of the app).
    void reload(World& w) {
        wait_pending();
        history.reset();
        bookmarks.reset();
        session = Session::load(session_file(w));
    }
    Bookmarks& get_bookmarks(World& w) {
        if (!bookmarks) {
            bookmarks = std::make_unique<Bookmarks>(get_session(w));
        }
        return *bookmarks;
    }
    SearchHistory& get_history(World& w) {
        if (!history) {
            history = std::make_unique<SearchHistory>(get_session(w));
        }
        return *history;
    }
    void wait_pending() {
        if (pending.valid()) {
            pending.wait();
        }
    }
};

}  // namespace fileem::bdd
