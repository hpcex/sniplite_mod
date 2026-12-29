#include "core/ini.hpp"

#include "core/action.hpp"
#include "editor/tools.hpp"
#include "features.hpp"
#include "platform_types.hpp"
#include "record/settings.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string_view>

namespace snip::ini {

namespace {

using Config = config::Config;
using Text = std::string_view;

constexpr Text kBom = "\xef\xbb\xbf";

inline bool eq(Text a, Text b) noexcept {
    return ascii_iequals(a, b);
}

inline void hex_rgb(uint32_t rgb, char out[6]) noexcept {
    static constexpr char kHex[] = "0123456789ABCDEF";
    uint32_t value = rgb;
    for (size_t i = 0; i < 6; ++i) {
        out[5 - i] = kHex[value & 15u];
        value >>= 4;
    }
}

inline std::optional<uint8_t> char_to_digit(char c, uint8_t base) noexcept {
    uint8_t d = 255;
    if (c >= '0' && c <= '9') d = static_cast<uint8_t>(c - '0');
    else if (c >= 'a' && c <= 'f') d = static_cast<uint8_t>(10 + (c - 'a'));
    else if (c >= 'A' && c <= 'F') d = static_cast<uint8_t>(10 + (c - 'A'));
    if (d < base) return d;
    return std::nullopt;
}

constexpr std::array<Text, 9> kLanguages = { "auto", "en", "zh-CN", "zh-TW", "ja", "ko", "fr", "de", "es" };
constexpr std::array<Text, 7> kOcrEngines = { "tiny", "small", "korean", "system", "umi", "space", "vision" };
constexpr std::array<Text, 3> kThemes = { "auto", "light", "dark" };
constexpr std::array<Text, 3> kDetects = { "controls", "windows", "elements" };
constexpr std::array<Text, 4> kQuality = { "auto", "small", "high", "custom" };
constexpr std::array<Text, 4> kAudio = { "off", "system", "mic", "both" };
constexpr std::array<Text, 3> kPatterns = { "solid", "dashed", "dotted" };
constexpr std::array<Text, 3> kShapes = { "rectangle", "ellipse", "star" };
constexpr std::array<uint8_t, 3> kShapeIds = { 1, 2, 12 };
constexpr std::array<Text, 7> kFilenames = {
    "sniplite_yyyy-MM-dd_HH-mm-ss",   "sniplite_yyyyMMdd_HHmmss",
    "Screenshot_yyyy-MM-dd_HH-mm-ss", "Screenshot_yyyyMMdd_HHmmss",
    "yyyy-MM-dd_HH-mm-ss",            "yyyyMMdd_HHmmss",
    "yyyyMMddHHmmss",
};
constexpr std::array<Text, actions::HOTKEY_COUNT> kHotkeys = {
    "hotkey",        "copy_hotkey",   "quick_hotkey",   "pin_hotkey",      "toggle_hotkey",
    "pick_hotkey",   "record_hotkey", "ocr_hotkey",     "ocr_copy_hotkey", "long_hotkey",
    "window_hotkey", "size_hotkey",   "restore_hotkey",
};

enum class Key : uint8_t {
    lang = 0,
    theme,
    tray,
    autostart,
    auto_update,
    open_capture,
    mcp_enabled,
    save_dir,
    quick_save_selection,
    also_save,
    double_click_copy,
    file_name,
    app_name,
    app_title,
    exit_ask,
    exit_ask_right,
    detect,
    rotate,
    remember_tools,
    capture,
    hdr_output,
    image_format,
    pin_top,
    pin_text,
    pin_border,
    pin_shadow,
    keep_history,
    cache_history_on_disk,
    rec_dir,
    rec_previous,
    last_dir,
    block_apps,
    rec_format,
    rec_hdr,
    rec_fps,
    rec_quality,
    rec_kbps,
    rec_countdown,
    rec_border,
    rec_cursor,
    rec_audio,
    rec_click_fx,
    rec_toolbar,
    rec_include_toolbar,
    color_hex,
    picker_live,
    ocr_engine,
    umi_ocr_address,
    ocr_language,
    ocr_accurate,
    ocr_enabled,
    ocr_preserve_table,
    hotkey_priority,
    block_fullscreen,
    tool_shape,
    tool_brush,
    tool_stroke,
    tool_line_pattern,
    tool_arrow_head,
    tool_arrow_pattern,
    tool_text_bold,
    tool_text_italic,
    tool_text_shadow,
    tool_text_outline,
    tool_text_outline_color,
    kKeyCount,
};

constexpr size_t kHk = static_cast<size_t>(Key::kKeyCount);
constexpr size_t kBind = kHk + kHotkeys.size();
constexpr size_t kSwatch = kBind + actions::EDITOR_COUNT;
constexpr size_t kCount = kSwatch + PALETTE_SIZE;

constexpr std::array<Text, kHk> kKeyNames = {
    "lang",
    "theme",
    "tray",
    "autostart",
    "auto_update",
    "open_capture",
    "mcp_enabled",
    "save_dir",
    "quick_save_selection",
    "also_save",
    "double_click_copy",
    "file_name",
    "app_name",
    "app_title",
    "exit_ask",
    "exit_ask_right",
    "detect",
    "rotate",
    "remember_tools",
    "capture",
    "hdr_output",
    "image_format",
    "pin_top",
    "pin_text",
    "pin_border",
    "pin_shadow",
    "keep_history",
    "cache_history_on_disk",
    "rec_dir",
    "rec_previous",
    "last_dir",
    "block_apps",
    "rec_format",
    "rec_hdr",
    "rec_fps",
    "rec_quality",
    "rec_kbps",
    "rec_countdown",
    "rec_border",
    "rec_cursor",
    "rec_audio",
    "rec_click_fx",
    "rec_toolbar",
    "rec_include_toolbar",
    "color_hex",
    "picker_live",
    "ocr_engine",
    "umi_ocr_address",
    "ocr_language",
    "ocr_accurate",
    "ocr_enabled",
    "ocr_preserve_table",
    "hotkey_priority",
    "block_fullscreen",
    "tool_shape",
    "tool_brush",
    "tool_stroke",
    "tool_line_pattern",
    "tool_arrow_head",
    "tool_arrow_pattern",
    "tool_text_bold",
    "tool_text_italic",
    "tool_text_shadow",
    "tool_text_outline",
    "tool_text_outline_color",
};

constexpr std::array<Text, actions::EDITOR_COUNT> kBindNames = {
    "bind_copy",    "bind_save",      "bind_pin",      "bind_ocr",    "bind_ocr_copy", "bind_scroll",
    "bind_record",  "bind_gif",       "bind_size",     "bind_undo",   "bind_redo",     "bind_monitor",
    "bind_rect",    "bind_ellipse",   "bind_line",     "bind_arrow",  "bind_pen",      "bind_marker",
    "bind_mosaic",  "bind_text",      "bind_number",   "bind_spotlight", "bind_magnify", "bind_color",
};

constexpr std::array<Text, PALETTE_SIZE> kSwatchNames = {
    "swatch_1", "swatch_2", "swatch_3", "swatch_4",
    "swatch_5", "swatch_6", "swatch_7", "swatch_8",
};

struct FlagEntry {
    Key key;
    bool Config::* field;
};

constexpr std::array<FlagEntry, 31> kFlags = {{
    { Key::tray, &Config::show_tray_icon },
    { Key::autostart, &Config::autostart },
    { Key::auto_update, &Config::auto_update },
    { Key::open_capture, &Config::open_capture_on_launch },
    { Key::also_save, &Config::also_save_on_copy },
    { Key::double_click_copy, &Config::auto_copy_on_double_click },
    { Key::app_name, &Config::app_name_prefix },
    { Key::rotate, &Config::rotate_selection },
    { Key::remember_tools, &Config::remember_tools },
    { Key::hdr_output, &Config::hdr_output },
    { Key::pin_top, &Config::pin_always_on_top },
    { Key::pin_text, &Config::pin_text_enabled },
    { Key::pin_border, &Config::pin_border },
    { Key::pin_shadow, &Config::pin_shadow },
    { Key::rec_border, &Config::rec_border },
    { Key::rec_cursor, &Config::rec_cursor },
    { Key::rec_click_fx, &Config::rec_click_fx },
    { Key::rec_toolbar, &Config::rec_toolbar },
    { Key::rec_include_toolbar, &Config::rec_include_toolbar },
    { Key::color_hex, &Config::picker_hex_default },
    { Key::picker_live, &Config::picker_live },
    { Key::ocr_accurate, &Config::ocr_accurate },
    { Key::ocr_enabled, &Config::ocr_enabled },
    { Key::hotkey_priority, &Config::hotkey_priority },
    { Key::ocr_preserve_table, &Config::ocr_preserve_table },
    { Key::mcp_enabled, &Config::mcp_enabled },
    { Key::cache_history_on_disk, &Config::cache_history_on_disk },
    { Key::keep_history, &Config::keep_history },
    { Key::block_fullscreen, &Config::yield_hotkey_fullscreen },
    { Key::quick_save_selection, &Config::quick_save_selection },
    { Key::rec_hdr, &Config::rec_hdr },
}};

Text name_at(size_t id) noexcept {
    if (id < kHk) return kKeyNames[id];
    if (id < kBind) return kHotkeys[id - kHk];
    if (id < kSwatch) return kBindNames[id - kBind];
    return kSwatchNames[id - kSwatch];
}

std::optional<uint8_t> key_id(Text key) noexcept {
    for (size_t id = 0; id < kCount; ++id) {
        if (eq(name_at(id), key)) return static_cast<uint8_t>(id);
    }
    return std::nullopt;
}

template <size_t N>
std::optional<uint8_t> index_of(const std::array<Text, N>& words, Text value) noexcept {
    for (size_t i = 0; i < N; ++i) {
        if (eq(value, words[i])) return static_cast<uint8_t>(i);
    }
    return std::nullopt;
}

std::optional<uint32_t> decimal(Text value) noexcept {
    if (value.empty()) return std::nullopt;
    uint32_t n = 0;
    for (char c : value) {
        if (c < '0' || c > '9' || n > 200000u) return std::nullopt;
        n = n * 10u + static_cast<uint32_t>(c - '0');
    }
    return n;
}

// Windows profile integers allow signs, a hexadecimal prefix and trailing comments.
bool parse_boolean(Text value, bool preview) noexcept {
    if (preview && (eq(value, "true") || eq(value, "yes"))) return true;
    size_t p = (!value.empty() && (value[0] == '-' || value[0] == '+')) ? 1 : 0;
    bool hex = (value.size() >= p + 2 && eq(value.substr(p, 2), "0x"));
    if (hex) p += 2;
    uint8_t base = hex ? 16 : 10;
    uint32_t n = 0;
    for (size_t i = p; i < value.size(); ++i) {
        auto d = char_to_digit(value[i], base);
        if (!d) break;
        n = static_cast<uint32_t>(n * base + *d);
    }
    return n != 0;
}

std::optional<uint8_t> preview_key(Text key) noexcept {
    struct Alias { Text name; Key key; };
    static constexpr std::array<Alias, 13> kAliases = {{
        { "language", Key::lang },
        { "name_rule", Key::file_name },
        { "low_memory", Key::capture },
        { "capture_gdi", Key::capture },
        { "pin_always_on_top", Key::pin_top },
        { "pin_text_enabled", Key::pin_text },
        { "picker_hex_default", Key::color_hex },
        { "yield_hotkey_fullscreen", Key::block_fullscreen },
        { "shape_tool", Key::tool_shape },
        { "brush_tool", Key::tool_brush },
        { "stroke_choice", Key::tool_stroke },
        { "uniform_arrow", Key::tool_arrow_head },
        { "rec_follow_save", Key::rec_previous },
    }};
    for (const auto& pair : kAliases) {
        if (eq(key, pair.name)) return static_cast<uint8_t>(pair.key);
    }
    if (key.starts_with("hotkey_")) {
        auto n = decimal(key.substr(7));
        if (n && *n < kHotkeys.size()) return static_cast<uint8_t>(kHk + *n);
        return std::nullopt;
    }
    if (key.starts_with("color_")) {
        auto n = decimal(key.substr(6));
        if (n && *n < (kCount - kSwatch)) return static_cast<uint8_t>(kSwatch + *n);
        return std::nullopt;
    }
    return key_id(key);
}

template <size_t N>
std::optional<uint8_t> choice(Text value, const std::array<Text, N>& words, bool preview) noexcept {
    if (!preview) return index_of(words, value);
    auto n = decimal(value);
    if (!n || *n >= N) return std::nullopt;
    return static_cast<uint8_t>(*n);
}

uint8_t style_bit(Key key) noexcept {
    switch (key) {
        case Key::tool_text_bold:    return editor::TEXT_BOLD;
        case Key::tool_text_italic:  return editor::TEXT_ITALIC;
        case Key::tool_text_outline: return editor::TEXT_OUTLINE;
        default:                     return editor::TEXT_SHADOW;
    }
}

bool available(size_t id) noexcept {
    if (features::update || id >= kSwatch) return true;
    if (id >= kBind) return actions::editor_available(id - kBind);
    if (id >= kHk) return actions::global_available(id - kHk);
    switch (static_cast<Key>(id)) {
        case Key::rec_dir:
        case Key::rec_previous:
        case Key::rec_format:
        case Key::rec_hdr:
        case Key::rec_fps:
        case Key::rec_quality:
        case Key::rec_kbps:
        case Key::rec_countdown:
        case Key::rec_border:
        case Key::rec_cursor:
        case Key::rec_audio:
        case Key::rec_click_fx:
        case Key::rec_toolbar:
        case Key::rec_include_toolbar:
            return features::record;
        case Key::ocr_engine:
        case Key::umi_ocr_address:
        case Key::ocr_accurate:
        case Key::ocr_language:
        case Key::ocr_enabled:
        case Key::ocr_preserve_table:
            return features::ocr;
        case Key::mcp_enabled:
            return features::mcp;
        case Key::auto_update:
            return features::update;
        default:
            return true;
    }
}

void apply(Config* cfg, uint8_t id, Text value, bool preview) noexcept {
    if (!available(id)) return;
    if (id >= kSwatch || id == static_cast<uint8_t>(Key::tool_text_outline_color)) {
        Text rgb = (value.size() == 7 && value[0] == '#') ? value.substr(1) : value;
        if ((!preview && rgb.size() != 6) || rgb.empty() || rgb.size() > 6) return;
        uint32_t parsed = 0;
        for (char c : rgb) {
            auto d = char_to_digit(c, 16);
            if (!d) return;
            parsed = (parsed << 4) | *d;
        }
        if (id >= kSwatch) cfg->palette[id - kSwatch] = parsed;
        else cfg->text_outline_color = parsed;
        return;
    }
    if (id >= kHk) {
        auto parsed = actions::Hotkey::parse(value);
        if (!parsed) return;
        if (id >= kBind) {
            auto ek = actions::editor_key(parsed->key, parsed->modifiers);
            if (!ek) return;
            cfg->editor_keys[id - kBind] = *ek;
        } else {
            char buf[32]{};
            auto lbl = parsed->label(buf);
            if (!lbl) return;
            cfg->set_hotkey(id - kHk, *lbl);
        }
        return;
    }
    const Key key = static_cast<Key>(id);
    if (key == Key::last_dir || key == Key::block_apps) {
        (void)Config::set_text(key == Key::last_dir ? cfg->last_dir : cfg->block_apps, value);
        return;
    }
    if (key == Key::save_dir || key == Key::rec_dir) {
        if (cfg->set_dir(key == Key::rec_dir, value) && key == Key::rec_dir && !preview) {
            cfg->rec_follow_save_dir = value.empty();
        }
        return;
    }
    if (key == Key::rec_previous) {
        if (preview) {
            cfg->rec_follow_save_dir = parse_boolean(value, true);
        } else if (cfg->rec_follow_save_dir) {
            (void)cfg->set_dir(true, value);
        }
        return;
    }
    if constexpr (features::ocr) {
        if (key == Key::umi_ocr_address) {
            cfg->umi_ocr_address = config::UmiAddress::parse(value).value_or(config::UmiAddress{});
            return;
        }
    }
    if (value.empty() || value.size() >= 64) return;
    for (const auto& flag : kFlags) {
        if (key == flag.key) {
            cfg->*(flag.field) = parse_boolean(value, preview);
            return;
        }
    }
    switch (key) {
        case Key::lang:
            cfg->language = static_cast<config::Language>(choice(value, kLanguages, preview).value_or(0));
            break;
        case Key::theme:
            if (auto c = choice(value, kThemes, preview)) cfg->theme = static_cast<config::Theme>(*c);
            break;
        case Key::file_name:
            if (auto c = choice(value, kFilenames, preview)) cfg->file_name_rule = *c;
            break;
        case Key::app_title:
            cfg->app_title_mode = parse_boolean(value, preview) ? 1 : 0;
            break;
        case Key::exit_ask:
        case Key::exit_ask_right:
            if (preview) {
                auto n = decimal(value);
                if (n && *n <= 3) cfg->exit_ask = static_cast<config::ExitAskMode>(*n);
            } else {
                int32_t mask = (key == Key::exit_ask) ? 1 : 2;
                int32_t cur = static_cast<int32_t>(cfg->exit_ask);
                cfg->exit_ask = static_cast<config::ExitAskMode>((cur & ~mask) | (parse_boolean(value, false) ? mask : 0));
            }
            break;
        case Key::ocr_engine:
            if (auto c = choice(value, kOcrEngines, preview)) cfg->ocr_engine = *c;
            break;
        case Key::ocr_language:
            if (auto c = choice(value, kLanguages, preview)) cfg->ocr_language = *c;
            break;
        case Key::detect:
            if (auto c = choice(value, kDetects, preview)) cfg->detect_mode = static_cast<config::DetectMode>(*c);
            break;
        case Key::capture:
            cfg->capture_gdi = preview ? parse_boolean(value, true) : eq(value, "gdi");
            break;
        case Key::image_format:
            cfg->default_format = (eq(value, "jpg") || eq(value, "jpeg") || eq(value, "1")) ? SNIP_FORMAT_JPEG : SNIP_FORMAT_PNG;
            break;
        case Key::rec_format:
            if (auto c = choice(value, record::kRecFormatNames, preview)) {
                if (auto f = record::rec_format_from_index(*c)) cfg->rec_format = *f;
            }
            break;
        case Key::rec_audio:
            if (auto c = choice(value, kAudio, preview)) cfg->rec_audio = *c;
            break;
        case Key::rec_quality:
            if (auto c = choice(value, kQuality, preview)) cfg->rec_quality = static_cast<record::RecQuality>(*c);
            break;
        case Key::rec_fps: {
            auto n = decimal(value);
            if (!n || *n > 60) return;
            if (preview) {
                for (size_t i = 0; i < record::FPS_IDS.size(); ++i) {
                    if (record::FPS_IDS[i] == static_cast<uint8_t>(*n)) {
                        cfg->rec_fps_index = i;
                        return;
                    }
                }
            } else {
                for (size_t i = 0; i < record::RECORD_FPS.size(); ++i) {
                    if (record::RECORD_FPS[i] == static_cast<int32_t>(*n)) {
                        cfg->rec_fps_index = i;
                        return;
                    }
                }
            }
            break;
        }
        case Key::rec_countdown:
            if (auto n = decimal(value); n && *n <= 9) cfg->rec_countdown = static_cast<int32_t>(*n);
            break;
        case Key::rec_kbps:
            if (auto n = decimal(value); n && *n >= 100 && *n <= 200000) cfg->rec_kbps = static_cast<int32_t>(*n);
            break;
        case Key::tool_shape:
            if (preview) {
                auto n = decimal(value);
                if (!n) return;
                for (uint8_t shape : kShapeIds) {
                    if (*n == shape) {
                        cfg->shape_tool = shape;
                        break;
                    }
                }
            } else if (auto idx = index_of(kShapes, value)) {
                cfg->shape_tool = kShapeIds[*idx];
            }
            break;
        case Key::tool_brush:
            if (preview) {
                if (auto n = decimal(value); n && (*n == 5 || *n == 6)) cfg->brush_tool = static_cast<uint8_t>(*n);
            } else {
                cfg->brush_tool = eq(value, "marker") ? 6 : 5;
            }
            break;
        case Key::tool_stroke:
            if (preview) {
                if (auto n = decimal(value); n && *n <= 8) cfg->stroke_choice = static_cast<uint8_t>(*n);
            } else {
                cfg->stroke_choice = eq(value, "arrow") ? 3 : 0;
            }
            break;
        case Key::tool_line_pattern:
            if (cfg->stroke_choice < 3) {
                if (auto idx = index_of(kPatterns, value)) cfg->stroke_choice = *idx;
            }
            break;
        case Key::tool_arrow_head:
            cfg->uniform_arrow = preview ? parse_boolean(value, true) : eq(value, "uniform");
            if (!preview && cfg->stroke_choice >= 3 && cfg->uniform_arrow) cfg->stroke_choice = 6;
            break;
        case Key::tool_arrow_pattern:
            if (cfg->stroke_choice >= 3) {
                if (auto idx = index_of(kPatterns, value)) cfg->stroke_choice = static_cast<uint8_t>(cfg->stroke_choice + *idx);
            }
            break;
        case Key::tool_text_bold:
        case Key::tool_text_italic:
        case Key::tool_text_shadow:
        case Key::tool_text_outline: {
            uint8_t bit = style_bit(key);
            if (eq(value, "on")) cfg->text_style |= bit;
            else if (eq(value, "off")) cfg->text_style &= static_cast<uint8_t>(~bit);
            break;
        }
        default:
            break;
    }
}

inline Text digit(bool b) noexcept {
    return b ? "1" : "0";
}

std::optional<Text> render(const Config* cfg, size_t id, char buf[32]) noexcept {
    if (!available(id)) return std::nullopt;
    if (id >= kSwatch || id == static_cast<size_t>(Key::tool_text_outline_color)) {
        uint32_t color = (id >= kSwatch) ? cfg->palette[id - kSwatch] : cfg->text_outline_color;
        hex_rgb(color, buf);
        return Text(buf, 6);
    }
    if (id >= kBind) return cfg->editor_keys[id - kBind].label(buf);
    if (id >= kHk) {
        Text value = cfg->hotkey_slice(id - kHk);
        size_t pos = value.find("Cmd+");
        if (pos != Text::npos && value.size() <= 32) {
            std::memcpy(buf, value.data(), value.size());
            std::memcpy(buf + pos, "Win", 3);
            return Text(buf, value.size());
        }
        return value;
    }
    const Key key = static_cast<Key>(id);
    for (const auto& flag : kFlags) {
        if (key == flag.key) return digit(cfg->*(flag.field));
    }
    switch (key) {
        case Key::lang:
            return kLanguages[static_cast<size_t>(cfg->language)];
        case Key::theme:
            return kThemes[static_cast<size_t>(cfg->theme)];
        case Key::save_dir:
            return Text(cfg->save_dir, cfg->save_dir_len);
        case Key::last_dir:
            return Text(cfg->last_dir, strnlen(cfg->last_dir, sizeof(cfg->last_dir)));
        case Key::block_apps:
            return Text(cfg->block_apps, strnlen(cfg->block_apps, sizeof(cfg->block_apps)));
        case Key::rec_dir:
            return cfg->rec_follow_save_dir ? Text("") : Text(cfg->rec_dir, cfg->rec_dir_len);
        case Key::rec_previous:
            return cfg->rec_follow_save_dir ? std::optional<Text>(Text(cfg->rec_dir, cfg->rec_dir_len)) : std::nullopt;
        case Key::file_name:
            return kFilenames[static_cast<size_t>(cfg->file_name_rule)];
        case Key::app_title:
            return digit(cfg->app_title_mode != 0);
        case Key::exit_ask:
            return digit((static_cast<int32_t>(cfg->exit_ask) & 1) != 0);
        case Key::exit_ask_right:
            return digit((static_cast<int32_t>(cfg->exit_ask) & 2) != 0);
        case Key::ocr_engine:
            return kOcrEngines[cfg->ocr_engine];
        case Key::umi_ocr_address:
            if (!features::ocr || eq(cfg->umi_ocr_address.slice(), config::UmiAddress::kDefaultText)) return std::nullopt;
            return cfg->umi_ocr_address.slice();
        case Key::ocr_language:
            return kLanguages[cfg->ocr_language];
        case Key::detect:
            return kDetects[static_cast<size_t>(cfg->detect_mode)];
        case Key::capture:
            return cfg->capture_gdi ? "gdi" : "dxgi";
        case Key::image_format:
            return cfg->default_format == SNIP_FORMAT_JPEG ? "jpg" : "png";
        case Key::rec_format:
            return record::kRecFormatNames[static_cast<size_t>(cfg->rec_format)];
        case Key::rec_audio:
            return kAudio[static_cast<size_t>(cfg->rec_audio)];
        case Key::rec_quality:
            return kQuality[static_cast<size_t>(cfg->rec_quality)];
        case Key::rec_fps:
        case Key::rec_countdown:
        case Key::rec_kbps: {
            int32_t v = (key == Key::rec_fps) ? record::RECORD_FPS[cfg->rec_fps_index]
                        : (key == Key::rec_countdown ? cfg->rec_countdown : cfg->rec_kbps);
            int n = std::snprintf(buf, 32, "%d", v);
            return Text(buf, static_cast<size_t>(n));
        }
        case Key::tool_shape: {
            size_t idx = 0;
            for (size_t i = 0; i < kShapeIds.size(); ++i) {
                if (kShapeIds[i] == cfg->shape_tool) {
                    idx = i;
                    break;
                }
            }
            return kShapes[idx];
        }
        case Key::tool_brush:
            return cfg->brush_tool == 6 ? "marker" : "pen";
        case Key::tool_stroke:
            return cfg->stroke_choice >= 3 ? "arrow" : "line";
        case Key::tool_line_pattern:
            return cfg->stroke_choice < 3 ? std::optional<Text>(kPatterns[cfg->stroke_choice]) : std::nullopt;
        case Key::tool_arrow_pattern:
            return cfg->stroke_choice >= 3 ? std::optional<Text>(kPatterns[cfg->stroke_choice % 3]) : std::nullopt;
        case Key::tool_arrow_head:
            return cfg->arrow_uniform() ? "uniform" : "tapered";
        case Key::tool_text_bold:
        case Key::tool_text_italic:
        case Key::tool_text_shadow:
        case Key::tool_text_outline:
            return (cfg->text_style & style_bit(key)) != 0 ? "on" : "off";
        default:
            return std::nullopt;
    }
}

struct Lines {
    Text text;
    size_t pos = 0;

