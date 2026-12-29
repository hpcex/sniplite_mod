//
// main.cpp
//
// C ABI exported entrypoints connecting platform backends to the shared C++20 core.
//

#include "snip_core.h"

#include "automation/draw.hpp"
#include "capture/desktop.hpp"
#include "capture/ocr_table.hpp"
#include "capture/pin.hpp"
#include "capture/rotation.hpp"
#include "capture/session.hpp"
#include "capture/stitcher.hpp"
#include "core/action.hpp"
#include "core/app.hpp"
#include "core/cli.hpp"
#include "core/config.hpp"
#include "core/events.hpp"
#include "core/i18n.hpp"
#include "core/ini.hpp"
#include "core/update.hpp"
#include "editor/annotation.hpp"
#include "features.hpp"
#include "graphics/composite.hpp"
#include "graphics/cpu.hpp"
#include "graphics/draw.hpp"
#include "graphics/hdr.hpp"
#include "graphics/pixel.hpp"
#include "platform_types.hpp"
#include "record/gif.hpp"
#include "record/region.hpp"
#include "record/session.hpp"
#include "record/settings.hpp"
#include "ui/icons.hpp"
#include "ui/preferences.hpp"
#include "ui/views/capture_bar.hpp"
#include "ui/views/preferences.hpp"
#include "ui/views/record_bar.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace {

std::unique_ptr<snip::app::CoreState> g_core_state;

snip_settings_t make_native_settings(const snip::config::Config* cfg, bool has_ocr) noexcept {
    snip_settings_t out{};
    out.show_tray = cfg->show_tray_icon;
    out.autostart = cfg->autostart;
    out.open_capture = cfg->open_capture_on_launch;
    out.yield_fullscreen = cfg->yield_hotkey_fullscreen;
    out.pin_top = cfg->pin_always_on_top;
    out.pin_text = cfg->pin_text_enabled;
    out.rec_border = cfg->rec_border;
    out.rec_cursor = cfg->rec_cursor;
    out.app_prefix = cfg->app_name_prefix;
    out.app_title = cfg->app_title_mode != 0;
    out.ocr_table = cfg->ocr_preserve_table;
    out.capture_gdi = cfg->capture_gdi;
    out.fps = snip::record::RECORD_FPS[cfg->frame_rate_index()];
    out.rec_quality = static_cast<int32_t>(cfg->rec_quality);
    out.rec_kbps = cfg->rec_kbps;
    out.rec_countdown = cfg->rec_countdown;
    out.rec_format = static_cast<int32_t>(cfg->rec_format);
    out.rec_audio = cfg->rec_audio;
    out.detect_mode = static_cast<int32_t>(cfg->detect_mode);
    out.rec_click_fx = cfg->rec_click_fx;
    out.rec_toolbar = cfg->rec_toolbar;
    out.rec_include_toolbar = cfg->rec_toolbar && cfg->rec_include_toolbar;
    out.hdr_output = cfg->hdr_output;
    out.ocr_enabled = snip::features::ocr && cfg->ocr_enabled && has_ocr;
    out.save_jpeg = (cfg->default_format == SNIP_FORMAT_JPEG);
    out.pin_border = cfg->pin_border;
    out.pin_shadow = cfg->pin_shadow;
    out.hotkey_priority = cfg->hotkey_priority;
    return out;
}

bool export_stitch(
    snip::app::CoreState* state,
    const snip::capture::stitcher::Stitcher* st,
    int32_t output_mode,
    int32_t display_index,
    snip_rect_t frame) {
    const auto px = st->result_pixels();
    const int32_t w = static_cast<int32_t>(st->width);
    const int32_t h = static_cast<int32_t>(st->total_rows());
    if (px.empty() || w <= 0 || h <= 0) return false;

    switch (output_mode) {
        case 0:
            if (state->platform.clipboard_write_image) {
                if (!state->platform.clipboard_write_image(state->platform.context, px.data(), w, h, w)) return false;
                if (state->cfg.also_save_on_copy && state->platform.image_save_file) {
                    (void)state->platform.image_save_file(state->platform.context, "", state->cfg.default_format, px.data(), w, h, w);
                }
                return true;
            }
            break;
        case 1:
            if (state->cfg.quick_save_selection) {
                if (!state->platform.image_save_file) return false;
                return state->platform.image_save_file(state->platform.context, "", state->cfg.default_format, px.data(), w, h, w);
            }
            if (state->platform.image_save_dialog) {
                return state->platform.image_save_dialog(state->platform.context, "sniplite-long", px.data(), w, h, w);
            }
            break;
        case 2:
            if (state->platform.pin_create) {
                const int32_t pin_h = std::min(h, snip::rect_height(frame));
                const snip_rect_t r{frame.left, frame.top, frame.left + w, frame.top + pin_h};
                if (!state->platform.pin_create(state->platform.context, display_index, r, px.data(), w, h, w)) return false;
                if (state->cfg.also_save_on_copy && state->platform.image_save_file) {
                    (void)state->platform.image_save_file(state->platform.context, "", state->cfg.default_format, px.data(), w, h, w);
                }
                return true;
            }
            break;
        case 3:
        case 4:
            if (!state->session.has_ocr()) return false;
            return state->session.recognize_output(px.data(), w, h, output_mode == 4, true);
        default:
            break;
    }
    return false;
}

#if SNIP_HAS_OCR
void pin_ocr_result(const char* text, size_t len, bool ok, void*) {
    if (!g_core_state || !ok || len == 0) return;
    if (g_core_state->platform.clipboard_write_text) {
        (void)g_core_state->platform.clipboard_write_text(g_core_state->platform.context, text, len);
    }
}
#endif

