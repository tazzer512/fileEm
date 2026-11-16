#include "core/autosave.h"

#include <memory>

namespace fileem {

void Autosave::start() {
    ticker_.start(kInterval, [this] { tick_write_ = save_in_background(); });
}

void Autosave::stop() {
    ticker_.stop();
}

std::future<void> Autosave::save_in_background() {
    collect_();
    return session_.save_in_background();
}

void Autosave::wait_for_tick_write() {
    if (tick_write_.valid()) {
        tick_write_.wait();
    }
}

void Autosave::save_now() {
    collect_();
    session_.save();
}

void Autosave::save_on_shutdown(Dispatcher& ui, std::chrono::milliseconds wait) {
    if (ui.is_ui_thread()) {
        collect_();
    } else {
        // The task may run after we gave up waiting: it owns what it needs.
        auto done = std::make_shared<std::promise<void>>();
        auto finished = done->get_future();
        ui.post([collect = collect_, done] {
            collect();
            done->set_value();
        });
        finished.wait_for(wait);  // the UI is gone or stuck: write what the last collection gathered
    }
    session_.save();
}

}  // namespace fileem