    std::optional<Text> next() noexcept {
        size_t start = pos;
        if (start == text.size()) return std::nullopt;
        size_t nl = text.find_first_of("\r\n", start);
        size_t n = (nl == Text::npos) ? text.size() : nl;
        pos = n;
        if (n < text.size() && text[n] == '\r') ++pos;
        if (pos < text.size() && text[pos] == '\n') ++pos;
        return trim_ws(text.substr(start, n - start));
    }
};

struct Section {
    enum class Kind { empty, unknown, preview, sniplite };

    size_t header = 0;
    size_t preamble = 0;
    size_t start = 0;
    size_t end = 0;
    Kind kind = Kind::empty;

    static Section find(Text text) noexcept {
        Section s{};
        s.end = text.size();
        Lines lines{ text, 0 };
        bool inside = false;
        size_t first = text.size();
        while (true) {
            size_t line_start = lines.pos;
            auto line_opt = lines.next();
            if (!line_opt) break;
            Text line = *line_opt;
            if (line.empty() || line[0] == ';' || line[0] == '#') continue;
            if (s.kind == Kind::empty) {
                first = line_start;
                s.kind = Kind::unknown;
            }
            if (line[0] != '[') continue;
            size_t close = line.find(']');
            if (close == Text::npos) continue;
            if (inside) {
                s.end = line_start;
                if (s.kind == Kind::sniplite) break;
                inside = false;
            }
            Text name = trim_ws(line.substr(1, close - 1));
            bool native = eq(name, "sniplite");
            if (native || (s.kind != Kind::preview && eq(name, "sniplite-next"))) {
                s = Section{ line_start, 0, lines.pos, text.size(), native ? Kind::sniplite : Kind::preview };
                inside = true;
            } else if (s.kind == Kind::unknown) {
                s.end = std::min(s.end, line_start);
            }
        }
        if (s.kind == Kind::empty || s.header == first) s.preamble = first;
        return s;
    }
};

struct Entry {
    Text key;
    Text value;

