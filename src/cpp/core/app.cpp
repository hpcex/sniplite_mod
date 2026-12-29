//
// app.cpp
//
// Application state and discrete actions. Continuous input stays on the
// capture session's direct path.
//

#include "core/app.hpp"

#include "core/ini.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace snip::app {

namespace {

void refresh_config_path(CoreState* state) noexcept {
    if (state->platform.config_path) {
        const size_t len = state->platform.config_path(
            state->platform.context,
            state->prefs.config_path,
            sizeof(state->prefs.config_path));
        state->prefs.config_path[len < sizeof(state->prefs.config_path) ? len : 0] = '\0';
    }
}

void load_config_file(const Platform* plat, config::Config* cfg) noexcept {
    Document doc{};
    if (!doc.read(plat)) return;
    if (doc.size != 0) ini::parse(cfg, doc.bytes());
}

void run(CoreState* state, actions::Action action, bool from_hotkey) {
    if (!features::ocr && (action == SNIP_ACTION_OCR_SHOW || action == SNIP_ACTION_OCR_COPY)) return;
    if (!features::record && (action == SNIP_ACTION_RECORD_SCREEN || action == SNIP_ACTION_RECORD_GIF)) return;
    if ((action == SNIP_ACTION_RECORD_SCREEN || action == SNIP_ACTION_RECORD_GIF) && !platform_can_record(&state->platform)) return;

    events::Event ev{};
    ev.kind = static_cast<uint32_t>(events::Kind::action);
    ev.detail = static_cast<uint32_t>(action);
    state->session.stream.push(ev);

    switch (action) {
        case SNIP_ACTION_CAPTURE:
            (void)state->session.begin(capture::Intent::edit);
            break;
        case SNIP_ACTION_QUICK_CAPTURE:
            state->session.quick_capture();
            break;
        case SNIP_ACTION_COLOR_PICK:
            (void)state->session.begin(capture::Intent::picker);
            break;
        case SNIP_ACTION_OCR_SHOW:
            (void)state->session.begin(capture::Intent::ocr_show);
            break;
        case SNIP_ACTION_OCR_COPY:
            (void)state->session.begin(capture::Intent::ocr_copy);
            break;
        case SNIP_ACTION_LONG_CAPTURE:
            (void)state->session.begin(capture::Intent::long_shot);
            break;
        case SNIP_ACTION_COPY_SELECTION:
            (void)state->session.begin(capture::Intent::copy);
            break;
        case SNIP_ACTION_RECORD_SCREEN:
            (void)state->session.begin(capture::Intent::record);
            break;
        case SNIP_ACTION_RECORD_GIF:
            (void)state->session.begin(capture::Intent::gif);
            break;
        case SNIP_ACTION_TOGGLE_PINS:
            state->session.toggle_pins();
            break;
        case SNIP_ACTION_OPEN_SETTINGS:
            if (state->platform.settings_show) state->platform.settings_show(state->platform.context);
            break;
        case SNIP_ACTION_QUIT:
            state->session.cancel();
            if (state->platform.request_quit) state->platform.request_quit(state->platform.context);
            break;
        case SNIP_ACTION_PIN_CLIPBOARD:
            if (state->platform.pin_clipboard) state->platform.pin_clipboard(state->platform.context, !from_hotkey);
            break;
        case SNIP_ACTION_SIZE_CAPTURE:
            state->session.begin_sized();
            break;
        case SNIP_ACTION_RESTORE_PIN:
            (void)state->session.recall(HistoryCommand::restore);
            break;
        case SNIP_ACTION_CLOSE_PINS:
            if (state->platform.pin_close_all) state->platform.pin_close_all(state->platform.context);
            break;
        case SNIP_ACTION_SAVE_SCREEN:
        case SNIP_ACTION_SAVE_WINDOW:
            if (state->platform.quick_save) state->platform.quick_save(action == SNIP_ACTION_SAVE_WINDOW);
            break;
    }
}

} // namespace

bool valid(const char* utf8, size_t size) noexcept {
    if (!utf8 && size != 0) return false;
    return size <= max_ini && ini::valid(std::string_view(utf8, size));
}

bool Document::read(const Platform* plat) noexcept {
    deinit();
    if (!plat || !plat->config_path || !plat->config_read) return false;
    const size_t len = plat->config_path(plat->context, path, sizeof(path) - 1);
    if (len == 0 || len >= sizeof(path)) return false;
    path[len] = '\0';
    size_t n = 0;
    char* bytes_ptr = plat->config_read(path, &n);
    if (!bytes_ptr) return false;
    if (!valid(bytes_ptr, n)) {
        std::free(bytes_ptr);
        return false;
    }
    data = bytes_ptr;
    size = n;
    return true;
}

void CoreState::store() noexcept {
    if (save_config_file(this)) baseline = cfg;
}

bool save_config_file(CoreState* state) noexcept {
    if (!state || !state->platform.config_replace) return false;
    Document doc{};
    if (!doc.read(&state->platform)) return false;
    const size_t cap = std::min(max_ini, doc.size + 16384);
    std::vector<char> temp;
    try {
        temp.resize(cap);
    } catch (...) {
        return false;
    }
    const auto merged = ini::merge(&state->cfg, &state->baseline, doc.bytes(), temp.data(), temp.size());
    if (!merged) return false;
    if (doc.bytes() == *merged) return true;
    if (!state->platform.config_replace(doc.path, merged->data(), merged->size())) return false;
    // The first edit can move an imported preview to the regular INI.
    refresh_config_path(state);
    return true;
}

void load_settings(CoreState* state, bool reload) noexcept {
    config::Config cfg{};
    if (reload) {
        cfg.system_language = state->cfg.system_language;
        cfg.system_dark = state->cfg.system_dark;
        std::memcpy(cfg.pictures, state->cfg.pictures, sizeof(cfg.pictures));
    }
    load_config_file(&state->platform, &cfg);
    if (reload) {
        // A different INI may contain an obsolete login setting. Only
        // explicit changes in Preferences should modify the OS login item.
        cfg.autostart = state->cfg.autostart;
        for (auto& slot : state->session.temporary) slot.fill(0);
    }
    state->cfg = cfg;
    state->baseline = cfg;
    refresh_config_path(state);
}

void dispatch(CoreState* state, actions::Action action) {
    run(state, action, false);
}

void hotkey(CoreState* state, uint32_t slot) {
    if (!actions::global_available(slot) || state->session.is_active()) return;
    events::Event ev{};
    ev.kind = static_cast<uint32_t>(events::Kind::hotkey);
    ev.detail = slot;
    state->session.stream.push(ev);

    const auto binding = static_cast<config::HotkeySlot>(slot);
    // Only an explicit global shortcut toggles recording. Menu actions still start it.
    if (binding == config::HotkeySlot::record) {
        if (state->platform.record_state && state->platform.record_state() > 0) {
            if (state->platform.record_command) state->platform.record_command(true);
            return;
        }
    }
    run(state, actions::command_for_slot(binding), true);
}

} // namespace snip::app