#if SNIP_HAS_RECORD
FILE* open_utf8_file(const char* path, const char* mode) noexcept {
    if (!path || !mode) return nullptr;
#ifdef _WIN32
    wchar_t wide[1024];
    size_t out = 0;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(path);
    while (*p != 0) {
        uint32_t cp = 0;
        if (*p < 0x80) {
            cp = *p++;
        } else if ((*p & 0xE0) == 0xC0) {
            if ((p[1] & 0xC0) != 0x80) return nullptr;
            cp = ((*p & 0x1Fu) << 6) | (p[1] & 0x3Fu);
            if (cp < 0x80) return nullptr;
            p += 2;
        } else if ((*p & 0xF0) == 0xE0) {
            if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80) return nullptr;
            cp = ((*p & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return nullptr;
            p += 3;
        } else if ((*p & 0xF8) == 0xF0) {
            if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) return nullptr;
            cp = ((*p & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
            if (cp < 0x10000 || cp > 0x10FFFF) return nullptr;
            p += 4;
        } else {
            return nullptr;
        }
        if (cp <= 0xFFFF) {
            if (out + 1 >= 1024) return nullptr;
            wide[out++] = static_cast<wchar_t>(cp);
        } else {
            if (out + 2 >= 1024) return nullptr;
            cp -= 0x10000;
            wide[out++] = static_cast<wchar_t>(0xD800u + (cp >> 10));
            wide[out++] = static_cast<wchar_t>(0xDC00u + (cp & 0x3FFu));
        }
    }
    wide[out] = 0;

    wchar_t wmode[16];
    size_t m = 0;
    while (mode[m] != '\0' && m + 1 < 16) {
        wmode[m] = static_cast<wchar_t>(static_cast<unsigned char>(mode[m]));
        ++m;
    }
    wmode[m] = 0;
    return _wfopen(wide, wmode);
#else
    return std::fopen(path, mode);
#endif
}
#endif

} // namespace

extern "C" {

// Windows localized string table lookup (declared in win_platform.h).
const char* snip_core_win_label(uint32_t lang, uint32_t id) {
    if (id >= snip::labels::kTotal - snip::labels::kShared) return "";
    return snip::i18n::lookup_cstr(snip::labels::kShared + id, snip::i18n::language(lang));
}

bool snip_core_config_valid(const char* utf8, size_t size) {
    return snip::app::valid(utf8, size);
}

#ifdef _WIN32
bool snip_core_parse_command(int argc, const wchar_t* const* argv, snip_command_t* out) {
    if (argc < 2 || !argv || !out) return false;
    return snip::cli::parse(argc, argv, out);
}
#endif

const char* snip_core_cli_help(void) {
    return snip::cli::help;
}

int snip_core_command_notices(int mode) {
    if (!g_core_state) return -1;
    auto& s = g_core_state->session;
    const auto previous = s.command_notices;
    s.command_notices = (mode < 0) ? std::nullopt : std::optional<bool>(mode != 0);
    return previous.has_value() ? (*previous ? 1 : 0) : -1;
}

bool snip_core_notices_enabled(void) {
    if (!g_core_state) return true;
    return g_core_state->session.notices_enabled();
}

bool snip_core_cli_edit(uint32_t button) {
    if (!g_core_state) return false;
    return snip_core_invoke(g_core_state->session.stream.session, button);
}

bool snip_core_cli_select(snip_rect_t rect) {
    if (!g_core_state) return false;
    return g_core_state->session.begin_region(rect);
}

bool snip_core_cli_draw(const snip_draw_t* d) {
    if (!g_core_state || !d) return false;
    return snip::automation::append(&g_core_state->session, d);
}

uint64_t snip_core_output_serial(void) {
    if (!g_core_state) return 0;
    return g_core_state->session.output_serial;
}

int32_t snip_core_selection_frame(snip_rect_t* frame) {
    if (!g_core_state || !frame) return -1;
    const auto& s = g_core_state->session;
    if (!s.is_active() || snip::rect_is_empty(s.selection)) return -1;
    *frame = s.output_rect();
    return s.output_index();
}

bool snip_core_cli_export(snip_capture_sink_t sink, void* ctx) {
    return snip_core_cli_export_image(sink, ctx, true);
}

bool snip_core_cli_export_image(snip_capture_sink_t sink, void* ctx, bool want_png) {
    if (!g_core_state || !sink) return false;
    auto& s = g_core_state->session;
    if (!s.settled(s.stream.session)) return false;
    auto image = s.build_output_image();
    if (!image) return false;
    const snip_display_t* disp = &s.displays.displays[static_cast<size_t>(s.active_display)];
    std::optional<std::vector<uint8_t>> png;
    if (want_png && s.cfg->hdr_output && s.prepare_hdr(disp)) {
        png = s.encode_hdr(disp);
        if (!png) return false;
    }
    return sink(
        ctx,
        -1,
        snip_rect_t{0, 0, image->width, image->height},
        image->data(),
        png ? png->data() : nullptr,
        png ? png->size() : 0,
        SNIP_CAPTURE_COPY,
        false);
}

bool snip_core_init(const snip_platform_t* platform) {
    if (!platform) return false;
    (void)snip::graphics::cpu::init_dispatch();

    try {
        g_core_state = std::make_unique<snip::app::CoreState>(*platform);
    } catch (...) {
        g_core_state.reset();
        return false;
    }

    auto* state = g_core_state.get();
    snip::app::load_settings(state, false);
    state->prefs.temporary = &state->session.temporary;
    (void)state->session.recall(snip::HistoryCommand::startup);
    return true;
}

size_t snip_core_config_snapshot(char* out, size_t capacity) {
    if (!g_core_state || !out || capacity == 0) return 0;
    auto* state = g_core_state.get();
    if (state->session.is_active()) return 0;
    snip::app::Document doc{};
    if (!doc.read(&state->platform)) return 0;
    const auto text = snip::ini::merge(
        &state->cfg,
        &state->baseline,
        doc.bytes(),
        out,
        std::min(snip::app::max_ini, capacity));
    return text ? text->size() : 0;
}

void snip_core_reload_config(void) {
    if (!g_core_state) return;
    snip::app::load_settings(g_core_state.get(), true);
    (void)g_core_state->session.recall(snip::HistoryCommand::settings);
}

bool snip_core_mcp_enabled(void) {
    if (!g_core_state) return false;
    return snip::features::mcp && g_core_state->cfg.mcp_enabled;
}

int32_t snip_core_history_direction(uint32_t key, uint32_t modifiers) {
    return snip::actions::history_direction(key, modifiers);
}

unsigned snip_core_history_mode(void) {
    if (!g_core_state) return 0u;
    if (!g_core_state->cfg.keep_history) return 0u;
    return g_core_state->cfg.cache_history_on_disk ? 2u : 1u;
}

void snip_core_shutdown(void) {
    if (!g_core_state) return;
    auto* state = g_core_state.get();
    if (state->active_stitcher.has_value()) {
        state->active_stitcher->deinit();
        state->active_stitcher = std::nullopt;
    }
#if SNIP_HAS_RECORD
    if (state->active_gif.has_value()) {
        state->active_gif->deinit();
        state->active_gif = std::nullopt;
    }
#endif
    state->session.cancel();
    (void)state->session.recall(snip::HistoryCommand::shutdown);
    state->session.deinit();
    g_core_state.reset();
}

void snip_core_on_action(snip_action_t action) {
    if (!g_core_state) return;
    snip::app::dispatch(g_core_state.get(), action);
}

bool snip_core_capture_to(bool full, const snip_rect_t* rect, snip_capture_sink_t callback, void* ctx) {
    return snip_core_capture_image(full, rect, callback, ctx, true);
}

bool snip_core_capture_image(bool full, const snip_rect_t* rect, snip_capture_sink_t callback, void* ctx, bool want_png) {
    if (!g_core_state || !callback) return false;
    return g_core_state->session.capture_to(full, rect, callback, ctx, want_png);
}

void snip_core_on_pointer(const snip_pointer_event_t* event) {
    if (!g_core_state || !event) return;
    auto* state = g_core_state.get();
    state->session.on_pointer(event);
    if (!state->session.is_active() && state->cfg.tool_settings_changed(state->baseline.tools())) {
        state->store();
    }
}

void snip_core_pointer_capture_lost(void) {
    if (!g_core_state) return;
    g_core_state->session.interrupt_pointer();
}

void snip_core_on_key(const snip_key_event_t* event) {
    if (!g_core_state || !event) return;
    auto* state = g_core_state.get();
    state->session.on_key(event);
    if (!state->session.is_active() && state->cfg.tool_settings_changed(state->baseline.tools())) {
        state->store();
    }
}

bool snip_core_text_caret(int32_t display, snip_rect_t* caret) {
    if (!g_core_state || !caret) return false;
    const auto& s = g_core_state->session;
    if (display < 0 || display >= s.displays.count) return false;
    const auto c = s.text_caret(s.view ? s.active_display : display);
    if (!c) return false;
    *caret = *c;
    if (s.view) {
        const snip_rect_t b = s.view->screen(display);
        *caret = snip::capture::desktop::move(*caret, -b.left, -b.top);
    }
    return true;
}

void snip_core_paste_text(const char* text_utf8, size_t text_len) {
    if (!g_core_state || !text_utf8) return;
    g_core_state->session.paste_text(std::string_view(text_utf8, text_len));
}

void snip_core_on_text_input(const char* text_utf8, size_t text_len) {
    if (!g_core_state || !text_utf8) return;
    g_core_state->session.on_text_input(std::string_view(text_utf8, text_len));
}

void snip_core_on_pref_changed(uint32_t item_id, bool bool_value, int32_t int_value, const char* text_value) {
    (void)text_value;
    if (!g_core_state) return;
    auto* state = g_core_state.get();
    snip::events::Event ev{};
    ev.kind = static_cast<uint32_t>(snip::events::Kind::preference);
    ev.detail = item_id;
    state->session.stream.push(ev);
    snip::ui::prefs_schema::apply_change(&state->cfg, item_id, bool_value, int_value);
    state->store();

    if (item_id == snip::ui::prefs_schema::PREF_ID_LANGUAGE ||
        item_id == snip::ui::prefs_schema::PREF_ID_THEME) {
        if (state->platform.settings_show) state->platform.settings_show(state->platform.context);
    }
}

const snip_pref_schema_t* snip_core_get_pref_schema(void) {
    if (!g_core_state) return nullptr;
    static snip_pref_schema_t current{};
    current = g_core_state->schema_builder.build(&g_core_state->cfg);
    return &current;
}

void snip_core_tick(double now_ms) {
    (void)now_ms;
    if (!g_core_state) return;
    if (g_core_state->session.intent == snip::capture::Intent::picker) {
        g_core_state->session.refresh_picker();
    }
    g_core_state->session.flush_layers();
}

void snip_core_show_tooltip(void) {
    if (!g_core_state) return;
    g_core_state->session.show_tooltip();
}

bool snip_core_direct_capture(void) {
    if (!g_core_state) return false;
    return g_core_state->session.suppress_first_frame;
}

bool snip_core_requested_selection(snip_rect_t* box) {
    if (!g_core_state || !box) return false;
    if (!g_core_state->session.requested_selection.has_value()) return false;
    *box = *g_core_state->session.requested_selection;
    return true;
}

bool snip_core_capture_excludes(snip_rect_t bounds) {
    if (!g_core_state) return false;
    const auto& s = g_core_state->session;
    return s.capture_target.kind == snip::capture::OverlaySession::CaptureTarget::Kind::region &&
           !s.requires_display(bounds);
}

bool snip_core_capture_requires(snip_rect_t bounds) {
    if (!g_core_state) return false;
    return g_core_state->session.requires_display(bounds);
}

int32_t snip_core_picker_mode(void) {
    if (!g_core_state) return 0;
    if (g_core_state->session.sampling_color) return 3;
    if (g_core_state->session.intent != snip::capture::Intent::picker) return 0;
    return g_core_state->cfg.picker_live ? 2 : 1;
}

snip_cursor_t snip_core_overlay_cursor(int32_t display, int32_t x, int32_t y, int32_t* marker_width) {
    if (!g_core_state) return SNIP_CURSOR_ARROW;
    const auto& s = g_core_state->session;
    if (display < 0 || display >= s.displays.count) return SNIP_CURSOR_ARROW;
    const snip_point_t pt{x, y};
    const snip_cursor_t kind = s.view
        ? s.cursor_at(s.active_display, s.view->point(display, pt))
        : s.cursor_at(display, pt);
    if (kind == SNIP_CURSOR_MARKER && marker_width) {
        *marker_width = s.marker_width();
    }
    return kind;
}

void snip_core_draw_cursor(snip_cursor_t kind, uint32_t* pixels, int32_t side) {
    if (!pixels || side < 5 || side > 512) return;
    const size_t n = static_cast<size_t>(side);
    switch (kind) {
        case SNIP_CURSOR_ROTATE:
            snip::ui::icons::rotation_cursor(pixels, n);
            break;
        case SNIP_CURSOR_MARKER:
            snip::ui::icons::marker_cursor(pixels, n);
            break;
        case SNIP_CURSOR_PICKER:
            snip_core_picker_cursor(pixels, side);
            break;
        default:
            std::memset(pixels, 0, n * n * sizeof(uint32_t));
            break;
    }
}

void snip_core_picker_cursor(uint32_t* pixels, int32_t side) {
    if (!pixels || side < 8 || side > 256) return;
    snip::graphics::draw::Surface surf{};
    surf.pixels = pixels;
    surf.stride = side;
    surf.clip = snip_rect_t{0, 0, side, side};
    std::memset(pixels, 0, static_cast<size_t>(side) * static_cast<size_t>(side) * sizeof(uint32_t));
    const float size = static_cast<float>(side);
    const float d = std::max(1.0f, size / 32.0f);
    const float offsets[3] = {-d, 0.0f, d};
    for (float x : offsets) {
        for (float y : offsets) {
            snip::ui::icons::draw_icon(&surf, snip::ui::icons::IconKind::sampler, x, y, size, 0xffffffu, 255);
        }
    }
    snip::ui::icons::draw_icon(&surf, snip::ui::icons::IconKind::sampler, 0.0f, 0.0f, size, 0x151515u, 255);
}

bool snip_core_is_capturing(void) {
    if (!g_core_state) return false;
    return g_core_state->session.is_active();
}

const char* snip_core_simd_name(void) {
    return snip::graphics::cpu::kernels()->name;
}

const char* snip_core_version(void) {
    return snip::config::kProduct;
}

bool snip_core_plain_selection(int32_t display, snip_rect_t frame) {
    if (!g_core_state) return false;
    const auto& s = g_core_state->session;
    return s.is_active() && display == s.active_display && snip::rect_equals(frame, s.selection) &&
           s.rotation.radians == 0.0f && s.annotations.items.empty();
}

bool snip_core_pin_marks(int32_t display, snip_rect_t frame, uint32_t* pixels, int32_t w, int32_t h) {
    if (!g_core_state || !pixels) return false;
    auto& s = g_core_state->session;
    if (!s.is_active() || display != s.active_display || !snip::rect_equals(frame, s.selection) ||
        s.rotation.radians != 0.0f || w <= 0 || h <= 0) {
        return false;
    }
    return s.pin_marks(std::span<uint32_t>(pixels, static_cast<size_t>(w) * static_cast<size_t>(h)));
}

bool snip_core_spanning(void) {
    if (!g_core_state) return false;
    return g_core_state->session.view != nullptr;
}

bool snip_core_render_hdr_pin(int32_t display, snip_rect_t frame, const uint16_t* source, uint16_t* pixels) {
    if (!g_core_state || !pixels) return false;
    auto& s = g_core_state->session;
    if (!s.is_active() || display != s.output_index() ||
        !snip::rect_equals(frame, s.output_rect()) || snip::rect_is_empty(frame)) {
        return false;
    }
    snip_display_t disp = s.displays.displays[static_cast<size_t>(s.active_display)];
    if (source) {
        disp.hdr_rgba16f = source;
        if (disp.hdr_stride_pixels == 0) disp.hdr_stride_pixels = disp.pixel_width;
    } else if (!s.view && disp.hdr_rgba16f == nullptr) {
        return false;
    }
    auto hdr = s.hdr_frame(&disp);
    if (!hdr) return false;
#if defined(__APPLE__)
    hdr->source.hdr_white = 0.0f;
#endif
    return snip::graphics::hdr::render_pin(pixels, &hdr->source, hdr->rect, s.rotation, hdr->marks);
}

float snip_core_hdr_selection(int32_t display, snip_rect_t frame) {
    if (!g_core_state) return 0.0f;
    auto& s = g_core_state->session;
    if (!s.is_active() || display != s.output_index() ||
        !snip::rect_equals(frame, s.output_rect()) || snip::rect_is_empty(frame)) {
        return 0.0f;
    }
    return s.pin_white();
}

void snip_core_pq_to_scrgb(uint16_t* pixels, uint32_t* bgra, int32_t w, int32_t h, float white) {
    if (!pixels || !bgra || w <= 0 || h <= 0 || !(white > 0.0f)) return;
    snip::graphics::hdr::decode_pq(pixels, static_cast<size_t>(w) * static_cast<size_t>(h));
    snip_core_scrgb_to_sdr(pixels, bgra, w, h, white);
}

void snip_core_scrgb_to_sdr(const uint16_t* pixels, uint32_t* bgra, int32_t w, int32_t h, float white) {
    if (!pixels || !bgra || w <= 0 || h <= 0 || !(white > 0.0f)) return;
    snip_display_t disp{};
    disp.pixel_width = w;
    disp.pixel_height = h;
    disp.hdr_stride_pixels = w;
    disp.hdr_rgba16f = pixels;
    disp.hdr_white = white;
    snip::graphics::hdr::map_sdr(&disp, snip_rect_t{0, 0, w, h}, bgra, static_cast<size_t>(w), true);
}

bool snip_core_hdr_pin_output(const uint16_t* pixels, const uint32_t* bgra, int32_t w, int32_t h, bool copy) {
    if (!g_core_state || !g_core_state->platform.hdr_output) return false;
    auto* state = g_core_state.get();
    const auto send = state->platform.hdr_output;
    snip_display_t source{};
    source.pixel_width = w;
    source.pixel_height = h;
    source.hdr_stride_pixels = w;
    source.hdr_rgba16f = pixels;
    const auto png = snip::graphics::hdr::encode(&source, snip_rect_t{0, 0, w, h}, {}, {});
    if (png.empty()) {
        (void)send(state->platform.context, nullptr, 0, 4, nullptr, 0, 0);
        return false;
    }
    return send(state->platform.context, png.data(), png.size(), copy ? 2 : 1, bgra, w, h);
}

bool snip_core_rotation(int32_t display, snip_point_t points[4]) {
    if (!g_core_state || !points) return false;
    const auto& s = g_core_state->session;
    if (!s.is_active() || display < 0 || display >= s.displays.count || s.rotation.radians == 0.0f) return false;
    if (!s.view && display != s.active_display) return false;
    const auto corners = s.rotation.corners(s.selection);
    for (size_t i = 0; i < 4; ++i) points[i] = corners[i];
    if (s.view) {
        const snip_rect_t b = s.view->screen(display);
        for (size_t i = 0; i < 4; ++i) {
            points[i].x -= b.left;
            points[i].y -= b.top;
        }
    }
    return true;
}

void snip_core_rotation_band(
    const snip_point_t points[4],
    snip_rect_t band,
    uint32_t* dst,
    size_t dst_pitch,
    float scale,
    uint32_t color) {
    if (!points || !dst) return;
    snip::capture::rotation::shade(points, band, dst, dst_pitch, std::max(1.5f, 1.5f * scale), color);
}

void snip_core_blend_layer(
    uint32_t* dst,
    size_t pitch,
    const uint32_t* src,
    size_t stride,
    size_t w,
    size_t h,
    uint32_t color,
    uint8_t opacity) {
    snip::graphics::composite::layer(dst, pitch, src, stride, w, h, color, opacity);
}

void snip_core_dim_row(uint32_t* dst, const uint32_t* src, size_t count) {
    snip::graphics::pixel::dim_row(dst, src, count);
}

bool snip_core_pin_transform(uint32_t* dst, const uint32_t* src, int32_t w, int32_t h, uint32_t op) {
    if (w <= 0 || h <= 0 || op < 1 || op > 4 || !dst || !src || dst == src) return false;
    snip::capture::pin::transform(dst, src, static_cast<size_t>(w), static_cast<size_t>(h), static_cast<snip::capture::pin::Transform>(op));
    return true;
}

float snip_core_pin_zoom(float current, int32_t steps, int32_t longest, float initial_fit) {
    return snip::capture::pin::zoom(current, steps, longest, initial_fit);
}

uint32_t snip_core_pin_key(uint32_t key, uint32_t modifiers) {
    if (!g_core_state) return 0;
    snip_key_event_t ev{};
    ev.virtual_key = key;
    ev.modifiers = modifiers;
    const auto action = g_core_state->cfg.editor_binding(&ev);
    if (action == snip::actions::EditorAction::copy) return 1;
    if (action == snip::actions::EditorAction::save) return 2;
    return 0;
}

void snip_core_pin_label(uint32_t command, char label[32]) {
    if (!label) return;
    label[0] = '\0';
    if (!g_core_state) return;
    const auto text = g_core_state->cfg.editor_label(
        command == 1 ? snip::actions::EditorAction::copy : snip::actions::EditorAction::save,
        label);
    label[text.size()] = '\0';
}

void snip_core_pin_default(bool top) {
    if (!g_core_state) return;
    g_core_state->cfg.pin_always_on_top = top;
    g_core_state->store();
}

snip_rect_t snip_core_pin_frame(snip_rect_t view, int32_t width, int32_t height) {
    int32_t w = snip::rect_width(view);
    int32_t h = snip::rect_height(view);
    if (w <= 0 || h <= 0 || width <= 0 || height <= 0) return snip_rect_t{};
    if (w > width) {
        h = std::max<int32_t>(1, static_cast<int32_t>((static_cast<int64_t>(h) * width) / w));
        w = width;
    }
    if (h > height) {
        w = std::max<int32_t>(1, static_cast<int32_t>((static_cast<int64_t>(w) * height) / h));
        h = height;
    }
    const int32_t x = std::clamp(view.left + (snip::rect_width(view) - w) / 2, 0, width - w);
    const int32_t y = std::clamp(view.top + (snip::rect_height(view) - h) / 2, 0, height - h);
    return snip_rect_t{x, y, x + w, y + h};
}

bool snip_core_pin_edit(snip_rect_t frame) {
    if (!g_core_state) return false;
    return g_core_state->session.begin_pin_edit(frame);
}

snip_settings_t snip_core_settings(void) {
    if (!g_core_state) {
        const snip::config::Config def{};
        return make_native_settings(&def, false);
    }
    return make_native_settings(&g_core_state->cfg, g_core_state->session.has_ocr());
}

uint32_t snip_core_language(void) {
    if (!g_core_state) return 1u;
    return static_cast<uint32_t>(g_core_state->cfg.active_language());
}

const char* snip_core_translate_for(uint32_t lang, const char* english) {
    if (!english) return "";
    return snip::i18n::native(snip::i18n::language(lang), english);
}

const char* snip_core_translate(const char* english) {
    return snip_core_translate_for(snip_core_language(), english);
}

void snip_core_sync_autostart(bool enabled) {
    if (!g_core_state) return;
    g_core_state->cfg.autostart = enabled;
    g_core_state->baseline.autostart = enabled;
}

void snip_core_set_autostart(bool enabled) {
    if (!g_core_state) return;
    g_core_state->cfg.autostart = enabled;
    g_core_state->store();
}

void snip_core_set_system(uint32_t language, bool dark) {
    if (!g_core_state) return;
    g_core_state->cfg.system_language = (language > 0 && language <= 8)
        ? snip::i18n::language(language)
        : snip::config::Language::en;
    g_core_state->cfg.system_dark = dark;
}

void snip_core_set_pictures(const char* path) {
    if (!g_core_state || !path) return;
    const size_t len = std::strlen(path);
    if (len >= sizeof(g_core_state->cfg.pictures)) return;
    std::memcpy(g_core_state->cfg.pictures, path, len);
    g_core_state->cfg.pictures[len] = '\0';
}

const char* snip_core_block_apps(void) {
    if (!g_core_state) return "";
    return g_core_state->cfg.block_apps;
}

bool snip_core_set_block_apps(const char* text) {
    if (!g_core_state || !text) return false;
    auto* state = g_core_state.get();
    std::string_view list(text);
    while (!list.empty() && (list.front() == ' ' || list.front() == '\t' || list.front() == '|')) list.remove_prefix(1);
    while (!list.empty() && (list.back() == ' ' || list.back() == '\t' || list.back() == '|')) list.remove_suffix(1);
    char previous[1024];
    std::memcpy(previous, state->cfg.block_apps, sizeof(previous));
    if (!snip::config::Config::set_text(state->cfg.block_apps, list)) return false;
    if (!snip::app::save_config_file(state)) {
        std::memcpy(state->cfg.block_apps, previous, sizeof(previous));
        return false;
    }
    state->baseline = state->cfg;
    snip::events::Event ev{};
    ev.kind = static_cast<uint32_t>(snip::events::Kind::preference);
    state->session.stream.push(ev);
    return true;
}

bool snip_core_disable_exit_ask(snip_exit_source_t source) {
    if (!g_core_state) return false;
    auto* state = g_core_state.get();
    const auto previous = state->cfg.exit_ask;
    switch (source) {
        case SNIP_EXIT_ESC:
            state->cfg.exit_ask = (previous == snip::config::ExitAskMode::both || previous == snip::config::ExitAskMode::right_only)
                ? snip::config::ExitAskMode::right_only
                : snip::config::ExitAskMode::never;
            break;
        case SNIP_EXIT_RIGHT:
            state->cfg.exit_ask = (previous == snip::config::ExitAskMode::both || previous == snip::config::ExitAskMode::esc_only)
                ? snip::config::ExitAskMode::esc_only
                : snip::config::ExitAskMode::never;
            break;
        case SNIP_EXIT_CLOSE:
            return false;
    }
    if (!snip::app::save_config_file(state)) {
        state->cfg.exit_ask = previous;
        return false;
    }
    state->baseline = state->cfg;
    snip::events::Event ev{};
    ev.kind = static_cast<uint32_t>(snip::events::Kind::preference);
    state->session.stream.push(ev);
    return true;
}

snip_rect_t snip_core_prefs_field_rect(void) {
    if (!g_core_state) return snip_rect_t{};
    return g_core_state->prefs.native_field_rect();
}

uint32_t snip_core_prefs_field(void) {
    if (!g_core_state) return 0u;
    return static_cast<uint32_t>(g_core_state->prefs.field);
}

const char* snip_core_prefs_field_text(void) {
    if (!g_core_state) return "";
    switch (g_core_state->prefs.field) {
        case snip::ui::prefs_view::HostAction::apply_field:
            return snip_core_block_apps();
        case snip::ui::prefs_view::HostAction::choose_save_dir:
            return snip_core_output_dir(false);
        case snip::ui::prefs_view::HostAction::choose_rec_dir:
            return g_core_state->cfg.rec_dir;
        default:
            return "";
    }
}

const char* snip_core_last_dir(void) {
    if (!g_core_state) return "";
    return g_core_state->cfg.last_dir;
}

void snip_core_set_last_dir(const char* path) {
    if (!g_core_state || !path) return;
    auto* state = g_core_state.get();
    const std::string_view dir(path);
    const std::string_view cur(state->cfg.last_dir, strnlen(state->cfg.last_dir, sizeof(state->cfg.last_dir)));
    if (dir != cur && snip::config::Config::set_text(state->cfg.last_dir, dir)) {
        state->store();
    }
}

const char* snip_core_output_dir(bool recording) {
    if (!g_core_state) return "";
    return g_core_state->cfg.output_dir_cstr(recording);
}

bool snip_core_set_output_dir(bool recording, const char* path) {
    if (!g_core_state || !path) return false;
    auto* state = g_core_state.get();
    const snip::config::Config previous = state->cfg;
    if (!state->cfg.set_dir(recording, std::string_view(path))) return false;
    if (recording) state->cfg.rec_follow_save_dir = false;
    if (!snip::app::save_config_file(state)) {
        state->cfg = previous;
        return false;
    }
    state->baseline = state->cfg;
    snip::events::Event ev{};
    ev.kind = static_cast<uint32_t>(snip::events::Kind::preference);
    state->session.stream.push(ev);
    return true;
}

void snip_core_bgra_to_bgr24(uint8_t* dst, const uint32_t* src, size_t count) {
    snip::graphics::pixel::bgra_to_rgb24(dst, src, count);
}

bool snip_core_file_stem(const uint16_t date[6], char* out, size_t capacity) {
    if (!g_core_state || !date || !out || capacity == 0) return false;
    const auto name = g_core_state->cfg.file_stem(date, out, capacity);
    if (!name) return false;
    out[name->size()] = '\0';
    return true;
}

bool snip_core_file_suffix(uint32_t index, char out[5]) {
    if (!out || index >= 1000) return false;
    if (index == 0) {
        out[0] = '\0';
    } else {
        const int n = std::snprintf(out, 5, "_%u", index);
        if (n < 0 || n >= 5) return false;
    }
    return true;
}

bool snip_core_override_hotkeys(const char keys[SNIP_HOTKEY_COUNT][32]) {
    if (!g_core_state || !keys) return false;
    auto* state = g_core_state.get();
    snip::config::TemporaryKeys pending = state->session.temporary;
    for (size_t slot = 0; slot < snip::actions::HOTKEY_COUNT; ++slot) {
        const char* raw = keys[slot];
        if (raw[0] == '\0') continue;
        if (!snip::actions::global_available(slot)) return false;
        const size_t len = strnlen(raw, 32);
        if (len == 32) return false;
        const auto key = snip::config::Hotkey::parse(std::string_view(raw, len));
        if (!key) return false;
        if (key->key == 0 && snip::actions::hotkey_slot_required(slot)) return false;
        char* dest = pending[slot].data();
        const auto name = key->label(dest);
        if (!name) return false;
        if (key->key == 0) std::memcpy(dest, name->data(), name->size());
        dest[name->size()] = '\0';
    }
    for (size_t slot = 0; slot < snip::actions::HOTKEY_COUNT; ++slot) {
        if (!snip::actions::hotkey_slot_required(slot)) continue;
        const std::string_view key = state->cfg.effective_key(&pending, slot);
        for (size_t other = 0; other < snip::actions::HOTKEY_COUNT; ++other) {
            if (slot != other && key == state->cfg.effective_key(&pending, other)) return false;
        }
    }
    state->session.temporary = pending;
    return true;
}

snip_hotkey_t snip_core_pin_shortcut(void) {
    if (!g_core_state) return snip_hotkey_t{};
    return g_core_state->session.pin_shortcut().to_c();
}

snip_hotkey_t snip_core_save_shortcut(void) {
    if (!g_core_state) return snip_hotkey_t{};
    return g_core_state->cfg.editor_keys[static_cast<size_t>(snip::actions::EditorAction::save) - 1].to_c();
}

snip_hotkey_t snip_core_hotkey(uint32_t slot) {
    if (!g_core_state) return snip_hotkey_t{};
    auto* state = g_core_state.get();
    if (!snip::actions::global_available(slot) || state->prefs.recording_hk_slot >= 0 || state->session.is_active()) {
        return snip_hotkey_t{};
    }
    if ((slot == 7 || slot == 8) && !state->session.has_ocr()) return snip_hotkey_t{};
    const auto parsed = snip::config::Hotkey::parse(state->session.hotkey(slot));
    return parsed ? parsed->to_c() : snip_hotkey_t{};
}

void snip_core_on_hotkey(uint32_t slot) {
    if (!g_core_state) return;
    snip::app::hotkey(g_core_state.get(), slot);
}

void snip_core_hotkey_label(uint32_t slot, char out[32]) {
    if (!out) return;
    out[0] = '\0';
    if (!g_core_state) return;
    const std::string_view value = g_core_state->session.hotkey(slot);
    if (value.size() >= 32 || value == "None") return;
    std::memcpy(out, value.data(), value.size());
    out[value.size()] = '\0';
}

bool snip_core_quick_save_area(snip_rect_t area) {
    if (!g_core_state) return false;
    return g_core_state->session.quick_save_area(area);
}

bool snip_core_quick_save_display(int32_t display_id, const snip_rect_t* area) {
    if (!g_core_state) return false;
    auto& session = g_core_state->session;
    if (session.is_active()) return false;
    session.suppress_first_frame = true;
    const bool opened = session.begin(snip::capture::Intent::edit);
    session.suppress_first_frame = false;
    if (!opened) return false;

    struct CancelGuard {
        snip::capture::OverlaySession& s;
        ~CancelGuard() {
            if (s.is_active()) s.cancel();
        }
    } guard{session};

    for (int32_t i = 0; i < session.displays.count; ++i) {
        const snip_display_t& d = session.displays.displays[static_cast<size_t>(i)];
        if (d.display_id != display_id) continue;
        const snip_rect_t bounds{0, 0, d.pixel_width, d.pixel_height};
        session.selection = area ? snip::rect_intersect(bounds, *area) : bounds;
        if (snip::rect_is_empty(session.selection)) return false;
        session.active_display = i;
        return session.finish_quick_save();
    }
    return false;
}

void snip_core_hotkey_errors(uint32_t unavailable) {
    if (!g_core_state) return;
    g_core_state->prefs.unavailable_hotkeys = unavailable;
}

void snip_core_display_changed(void) {
    snip_core_cancel_capture();
}

void snip_core_cancel_capture(void) {
    if (!g_core_state) return;
    if (g_core_state->session.is_active()) g_core_state->session.cancel();
}

void snip_core_prefs_blur(void) {
    if (!g_core_state) return;
    auto* state = g_core_state.get();
    if (state->prefs.editing_rate) {
        bool changed = false;
        state->prefs.commit_rate(&state->cfg, &changed);
        if (changed) state->store();
    }
    state->prefs.blur();
}

bool snip_core_is_dark_theme(void) {
    if (!g_core_state) return false;
    return g_core_state->cfg.is_dark();
}

bool snip_core_stitch_begin(int32_t width, int32_t height, const uint32_t* first_frame_bgra, int32_t stride_pixels) {
    if (!g_core_state || !first_frame_bgra) return false;
    if (width < 16 || height < 16 || stride_pixels < width) return false;
    auto* state = g_core_state.get();
    if (state->active_stitcher.has_value()) {
        state->active_stitcher->deinit();
        state->active_stitcher = std::nullopt;
    }
    auto st = snip::capture::stitcher::Stitcher::init(static_cast<size_t>(width), static_cast<size_t>(height));
    if (!st) return false;
    if (!st->feed_frame(first_frame_bgra, static_cast<size_t>(stride_pixels))) {
        st->deinit();
        return false;
    }
    state->active_stitcher = std::move(*st);
    return true;
}

int32_t snip_core_stitch_feed(const uint32_t* frame_bgra, int32_t stride_pixels) {
    if (!g_core_state) return 0;
    auto* state = g_core_state.get();
    snip::events::Event ev{};
    ev.kind = static_cast<uint32_t>(snip::events::Kind::long_frame);
    state->session.stream.push(ev);
    if (!state->active_stitcher.has_value()) return 0;
    auto& st = *state->active_stitcher;
    if (!frame_bgra || stride_pixels < static_cast<int32_t>(st.width)) {
        return static_cast<int32_t>(st.total_rows());
    }
    (void)st.feed_frame(frame_bgra, static_cast<size_t>(stride_pixels));
    return static_cast<int32_t>(st.total_rows());
}

void snip_core_stitch_detach(void) {
    if (!g_core_state) return;
    if (g_core_state->active_stitcher.has_value()) {
        g_core_state->active_stitcher->partial = false;
    }
}

int32_t snip_core_stitch_bar(snip_long_bar_t* bar_c, int32_t x, int32_t y, uint32_t* pixels) {
    if (!g_core_state || !bar_c || !g_core_state->active_stitcher.has_value()) return 0;
    auto* state = g_core_state.get();
    const auto& st = *state->active_stitcher;
    auto* bar = reinterpret_cast<snip::ui::capture_bar::LongBar*>(bar_c);
    bar->rows = static_cast<int32_t>(st.total_rows());
    bar->position = st.last_pos - st.top_row;
    bar->lost = st.lost;
    bar->full = st.full;
    bar->paint_revision = st.paint_revision;
    bar->partial = st.partial;
    const bool ocr = state->session.has_ocr();
    return bar->layout(
        x, y, pixels, &state->platform, state->cfg.is_dark(), snip_core_language(), ocr,
        static_cast<int32_t>(st.width), static_cast<int32_t>(st.height));
}

const uint32_t* snip_core_stitch_source(int32_t width, int32_t height, snip_rect_t* view, snip_size_t* size) {
    if (!g_core_state || !view || !size || !g_core_state->active_stitcher.has_value()) return nullptr;
    const auto& st = *g_core_state->active_stitcher;
    if (width < 16 || height < 16 || st.total_rows() == 0) return nullptr;
    *size = snip_size_t{static_cast<int32_t>(st.width), static_cast<int32_t>(st.total_rows())};
    const snip_rect_t fit = snip_core_pin_frame(
        snip_rect_t{0, 0, size->width, size->height},
        width - width / 10,
        height - height / 5);
    const int32_t x = (width - snip::rect_width(fit)) / 2;
    const int32_t y = (height - snip::rect_height(fit)) / 2;
    *view = snip_rect_t{x, y, x + snip::rect_width(fit), y + snip::rect_height(fit)};
    return st.result_pixels().data();
}

bool snip_core_stitch_finish(int32_t output_mode, int32_t display_index, snip_rect_t frame) {
    if (!g_core_state || !g_core_state->active_stitcher.has_value()) return false;
    auto* state = g_core_state.get();
    if (state->active_stitcher->partial) return false;
    snip::capture::stitcher::Stitcher st = std::move(*state->active_stitcher);
    state->active_stitcher = std::nullopt;

    const bool has_reply = state->session.scroll_reply.has_value();
    bool ok = false;
    if (output_mode == 0 && has_reply) {
        ok = state->session.send_scroll(st.result_pixels(), static_cast<int32_t>(st.width), static_cast<int32_t>(st.total_rows()));
    } else if (output_mode == 5) {
        ok = state->session.begin_pin_edit(frame);
    } else {
        ok = export_stitch(state, &st, output_mode, display_index, frame);
    }

    if (ok && state->session.scroll_reply.has_value()) {
        auto& reply = *state->session.scroll_reply;
        reply.region.right = reply.region.left + static_cast<int32_t>(st.width);
        reply.region.bottom = reply.region.top + static_cast<int32_t>(st.total_rows());
    }
    if (ok && output_mode >= 0 && output_mode <= 2 && state->cfg.keep_history && !has_reply) {
        const auto cmd = (output_mode == 2) ? snip::HistoryCommand::add_pin : snip::HistoryCommand::add;
        if (state->platform.history) {
            (void)state->platform.history(
                state->platform.context,
                static_cast<int>(cmd),
                st.result_pixels().data(),
                static_cast<int>(st.width),
                static_cast<int>(st.total_rows()));
        }
    }
    if (ok && output_mode == 5) {
        state->session.stitch_canvas = st.take_canvas();
    }
    if (ok && output_mode >= 0 && output_mode <= 2) {
        const auto action = (output_mode == 0) ? snip::actions::CaptureAction::copy
                          : (output_mode == 1) ? snip::actions::CaptureAction::save
                          : snip::actions::CaptureAction::pin;
        state->session.finish_scroll(action);
    }
    if (ok || state->active_stitcher.has_value()) {
        st.deinit();
    } else {
        state->active_stitcher = std::move(st);
    }
    return ok;
}

bool snip_core_stitch_can_leave(snip_exit_source_t source) {
    if (!g_core_state) return true;
    return !g_core_state->active_stitcher.has_value() || g_core_state->session.can_leave(source, false);
}

void snip_core_stitch_cancel(void) {
    if (!g_core_state) return;
    auto* state = g_core_state.get();
    if (state->session.stitch_canvas.empty()) {
        state->session.finish_scroll(snip::actions::CaptureAction::cancel);
    }
    if (state->active_stitcher.has_value()) {
        state->active_stitcher->deinit();
        state->active_stitcher = std::nullopt;
    }
}

bool snip_core_download_progress(unsigned kind, uint32_t received, uint32_t total) {
    if (!g_core_state) return false;
    auto& prefs = g_core_state->prefs;
    if (kind == 2) {
        if (prefs.update.status != snip::update::Status::downloading) return false;
        return prefs.update_progress.set(received, total, false) && prefs.active_page == 8;
    }
    if (kind > 1 || prefs.ocr_state != 2) return false;
    return prefs.ocr_progress.set(received, total, kind == 1) && prefs.active_page == 5;
}

void snip_core_prefs_set_page(uint32_t page_index) {
    if (!g_core_state) return;
    g_core_state->prefs.set_page(page_index);
}

bool snip_core_prefs_render(uint32_t* out_bgra, int32_t width, int32_t height, float scale, double now_ms, snip_rect_t* pulse) {
    if (!g_core_state || !out_bgra) return false;
    return g_core_state->prefs.render_frame(&g_core_state->cfg, &g_core_state->platform, out_bgra, width, height, scale, now_ms, pulse);
}

snip_cursor_t snip_core_prefs_cursor(int32_t x, int32_t y) {
    if (!g_core_state) return SNIP_CURSOR_ARROW;
    return g_core_state->prefs.cursor_at(x, y);
}

bool snip_core_prefs_hover(int32_t x, int32_t y) {
    if (!g_core_state) return false;
    auto& ui = g_core_state->prefs;
    const auto id = ui.hovered_id;
    const int32_t help = ui.hovered_help_idx;
    const int32_t row = ui.hovered_combo_row;
    const int32_t scroll = ui.scroll_y;
    bool changed = false;
    (void)ui.on_mouse(&g_core_state->cfg, SNIP_POINTER_MOVE, x, y, 0.0f, 0.0, &changed);
    return id != ui.hovered_id || help != ui.hovered_help_idx || row != ui.hovered_combo_row || scroll != ui.scroll_y;
}

void snip_core_prefs_set_record_support(bool clicks, bool hdr) {
    if (!g_core_state) return;
    g_core_state->prefs.click_effects_available = clicks;
    g_core_state->prefs.rec_hdr_available = hdr;
}

bool snip_core_prefs_recording_key(void) {
    if (!g_core_state) return false;
    return g_core_state->prefs.recording_hk_slot >= 0;
}

uint32_t snip_core_prefs_mouse(snip_pointer_kind_t kind, int32_t x, int32_t y, float wheel_y, double now_ms) {
    if (!g_core_state) return 0u;
    auto* state = g_core_state.get();
    bool changed = false;
    const unsigned history_mode = snip_core_history_mode();
    const auto act = state->prefs.on_mouse(&state->cfg, kind, x, y, wheel_y, now_ms, &changed);
    if (changed) {
        snip::events::Event ev{};
        ev.kind = static_cast<uint32_t>(snip::events::Kind::preference);
        state->session.stream.push(ev);
        state->store();
        if (history_mode != snip_core_history_mode()) {
            (void)state->session.recall(snip::HistoryCommand::settings);
        }
    } else if (act == snip::ui::prefs_view::HostAction::clear_history) {
        (void)state->session.recall(snip::HistoryCommand::clear);
        return 0u;
    } else if (act == snip::ui::prefs_view::HostAction::open_ini_file && state->prefs.config_path[0] != '\0') {
        snip::app::Document doc{};
        if (!doc.read(&state->platform)) return 0u;
        const std::string_view bytes = doc.bytes();
        if (bytes.empty() || bytes.starts_with("[sniplite-next]")) state->store();
    }
    return static_cast<uint32_t>(act);
}

bool snip_core_prefs_key(uint32_t key, uint32_t modifiers) {
    if (!g_core_state) return false;
    auto* state = g_core_state.get();
    bool changed = false;
    const bool handled = state->prefs.on_key(&state->cfg, key, modifiers, &changed);
    if (changed) {
        snip::events::Event ev{};
        ev.kind = static_cast<uint32_t>(snip::events::Kind::preference);
        state->session.stream.push(ev);
        state->store();
    }
    return handled;
}

snip_rect_t snip_core_prefs_permission_rect(void) {
    if (!g_core_state) return snip_rect_t{};
    return g_core_state->prefs.permission_rect;
}

bool snip_core_selection_center(snip_point_t* out) {
    if (!g_core_state || !out) return false;
    const auto& s = g_core_state->session;
    const snip_rect_t r = s.selection;
    if (!s.is_active() || snip::rect_is_empty(r) || s.active_display < 0 || s.active_display >= s.displays.count) {
        return false;
    }
    const snip_rect_t d = s.displays.displays[static_cast<size_t>(s.active_display)].bounds;
    out->x = d.left + r.left + snip::rect_width(r) / 2;
    out->y = d.top + r.top + snip::rect_height(r) / 2;
    return true;
}

bool snip_core_stitch_preview(uint32_t* out_bgra, int32_t thumb_w, int32_t thumb_h) {
    if (!g_core_state || !g_core_state->active_stitcher.has_value() || !out_bgra) return false;
    const auto& st = *g_core_state->active_stitcher;
    if (thumb_w <= 4 || thumb_h <= 4 || st.total_rows() == 0) return false;

    const size_t tw_u = static_cast<size_t>(thumb_w);
    const size_t th_u = static_cast<size_t>(thumb_h);
    const size_t total_rows = st.total_rows();
    const auto px = st.result_pixels();

    snip::graphics::pixel::fill_solid_span(out_bgra, tw_u * th_u, 0xFF2B2B2Bu);

    const size_t scaled_h = std::min(th_u, std::max<size_t>(1, (total_rows * tw_u) / std::max<size_t>(st.width, 1)));
    const float scale_y = (total_rows > scaled_h)
        ? (static_cast<float>(total_rows) / static_cast<float>(scaled_h))
        : 1.0f;

    for (size_t ty = 0; ty < scaled_h; ++ty) {
        const size_t sy = std::min(total_rows - 1, static_cast<size_t>(static_cast<float>(ty) * scale_y));
        const uint32_t* src_row = px.data() + sy * st.width;
        uint32_t* dst_row = out_bgra + ty * tw_u;
        for (size_t tx = 0; tx < tw_u; ++tx) {
            const size_t sx = (tx * st.width) / tw_u;
            dst_row[tx] = src_row[sx] | 0xFF000000u;
        }
    }

    const size_t vp_top_rel = static_cast<size_t>(std::max<int32_t>(0, st.last_pos - st.top_row));
    const size_t max_y0 = scaled_h > 0 ? (scaled_h - 1) : 0;
    const int32_t vp_y0 = static_cast<int32_t>(std::min(max_y0, static_cast<size_t>(static_cast<float>(vp_top_rel) / scale_y)));
    const int32_t vp_y1 = static_cast<int32_t>(std::min(scaled_h, static_cast<size_t>(static_cast<float>(vp_top_rel + st.height) / scale_y)));
    snip::graphics::draw::Surface surf{};
    surf.pixels = out_bgra;
    surf.stride = thumb_w;
    surf.clip = snip_rect_t{0, 0, thumb_w, thumb_h};
    if (vp_y1 > vp_y0 + 2) {
        snip::graphics::draw::draw_frame(&surf, snip_rect_t{0, vp_y0, thumb_w, vp_y1}, 2, 0x1A8CFFu, 255);
    }
    return true;
}

bool snip_core_subscribe(uint32_t version, uint32_t mask) {
    if (!g_core_state || version != 1) return false;
    g_core_state->session.stream.subscribe(mask);
    return true;
}

bool snip_core_poll(snip_event_t* out) {
    if (!g_core_state || !out) return false;
    const auto ev = g_core_state->session.stream.poll();
    if (!ev) return false;
    *out = *ev;
    return true;
}

uint64_t snip_core_revision(uint64_t session) {
    if (!g_core_state) return 0;
    const auto& s = g_core_state->session;
    return s.settled(session) ? s.revision : 0;
}

bool snip_core_snapshot(uint64_t session, snip_rect_t expected, uint32_t* pixels, size_t capacity) {
    if (!g_core_state || !pixels) return false;
    auto& s = g_core_state->session;
    if (!s.settled(session) || !snip::rect_equals(expected, s.selection)) return false;
    const size_t needed = static_cast<size_t>(snip::rect_width(expected)) * static_cast<size_t>(snip::rect_height(expected));
    if (needed == 0 || capacity < needed) return false;
    return s.compose(false, std::span<uint32_t>(pixels, needed)).has_value();
}

bool snip_core_invoke_at(uint64_t session, uint64_t revision, uint32_t button) {
    if (revision == 0 || snip_core_revision(session) != revision) return false;
    return snip_core_invoke(session, button);
}

bool snip_core_invoke(uint64_t session, uint32_t button) {
    if (!g_core_state) return false;
    auto* state = g_core_state.get();
    if (!state->session.settled(session) || button == 0 ||
        button > static_cast<uint32_t>(snip::ui::capture_bar::ToolbarButtonId::action_ok)) {
        return false;
    }
    const auto id = static_cast<snip::ui::capture_bar::ToolbarButtonId>(button);
    if (!state->session.accepts(id)) return false;
    state->session.trigger_toolbar_button(id);
    if (state->session.is_active()) {
        state->session.flush_layers();
    } else if (state->cfg.tool_settings_changed(state->baseline.tools())) {
        state->store();
    }
    return true;
}

#if SNIP_HAS_UPDATE
uint32_t snip_update_check(const char* url, char tag[24]) {
    if (!url || !tag) return SNIP_UPDATE_INVALID;
    return static_cast<uint32_t>(snip::update::check_release(std::string_view(url), tag));
}

bool snip_update_auto(void) {
    return g_core_state ? g_core_state->cfg.auto_update : false;
}

const char* snip_update_available_tag(void) {
    if (!g_core_state) return nullptr;
    const auto& u = g_core_state->prefs.update;
    return (u.status == snip::update::Status::available && u.ready()) ? u.tag : nullptr;
}

uint32_t snip_update_asset(const void* json, size_t len, const char* tag, const char* name, uint8_t sha[32]) {
    if (!json || !tag || !name || !sha) return SNIP_UPDATE_INVALID;
    return snip::update::asset(
        std::string_view(static_cast<const char*>(json), len),
        std::string_view(tag),
        std::string_view(name),
        sha);
}

bool snip_update_begin(bool install, char tag[24]) {
    if (!g_core_state || !tag) return false;
    auto* s = g_core_state.get();
    if (!s->prefs.update.begin(install, tag)) return false;
    s->prefs.update_progress = {};
    return true;
}

uint32_t snip_update_end(uint32_t result, const char* location) {
    if (!g_core_state) return SNIP_UPDATE_INVALID;
    auto& u = g_core_state->prefs.update;
    u.status = location ? u.checked(std::string_view(location)) : static_cast<snip::update::Status>(result);
    return static_cast<uint32_t>(u.status);
}
#endif // SNIP_HAS_UPDATE

#if SNIP_HAS_OCR
snip_ocr_options_t snip_core_ocr_options(void) {
    snip_ocr_options_t out{};
    if (!g_core_state) {
        out.engine = 0;
        out.language = 0;
        out.accurate = true;
        out.umi_ocr_address = snip::config::UmiAddress{}.to_c();
        return out;
    }
    out.engine = g_core_state->cfg.ocr_engine;
    out.language = g_core_state->cfg.ocr_language;
    out.accurate = g_core_state->cfg.ocr_accurate;
    out.umi_ocr_address = g_core_state->cfg.umi_ocr_address.to_c();
    return out;
}

size_t snip_core_format_ocr_table(
    const snip_rect_t* rects,
    const char* const* texts,
    const size_t* lens,
    size_t line_count,
    char* out_buf,
    size_t out_cap) {
    if (line_count == 0 || out_cap == 0 || !rects || !texts || !lens || !out_buf) return 0;
    try {
        std::vector<snip::capture::ocr_table::OcrLine> lines;
        lines.reserve(line_count);
        for (size_t i = 0; i < line_count; ++i) {
            lines.push_back(snip::capture::ocr_table::OcrLine{
                rects[i],
                std::string_view(texts[i], lens[i]),
            });
        }
        const std::string formatted = snip::capture::ocr_table::format_ocr_output(lines);
        const size_t n = std::min(formatted.size(), out_cap - 1);
        std::memcpy(out_buf, formatted.data(), n);
        out_buf[n] = '\0';
        return n;
    } catch (...) {
        return 0;
    }
}

bool snip_core_pin_ocr(const uint32_t* pixels, int32_t w, int32_t h) {
    if (!g_core_state || !pixels || !g_core_state->platform.ocr_recognize_async) return false;
    auto* state = g_core_state.get();
    return state->session.has_ocr() &&
           state->platform.ocr_recognize_async(state->platform.context, pixels, w, h, w, pin_ocr_result, nullptr);
}

void snip_core_ocr_state(int status) {
    if (!g_core_state) return;
    auto* state = g_core_state.get();
    if (status != 2) state->prefs.ocr_progress = {};
    state->prefs.ocr_state = status;
#if defined(__APPLE__)
    state->session.set_ocr_installed(true);
#else
    state->session.set_ocr_installed(status == 1 || status == 4);
#endif
}

void snip_core_ocr_dismiss(void) {
    if (!g_core_state) return;
    g_core_state->session.dismiss_ocr(false);
}

void snip_core_ocr_copied(void) {
    if (!g_core_state) return;
    g_core_state->session.ocr_copied();
}

bool snip_core_ocr_pending(void) {
    if (!g_core_state) return false;
    return g_core_state->session.ocr.busy;
}

size_t snip_core_ocr_to_markdown(const char* tsv_utf8, size_t tsv_len, char* out_buf, size_t out_cap) {
    if (!tsv_utf8 || !out_buf || tsv_len == 0 || out_cap < 2) return 0;
    try {
        const auto md = snip::capture::ocr_table::format_markdown_from_tsv(std::string_view(tsv_utf8, tsv_len));
        if (!md || md->size() >= out_cap) return 0;
        std::memcpy(out_buf, md->data(), md->size());
        out_buf[md->size()] = '\0';
        return md->size();
    } catch (...) {
        return 0;
    }
}
#endif // SNIP_HAS_OCR

#if SNIP_HAS_RECORD
void snip_core_capture_gif(void) {
    if (!g_core_state) return;
    snip::app::dispatch(g_core_state.get(), SNIP_ACTION_RECORD_GIF);
}

bool snip_core_rec_begin(int32_t width, int32_t height, int32_t fps) {
    if (!g_core_state) return false;
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) return false;
    auto* state = g_core_state.get();
    if (state->active_gif.has_value()) {
        state->active_gif->deinit();
        state->active_gif = std::nullopt;
    }
    auto enc = snip::record::GifEncoder::init(
        static_cast<uint16_t>(width),
        static_cast<uint16_t>(height),
        static_cast<uint16_t>(std::max<int32_t>(fps, 5)));
    if (!enc) return false;
    state->active_gif = std::move(*enc);
    return true;
}

bool snip_core_rec_feed(const uint32_t* frame_bgra, int32_t stride_pixels) {
    return snip_core_rec_delta(frame_bgra, stride_pixels, nullptr, 0);
}

bool snip_core_rec_delta(const uint32_t* frame_bgra, int32_t stride_pixels, const uint32_t* previous, int32_t previous_stride) {
    if (!g_core_state || !g_core_state->active_gif.has_value() || !frame_bgra) return false;
    auto& enc = *g_core_state->active_gif;
    if (stride_pixels < enc.width || (previous != nullptr && previous_stride < enc.width)) return false;
    const size_t start = enc.out.size();
    const size_t offset = enc.delay_offset;
    if (!enc.add_delta(frame_bgra, static_cast<size_t>(stride_pixels), previous, static_cast<size_t>(std::max<int32_t>(0, previous_stride)))) {
        enc.out.resize(start);
        enc.delay_offset = offset;
        return false;
    }
    return true;
}

bool snip_core_rec_flush_at(void* stream, double end_ms, bool final) {
    if (!g_core_state || !g_core_state->active_gif.has_value()) return false;
    if (!g_core_state->active_gif->hold_until(end_ms)) {
        snip_core_rec_cancel();
        return false;
    }
    return snip_core_rec_flush(stream, final);
}

bool snip_core_rec_flush(void* stream, bool final) {
    if (!g_core_state || !g_core_state->active_gif.has_value()) return false;
    struct FinalGuard {
        bool do_final;
        ~FinalGuard() {
            if (do_final) snip_core_rec_cancel();
        }
    } guard{final};

    if (!stream) return false;
    auto& enc = *g_core_state->active_gif;
    std::span<const uint8_t> bytes;
    if (final) {
        auto done = enc.finish();
        if (!done) return false;
        bytes = *done;
    } else {
        bytes = enc.out;
    }
    FILE* fp = static_cast<FILE*>(stream);
    if (!bytes.empty() && std::fwrite(bytes.data(), 1, bytes.size(), fp) != bytes.size()) {
        return false;
    }
    enc.out.clear();
    enc.delay_offset = 0;
    return true;
}

bool snip_core_rec_finish_file(const char* path_utf8) {
    if (!path_utf8 || !g_core_state || !g_core_state->active_gif.has_value()) return false;
    FILE* fp = open_utf8_file(path_utf8, "wb");
    if (!fp) {
        snip_core_rec_cancel();
        return false;
    }
    const bool ok = snip_core_rec_flush(fp, true);
    return (std::fclose(fp) == 0) && ok;
}

void snip_core_rec_cancel(void) {
    if (!g_core_state) return;
    if (g_core_state->active_gif.has_value()) {
        g_core_state->active_gif->deinit();
        g_core_state->active_gif = std::nullopt;
    }
}

bool snip_core_record_pause_available(const snip_hotkey_t bindings[SNIP_HOTKEY_COUNT]) {
    if (!bindings || snip_core_prefs_recording_key()) return false;
    for (size_t i = 0; i < SNIP_HOTKEY_COUNT; ++i) {
        if (bindings[i].key == 'P' && bindings[i].modifiers == (SNIP_MOD_CTRL | SNIP_MOD_SHIFT)) {
            return false;
        }
    }
    return true;
}

int32_t snip_core_record_guide(const snip_record_bar_t* bar, bool border, bool panning) {
    if (!bar) return SNIP_GUIDE_HIDDEN;
    return static_cast<int32_t>(snip::record::guide(reinterpret_cast<const snip::record::Bar*>(bar), border, panning));
}

snip_rect_t snip_core_record_drag(const snip_record_bar_t* bar, snip_rect_t initial, snip_rect_t screen, int32_t edges, int32_t dx, int32_t dy) {
    if (!bar) return initial;
    return snip::record::drag(reinterpret_cast<const snip::record::Bar*>(bar), initial, screen, edges, dx, dy);
}

snip_size_t snip_core_record_dimensions(int32_t width, int32_t height, bool gif) {
    return snip::record::dimensions(width, height, gif);
}

void snip_core_record_init(snip_record_bar_t* bar, bool as_gif) {
    if (!g_core_state || !bar) return;
    snip::record::init(
        reinterpret_cast<snip::record::Bar*>(bar),
        &g_core_state->cfg,
        as_gif,
        g_core_state->prefs.click_effects_available);
}

void snip_core_record_set_hdr_support(snip_record_bar_t* bar, bool supported) {
    if (!g_core_state || !bar) return;
    snip::record::set_hdr_support(
        reinterpret_cast<snip::record::Bar*>(bar),
        supported && g_core_state->prefs.rec_hdr_available);
}

snip_size_t snip_core_record_size(const snip_record_bar_t* bar, float scale) {
    if (!bar) return snip_size_t{};
    return snip_size_t{
        snip_core_record_bar(bar, scale, -1, -1, nullptr),
        snip::ui::record_bar::total_height(reinterpret_cast<const snip::record::Bar*>(bar), scale),
    };
}

int32_t snip_core_record_bar(const snip_record_bar_t* bar, float scale, int32_t x, int32_t y, uint32_t* pixels) {
    if (!g_core_state || !bar) return 0;
    return snip::ui::record_bar::layout(
        reinterpret_cast<const snip::record::Bar*>(bar),
        scale, x, y, pixels,
        &g_core_state->platform,
        &g_core_state->cfg,
        g_core_state->prefs.click_effects_available,
        nullptr);
}

snip_record_pointer_t snip_core_record_pointer(snip_record_bar_t* bar, snip_pointer_kind_t kind, int32_t hit) {
    if (!g_core_state || !bar) return snip_record_pointer_t{};
    return snip::record::pointer(
        reinterpret_cast<snip::record::Bar*>(bar),
        kind, hit,
        g_core_state->prefs.click_effects_available);
}

int32_t snip_core_record_action(snip_record_bar_t* bar, int32_t control, uint64_t now_ms) {
    if (!g_core_state || !bar) return SNIP_FX_IGNORE;
    return static_cast<int32_t>(snip::record::dispatch(
        reinterpret_cast<snip::record::Bar*>(bar),
        control, now_ms,
        g_core_state->prefs.click_effects_available,
        &g_core_state->session.stream));
}

bool snip_core_record_audio(snip_record_bar_t* bar, int32_t active, int32_t interrupted) {
    if (!bar) return false;
    return snip::record::audio_changed(reinterpret_cast<snip::record::Bar*>(bar), active, interrupted);
}

bool snip_core_record_ack(snip_record_bar_t* bar, bool ok, uint64_t now_ms) {
    if (!g_core_state || !bar) return false;
    return snip::record::acknowledge(
        reinterpret_cast<snip::record::Bar*>(bar),
        ok, now_ms,
        &g_core_state->session.stream);
}

const char* snip_core_record_notice(char buf[256], bool interrupted, int32_t active, int32_t missing, int32_t lost) {
    if (!g_core_state || !buf) return "";
    return snip::ui::record_bar::saved(
        snip::i18n::Locale{g_core_state->cfg.active_language()},
        buf, interrupted, active, missing, lost);
}

const char* snip_core_record_extension(const snip_record_bar_t* bar) {
    if (!bar) return "mp4";
    return snip::record::rec_format_ext(reinterpret_cast<const snip::record::Bar*>(bar)->format);
}

uint32_t snip_core_record_bitrate(const snip_record_bar_t* bar) {
    if (!bar) return 0;
    return snip::record::bitrate(reinterpret_cast<const snip::record::Bar*>(bar));
}

bool snip_core_record_recovering(snip_record_bar_t* bar, bool lost) {
    if (!bar) return false;
    return snip::record::recovering(reinterpret_cast<snip::record::Bar*>(bar), lost);
}

bool snip_core_record_started(snip_record_bar_t* bar, uint64_t now_ms) {
    if (!bar) return false;
    return snip::record::started(reinterpret_cast<snip::record::Bar*>(bar), now_ms);
}

bool snip_core_record_finish(snip_record_bar_t* bar) {
    if (!bar) return false;
    return snip::record::finish(reinterpret_cast<snip::record::Bar*>(bar));
}

int32_t snip_core_record_tick(snip_record_bar_t* bar, uint64_t now_ms) {
    if (!bar) return SNIP_TICK_IDLE;
    return static_cast<int32_t>(snip::record::tick(reinterpret_cast<snip::record::Bar*>(bar), now_ms));
}

int32_t snip_core_record_status(const snip_record_bar_t* bar) {
    if (!bar) return 0;
    return static_cast<int32_t>(snip::record::status(reinterpret_cast<const snip::record::Bar*>(bar)));
}

const char* snip_core_record_hint(const snip_record_bar_t* bar, float scale, bool shortcut, int32_t* center) {
    if (!g_core_state || !bar || !center) return nullptr;
    snip::ui::record_bar::Hint hint{};
    hint.shortcut = shortcut;
    (void)snip::ui::record_bar::layout(
        reinterpret_cast<const snip::record::Bar*>(bar),
        scale, -1, -1, nullptr,
        &g_core_state->platform,
        &g_core_state->cfg,
        g_core_state->prefs.click_effects_available,
        &hint);
    *center = hint.center;
    return hint.text;
}

void snip_core_record_remember(const snip_record_bar_t* bar) {
    if (!g_core_state || !bar) return;
    if (snip::record::remember(
            &g_core_state->cfg,
            reinterpret_cast<const snip::record::Bar*>(bar),
            g_core_state->prefs.click_effects_available)) {
        g_core_state->store();
    }
}
#endif // SNIP_HAS_RECORD

} // extern "C"