    static std::optional<Entry> read(Text line) noexcept {
        if (line.empty() || line[0] == '#' || line[0] == ';') return std::nullopt;
        size_t pos = line.find('=');
        if (pos == Text::npos) return std::nullopt;
        Text key = line.substr(0, pos);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.remove_suffix(1);
        Text value = line.substr(pos + 1);
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.front() == value.back()) {
            value = value.substr(1, value.size() - 2);
        }
        return Entry{ key, value };
    }
};

std::optional<Text> changed(const Config* cfg, const Config* old, size_t id, char buf[32]) noexcept {
    auto value = render(cfg, id, buf);
    if (!value) return std::nullopt;
    char scratch[32]{};
    auto before = render(old, id, scratch);
    if (!before) return value;
    return (*value == *before) ? std::nullopt : value;
}

struct Entries {
    std::array<std::optional<Text>, kCount> values{};
    std::array<uint8_t, kCount> order{};
    std::array<bool, actions::HOTKEY_COUNT> repair{};
    bool legacy_history = false;
    size_t len = 0;

    void load(Config* cfg, Text section, bool preview) noexcept {
        std::optional<Text> quick;
        Lines lines{ section, 0 };
        while (auto line = lines.next()) {
            auto entry = Entry::read(*line);
            if (!entry) continue;
            if (eq(entry->key, "save_history")) legacy_history = true;
            if (!quick && eq(entry->key, "quick_dir")) quick = entry->value;
            auto id_opt = preview ? preview_key(entry->key) : key_id(entry->key);
            if (!id_opt) continue;
            uint8_t id = *id_opt;
            if (values[id].has_value()) continue;
            values[id] = entry->value;
            order[len++] = id;
        }
        if (!preview) cfg->auto_update = features::update;
        if (!values[static_cast<size_t>(Key::save_dir)].has_value() && quick) {
            (void)cfg->set_dir(false, *quick);
        }
        for (size_t i = 0; i < kCount; ++i) {
            if (values[i]) apply(cfg, static_cast<uint8_t>(i), *values[i], preview);
        }
        for (size_t slot = 0; slot < actions::HOTKEY_COUNT; ++slot) {
            if (!actions::hotkey_slot_required(slot)) continue;
            auto saved = actions::Hotkey::parse(values[kHk + slot].value_or(Text{}));
            repair[slot] = !saved || saved->key == 0;
            for (size_t other = 0; other < actions::HOTKEY_COUNT; ++other) {
                if (!actions::global_available(other) || actions::hotkey_slot_required(other)) continue;
                if (cfg->hotkey_slice(slot) == cfg->hotkey_slice(other)) {
                    cfg->set_hotkey(other, "None");
                    repair[other] = true;
                }
            }
        }
    }

