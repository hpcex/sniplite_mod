#pragma once

#include "platform_types.hpp"
#include "features.hpp"
#include "core/version.hpp"
#include "core/action.hpp"
#include "editor/tools.hpp"
#include "record/settings.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string_view>

namespace snip::config {

inline constexpr const char* kVersion = version::number;
inline constexpr const char* kProduct = "sniplite 2.0";
#if SNIP_HAS_UPDATE
inline constexpr const char* kDisplayProduct = "sniplite 2.0 mod";
#else
inline constexpr const char* kDisplayProduct = "sniplite 2.0 " SNIP_EDITION_NAME " mod";
#endif

// Matches snip_umi_address_t in snip_core.h
struct UmiAddress {
    static constexpr std::string_view kDefaultText = "127.0.0.1:1224";

    char text[54] = "127.0.0.1:1224";
    uint16_t port = 1224;
    uint8_t host_len = 9;
    bool remote = false;

    std::string_view slice() const noexcept {
        return std::string_view(text, strnlen(text, sizeof(text)));
    }

    snip_umi_address_t to_c() const noexcept {
        snip_umi_address_t out{};
        std::memcpy(out.text, text, sizeof(out.text));
        out.port = port;
        out.host_len = host_len;
        out.remote = remote;
        return out;
    }

    static std::optional<UmiAddress> parse(std::string_view value) noexcept {
        UmiAddress addr{};
        if (value.empty() || value.size() >= sizeof(addr.text)) return std::nullopt;
        size_t colon = value.rfind(':');
        if (colon == std::string_view::npos) return std::nullopt;
        std::string_view digits = value.substr(colon + 1);
        if (digits.empty() || digits.size() > 5) return std::nullopt;
        for (char c : digits) if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
        uint32_t port_val = 0;
        auto pr = std::from_chars(digits.data(), digits.data() + digits.size(), port_val);
        if (pr.ec != std::errc{} || port_val == 0 || port_val > 65535) return std::nullopt;

        std::string_view host = value.substr(0, colon);
        bool is_remote = false;
        if (host.size() >= 2 && host.front() == '[' && host.back() == ']') {
            // IPv6 literal
            std::string_view v6 = host.substr(1, host.size() - 2);
            if (v6.empty()) return std::nullopt;
            for (char c : v6) {
                if (!std::isxdigit(static_cast<unsigned char>(c)) && c != ':' && c != '.') return std::nullopt;
            }
            // Check loopback ::1
            is_remote = (v6 != "::1" && v6 != "0:0:0:0:0:0:0:1");
        } else {
            // IPv4 literal: a.b.c.d
            uint32_t octets[4]{};
            size_t idx = 0, start = 0;
            while (idx < 4) {
                size_t dot = host.find('.', start);
                std::string_view part = (dot == std::string_view::npos) ? host.substr(start) : host.substr(start, dot - start);
                if (part.empty() || part.size() > 3) return std::nullopt;
                for (char c : part) if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
                uint32_t oct = 0;
                auto r = std::from_chars(part.data(), part.data() + part.size(), oct);
                if (r.ec != std::errc{} || oct > 255) return std::nullopt;
                octets[idx++] = oct;
                if (dot == std::string_view::npos) break;
                start = dot + 1;
            }
            if (idx != 4 || host.find('.', start) != std::string_view::npos) return std::nullopt;
            is_remote = (octets[0] != 127);
        }

        addr.port = static_cast<uint16_t>(port_val);
        addr.remote = is_remote;
        addr.host_len = static_cast<uint8_t>(colon);
        std::memset(addr.text, 0, sizeof(addr.text));
        std::memcpy(addr.text, value.data(), value.size());
        return addr;
    }
};

enum class Language : int32_t {
    system = 0,
    en     = 1,
    zh_cn  = 2,
    zh_tw  = 3,
    ja     = 4,
    ko     = 5,
    fr     = 6,
    de     = 7,
    es     = 8,
};

enum class Theme : int32_t {
    auto_t = 0,
    light  = 1,
    dark   = 2,
};

enum class DetectMode : int32_t {
    controls = 0,
    windows  = 1,
    elements = 2,
};

enum class ExitAskMode : int32_t {
    never      = 0,
    esc_only   = 1,
    right_only = 2,
    both       = 3,
};

using RecFormat  = record::RecFormat;
using RecQuality = record::RecQuality;
using Hotkey     = actions::Hotkey;
using HotkeySlot = actions::HotkeySlot;
using EditorAction = actions::EditorAction;
using TemporaryKeys = actions::TemporaryKeys;

struct Config {
    // General
    Language language = Language::system;
    Theme theme = Theme::auto_t;
    bool system_dark = false;
    Language system_language = Language::en;
    bool show_tray_icon = true;
    bool autostart = false;
    bool auto_update = false;
    bool open_capture_on_launch = false;
    bool mcp_enabled = true;

