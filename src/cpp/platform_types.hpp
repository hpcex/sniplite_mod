#pragma once

#include "snip_core.h"
#include "features.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace snip {

inline constexpr size_t MAX_DISPLAYS   = SNIP_MAX_DISPLAYS;
inline constexpr size_t MAX_SNAP_RECTS = SNIP_MAX_SNAP_RECTS;
inline constexpr size_t PALETTE_SIZE   = SNIP_PALETTE_SIZE;

using Point      = snip_point_t;
using Size       = snip_size_t;
using Rect       = snip_rect_t;
using Display    = snip_display_t;
using DisplayList = snip_display_list_t;
using LayerKind  = snip_layer_kind_t;
using LayerHandle = snip_layer_handle_t;
using Cursor     = snip_cursor_t;
using PointerKind = snip_pointer_kind_t;
using Button     = snip_button_t;
using PointerEvent = snip_pointer_event_t;
using KeyCode    = snip_key_code_t;
using KeyEvent   = snip_key_event_t;
using ImageFormat = snip_image_format_t;
using Font       = snip_font_t;
using PrefKind   = snip_pref_kind_t;
using PrefItem   = snip_pref_item_t;
using PrefSchema = snip_pref_schema_t;
using ExitSource = snip_exit_source_t;
using Platform   = snip_platform_t;
using SnapCallback = snip_snap_callback_t;
using OcrCallback  = snip_ocr_callback_t;

inline constexpr uint32_t MOD_NONE  = SNIP_MOD_NONE;
inline constexpr uint32_t MOD_SHIFT = SNIP_MOD_SHIFT;
inline constexpr uint32_t MOD_CTRL  = SNIP_MOD_CTRL;
inline constexpr uint32_t MOD_ALT   = SNIP_MOD_ALT;
inline constexpr uint32_t MOD_SUPER = SNIP_MOD_SUPER;

inline constexpr uint32_t PLAT_WINDOWS = SNIP_PLAT_WINDOWS;
inline constexpr uint32_t PLAT_MACOS   = SNIP_PLAT_MACOS;
inline constexpr uint32_t PLAT_LINUX   = SNIP_PLAT_LINUX;
inline constexpr uint32_t PLAT_ALL     = SNIP_PLAT_ALL;

enum class HistoryCommand : int32_t {
    add = 0,
    shutdown = 1,
    clear = 2,
    settings = 3,
    restore = 4,
    latest = 5,
    available = 6,
    startup = 7,
    add_pin = 8,
};
inline constexpr int32_t kHistoryOwned = 256;

static_assert(sizeof(Rect) == 16, "Rect must be 16 bytes");
static_assert(sizeof(Point) == 8, "Point must be 8 bytes");

inline bool rect_is_empty(Rect r) noexcept {
    return r.right <= r.left || r.bottom <= r.top;
}
inline int32_t rect_width(Rect r) noexcept {
    return r.right > r.left ? r.right - r.left : 0;
}
inline int32_t rect_height(Rect r) noexcept {
    return r.bottom > r.top ? r.bottom - r.top : 0;
}
inline bool rect_contains(Rect r, int32_t x, int32_t y) noexcept {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}
inline Rect rect_intersect(Rect a, Rect b) noexcept {
    return Rect{
        std::max(a.left, b.left),
        std::max(a.top, b.top),
        std::min(a.right, b.right),
        std::min(a.bottom, b.bottom),
    };
}
inline Rect rect_unite(Rect a, Rect b) noexcept {
    if (rect_is_empty(a)) return b;
    if (rect_is_empty(b)) return a;
    return Rect{
        std::min(a.left, b.left),
        std::min(a.top, b.top),
        std::max(a.right, b.right),
        std::max(a.bottom, b.bottom),
    };
}
inline Rect rect_inflate(Rect r, int32_t d) noexcept {
    return Rect{r.left - d, r.top - d, r.right + d, r.bottom + d};
}
inline Rect rect_from_corners(Point a, Point b) noexcept {
    return Rect{
        std::min(a.x, b.x),
        std::min(a.y, b.y),
        std::max(a.x, b.x) + 1,
        std::max(a.y, b.y) + 1,
    };
}
inline bool rect_equals(Rect a, Rect b) noexcept {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}
inline bool point_equals(Point a, Point b) noexcept {
    return a.x == b.x && a.y == b.y;
}
inline bool platform_can_record(const Platform* p) noexcept {
    if (!features::record || !p || !p->record_start) return false;
    return p->record_state ? (p->record_state() == 0) : true;
}

inline bool utf8_valid(std::string_view s) noexcept {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        uint8_t c = static_cast<uint8_t>(s[i]);
        if (c < 0x80) {
            ++i;
        } else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= n) return false;
            uint8_t c1 = static_cast<uint8_t>(s[i + 1]);
            if ((c1 & 0xC0) != 0x80 || c < 0xC2) return false;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= n) return false;
            uint8_t c1 = static_cast<uint8_t>(s[i + 1]);
            uint8_t c2 = static_cast<uint8_t>(s[i + 2]);
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return false;
            uint32_t cp = ((c & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= n) return false;
            uint8_t c1 = static_cast<uint8_t>(s[i + 1]);
            uint8_t c2 = static_cast<uint8_t>(s[i + 2]);
            uint8_t c3 = static_cast<uint8_t>(s[i + 3]);
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) return false;
            uint32_t cp = ((c & 0x07u) << 18) | ((c1 & 0x3Fu) << 12) | ((c2 & 0x3Fu) << 6) | (c3 & 0x3Fu);
            if (cp < 0x10000 || cp > 0x10FFFF) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

inline int32_t iroundf(float v) noexcept {
    return static_cast<int32_t>(std::lround(v));
}

inline bool ascii_iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return false;
    }
    return true;
}

inline int ascii_icmp(std::string_view a, std::string_view b) noexcept {
    size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return ca < cb ? -1 : 1;
    }
    if (a.size() == b.size()) return 0;
    return a.size() < b.size() ? -1 : 1;
}

inline std::string_view trim_ws(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

} // namespace snip