    std::optional<Text> replacement(const Config* cfg, const Config* old, const Config* disk, size_t id, char tmp[32]) const noexcept {
        if (id >= kHk && id < kBind && repair[id - kHk] &&
            cfg->hotkey_slice(id - kHk) == disk->hotkey_slice(id - kHk)) {
            return render(cfg, id, tmp);
        }
        return changed(cfg, old, id, tmp);
    }
};

Text without_bom(Text text) noexcept {
    return text.starts_with(kBom) ? text.substr(kBom.size()) : text;
}

std::optional<Section> checked(Text text) noexcept {
    if (text.find('\0') != Text::npos || !utf8_valid(text)) return std::nullopt;
    Section s = Section::find(text);
    if (s.kind == Section::Kind::unknown) return std::nullopt;
    return s;
}

struct Output {
    char* buf = nullptr;
    size_t cap = 0;
    size_t len = 0;

    bool add(Text value) noexcept {
        if (value.size() > cap - len) return false;
        if (!value.empty()) std::memcpy(buf + len, value.data(), value.size());
        len += value.size();
        return true;
    }

    void drop_legacy_history(size_t start) noexcept {
        Text view(buf + start, len - start);
        Lines lines{ view, 0 };
        len = start;
        while (true) {
            size_t pos = lines.pos;
            auto line = lines.next();
            if (!line) break;
            if (auto entry = Entry::read(*line)) {
                if (eq(entry->key, "save_history")) continue;
            }
            Text raw = view.substr(pos, lines.pos - pos);
            if (!raw.empty()) std::memmove(buf + len, raw.data(), raw.size());
            len += raw.size();
        }
    }