    // Capture
    bool quick_save_selection = false;
    bool also_save_on_copy = false;
    bool auto_copy_on_double_click = true;
    int32_t file_name_rule = 0;
    bool app_name_prefix = false;
    int32_t app_title_mode = 0;
    ExitAskMode exit_ask = ExitAskMode::esc_only;
    DetectMode detect_mode = DetectMode::controls;
    bool rotate_selection = true;
    bool remember_tools = true;
    uint8_t shape_tool = 1;
    uint8_t brush_tool = 5;
    uint8_t stroke_choice = 0;
    uint8_t text_style = editor::TEXT_SHADOW;
    uint32_t text_outline_color = 0;
    bool capture_gdi = false;
    bool hdr_output = false;
    bool uniform_arrow = false;
    ImageFormat default_format = SNIP_FORMAT_PNG;

    // Pin
    bool pin_always_on_top = true;
    bool pin_text_enabled = true;
    bool pin_border = true;
    bool pin_shadow = true;
    bool keep_history = true;
    bool cache_history_on_disk = true;

    // Record
    bool rec_follow_save_dir = true;
    RecFormat rec_format = RecFormat::mp4;
    bool rec_hdr = false;
    size_t rec_fps_index = 4;
    RecQuality rec_quality = RecQuality::auto_q;
    int32_t rec_kbps = 8000;
    int32_t rec_countdown = 3;
    bool rec_border = true;
    bool rec_cursor = true;
    bool rec_click_fx = false;
    bool rec_toolbar = true;
    bool rec_include_toolbar = false;
    int32_t rec_audio = 0;

    // Color Picker
    bool picker_hex_default = true;
    bool picker_live = false;

    // OCR
    uint8_t ocr_engine = 0;
    UmiAddress umi_ocr_address{};
    uint8_t ocr_language = 0;
    bool ocr_accurate = true;
    bool ocr_enabled = features::ocr;
    bool ocr_preserve_table = true;

    // Hotkeys & Exclusions
    bool hotkey_priority = true;
    bool yield_hotkey_fullscreen = false;
    char block_apps[1024]{};

    // Fixed-capacity UTF-8 buffers for paths and custom hotkeys
    char pictures[1024]{};
    char last_dir[1024]{};
    char save_dir[1024]{};
    size_t save_dir_len = 0;
    char rec_dir[1024]{};
    size_t rec_dir_len = 0;
    std::array<std::array<char, 32>, actions::HOTKEY_COUNT> hotkeys = init_default_hotkeys();
    std::array<size_t, actions::HOTKEY_COUNT> hotkey_lens = init_default_hotkey_lens();
    std::array<Hotkey, actions::EDITOR_COUNT> editor_keys = actions::DEFAULT_EDITOR_KEYS;
    std::array<uint32_t, PALETTE_SIZE> palette = editor::DEFAULT_PALETTE;

    static std::array<std::array<char, 32>, actions::HOTKEY_COUNT> init_default_hotkeys() noexcept {
        std::array<std::array<char, 32>, actions::HOTKEY_COUNT> out{};
        for (size_t i = 0; i < actions::HOTKEY_COUNT; ++i) {
            auto s = actions::DEFAULT_HOTKEYS[i];
            std::memcpy(out[i].data(), s.data(), s.size());
        }
        return out;
    }

    static std::array<size_t, actions::HOTKEY_COUNT> init_default_hotkey_lens() noexcept {
        std::array<size_t, actions::HOTKEY_COUNT> out{};
        for (size_t i = 0; i < actions::HOTKEY_COUNT; ++i) {
            out[i] = actions::DEFAULT_HOTKEYS[i].size();
        }
        return out;
    }

