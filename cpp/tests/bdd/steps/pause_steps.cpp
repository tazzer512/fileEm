// Steps of spec/features/operations/pause_and_cancel.feature: operations run on their own thread
// (Jobs::operation); hooks in the progress listener pause or hold the worker at an exact point.
#include <chrono>

#include "core/fs_util.h"
#include "ops_state.h"

namespace {

namespace fs = std::filesystem;
using namespace fileem;
using namespace fileem::bdd;
using namespace std::chrono_literals;

void prepare_copy(World& w, const std::vector<fs::path>& sources) {
    fs::create_directories(w.path("dst"));
    prepare(w, ops::Kind::Copy, sources, w.path("dst"), nullptr);
}

std::vector<fs::path> make_files(World& w, const std::vector<std::string>& names) {
    std::vector<fs::path> out;
    for (const auto& n : names) {
        write_all(w.path("src") / fs_util::from_utf8(n), n);
        out.push_back(w.path("src") / fs_util::from_utf8(n));
    }
    return out;
}

void wait_paused(World& w) {
    const ops::Handle h = ops_state(w).handle;
    expect(wait_until_true([&] { return h.is_waiting_while_paused(); }), "the operation never waited at a pause point");
}

const Step paused_before("a copy of {int} files that is paused before it starts", [](World& w, const StepArgs& a) {
    std::vector<std::string> names;
    for (long i = 1; i <= a.integer(0); ++i) {
        names.push_back(std::to_string(i) + ".txt");
    }
    prepare_copy(w, make_files(w, names));
    ops_state(w).handle.pause();
});

const Step it_runs("it runs", [](World& w, const StepArgs&) { start_prepared(w); });

const Step waiting_nothing_copied("it is waiting while paused and has copied nothing", [](World& w, const StepArgs&) {
    wait_paused(w);
    expect(ops_state(w).handle.is_paused(), "the operation is not paused");
    expect(fs::is_empty(w.path("dst")), "the target holds " + names_in(w.path("dst")));
});

const Step resume("I resume it", [](World& w, const StepArgs&) { ops_state(w).handle.resume(); });

const Step finishes_all("it finishes and all {int} files are copied", [](World& w, const StepArgs& a) {
    const ops::Handle h = ops_state(w).handle;
    expect(h.await_stopped(10s), "the operation did not finish");
    expect(h.state() == ops::State::Succeeded, "the operation did not succeed");
    expect(regular_files_below(w.path("dst")) == static_cast<std::size_t>(a.integer(0)),
           "the target holds " + names_in(w.path("dst")));
});

const Step copy_of_names("a copy of {string}",
                         [](World& w, const StepArgs& a) { prepare_copy(w, make_files(w, split_list(a.str(0)))); });

const Step pause_after("I pause it right after {string} is copied", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    ops::Handle h = s.handle;
    const fs::path copied = w.path("dst") / fs_util::from_utf8(a.str(0));
    s.hook = [h, copied, done = false](const ops::Progress& p) mutable {
        if (!done && p.items_done >= 1 && fs::exists(copied)) {
            done = true;
            h.pause();  // the worker's next checkpoint waits
        }
    };
    start_prepared(w);
});

const Step not_copied_while_paused("{string} is not copied while it is paused", [](World& w, const StepArgs& a) {
    wait_paused(w);
    expect(!fs::exists(w.path("dst") / fs_util::from_utf8(a.str(0))), "\"" + a.str(0) + "\" was copied");
});

const Step both_copied("{string} and {string} are copied", [](World& w, const StepArgs& a) {
    const ops::Handle h = ops_state(w).handle;
    expect(h.await_stopped(10s), "the operation did not finish");
    for (const auto& name : {a.str(0), a.str(1)}) {
        expect(fs::exists(w.path("dst") / fs_util::from_utf8(name)), "\"" + name + "\" was not copied");
    }
});

const Step big_paused("a copy of a {int} MB file paused halfway", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    write_all(w.path("src/big.bin"), std::string(static_cast<std::size_t>(a.integer(0)) << 20, 'b'));
    prepare_copy(w, {w.path("src/big.bin")});
    ops::Handle h = s.handle;
    s.hook = [h, done = false](const ops::Progress& p) mutable {
        if (!done && p.bytes_done > 0) {
            done = true;
            h.pause();  // after the first 16 MB chunk
        }
    };
    start_prepared(w);
    wait_paused(w);
});

const Step cancel_it("I cancel it", [](World& w, const StepArgs&) { ops_state(w).handle.cancel(); });

const Step is_cancelled("it is cancelled", [](World& w, const StepArgs&) {
    const ops::Handle h = ops_state(w).handle;
    expect(h.await_stopped(10s), "the operation did not stop");
    expect(h.state() == ops::State::Cancelled, "the operation was not cancelled");
});

const Step target_missing("the target file does not exist", [](World& w, const StepArgs&) {
    expect(!fs::exists(w.path("dst/big.bin")), "the target file exists");
});

const Step big_running("a copy of a {int} MB file that is running", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    write_all(w.path("src/big.bin"), std::string(static_cast<std::size_t>(a.integer(0)) << 20, 'b'));
    prepare_copy(w, {w.path("src/big.bin")});
    s.gate = std::make_shared<Gate>();
    auto gate = s.gate;
    // hold the worker inside the copy (after its first chunk) until the step lets go
    s.hook = [gate](const ops::Progress& p) {
        if (p.bytes_done > 0) {
            std::unique_lock lock(gate->mutex);
            gate->reached = true;
            gate->cv.notify_all();
            gate->cv.wait(lock, [&] { return gate->released; });
        }
    };
    start_prepared(w);
    expect(wait_until_true([gate] {
               const std::lock_guard lock(gate->mutex);
               return gate->reached;
           }),
           "the copy never got going");
});

const Step cancel_and_wait("I cancel it and wait until it stopped", [](World& w, const StepArgs&) {
    OpsState& s = ops_state(w);
    s.handle.cancel();
    if (s.gate) {
        s.gate->release();
    }
    expect(s.handle.await_stopped(10s), "the operation did not stop");
    s.temp_files_after_stop = temp_files_below(w.tmp());
});

const Step no_temp_at_return("no \".fileem-*.part\" file is left at the moment the wait returns",
                             [](World& w, const StepArgs&) {
                                 const auto& left = ops_state(w).temp_files_after_stop;
                                 expect(left.empty(), "temp files left: " + describe(left));
                             });

const Step not_started("a copy that has not started",
                       [](World& w, const StepArgs&) { prepare_copy(w, make_files(w, {"a.txt"})); });

const Step returns_at_once("waiting until it stopped returns at once", [](World& w, const StepArgs&) {
    expect(ops_state(w).handle.await_stopped(100ms), "the wait did not return");
});

}  // namespace