    bool newline(Text eol) noexcept {
        if (len != 0 && buf[len - 1] != '\n' && buf[len - 1] != '\r') return add(eol);
        return true;
    }

    bool setting(Text value, bool quoted) noexcept {
        if (value.find_first_of("\0\r\n", 0, 3) != Text::npos) return false;
        bool quote = !quoted && (trim_ws(value).size() != value.size() ||
            (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front()));
        if (quote && !add("\"")) return false;
        if (!add(value)) return false;
        if (quote && !add("\"")) return false;
        return true;
    }
};

} // namespace

bool valid(Text text) noexcept {
    return checked(without_bom(text)).has_value();
}

void parse(Config* cfg, Text original) noexcept {
    if (!cfg) return;
    Text body = without_bom(original);
    Section section = Section::find(body);
    Entries entries{};
    entries.load(cfg, body.substr(section.start, section.end - section.start), section.kind != Section::Kind::sniplite);
}

std::optional<Text> merge(const Config* cfg, const Config* baseline, Text original, char* buf, size_t cap) noexcept {
    if (!cfg || (!buf && cap > 0)) return std::nullopt;
    Text text = without_bom(original);
    size_t prefix = original.size() - text.size();
    auto s_opt = checked(text);
    if (!s_opt) return std::nullopt;
    const Section s = *s_opt;

    Text eol = "\r\n";
    if (size_t p = text.find_first_of("\r\n"); p != Text::npos) {
        eol = text.substr(p).starts_with("\r\n") ? Text("\r\n") : text.substr(p, 1);
    }

    Output out{ buf, cap, 0 };
    if (!out.add(original.substr(0, prefix))) return std::nullopt;

    char tmp[32]{};
    Entries entries{};
    Config disk{};
    const Config* old = baseline ? baseline : &disk;
    if (s.kind == Section::Kind::sniplite || (s.kind == Section::Kind::preview && baseline != nullptr)) {
        entries.load(&disk, text.substr(s.start, s.end - s.start), s.kind == Section::Kind::preview);
    }

    if (s.kind == Section::Kind::sniplite) {
        size_t start = s.preamble;
        for (size_t idx = 0; idx < entries.len; ++idx) {
            uint8_t id = entries.order[idx];
            auto value = entries.replacement(cfg, old, &disk, id, tmp);
            if (!value) continue;
            Text raw = *entries.values[id];
            size_t pos = static_cast<size_t>(raw.data() - text.data());
            if (!out.add(text.substr(start, pos - start))) return std::nullopt;
            bool quoted = (pos > 0 && (text[pos - 1] == '"' || text[pos - 1] == '\''));
            if (!out.setting(*value, quoted)) return std::nullopt;
            start = pos + raw.size();
        }
        if (!out.add(text.substr(start, s.end - start))) return std::nullopt;
        if (entries.legacy_history) out.drop_legacy_history(prefix + s.start - s.preamble);
    } else {
        size_t up_to = (s.kind == Section::Kind::preview) ? s.header : s.end;
        if (!out.add(text.substr(s.preamble, up_to - s.preamble))) return std::nullopt;
        if (out.len > prefix && !out.newline(eol)) return std::nullopt;
        if (!out.add("[sniplite]") || !out.add(eol)) return std::nullopt;
        if (s.kind == Section::Kind::preview) {
            Text sec = text.substr(s.start, s.end - s.start);
            Lines lines{ sec, 0 };
            while (true) {
                size_t start = lines.pos;
                auto line = lines.next();
                if (!line) break;
                if (auto entry = Entry::read(*line)) {
                    if (auto id = preview_key(entry->key)) {
                        if (available(*id)) continue;
                    }
                }
                if (!out.add(sec.substr(start, lines.pos - start))) return std::nullopt;
            }
        }
    }

    for (size_t id = 0; id < kCount; ++id) {
        if (s.kind == Section::Kind::sniplite && entries.values[id].has_value()) continue;
        const Config* source = (s.kind == Section::Kind::preview && baseline != nullptr && !changed(cfg, old, id, tmp).has_value())
            ? &disk : cfg;
        if (s.kind != Section::Kind::sniplite && id >= kBind && id < kSwatch &&
            source->editor_keys[id - kBind] == actions::DEFAULT_EDITOR_KEYS[id - kBind]) {
            continue;
        }
        auto value = (s.kind == Section::Kind::sniplite)
            ? entries.replacement(cfg, old, &disk, id, tmp)
            : render(source, id, tmp);
        if (!value) continue;
        if (!out.newline(eol)) return std::nullopt;
        if (!out.add(name_at(id)) || !out.add("=") || !out.setting(*value, false) || !out.add(eol)) {
            return std::nullopt;
        }
    }

    if (!out.add(text.substr(s.end))) return std::nullopt;
    return Text(out.buf, out.len);
}

std::optional<Text> format(const Config* cfg, char* buf, size_t cap) noexcept {
    return merge(cfg, nullptr, Text{}, buf, cap);
}

} // namespace snip::ini