    EditorAction editor_binding(const KeyEvent* ev) const noexcept {
        return actions::editor_binding(editor_keys, ev);
    }

    std::string_view editor_label(EditorAction action, char buf[32]) const noexcept {
        if (action == EditorAction::none || !actions::editor_available(static_cast<size_t>(action) - 1)) return {};
        Hotkey hk = editor_keys[static_cast<size_t>(action) - 1];
        if (hk.key == 0) return {};
        auto res = hk.label(buf);
        return res.value_or(std::string_view{});
    }

    bool is_dark() const noexcept {
        return theme == Theme::dark || (theme == Theme::auto_t && system_dark);
    }

    Language active_language() const noexcept {
        return language == Language::system ? system_language : language;
    }

    std::string_view effective_key(const TemporaryKeys* overrides, size_t idx) const noexcept {
        if (!actions::global_available(idx)) return "None";
        if (overrides && idx < overrides->size() && (*overrides)[idx][0] != '\0') {
            return std::string_view((*overrides)[idx].data(), strnlen((*overrides)[idx].data(), 32));
        }
        return hotkey_slice(idx);
    }

    std::string_view hotkey_slice(size_t idx) const noexcept {
        if (idx >= actions::HOTKEY_COUNT) return "None";
        size_t n = std::min(hotkey_lens[idx], hotkeys[idx].size());
        return n > 0 ? std::string_view(hotkeys[idx].data(), n) : std::string_view("None");
    }

    void set_hotkey(size_t idx, std::string_view text) noexcept {
        if (idx >= actions::HOTKEY_COUNT) return;
        if (actions::hotkey_slot_required(idx)) {
            auto parsed = Hotkey::parse(text);
            if (!parsed || parsed->key == 0) return;
        }
        size_t n = std::min(text.size(), hotkeys[idx].size() - 1);
        std::memset(hotkeys[idx].data(), 0, hotkeys[idx].size());
        std::memcpy(hotkeys[idx].data(), text.data(), n);
        hotkey_lens[idx] = n;
    }

    static bool set_text(char (&buf)[1024], std::string_view path) noexcept {
        if (path.size() >= sizeof(buf) || !utf8_valid(path)) return false;
        if (path.find_first_of("\0\r\n", 0, 3) != std::string_view::npos) return false;
        std::memcpy(buf, path.data(), path.size());
        buf[path.size()] = '\0';
        return true;
    }

    bool set_dir(bool recording, std::string_view path) noexcept {
        if (!set_text(recording ? rec_dir : save_dir, path)) return false;
        if (recording) rec_dir_len = path.size();
        else save_dir_len = path.size();
        return true;
    }

    const char* output_dir_cstr(bool recording) const noexcept {
        if (recording && !rec_follow_save_dir && rec_dir_len != 0) return rec_dir;
        if (save_dir_len != 0) return save_dir;
        return pictures;
    }

    std::string_view output_dir(bool recording) const noexcept {
        const char* p = output_dir_cstr(recording);
        return std::string_view(p, std::strlen(p));
    }

    std::optional<std::string_view> file_stem(const uint16_t date[6], char* buf, size_t cap) const noexcept {
        const char* prefix = (file_name_rule < 2) ? "sniplite_" : (file_name_rule < 4 ? "Screenshot_" : "");
        const char* dash = ((file_name_rule & 1) == 0 && file_name_rule < 6) ? "-" : "";
        const char* mid = (file_name_rule == 6) ? "" : "_";
        int n = std::snprintf(buf, cap, "%s%04u%s%02u%s%02u%s%02u%s%02u%s%02u",
            prefix, date[0], dash, date[1], dash, date[2], mid, date[3], dash, date[4], dash, date[5]);
        if (n < 0 || static_cast<size_t>(n) >= cap) return std::nullopt;
        return std::string_view(buf, static_cast<size_t>(n));
    }

