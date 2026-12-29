#pragma once

#include "platform_types.hpp"
#include "features.hpp"
#include <array>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string_view>

namespace snip::actions {

enum class CaptureAction : uint32_t {
    cancel  = SNIP_CAPTURE_CANCEL,
    copy    = SNIP_CAPTURE_COPY,
    pin     = SNIP_CAPTURE_PIN,
    save    = SNIP_CAPTURE_SAVE,
    text    = SNIP_CAPTURE_TEXT,
    view    = SNIP_CAPTURE_VIEW,
    failure = SNIP_CAPTURE_FAILURE,
};

using Action = snip_action_t;

inline int32_t history_direction(uint32_t key, uint32_t modifiers) noexcept {
    if (modifiers == MOD_ALT) {
        if (key == 38) return -1; // Up
        if (key == 40) return 1;  // Down
        return 0;
    }
    if (modifiers != 0) return 0;
    if (key == 33 || key == 188) return -1; // PgUp, comma
    if (key == 34 || key == 190) return 1;  // PgDn, period
    return 0;
}

inline constexpr size_t HOTKEY_COUNT = SNIP_HOTKEY_COUNT; // 13
using TemporaryKeys = std::array<std::array<char, 32>, HOTKEY_COUNT>;

enum class HotkeySlot : size_t {
    capture        = 0,
    copy_selection = 1,
    quick_save     = 2,
    pin            = 3,
    toggle_pins    = 4,
    color_pick     = 5,
    record         = 6,
    ocr            = 7,
    ocr_copy       = 8,
    long_shot      = 9,
    save_window    = 10,
    size_capture   = 11,
    restore_pin    = 12,
};

inline bool hotkey_slot_required(size_t index) noexcept {
    if (index >= HOTKEY_COUNT) return false;
    return static_cast<HotkeySlot>(index) == HotkeySlot::record ? features::record : false;
}

inline bool global_available(size_t index) noexcept {
    if (index >= HOTKEY_COUNT) return false;
    switch (static_cast<HotkeySlot>(index)) {
        case HotkeySlot::record: return features::record;
        case HotkeySlot::ocr:
        case HotkeySlot::ocr_copy: return features::ocr;
        default: return true;
    }
}

enum class EditorAction : uint8_t {
    none = 0,
    copy, save, pin, ocr, ocr_copy, long_shot, record, gif, size, undo, redo, all,
    rect, ellipse, line, arrow, pen, marker, mosaic, text, number, spot, lens, color,
};

inline constexpr std::array<std::string_view, 24> EDITOR_NAMES = {
    "copy", "save", "pin", "ocr", "ocr_copy", "scroll", "record", "gif", "size", "undo", "redo", "monitor",
    "rect", "ellipse", "line", "arrow", "pen", "marker", "mosaic", "text", "number", "spotlight", "magnify", "color",
};
inline constexpr size_t EDITOR_COUNT = EDITOR_NAMES.size();

inline bool editor_available(size_t index) noexcept {
    if (index >= EDITOR_COUNT) return false;
    switch (static_cast<EditorAction>(index + 1)) {
        case EditorAction::record:
        case EditorAction::gif: return features::record;
        case EditorAction::ocr:
        case EditorAction::ocr_copy: return features::ocr;
        default: return true;
    }
}

inline bool page_available(size_t index) noexcept {
    switch (index) {
        case 3: return features::record;
        case 5:
        case 10: return features::ocr;
        case 8: return features::update;
        default: return index <= 9;
    }
}

inline constexpr std::array<std::string_view, HOTKEY_COUNT> DEFAULT_HOTKEYS = {
    "F1", "None", "Shift+F1", "F3", "Shift+F3", "None",
    "Ctrl+Shift+R", "F4", "Shift+F4", "None", "None", "None", "None",
};

struct Hotkey {
    uint32_t key = 0;
    uint32_t modifiers = 0;

    bool operator==(const Hotkey&) const = default;

    static constexpr std::array<std::string_view, 4> kNames = { "Ctrl", "Alt", "Shift", "Cmd" };
    static constexpr std::array<uint32_t, 4> kMasks = { MOD_CTRL, MOD_ALT, MOD_SHIFT, MOD_SUPER };
    struct Special { std::string_view name; uint8_t vk; };
    static constexpr std::array<Special, 22> kSpecial = {{
        {"PrtSc", 44}, {"PrintScreen", 44}, {"Print", 44},
        {"Insert", 45}, {"Ins", 45}, {"Delete", 46}, {"Del", 46},
        {"Home", 36}, {"End", 35}, {"PgUp", 33}, {"PageUp", 33},
        {"PgDn", 34}, {"PageDown", 34}, {"Pause", 19}, {"ScrollLock", 145},
        {"Space", 32}, {"Tab", 9}, {"`", 192},
        {"Up", 38}, {"Down", 40}, {"Left", 37}, {"Right", 39},
    }};