    void restore_page_defaults(uint32_t page_index) noexcept {
        const Config def{};
        switch (page_index) {
            case 0:
                language = def.language;
                theme = def.theme;
                show_tray_icon = def.show_tray_icon;
                autostart = def.autostart;
                mcp_enabled = def.mcp_enabled;
                open_capture_on_launch = def.open_capture_on_launch;
                break;
            case 1:
                set_dir(false, "");
                quick_save_selection = def.quick_save_selection;
                also_save_on_copy = def.also_save_on_copy;
                auto_copy_on_double_click = def.auto_copy_on_double_click;
                file_name_rule = def.file_name_rule;
                app_name_prefix = def.app_name_prefix;
                app_title_mode = def.app_title_mode;
                exit_ask = def.exit_ask;
                detect_mode = def.detect_mode;
                rotate_selection = def.rotate_selection;
                remember_tools = def.remember_tools;
                shape_tool = def.shape_tool;
                brush_tool = def.brush_tool;
                stroke_choice = def.stroke_choice;
                text_style = def.text_style;
                text_outline_color = def.text_outline_color;
                palette = def.palette;
                capture_gdi = def.capture_gdi;
                hdr_output = def.hdr_output;
                default_format = def.default_format;
                uniform_arrow = def.uniform_arrow;
                break;
            case 2:
                pin_always_on_top = def.pin_always_on_top;
                pin_text_enabled = def.pin_text_enabled;
                pin_border = def.pin_border;
                pin_shadow = def.pin_shadow;
                keep_history = def.keep_history;
                break;
            case 3:
                rec_follow_save_dir = def.rec_follow_save_dir;
                set_dir(true, "");
                rec_format = def.rec_format;
                rec_hdr = def.rec_hdr;
                rec_fps_index = def.rec_fps_index;
                rec_quality = def.rec_quality;
                rec_kbps = def.rec_kbps;
                rec_countdown = def.rec_countdown;
                rec_border = def.rec_border;
                rec_cursor = def.rec_cursor;
                rec_click_fx = def.rec_click_fx;
                rec_toolbar = def.rec_toolbar;
                rec_include_toolbar = def.rec_include_toolbar;
                rec_audio = def.rec_audio;
                break;
            case 4:
                picker_hex_default = def.picker_hex_default;
                picker_live = def.picker_live;
                break;
            case 5:
                ocr_engine = def.ocr_engine;
                ocr_language = def.ocr_language;
                ocr_accurate = def.ocr_accurate;
                ocr_enabled = def.ocr_enabled;
                ocr_preserve_table = def.ocr_preserve_table;
                break;
            case 6:
                hotkey_priority = def.hotkey_priority;
                yield_hotkey_fullscreen = def.yield_hotkey_fullscreen;
                block_apps[0] = '\0';
                hotkeys = def.hotkeys;
                hotkey_lens = def.hotkey_lens;
                editor_keys = def.editor_keys;
                break;
            case 8:
                auto_update = def.auto_update;
                break;
            default: break;
        }
    }

    struct Tools {
        std::array<uint32_t, PALETTE_SIZE> palette;
        bool picker_hex_default;
        bool uniform_arrow;
        uint8_t shape_tool;
        uint8_t brush_tool;
        uint8_t stroke_choice;
        uint8_t text_style;
        uint32_t text_outline_color;
    };

    bool arrow_uniform() const noexcept {
        return stroke_choice >= 3 ? (stroke_choice >= 6) : uniform_arrow;
    }

    Tools tools() const noexcept {
        return Tools{
            palette,
            picker_hex_default,
            arrow_uniform(),
            shape_tool,
            brush_tool,
            stroke_choice,
            text_style,
            text_outline_color,
        };
    }

    bool tool_settings_changed(const Tools& saved) const noexcept {
        return picker_hex_default != saved.picker_hex_default ||
               arrow_uniform() != saved.uniform_arrow ||
               text_outline_color != saved.text_outline_color ||
               palette != saved.palette ||
               (remember_tools && (shape_tool != saved.shape_tool ||
                                   brush_tool != saved.brush_tool ||
                                   stroke_choice != saved.stroke_choice ||
                                   text_style != saved.text_style));
    }

    size_t frame_rate_index() const noexcept {
        return record::rec_format_rate_index(rec_format, rec_fps_index);
    }
};

} // namespace snip::config