    static std::optional<Hotkey> parse(std::string_view text) noexcept {
        if (text.empty() || ascii_iequals(text, "None") || ascii_iequals(text, "off")) {
            return Hotkey{};
        }
        Hotkey hk{};
        size_t pos = 0;
        while (pos <= text.size()) {
            size_t plus = text.find('+', pos);
            std::string_view part = (plus == std::string_view::npos) ? text.substr(pos) : text.substr(pos, plus - pos);
            if (hk.key != 0) return std::nullopt;
            std::string_view key = trim_ws(part);
            if (key.size() == 1 && std::isalnum(static_cast<unsigned char>(key[0]))) {
                hk.key = static_cast<uint32_t>(std::toupper(static_cast<unsigned char>(key[0])));
            } else if (key.size() == 4 && ascii_iequals(key.substr(0, 3), "Num") && std::isdigit(static_cast<unsigned char>(key[3]))) {
                hk.key = 0x60u + static_cast<uint32_t>(key[3] - '0');
            } else if (key.size() >= 2 && std::toupper(static_cast<unsigned char>(key[0])) == 'F') {
                uint32_t num = 0;
                auto res = std::from_chars(key.data() + 1, key.data() + key.size(), num);
                if (res.ec != std::errc{} || res.ptr != key.data() + key.size() || num < 1 || num > 24) return std::nullopt;
                hk.key = 0x6Fu + num;
            } else {
                bool matched = false;
                for (const auto& sp : kSpecial) {
                    if (ascii_iequals(sp.name, key)) {
                        hk.key = sp.vk;
                        matched = true;
                        break;
                    }
                }
                if (!matched) {
                    for (size_t i = 0; i < kNames.size(); ++i) {
                        if (ascii_iequals(kNames[i], key) ||
                            (kMasks[i] == MOD_SUPER && ascii_iequals(key, "Win")) ||
                            (kMasks[i] == MOD_CTRL && ascii_iequals(key, "Control"))) {
                            if ((hk.modifiers & kMasks[i]) != 0) return std::nullopt;
                            hk.modifiers |= kMasks[i];
                            matched = true;
                            break;
                        }
                    }
                }
                if (!matched) return std::nullopt;
            }
            if (plus == std::string_view::npos) break;
            pos = plus + 1;
        }
        if (hk.key == 0) return std::nullopt;
        return hk;
    }

    std::optional<std::string_view> record_global(char buf[32]) const noexcept {
        if (modifiers == MOD_NONE) {
            bool ok = (key >= 0x70 && key <= 0x87) || (key >= 0x60 && key <= 0x69) ||
                      key == 19 || key == 44 || key == 145 || key == 192 ||
                      (key >= 33 && key <= 36) || key == 45 || key == 46;
            if (!ok) return std::nullopt;
        }
        return label(buf);
    }

    std::optional<std::string_view> label(char buf[32]) const noexcept {
        if (key == 0) return std::string_view("None");
        size_t n = 0;
        for (size_t i = 0; i < kNames.size(); ++i) {
            if ((modifiers & kMasks[i]) == 0) continue;
            std::memcpy(buf + n, kNames[i].data(), kNames[i].size());
            n += kNames[i].size();
            buf[n++] = '+';
        }
        if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) {
            buf[n++] = static_cast<char>(key);
        } else if (key >= 0x60 && key <= 0x69) {
            std::memcpy(buf + n, "Num", 3);
            buf[n + 3] = static_cast<char>(key - 0x60 + '0');
            n += 4;
        } else if (key >= 0x70 && key <= 0x87) {
            n += static_cast<size_t>(std::snprintf(buf + n, 32 - n, "F%u", key - 0x6F));
        } else {
            bool found = false;
            for (const auto& sp : kSpecial) {
                if (key == sp.vk) {
                    std::memcpy(buf + n, sp.name.data(), sp.name.size());
                    n += sp.name.size();
                    found = true;
                    break;
                }
            }
            if (!found) return std::nullopt;
        }
        if (n < 32) buf[n] = '\0';
        return std::string_view(buf, n);
    }

    snip_hotkey_t to_c() const noexcept { return snip_hotkey_t{key, modifiers}; }
};

inline constexpr Hotkey hk_ctrl(uint32_t k) noexcept { return Hotkey{k, MOD_CTRL}; }
inline constexpr Hotkey hk_ctrl_shift(uint32_t k) noexcept { return Hotkey{k, MOD_CTRL | MOD_SHIFT}; }

inline constexpr std::array<Hotkey, EDITOR_COUNT> DEFAULT_EDITOR_KEYS = {{
    hk_ctrl('C'),       hk_ctrl('S'),       hk_ctrl('T'), hk_ctrl('O'), hk_ctrl_shift('C'), hk_ctrl('L'),
    hk_ctrl_shift('R'), hk_ctrl_shift('G'), hk_ctrl('R'), hk_ctrl('Z'), hk_ctrl('Y'),       hk_ctrl('A'),
    hk_ctrl('1'),       hk_ctrl('2'),       hk_ctrl('3'), hk_ctrl('4'), hk_ctrl('5'),       hk_ctrl('6'),
    hk_ctrl('7'),       hk_ctrl('8'),       hk_ctrl('9'), Hotkey{},     Hotkey{},           Hotkey{'C', 0},
}};

inline std::optional<Hotkey> editor_key(uint32_t key, uint32_t mods) noexcept {
    Hotkey hk{key, mods};
    if (key == 0 && mods == 0) return hk;
    if ((mods & MOD_SUPER) != 0) return std::nullopt; // Windows
    if (key == 0x79 || (key == 0x73 && (mods & MOD_ALT) != 0)) return std::nullopt;
    if (key >= 0x70 && key <= 0x87) return hk;
    if (key > 127 || !std::isalnum(static_cast<unsigned char>(key))) return std::nullopt;
    if ((hk.modifiers & (MOD_CTRL | MOD_ALT)) != 0) return hk;
    if (mods != 0 || key < 'A' || key > 'Z') return std::nullopt;
    if (key == 'W' || key == 'A' || key == 'S' || key == 'D') return std::nullopt;
    return hk;
}

inline uint32_t synthetic_key(KeyCode code) noexcept {
    switch (code) {
        case SNIP_KEY_A: return 'A';
        case SNIP_KEY_C: return 'C';
        case SNIP_KEY_D: return 'D';
        case SNIP_KEY_G: return 'G';
        case SNIP_KEY_L: return 'L';
        case SNIP_KEY_O: return 'O';
        case SNIP_KEY_R: return 'R';
        case SNIP_KEY_S: return 'S';
        case SNIP_KEY_T: return 'T';
        case SNIP_KEY_W: return 'W';
        case SNIP_KEY_Y: return 'Y';
        case SNIP_KEY_Z: return 'Z';
        case SNIP_KEY_1: case SNIP_KEY_2: case SNIP_KEY_3:
        case SNIP_KEY_4: case SNIP_KEY_5: case SNIP_KEY_6:
        case SNIP_KEY_7: case SNIP_KEY_8: case SNIP_KEY_9:
            return static_cast<uint32_t>('1' + (static_cast<int>(code) - static_cast<int>(SNIP_KEY_1)));
        default: return 0;
    }
}

inline EditorAction editor_binding(const std::array<Hotkey, EDITOR_COUNT>& bindings, const KeyEvent* event) noexcept {
    bool synthetic = (event->virtual_key == 0);
    uint32_t key = synthetic ? synthetic_key(event->key) : event->virtual_key;
    if (key == 0) return EditorAction::none;
    uint32_t mods = (synthetic && (event->modifiers & MOD_SUPER) != 0)
        ? ((event->modifiers & ~MOD_SUPER) | MOD_CTRL)
        : event->modifiers;
    auto hk_opt = editor_key(key, mods);
    if (!hk_opt) return EditorAction::none;
    const Hotkey hk = *hk_opt;
    const auto& keys = synthetic ? DEFAULT_EDITOR_KEYS : bindings;
    for (size_t i = 0; i < EDITOR_COUNT; ++i) {
        if (keys[i] == hk && editor_available(i)) return static_cast<EditorAction>(i + 1);
    }
    if (hk == hk_ctrl_shift('Z') && keys[static_cast<size_t>(EditorAction::redo) - 1] == hk_ctrl('Y')) {
        return EditorAction::redo;
    }
    return EditorAction::none;
}

inline Action command_for_slot(HotkeySlot slot) noexcept {
    switch (slot) {
        case HotkeySlot::capture:        return SNIP_ACTION_CAPTURE;
        case HotkeySlot::copy_selection: return SNIP_ACTION_COPY_SELECTION;
        case HotkeySlot::quick_save:     return SNIP_ACTION_SAVE_SCREEN;
        case HotkeySlot::pin:            return SNIP_ACTION_PIN_CLIPBOARD;
        case HotkeySlot::toggle_pins:    return SNIP_ACTION_TOGGLE_PINS;
        case HotkeySlot::color_pick:     return SNIP_ACTION_COLOR_PICK;
        case HotkeySlot::record:         return SNIP_ACTION_RECORD_SCREEN;
        case HotkeySlot::ocr:            return SNIP_ACTION_OCR_SHOW;
        case HotkeySlot::ocr_copy:       return SNIP_ACTION_OCR_COPY;
        case HotkeySlot::long_shot:      return SNIP_ACTION_LONG_CAPTURE;
        case HotkeySlot::save_window:    return SNIP_ACTION_SAVE_WINDOW;
        case HotkeySlot::size_capture:   return SNIP_ACTION_SIZE_CAPTURE;
        case HotkeySlot::restore_pin:    return SNIP_ACTION_RESTORE_PIN;
    }
    return SNIP_ACTION_CAPTURE;
}

} // namespace snip::actions
