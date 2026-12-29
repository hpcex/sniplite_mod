//
// capture_bar.cpp
//
// Self-drawn capture UI replicating original sniplite's exact visual design:
// 12-tool toolbar, dynamic property bar, 8 handles, size badge, tooltip.
//

#include "ui/views/capture_bar.hpp"

#include "graphics/pixel.hpp"
#include "graphics/text.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace snip::ui::capture_bar {
namespace {

namespace draw = snip::graphics::draw;
namespace pixel = snip::graphics::pixel;
namespace text_draw = snip::graphics::text;

using editor::FillStyle;
using editor::LineStyle;
using editor::ToolKind;
using i18n::Locale;
using i18n::StringId;
using icons::IconKind;
using ui::controls::Button;
using ui::controls::icon;

uint8_t stroke_index(ToolKind tool, LineStyle pattern, bool uniform) noexcept {
    const uint8_t base = (tool == ToolKind::line) ? 0u : (uniform ? 6u : 3u);
    return static_cast<uint8_t>(base + static_cast<uint8_t>(pattern));
}

// Local effective_stroke_px using editor/tools.hpp constants so there is no
// dependency on editor/annotation.hpp.
float effective_stroke_px(ToolKind tool, uint8_t size_index, int32_t custom_size, float scale) noexcept {
    if (custom_size > 0) {
        return static_cast<float>(custom_size) * scale;
    }
    const size_t idx = std::min<size_t>(size_index, 2);
    switch (tool) {
        case ToolKind::marker: return editor::MARKER_SIZES[idx] * scale;
        case ToolKind::text:   return editor::FONT_SIZES[idx] * scale;
        case ToolKind::number: return editor::NUMBER_RADII[idx] * scale;
        case ToolKind::mosaic: return static_cast<float>(editor::MOSAIC_BLOCKS[idx]) * scale;
        default:               return editor::STROKE_SIZES[idx] * scale;
    }
}

uint16_t sat_sub_u16(uint16_t a, uint16_t b) noexcept {
    return a > b ? static_cast<uint16_t>(a - b) : 0u;
}

uint16_t sat_add_u16(uint16_t a, uint16_t b) noexcept {
    const uint32_t s = static_cast<uint32_t>(a) + static_cast<uint32_t>(b);
    return s > 65535u ? 65535u : static_cast<uint16_t>(s);
}

IconKind button_icon(ToolbarButtonId btn) noexcept {
    if (auto tool = button_to_tool(btn)) {
        return static_cast<IconKind>(static_cast<uint8_t>(*tool) - 1u);
    }
    switch (btn) {
        case ToolbarButtonId::action_undo:     return IconKind::undo;
        case ToolbarButtonId::action_redo:     return IconKind::redo;
        case ToolbarButtonId::action_long:     return IconKind::long_shot;
        case ToolbarButtonId::action_rec:      return IconKind::rec;
        case ToolbarButtonId::action_ocr:      return IconKind::ocr;
        case ToolbarButtonId::action_ocr_copy: return IconKind::ocr_copy;
        case ToolbarButtonId::action_pin:      return IconKind::pin;
        case ToolbarButtonId::action_save:     return IconKind::save;
        case ToolbarButtonId::action_close:    return IconKind::close;
        case ToolbarButtonId::action_ok:       return IconKind::ok;
        default:                               return IconKind::rect;
    }
}

std::string_view zoom_label(char* buf, size_t cap, int32_t milli) noexcept {
    if (cap == 0) return {};
    const uint32_t n = static_cast<uint32_t>(std::max<int32_t>(0, milli));
    const int wrote = std::snprintf(buf, cap, "%u.%03u", n / 1000u, n % 1000u);
    if (wrote <= 0 || static_cast<size_t>(wrote) >= cap) return {};
    size_t len = static_cast<size_t>(wrote);
    while (len > 0 && buf[len - 1] == '0') --len;
    while (len > 0 && buf[len - 1] == '.') --len;
    constexpr char kTimes[] = "\xC3\x97"; // "×"
    constexpr size_t kTimesLen = 2;
    if (len + kTimesLen > cap) return {};
    std::memcpy(buf + len, kTimes, kTimesLen);
    return std::string_view(buf, len + kTimesLen);
}

std::string_view zoom_caption(char* buf, size_t cap, const PropBarState& state) noexcept {
    if (!state.has_picked) return zoom_label(buf, cap, state.size_value());
    char cur_buf[16];
    char lim_buf[16];
    const auto cur = zoom_label(cur_buf, sizeof(cur_buf), state.size_value());
    const auto lim = zoom_label(lim_buf, sizeof(lim_buf), state.size_range()[1]);
    const int n = std::snprintf(
        buf, cap, "%.*s / %.*s",
        static_cast<int>(cur.size()), cur.data(),
        static_cast<int>(lim.size()), lim.data());
    if (n <= 0 || static_cast<size_t>(n) >= cap) return {};
    return std::string_view(buf, static_cast<size_t>(n));
}

std::string_view button_label(ToolbarButtonId id, const config::Config* cfg, bool pin, char* buf, size_t cap) noexcept {
    const Locale l{ cfg->active_language() };
    const auto action = button_keys[static_cast<size_t>(id)];
    std::string_view name;
    switch (id) {
        case ToolbarButtonId::tool_star:
            name = l.tr(StringId::star);
            break;
        case ToolbarButtonId::action_pin:
            name = l.tr(StringId::pin_to_the_screen);
            break;
        case ToolbarButtonId::action_close:
            return l.tr(StringId::cancel_esc);
        case ToolbarButtonId::action_ok:
            if (pin) return l.tr(StringId::done_enter);
            name = l.tr(StringId::copy_enter);
            break;
        default:
            name = l.editor_name(action);
            break;
    }
    char key[32];
    const auto shortcut = cfg->editor_label(action, key);
    if (shortcut.empty()) return name;
    const char* sep = (id == ToolbarButtonId::action_ok) ? " / " : "  ";
    const int n = std::snprintf(
        buf, cap, "%.*s%s%.*s",
        static_cast<int>(name.size()), name.data(),
        sep,
        static_cast<int>(shortcut.size()), shortcut.data());
    if (n <= 0 || static_cast<size_t>(n) >= cap) return name;
    return std::string_view(buf, static_cast<size_t>(n));
}

void stroke_icon(const draw::Surface* s, Rect r, float size, uint8_t choice, uint32_t ink) noexcept {
    const float u = size / 20.0f;
    const float x = (flt(r.left + r.right) - size) * 0.5f;
    const float y = (flt(r.top + r.bottom) - size) * 0.5f;
    const float end = (choice < 3u) ? 17.0f : 12.0f;
    const float w = std::max(1.0f, u * 1.7f);
    const float w0 = (choice < 6u && choice >= 3u) ? (w * 0.55f) : w;
    draw::patterned_line(
        s,
        x + 3.0f * u,
        y + 17.0f * u,
        x + end * u,
        y + (20.0f - end) * u,
        w0,
        w,
        ink,
        255,
        static_cast<uint8_t>(choice % 3u));
    if (choice >= 3u) {
        const float tri[6] = {
            x + 17.0f * u, y + 3.0f * u,
            x + 9.0f * u,  y + 5.0f * u,
            x + 15.0f * u, y + 11.0f * u,
        };
        draw::draw_convex_polygon(s, tri, 6, ink, 255);
    }
}

void variant_preview(const draw::Surface* s, Rect r, const PropBarState& state, uint8_t index, uint32_t ink) noexcept {
    const ToolKind tool = state.variant_tool(index);
    const float h = flt(rect_height(r));
    const float pen = std::max(1.0f, h * 0.1f);
    const float x0 = flt(r.left) + pen * 0.5f;
    const float x1 = flt(r.right) - pen * 0.5f;
    const float y = flt(r.top + r.bottom) * 0.5f;
    switch (tool) {
        case ToolKind::line:
            draw::draw_styled_line(s, x0, y, x1, y, pen, ink, 255, static_cast<uint8_t>(index % 3u));
            break;
        case ToolKind::arrow:
            draw::draw_arrow(s, x0, y, x1, y, pen, ink, 255, index >= 6u, static_cast<uint8_t>(index % 3u));
            break;
        default:
            icon(s, r, h * 0.75f, button_icon(tool_button(tool)), ink);
            break;
    }
}

// Measure the translated labels and the actual bindings once on opening.
// Use the same two columns when painting, including custom shortcuts.
int32_t command_row(
    ToolbarButtonId id,
    const config::Config* cfg,
    const Platform* host,
    const draw::Surface* surface_opt,
    Rect r,
    uint32_t ink) noexcept {
    if (!host || !host->text_measure) return 0;
    const auto measure = host->text_measure;
    const auto action = button_keys[static_cast<size_t>(id)];
    const Locale locale{ cfg->active_language() };
    const int32_t h = rect_height(r);
    Font font{};
    font.pixel_size = flt(h) * 0.54f;
    char buf[32];
    int32_t width = h * 2;
    const std::string_view cols[2] = { locale.editor_name(action), cfg->editor_label(action, buf) };
    for (size_t i = 0; i < 2; ++i) {
        const auto text = cols[i];
        if (text.empty()) continue;
        const Size sz = measure(host->context, &font, text.data(), text.size());
        width += sz.width;
        if (surface_opt) {
            const int32_t x = (i == 0) ? (r.left + h) : (r.right - (h / 3) - sz.width);
            text_draw::render_styled_text(
                surface_opt,
                host,
                x,
                r.top + (h - sz.height) / 2,
                &font,
                sz,
                text,
                ink,
                (i == 0) ? 255u : 200u,
                false,
                {});
        }
    }
    return width;
}

bool utf8_next_codepoint(std::string_view s, size_t& pos, uint32_t& cp) noexcept {
    if (pos >= s.size()) return false;
    const uint8_t b0 = static_cast<uint8_t>(s[pos]);
    if (b0 < 0x80u) {
        cp = b0;
        pos += 1;
        return true;
    }
    if ((b0 & 0xE0u) == 0xC0u && pos + 1 < s.size()) {
        cp = ((b0 & 0x1Fu) << 6) | (static_cast<uint8_t>(s[pos + 1]) & 0x3Fu);
        pos += 2;
        return true;
    }
    if ((b0 & 0xF0u) == 0xE0u && pos + 2 < s.size()) {
        cp = ((b0 & 0x0Fu) << 12) |
             ((static_cast<uint8_t>(s[pos + 1]) & 0x3Fu) << 6) |
             (static_cast<uint8_t>(s[pos + 2]) & 0x3Fu);
        pos += 3;
        return true;
    }
    if ((b0 & 0xF8u) == 0xF0u && pos + 3 < s.size()) {
        cp = ((b0 & 0x07u) << 18) |
             ((static_cast<uint8_t>(s[pos + 1]) & 0x3Fu) << 12) |
             ((static_cast<uint8_t>(s[pos + 2]) & 0x3Fu) << 6) |
             (static_cast<uint8_t>(s[pos + 3]) & 0x3Fu);
        pos += 4;
        return true;
    }
    cp = b0;
    pos += 1;
    return true;
}

// Fit the name with the same native metrics used to draw it. Keep the
// dropdown arrow clear, even on a scaled-down toolbar.
void family_label(
    const draw::Surface* s,
    const Platform* host,
    Rect r,
    float size,
    std::string_view name,
    uint32_t ink) noexcept {
    if (!host || !host->text_measure) return;
    const auto measure = host->text_measure;
    Font font{};
    font.pixel_size = size;
    std::string_view text = name;
    Size sz = measure(host->context, &font, text.data(), text.size());
    char buf[128];
    if (sz.width > rect_width(r)) {
        constexpr char kDots[] = "\xE2\x80\xA6"; // "…"
        constexpr size_t kDotsLen = 3;
        uint8_t cuts[sizeof(buf)];
        size_t n = 0;
        size_t pos = 0;
        bool joined = false;
        while (pos <= sizeof(buf) - kDotsLen) {
            const size_t i = pos;
            uint32_t c = 0;
            if (!utf8_next_codepoint(name, pos, c)) break;
            const bool keep = joined || c == 0x200Du || (c >= 0x300u && c <= 0x36Fu) ||
                              (c >= 0xFE00u && c <= 0xFE0Fu) || (c >= 0x1F3FBu && c <= 0x1F3FFu);
            joined = (c == 0x200Du);
            if (keep || (i > 0 && name[i - 1] == ' ')) continue;
            cuts[n++] = static_cast<uint8_t>(i);
        }
        size_t lo = 0;
        while (lo < n) {
            const size_t mid = lo + (n - lo) / 2;
            const size_t end = cuts[mid];
            std::memcpy(buf, name.data(), end);
            std::memcpy(buf + end, kDots, kDotsLen);
            const Size fit = measure(host->context, &font, buf, end + kDotsLen);
            if (fit.width <= rect_width(r)) {
                sz = fit;
                lo = mid + 1;
            } else {
                n = mid;
            }
        }
        if (lo == 0) return;
        const size_t end = cuts[lo - 1];
        std::memcpy(buf, name.data(), end);
        std::memcpy(buf + end, kDots, kDotsLen);
        text = std::string_view(buf, end + kDotsLen);
    }
    draw::Surface line = *s;
    line.clip = r;
    text_draw::render_styled_text(
        &line,
        host,
        r.left,
        r.top + (rect_height(r) - sz.height) / 2,
        &font,
        sz,
        text,
        ink,
        255,
        false,
        {});
}

// Keep typography controls independent of the system font and text layout.
void style_icon(
    const draw::Surface* s,
    Rect r,
    PropActionId id,
    ToolKind shape,
    uint32_t ink,
    uint32_t bg) noexcept {
    const float cx = flt(r.left + r.right) * 0.5f;
    const float cy = flt(r.top + r.bottom) * 0.5f;
    const float side = flt(rect_width(r)) * 0.65f;
    const Rect rect = rect_inflate(r, -std::max<int32_t>(3, rect_width(r) / 4));
    const float radius = flt(rect_width(rect)) * 0.5f;
    const float width = std::max(1.3f, side * 0.13f);
    const float x = cx - side * 0.5f;
    const float y = cy - side * 0.5f;
    switch (id) {
        case PropActionId::outline:
        case PropActionId::solid:
        case PropActionId::bordered: {
            const int32_t border = std::max<int32_t>(1, px(2.0f, flt(rect_width(r)) / 30.0f));
            switch (shape) {
                case ToolKind::star:
                    draw::draw_star(
                        s,
                        rect,
                        flt(border),
                        (id == PropActionId::bordered) ? bg : ink,
                        ink,
                        255,
                        static_cast<uint8_t>(static_cast<uint8_t>(id) - static_cast<uint8_t>(PropActionId::outline)));
                    break;
                case ToolKind::ellipse:
                    if (id == PropActionId::outline) {
                        const float rad = radius - flt(border) * 0.5f;
                        draw::draw_ellipse(s, cx, cy, rad, rad, flt(border), ink, 255);
                    } else {
                        draw::fill_ellipse(s, cx, cy, radius, radius, ink, 255);
                        const float rad = radius - 1.25f * flt(border);
                        if (id == PropActionId::bordered) {
                            draw::draw_ellipse(s, cx, cy, rad, rad, flt(border) * 0.75f, bg, 255);
                        }
                    }
                    break;
                default:
                    if (id == PropActionId::outline) {
                        draw::draw_frame(s, rect, border, ink, 255);
                    } else {
                        draw::fill_rect(s, rect, ink);
                    }
                    if (id == PropActionId::bordered) {
                        draw::draw_frame(s, rect_inflate(rect, -border), std::max<int32_t>(1, border / 2), bg, 255);
                    }
                    break;
            }
            break;
        }
        case PropActionId::opacity:
            draw::draw_disc(s, cx - radius * 0.34f, cy, radius * 0.66f, ink, 110);
            draw::draw_disc(s, cx + radius * 0.34f, cy, radius * 0.66f, ink, 210);
            break;
        case PropActionId::text_bold: {
            const float w = std::max(1.5f, side * 0.17f);
            const float l = x + side * 0.22f;
            const float t = y + side * 0.12f;
            const float m = y + side * 0.49f;
            const float b = y + side * 0.88f;
            draw::draw_line(s, l, t, l, b, w, ink, 255);
            const float top_loop[12] = {
                l, t,
                l + side * 0.35f, t,
                l + side * 0.50f, t + side * 0.08f,
                l + side * 0.50f, m - side * 0.08f,
                l + side * 0.35f, m,
                l, m,
            };
            const float bot_loop[12] = {
                l, m,
                l + side * 0.41f, m,
                l + side * 0.56f, m + side * 0.09f,
                l + side * 0.56f, b - side * 0.09f,
                l + side * 0.41f, b,
                l, b,
            };
            draw::draw_polyline(s, top_loop, 12, w, ink, 255, false);
            draw::draw_polyline(s, bot_loop, 12, w, ink, 255, false);
            break;
        }
        case PropActionId::text_italic: {
            const float t = y + side * 0.13f;
            const float b = y + side * 0.87f;
            draw::draw_line(s, cx - side * 0.08f, t, cx + side * 0.30f, t, width, ink, 255);
            draw::draw_line(s, cx - side * 0.30f, b, cx + side * 0.08f, b, width, ink, 255);
            draw::draw_line(s, cx + side * 0.11f, t, cx - side * 0.11f, b, width, ink, 255);
            break;
        }
        case PropActionId::text_outline: {
            const float a[6] = {
                x + side * 0.12f, y + side * 0.87f,
                cx,               y + side * 0.10f,
                x + side * 0.88f, y + side * 0.87f,
            };
            const uint32_t colors[2] = { ink, bg };
            for (size_t i = 0; i < 2; ++i) {
                const float pen = (i == 0) ? (width * 2.0f) : (width * 0.83f);
                draw::draw_polyline(s, a, 6, pen, colors[i], 255, false);
                draw::draw_line(s, x + side * 0.24f, y + side * 0.62f, x + side * 0.76f, y + side * 0.62f, pen, colors[i], 255);
            }
            break;
        }
        case PropActionId::caption_frame:
        case PropActionId::caption_tail: {
            const Rect face = (id == PropActionId::caption_tail) ? rect : rect_inflate(rect, 1);
            draw::fill_rounded_rect(s, face, width, ink, 255);
            if (id == PropActionId::caption_tail) {
                const float edge = flt(face.left);
                const float tail_pts[6] = {
                    edge, cy - width * 2.0f,
                    edge - width * 2.0f, cy,
                    edge, cy + width * 2.0f,
                };
                draw::draw_convex_polygon(s, tail_pts, 6, ink, 255);
            }
            const float top = (id == PropActionId::caption_tail) ? cy : (cy - radius * 0.5f);
            draw::draw_line(s, cx - side * 0.25f, top, cx + side * 0.25f, top, width, bg, 255);
            if (id == PropActionId::caption_frame) {
                draw::draw_line(s, cx, top, cx, cy + radius * 0.5f, width, bg, 255);
            }
            break;
        }
        case PropActionId::text_shadow: {
            const uint8_t alphas[2] = { 95, 255 };
            for (uint8_t alpha : alphas) {
                const float off = (alpha == 255) ? 0.0f : std::max(1.6f, side * 0.14f);
                const float l = x + off;
                const float t = y + off;
                const float pts[6] = {
                    l + side * 0.13f, t + side * 0.83f,
                    l + side * 0.45f, t + side * 0.11f,
                    l + side * 0.77f, t + side * 0.83f,
                };
                draw::draw_polyline(s, pts, 6, width, ink, alpha, false);
                draw::draw_line(s, l + side * 0.24f, t + side * 0.60f, l + side * 0.66f, t + side * 0.60f, width, ink, alpha);
            }
            break;
        }
        default:
            break;
    }
}

std::string_view badge_text(char buf[52], int32_t sel_w, int32_t sel_h, std::string_view range, std::optional<int32_t> angle) noexcept {
    int n = std::snprintf(
        buf, 52, "%d \xC3\x97 %d %.*s",
        sel_w, sel_h,
        static_cast<int>(range.size()), range.data());
    if (n <= 0 || n >= 52) return {};
    size_t length = static_cast<size_t>(n);
    if (angle.has_value()) {
        const int32_t t = *angle;
        const uint32_t a = static_cast<uint32_t>(t < 0 ? -static_cast<int64_t>(t) : static_cast<int64_t>(t));
        const char* sign = (t < 0) ? "-" : "";
        int m = 0;
        if (a % 10u == 0u) {
            m = std::snprintf(buf + length, 52 - length, "  %s%u\xC2\xB0", sign, a / 10u);
        } else {
            m = std::snprintf(buf + length, 52 - length, "  %s%u.%u\xC2\xB0", sign, a / 10u, a % 10u);
        }
        if (m <= 0 || length + static_cast<size_t>(m) >= 52) return {};
        length += static_cast<size_t>(m);
    }
    return std::string_view(buf, length);
}

struct Run {
    ToolbarLayout* bar;
    int32_t x;
    int32_t y;

    Rect take(int32_t count) noexcept {
        const Rect r = box(x, y, bar->button * count, bar->button);
        x = r.right;
        return r;
    }

    void action(PropActionId id, int32_t count) noexcept {
        bar->action_ids[bar->action_count] = id;
        bar->action_rects[bar->action_count] = take(count);
        bar->action_count += 1;
    }

    void separate() noexcept {
        const int32_t pad_y = bar->button / 5;
        bar->sep_rects[bar->sep_count] = box(x + bar->sep / 2, y + pad_y, 1, bar->button - 2 * pad_y);
        bar->sep_count += 1;
        x += bar->sep;
    }
};

struct LongControlDef {
    LongBar::Control control;
    IconKind icon_kind;
    StringId label_id;
};

inline constexpr std::array<LongControlDef, 7> kLongControls = {{
    { LongBar::Control::save,   IconKind::save,     StringId::save },
    { LongBar::Control::pin,    IconKind::pin,      StringId::page_pin },
    { LongBar::Control::edit,   IconKind::pen,      StringId::edit_image },
    { LongBar::Control::ocr,    IconKind::ocr,      StringId::recognize_text },
    { LongBar::Control::text,   IconKind::ocr_copy, StringId::copy_text },
    { LongBar::Control::cancel, IconKind::close,    StringId::ui_cancel },
    { LongBar::Control::copy,   IconKind::ok,       StringId::copy },
}};

} // namespace

// --- Hover ---

std::string_view Hover::label(const config::Config* cfg, const PropBarState& state, char* buf, size_t cap) const noexcept {
    const Locale l{ cfg->active_language() };
    switch (kind) {
        case HoverKind::none:
            return {};
        case HoverKind::button:
            return button_label(data.button_id, cfg, state.pin_edit, buf, cap);
        case HoverKind::size:
            switch (data.size_index) {
                case 0:  return l.tr(StringId::thin_wheel_to_change);
                case 1:  return l.tr(StringId::medium_wheel_to_change);
                default: return l.tr(StringId::thick_wheel_to_change);
            }
        case HoverKind::slider: {
            if (state.tool == ToolKind::lens) {
                if (!state.has_picked) return l.tr(StringId::draw_the_magnified_area_first);
                if (state.zoom_limit <= 1000) return l.tr(StringId::no_room_for_magnified_view);
                return zoom_caption(buf, cap, state);
            }
            const auto drag = l.tr(StringId::drag_or_scroll_to_adjust);
            const int n = std::snprintf(
                buf, cap, "%.*s  %d px",
                static_cast<int>(drag.size()), drag.data(),
                state.size_value());
            if (n <= 0 || static_cast<size_t>(n) >= cap) return drag;
            return std::string_view(buf, static_cast<size_t>(n));
        }
        case HoverKind::action:
            switch (data.action_id) {
                case PropActionId::none:          return {};
                case PropActionId::variants:      return l.tr(StringId::choose_tool);
                case PropActionId::outline:       return l.tr(StringId::outline);
                case PropActionId::solid:         return l.tr(StringId::solid_fill);
                case PropActionId::bordered:      return l.tr(StringId::fill_with_border_choose_border);
                case PropActionId::opacity:       return l.tr(StringId::highlighter_opacity);
                case PropActionId::random_mosaic: return l.tr(StringId::random_mosaic);
                case PropActionId::text_bold:     return l.tr(StringId::bold);
                case PropActionId::text_italic:   return l.tr(StringId::italic);
                case PropActionId::text_shadow:   return l.tr(StringId::text_shadow);
                case PropActionId::text_outline:  return l.tr(StringId::text_outline);
                case PropActionId::caption_frame:
                    return (state.tool == ToolKind::text) ? l.tr(StringId::text_background) : l.tr(StringId::caption_frame);
                case PropActionId::caption_tail:  return l.tr(StringId::caption_tail);
                case PropActionId::select_font: {
                    const auto name = state.font_name(cfg);
                    const auto sel_font = l.tr(StringId::select_font);
                    const int n = std::snprintf(
                        buf, cap, "%.*s  %.*s",
                        static_cast<int>(sel_font.size()), sel_font.data(),
                        static_cast<int>(name.size()), name.data());
                    if (n <= 0 || static_cast<size_t>(n) >= cap) return name;
                    return std::string_view(buf, static_cast<size_t>(n));
                }
                case PropActionId::bring_front:   return l.tr(StringId::bring_to_front);
                case PropActionId::send_back:     return l.tr(StringId::send_to_back);
                case PropActionId::color_sampler:
                    return state.disabled(data.action_id)
                        ? l.tr(StringId::select_swatch_first)
                        : l.tr(StringId::pick_for_selected_swatch_esc);
            }
            return {};
        case HoverKind::color: {
            const auto hex = pixel::hex_rgb(cfg->palette[data.color_index]);
            const auto edit = l.tr(StringId::right_click_to_edit);
            const int n = std::snprintf(
                buf, cap, "#%.6s  %.*s",
                hex.data(),
                static_cast<int>(edit.size()), edit.data());
            if (n <= 0 || static_cast<size_t>(n) >= cap) return {};
            return std::string_view(buf, static_cast<size_t>(n));
        }
        case HoverKind::variant: {
            const uint8_t i = data.variant_index;
            if (i >= state.variant_count()) return {};
            if (state.variant_count() != 9u) {
                return button_label(tool_button(state.variant_tool(i)), cfg, false, buf, cap);
            }
            std::string_view pattern;
            switch (i % 3u) {
                case 0:  pattern = l.tr(StringId::solid_line); break;
                case 1:  pattern = l.tr(StringId::dashed_line); break;
                default: pattern = l.tr(StringId::dotted_line); break;
            }
            if (i < 3u) return pattern;
            const auto arrow = (i < 6u) ? l.tr(StringId::tapered_arrow) : l.tr(StringId::uniform_width_arrow);
            const int n = std::snprintf(
                buf, cap, "%.*s, %.*s",
                static_cast<int>(arrow.size()), arrow.data(),
                static_cast<int>(pattern.size()), pattern.data());
            if (n <= 0 || static_cast<size_t>(n) >= cap) return pattern;
            return std::string_view(buf, static_cast<size_t>(n));
        }
    }
    return {};
}

// --- Groups ---

void Groups::remember(ToolKind tool, LineStyle pattern, bool uniform) noexcept {
    switch (tool) {
        case ToolKind::rect:
        case ToolKind::ellipse:
        case ToolKind::star:
            shape = tool;
            break;
        case ToolKind::pen:
        case ToolKind::marker:
            brush = tool;
            break;
        case ToolKind::line:
        case ToolKind::arrow:
            stroke = stroke_index(tool, pattern, uniform);
            break;
        default:
            break;
    }
}

// --- PropBarState ---

std::string_view PropBarState::font_name(const config::Config* cfg) const noexcept {
    const char* s = family ? family : i18n::native(cfg->active_language(), "System default");
    return std::string_view(s, std::strlen(s));
}

uint8_t PropBarState::variant_count() const noexcept {
    switch (tool) {
        case ToolKind::rect:
        case ToolKind::ellipse:
        case ToolKind::star:
            return 3;
        case ToolKind::line:
        case ToolKind::arrow:
            return 9;
        case ToolKind::pen:
        case ToolKind::marker:
            return 2;
        default:
            return 0;
    }
}

uint8_t PropBarState::variant() const noexcept {
    switch (tool) {
        case ToolKind::ellipse:
        case ToolKind::marker:
            return 1;
        case ToolKind::star:
            return 2;
        case ToolKind::line:
        case ToolKind::arrow:
            return stroke_index(tool, line_style, uniform_arrow);
        default:
            return 0;
    }
}

ToolKind PropBarState::variant_tool(uint8_t index) const noexcept {
    switch (tool) {
        case ToolKind::rect:
        case ToolKind::ellipse:
        case ToolKind::star: {
            constexpr ToolKind shapes[3] = { ToolKind::rect, ToolKind::ellipse, ToolKind::star };
            return shapes[index];
        }
        case ToolKind::pen:
        case ToolKind::marker:
            return (index == 0) ? ToolKind::pen : ToolKind::marker;
        case ToolKind::line:
        case ToolKind::arrow:
            return (index < 3) ? ToolKind::line : ToolKind::arrow;
        default:
            return ToolKind::none;
    }
}

bool PropBarState::slider_enabled() const noexcept {
    return tool != ToolKind::lens || (has_picked && zoom_limit > 1000);
}

std::array<int32_t, 2> PropBarState::size_range() const noexcept {
    switch (tool) {
        case ToolKind::lens:   return { 1000, std::max<int32_t>(1000, zoom_limit) };
        case ToolKind::marker: return { 1, 96 };
        case ToolKind::text:   return { 6, 144 };
        case ToolKind::number: return { 4, 64 };
        case ToolKind::mosaic: return { 2, 64 };
        default:               return { 1, 64 };
    }
}

bool PropBarState::disabled(PropActionId id) const noexcept {
    switch (id) {
        case PropActionId::bring_front:   return !can_front;
        case PropActionId::send_back:     return !can_back;
        case PropActionId::caption_tail:  return !caption_frame;
        case PropActionId::color_sampler: return color_index >= PALETTE_SIZE;
        default:                          return false;
    }
}

int32_t PropBarState::size_value() const noexcept {
    if (tool == ToolKind::lens) {
        return std::min(zoom, std::max<int32_t>(1000, zoom_limit));
    }
    return static_cast<int32_t>(effective_stroke_px(tool, size_index, custom_size, 1.0f));
}

// --- SizeEditor ---

SizeEditor SizeEditor::open(Rect sel, Rect screen, float scale) noexcept {
    const int32_t w = std::min(rect_width(screen), px(372.0f, scale));
    const int32_t h = std::min(rect_height(screen), px(38.0f, scale));
    const int32_t x = std::clamp(sel.left, screen.left, screen.right - w);
    const int32_t y = std::clamp(sel.top + px(8.0f, scale), screen.top, screen.bottom - h);
    SizeEditor ed{};
    ed.rect = box(x, y, w, h);
    ed.values = { sel.left, sel.top, rect_width(sel), rect_height(sel) };
    return ed;
}

Rect SizeEditor::value(Rect full) const noexcept {
    const int32_t fw = rect_width(full);
    const int32_t fh = rect_height(full);
    const int32_t w = std::clamp(values[2], std::min<int32_t>(4, fw), fw);
    const int32_t h = std::clamp(values[3], std::min<int32_t>(4, fh), fh);
    return box(std::clamp(values[0], 0, fw - w), std::clamp(values[1], 0, fh - h), w, h);
}

Rect SizeEditor::item(size_t i) const noexcept {
    const int32_t w = rect_width(rect) / 10;
    const int32_t u = static_cast<int32_t>((i < 4) ? (2 * i) : (4 + i));
    return box(rect.left + u * w, rect.top, (i < 4) ? (2 * w) : w, rect_height(rect));
}

void SizeEditor::select(size_t i) noexcept {
    field = i % 4;
    replace = true;
}

void SizeEditor::input(KeyCode key, uint32_t vk, bool shift) noexcept {
    int32_t& n = values[field];
    switch (key) {
        case SNIP_KEY_TAB:
            select(field + (shift ? 3u : 1u));
            break;
        case SNIP_KEY_LEFT:
            select(field + 3u);
            break;
        case SNIP_KEY_RIGHT:
            select(field + 1u);
            break;
        case SNIP_KEY_UP:
        case SNIP_KEY_DOWN: {
            const int32_t step = shift ? 10 : 1;
            n = std::clamp(n + ((key == SNIP_KEY_UP) ? step : -step), 0, 99999);
            replace = true;
            break;
        }
        case SNIP_KEY_BACKSPACE:
        case SNIP_KEY_DELETE:
            n = (replace || key == SNIP_KEY_DELETE) ? 0 : (n / 10);
            replace = false;
            break;
        default: {
            const auto digit = decimal_digit(vk);
            if (!digit.has_value()) return;
            n = std::min<int32_t>(99999, (replace ? 0 : n * 10) + static_cast<int32_t>(*digit));
            replace = false;
            break;
        }
    }
}

void SizeEditor::render(uint32_t* pixels, const UiPalette* pal, float scale, const Platform* platform) const noexcept {
    const draw::Surface surf = surface(pixels, rect, pal);
    constexpr char labels[4] = { 'X', 'Y', 'W', 'H' };
    for (size_t i = 0; i < 4; ++i) {
        const Rect r = item(i);
        if (field == i) {
            draw::fill_rect(&surf, rect_inflate(r, -px(4.0f, scale)), pal->sel_bg);
        }
        char buf[16];
        const int n = std::snprintf(buf, sizeof(buf), "%c %d", labels[i], values[i]);
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(buf)) continue;
        text_draw::render_native_text(
            &surf,
            platform,
            (r.left + r.right) / 2,
            (r.top + r.bottom) / 2,
            12.0f * scale,
            false,
            std::string_view(buf, static_cast<size_t>(n)),
            (field == i) ? pal->accent_ink : pal->ink,
            255,
            true);
    }
    icon(&surf, item(4), 18.0f * scale, IconKind::close, pal->ink);
    icon(&surf, item(5), 18.0f * scale, IconKind::ok, pal->ok_green);
}

// --- Popup ---

int32_t Popup::edge() const noexcept {
    return rect.right - ((rows < count) ? (row / 2) : 0);
}

Rows Popup::list() const noexcept {
    Rect bounds = rect;
    bounds.right = edge();
    return Rows{ bounds, row };
}

std::optional<uint16_t> Popup::hit(int32_t x, int32_t y) const noexcept {
    const Rows rows_view = list();
    if (!rect_contains(rows_view.bounds, x, y)) return std::nullopt;
    return static_cast<uint16_t>(first + static_cast<uint16_t>(rows_view.index(y)));
}

Rect Popup::item(uint16_t index) const noexcept {
    return list().item(static_cast<int32_t>(index - first));
}

void Popup::reveal(uint16_t i) noexcept {
    const uint16_t lo = sat_sub_u16(static_cast<uint16_t>(i + 1u), rows);
    first = std::clamp(first, lo, i);
}

controls::Scrollbar Popup::scrollbar() const noexcept {
    Rect track = rect;
    track.left = edge();
    return controls::Scrollbar{ track, rows, count, row };
}

Rect Popup::thumb() const noexcept {
    return scrollbar().thumb(first);
}

bool Popup::pointer(const PointerEvent* e) noexcept {
    if (grab.has_value()) {
        first = static_cast<uint16_t>(scrollbar().drag(e->y, *grab, first, true));
        if (e->kind == SNIP_POINTER_UP) grab = std::nullopt;
    } else if (e->kind == SNIP_POINTER_WHEEL) {
        const uint16_t step = std::min<uint16_t>(3u, rows);
        if (e->wheel_delta_y < 0.0f) {
            first = std::min<uint16_t>(sat_add_u16(first, step), static_cast<uint16_t>(count - rows));
        }
        if (e->wheel_delta_y > 0.0f) {
            first = sat_sub_u16(first, step);
        }
    } else if (e->kind == SNIP_POINTER_DOWN && e->button == SNIP_BUTTON_LEFT &&
               rect_contains(rect, e->x, e->y) && e->x >= edge()) {
        const Rect r = thumb();
        if (e->y < r.top) {
            first = sat_sub_u16(first, rows);
        } else if (e->y >= r.bottom) {
            first = std::min<uint16_t>(sat_add_u16(first, rows), static_cast<uint16_t>(count - rows));
        } else {
            grab = e->y - r.top;
        }
    } else if (e->kind != SNIP_POINTER_MOVE) {
        return false;
    }
    hover = !grab.has_value() ? hit(e->x, e->y) : std::nullopt;
    return true;
}

// --- ToolbarLayout ---

int32_t ToolbarLayout::property_row(const PropBarState& state, int32_t x, int32_t y) noexcept {
    Run row{ this, x + pad, y + pad };
    const ToolKind tool = state.tool;
    if (tool == ToolKind::text || tool == ToolKind::number) {
        row.action(PropActionId::select_font, 3);
        row.separate();
    }
    // Keep the controls in place even when the only layer cannot move.
    const bool order = state.has_picked;
    if (order) {
        row.action(PropActionId::bring_front, 1);
        row.action(PropActionId::send_back, 1);
        if (tool != ToolKind::spot) row.separate();
    }
    if (tool == ToolKind::spot || tool == ToolKind::none) {
        return order ? (row.x - x + pad) : 0;
    }
    if (tool == ToolKind::lens) {
        slider = row.take(state.has_picked ? 5 : 4);
        if (state.has_picked) {
            char a[16];
            char b_buf[16];
            const size_t chars = zoom_label(a, sizeof(a), state.size_value()).size() +
                                 zoom_label(b_buf, sizeof(b_buf), state.zoom_limit).size();
            const int32_t extra = std::max<int32_t>(0, static_cast<int32_t>(chars) - 10) * (button / 4);
            slider.right += extra;
            row.x += extra;
        }
    } else {
        for (Rect& r : size_rects) r = row.take(1);
        slider = row.take(3);
        if (tool == ToolKind::mosaic) {
            row.action(PropActionId::random_mosaic, 1);
            return row.x - x + pad;
        }
        row.separate();
        if (state.variant_count() != 0) {
            row.action(PropActionId::variants, 3);
            if (state.variant_count() == 3) {
                row.action(PropActionId::outline, 1);
                row.action(PropActionId::solid, 1);
                row.action(PropActionId::bordered, 1);
            }
            if (tool == ToolKind::marker) row.action(PropActionId::opacity, 1);
            row.separate();
        } else if (tool == ToolKind::text || tool == ToolKind::number) {
            if (tool == ToolKind::text) {
                row.action(PropActionId::text_bold, 1);
                row.action(PropActionId::text_italic, 1);
                row.action(PropActionId::text_shadow, 1);
                row.action(PropActionId::text_outline, 1);
            } else {
                row.action(PropActionId::caption_tail, 1);
            }
            row.action(PropActionId::caption_frame, 1);
            row.separate();
        }
    }
    for (Rect& r : color_rects) r = row.take(1);
    row.action(PropActionId::color_sampler, 1);
    return row.x - x + pad;
}

ToolbarLayout ToolbarLayout::compute(
    Rect sel,
    Rect bounds,
    float scale,
    bool show_props,
    const PropBarState& state,
    std::optional<Point> position) noexcept {
    ToolbarLayout b{};
    b.stroke = state.groups.stroke;
    const int32_t gap = px(6.0f, scale);
    const int32_t count = 14 +
        static_cast<int32_t>(Actions::visible(ToolbarButtonId::action_long, state.pin_edit, state.show_ocr)) +
        static_cast<int32_t>(Actions::visible(ToolbarButtonId::action_rec, state.pin_edit, state.show_ocr)) +
        2 * static_cast<int32_t>(Actions::visible(ToolbarButtonId::action_ocr, state.pin_edit, state.show_ocr));
    const bool split = count * px(32.0f, scale) + 2 * (px(7.0f, scale) + px(3.0f, scale)) > rect_width(bounds);
    int32_t bs = std::min<int32_t>(px(32.0f, scale), 255);
    int32_t tw = 0;
    int32_t pw = 0;
    int32_t th = 0;
    int32_t ph = 0;
    while (true) {
        b.button = bs;
        b.pad = std::max<int32_t>(1, px(3.0f, flt(bs) / 32.0f));
        b.sep = std::max<int32_t>(1, px(7.0f, flt(bs) / 32.0f));
        tw = 2 * b.pad + (split ? std::max(8 * bs, (count - 8) * bs + b.sep) : (count * bs + 2 * b.sep));
        pw = show_props ? b.property_row(state, 0, 0) : 0;
        b.action_count = 0;
        b.sep_count = 0;
        th = bs + 2 * b.pad + (split ? bs : 0);
        ph = (pw == 0) ? 0 : (bs + 2 * b.pad);
        if (bs <= 2 || (std::max(tw, pw) <= rect_width(bounds) && th + ph + gap <= rect_height(bounds))) {
            break;
        }
        bs -= 1;
    }
    int32_t x = std::clamp(sel.right - tw, bounds.left, std::max(bounds.left, bounds.right - tw));
    const int32_t total = th + ph + ((ph == 0) ? 0 : gap);
    int32_t y = sel.bottom + gap;
    int32_t py = y + th + gap;
    if (y + total > bounds.bottom) {
        if (sel.top - gap - total >= bounds.top) {
            y = sel.top - gap - th;
        } else {
            const int32_t hi = std::max(bounds.top, bounds.bottom - th);
            const int32_t lo = std::min(bounds.top + total - th, hi);
            y = std::clamp(sel.bottom - gap - th, lo, hi);
        }
        py = std::max(bounds.top, y - gap - ph);
    }
    int32_t left = std::min(x, std::max(bounds.left, bounds.right - pw));
    if (position.has_value()) {
        const Rect group = rect_unite(box(x, y, tw, th), box(left, py, pw, ph));
        const int32_t dx_lo = bounds.left - group.left;
        const int32_t dx_hi = std::max(dx_lo, bounds.right - group.right);
        const int32_t dy_lo = bounds.top - group.top;
        const int32_t dy_hi = std::max(dy_lo, bounds.bottom - group.bottom);
        const int32_t dx = std::clamp(position->x - x, dx_lo, dx_hi);
        const int32_t dy = std::clamp(position->y - y, dy_lo, dy_hi);
        x += dx;
        left += dx;
        y += dy;
        py += dy;
    }
    b.bar_rect = box(x, y, tw, th);
    Run row{ &b, x + b.pad, y + b.pad };
    const ToolbarButtonId order[18] = {
        tool_button(state.groups.shape),
        (b.stroke < 3u) ? ToolbarButtonId::tool_line : ToolbarButtonId::tool_arrow,
        tool_button(state.groups.brush),
        ToolbarButtonId::tool_mosaic,
        ToolbarButtonId::tool_text,
        ToolbarButtonId::tool_number,
        ToolbarButtonId::tool_spot,
        ToolbarButtonId::tool_lens,
        ToolbarButtonId::action_undo,
        ToolbarButtonId::action_redo,
        ToolbarButtonId::action_long,
        ToolbarButtonId::action_ocr,
        ToolbarButtonId::action_ocr_copy,
        ToolbarButtonId::action_pin,
        ToolbarButtonId::action_rec,
        ToolbarButtonId::action_save,
        ToolbarButtonId::action_close,
        ToolbarButtonId::action_ok,
    };
    size_t n = 0;
    for (size_t i = 0; i < 18; ++i) {
        const ToolbarButtonId id = order[i];
        if (!Actions::visible(id, state.pin_edit, state.show_ocr)) continue;
        if (i == 8 && split) {
            row.x = x + b.pad;
            row.y += bs;
        } else if (i == 8 || n == 10) {
            row.separate();
        }
        b.buttons[n] = id;
        b.button_rects[n] = row.take(1);
        n += 1;
    }
    if (pw > 0) {
        b.prop_rect = box(left, py, pw, ph);
        (void)b.property_row(state, left, py);
    }
    return b;
}

Popup ToolbarLayout::popup(Rect bounds, Rect sel, const PropBarState& state, bool opacity) const noexcept {
    const Rect anchor = action_rect(opacity ? PropActionId::opacity : PropActionId::variants);
    const uint8_t count = opacity ? 10u : state.variant_count();
    if (count == 0 || rect_is_empty(anchor)) return Popup{};
    uint16_t selected = 0;
    if (opacity) {
        const uint16_t q = static_cast<uint16_t>((static_cast<uint16_t>(state.marker_alpha) * 10u + 127u) / 255u);
        selected = sat_sub_u16(q, 1u);
    } else {
        selected = state.variant();
    }
    Popup opts{};
    opts.count = count;
    opts.opacity = opacity;
    opts.selected = selected;
    return place_popup(bounds, sel, anchor.left, button * 3, opts);
}

Popup ToolbarLayout::more(
    Rect bounds,
    Rect sel,
    const PropBarState& state,
    const Actions& actions,
    const config::Config* cfg,
    const Platform* host) const noexcept {
    constexpr ToolbarButtonId ids[11] = {
        ToolbarButtonId::tool_ellipse,
        ToolbarButtonId::tool_line,
        ToolbarButtonId::tool_marker,
        ToolbarButtonId::tool_number,
        ToolbarButtonId::tool_spot,
        ToolbarButtonId::tool_lens,
        ToolbarButtonId::action_redo,
        ToolbarButtonId::action_ocr,
        ToolbarButtonId::action_ocr_copy,
        ToolbarButtonId::action_long,
        ToolbarButtonId::action_rec,
    };
    Popup menu{};
    menu.hover = 0;
    int32_t width = button * 6;
    const int32_t row = (button * 4) / 5;
    for (ToolbarButtonId id : ids) {
        if (!Actions::visible(id, state.pin_edit, state.show_ocr) || !actions.enabled(id)) continue;
        menu.commands[menu.count] = id;
        menu.count += 1;
        width = std::max(width, command_row(id, cfg, host, nullptr, Rect{ 0, 0, 0, row }, 0));
    }
    return place_popup(bounds, sel, bar_rect.left, width, menu);
}

Popup ToolbarLayout::place_popup(Rect bounds, Rect sel, int32_t left, int32_t width, const Popup& options) const noexcept {
    const uint16_t count = options.count;
    const Rect bars = rect_unite(bar_rect, prop_rect);
    const int32_t top = bars.top - bounds.top;
    const int32_t bottom = bounds.bottom - bars.bottom;
    const int32_t height = (options.commands[0] == ToolbarButtonId::none && options.families.empty())
        ? button
        : ((button * 4) / 5);
    const int32_t room = std::max({ 1, top, bottom });
    const int32_t div_min = std::max<int32_t>(1, std::min<int32_t>(3, count));
    const int32_t row = std::max<int32_t>(1, std::min(height, room / div_min));
    const uint16_t min_rows = (count > 12u) ? 5u : count;
    const int32_t w = std::min(width, rect_width(bounds));
    const int32_t x = std::clamp(left, bounds.left, bounds.right - w);
    bool above = prop_rect.top < bar_rect.top;
    if (std::min(top, bottom) < static_cast<int32_t>(min_rows) * row) {
        above = top > bottom;
    } else {
        const int32_t h = static_cast<int32_t>(std::min<uint16_t>(count, 12u)) * row;
        const int32_t a = rect_height(rect_intersect(box(x, bars.top - std::min(h, top), w, std::min(h, top)), sel));
        const int32_t b_h = rect_height(rect_intersect(box(x, bars.bottom, w, std::min(h, bottom)), sel));
        if (a != b_h) above = a < b_h;
    }
    const int32_t space = above ? top : bottom;
    const int32_t max_rows = std::max<int32_t>(1, space / row);
    const uint16_t rows = static_cast<uint16_t>(std::min<int32_t>({ static_cast<int32_t>(count), 12, max_rows }));
    const int32_t h = row * static_cast<int32_t>(rows);
    const int32_t y = above ? (bars.top - h) : bars.bottom;
    Popup menu = options;
    menu.rect = box(x, y, w, h);
    menu.row = row;
    menu.rows = rows;
    menu.first = std::min<uint16_t>(sat_sub_u16(menu.selected, static_cast<uint16_t>(rows / 2u)), static_cast<uint16_t>(count - rows));
    return menu;
}

bool ToolbarLayout::background(int32_t x, int32_t y) const noexcept {
    if (rect_contains(bar_rect, x, y)) {
        return hit_button(x, y) == ToolbarButtonId::none;
    }
    return rect_contains(prop_rect, x, y) &&
           !rect_contains(slider, x, y) &&
           !hit_size(x, y).has_value() &&
           hit_prop_action(x, y) == PropActionId::none &&
           !hit_color(x, y).has_value();
}

ToolbarButtonId ToolbarLayout::hit_button(int32_t x, int32_t y) const noexcept {
    if (rect_contains(bar_rect, x, y)) {
        for (size_t i = 0; i < buttons.size(); ++i) {
            if (rect_contains(button_rects[i], x, y)) return buttons[i];
        }
    }
    return ToolbarButtonId::none;
}

std::optional<Rect> ToolbarLayout::button_rect(ToolbarButtonId id) const noexcept {
    if (id == ToolbarButtonId::none) return std::nullopt;
    for (size_t i = 0; i < buttons.size(); ++i) {
        if (buttons[i] == id) return button_rects[i];
    }
    return std::nullopt;
}

Rect ToolbarLayout::action_rect(PropActionId id) const noexcept {
    for (size_t i = 0; i < action_count; ++i) {
        if (action_ids[i] == id) return action_rects[i];
    }
    return Rect{};
}

std::optional<uint8_t> ToolbarLayout::hit_size(int32_t x, int32_t y) const noexcept {
    for (size_t i = 0; i < size_rects.size(); ++i) {
        if (rect_contains(size_rects[i], x, y)) return static_cast<uint8_t>(i);
    }
    return std::nullopt;
}

PropActionId ToolbarLayout::hit_prop_action(int32_t x, int32_t y) const noexcept {
    for (size_t i = 0; i < action_count; ++i) {
        if (rect_contains(action_rects[i], x, y)) return action_ids[i];
    }
    return PropActionId::none;
}

std::optional<uint8_t> ToolbarLayout::hit_color(int32_t x, int32_t y) const noexcept {
    for (size_t i = 0; i < color_rects.size(); ++i) {
        if (rect_contains(color_rects[i], x, y)) return static_cast<uint8_t>(i);
    }
    return std::nullopt;
}

Hover ToolbarLayout::hover_at(int32_t x, int32_t y) const noexcept {
    if (rect_contains(prop_rect, x, y)) {
        if (rect_contains(slider, x, y)) return Hover::from_slider(slider);
        if (auto i = hit_size(x, y)) return Hover::from_size(size_rects[*i], *i);
        if (auto i = hit_color(x, y)) return Hover::from_color(color_rects[*i], *i);
        const PropActionId id = hit_prop_action(x, y);
        if (id != PropActionId::none) return Hover::from_action(action_rect(id), id);
    } else if (rect_contains(bar_rect, x, y)) {
        const ToolbarButtonId id = hit_button(x, y);
        if (auto r = button_rect(id)) return Hover::from_button(*r, id);
    }
    return Hover{};
}

Rect ToolbarLayout::tooltip_rect(Rect anchor, Rect menu, Rect bounds, int32_t w, int32_t h, int32_t gap) const noexcept {
    if (w > rect_width(bounds) || h > rect_height(bounds)) return Rect{};
    const Rect bars = rect_unite(bar_rect, prop_rect);
    if (!rect_is_empty(menu) && h <= rect_height(menu)) {
        const int32_t y = std::clamp((anchor.top + anchor.bottom - h) / 2, menu.top, menu.bottom - h);
        if (menu.right + gap + w <= bounds.right) return box(menu.right + gap, y, w, h);
        if (menu.left - gap - w >= bounds.left) return box(menu.left - gap - w, y, w, h);
    }
    const Rect area = rect_unite(bars, menu);
    const int32_t x = std::clamp((anchor.left + anchor.right - w) / 2, bounds.left, bounds.right - w);
    const int32_t above = area.top - gap - h;
    const int32_t below = area.bottom + gap;
    const bool prefer_above = rect_is_empty(menu)
        ? (prop_rect.top < bar_rect.top && !rect_is_empty(prop_rect))
        : (menu.top < bars.top);
    if (above >= bounds.top && (prefer_above || below + h > bounds.bottom)) {
        return box(x, above, w, h);
    }
    if (below + h <= bounds.bottom) {
        return box(x, below, w, h);
    }
    return Rect{};
}

// --- Rendering Functions ---

void render_toolbar(
    uint32_t* pixels,
    const ToolbarLayout* b,
    ToolKind active,
    ToolbarButtonId hovered,
    ToolbarButtonId pressed,
    const Actions& actions,
    const UiPalette* pal) noexcept {
    const draw::Surface s = surface(pixels, b->bar_rect, pal);
    const float scale = flt(b->button) / 30.0f;
    for (size_t i = 0; i < b->sep_count; ++i) {
        draw::fill_rect(&s, b->sep_rects[i], pal->sep);
    }
    const Button button{ px(2.0f, scale), 0.0f };
    for (size_t i = 0; i < b->buttons.size(); ++i) {
        const ToolbarButtonId id = b->buttons[i];
        const Rect r = b->button_rects[i];
        if (id == ToolbarButtonId::none) break;
        const bool disabled = !actions.enabled(id);
        const auto tool_opt = button_to_tool(id);
        const bool selected = tool_opt.has_value() && (*tool_opt == active);
        if (!disabled) {
            (void)button.paint(&s, r, pal->button_bg(ButtonState{ id == hovered, selected, id == pressed }));
        }
        const uint32_t ink = (id == ToolbarButtonId::action_ok) ? pal->ok_green : pal->button_ink(disabled, selected);
        const float size = flt(b->button) * 0.75f;
        if ((id == ToolbarButtonId::tool_arrow || id == ToolbarButtonId::tool_line) && (b->stroke % 3u) != 0u) {
            stroke_icon(&s, r, size, b->stroke, ink);
        } else {
            const IconKind ic = (id == ToolbarButtonId::tool_arrow && b->stroke >= 6u)
                ? IconKind::arrow_uniform
                : button_icon(id);
            icon(&s, r, size, ic, ink);
        }
    }
}

void render_popup(
    uint32_t* pixels,
    const Popup& menu,
    const PropBarState& state,
    const UiPalette* pal,
    const Platform* platform,
    const config::Config* cfg) noexcept {
    const draw::Surface s = surface(pixels, menu.rect, pal);
    const Button row{};
    for (uint16_t i = menu.first; i < static_cast<uint16_t>(menu.first + menu.rows); ++i) {
        const Rect r = menu.item(i);
        const ToolbarButtonId id = (menu.commands[0] == ToolbarButtonId::none) ? ToolbarButtonId::none : menu.commands[i];
        const bool selected = (id == ToolbarButtonId::none) ? (i == menu.selected) : (id == tool_button(state.tool));
        (void)row.paint(&s, r, pal->button_bg(ButtonState{ menu.hover.has_value() && *menu.hover == i, selected, false }));
        if (id != ToolbarButtonId::none) {
            const uint32_t ink = pal->button_ink(false, selected);
            icon(&s, box(r.left, r.top, menu.row, menu.row), flt(menu.row) * 0.65f, button_icon(id), ink);
            if (!platform) continue;
            (void)command_row(id, cfg, platform, &s, r, ink);
        } else if (!menu.families.empty()) {
            if (!platform) continue;
            const int32_t pad = menu.row / 3;
            const Rect label = box(r.left + pad, r.top, rect_width(r) - 2 * pad, rect_height(r));
            const char* fam = menu.families[i];
            family_label(&s, platform, label, flt(menu.row) * 0.54f, std::string_view(fam, std::strlen(fam)), pal->button_ink(false, selected));
        } else if (menu.opacity) {
            char buf[8];
            const int n = std::snprintf(buf, sizeof(buf), "%u%%", static_cast<unsigned>((i + 1u) * 10u));
            if (n <= 0 || static_cast<size_t>(n) >= sizeof(buf)) continue;
            text_draw::render_native_text(
                &s,
                platform,
                (r.left + r.right) / 2,
                (r.top + r.bottom) / 2,
                flt(menu.row) * 0.46f,
                false,
                std::string_view(buf, static_cast<size_t>(n)),
                pal->ink,
                255,
                true);
        } else {
            const int32_t pad = rect_height(r) / 4;
            variant_preview(&s, box(r.left + pad, r.top, rect_width(r) - 2 * pad, rect_height(r)), state, static_cast<uint8_t>(i), pal->ink);
        }
    }
    if (menu.rows < menu.count) {
        const Rect t = menu.thumb();
        const int32_t pad = std::max<int32_t>(1, rect_width(t) / 4);
        draw::fill_rounded_rect(
            &s,
            box(t.left + pad, t.top + 2, rect_width(t) - 2 * pad, rect_height(t) - 4),
            flt(pad),
            pal->ink,
            menu.grab.has_value() ? 175u : 105u);
    }
    draw::draw_frame(&s, menu.rect, 1, pal->edge, 255);
}

std::array<int32_t, 2> slider_track(Rect r, bool lens) noexcept {
    const int32_t h = rect_height(r);
    const int32_t pad = std::max<int32_t>(1, h / (lens ? 5 : 3));
    const int32_t x = r.left + pad;
    return { x, lens ? (x + (h * 12) / 5) : std::max(x + 1, r.right - pad - 1) };
}

void render_propbar(
    uint32_t* pixels,
    const ToolbarLayout* b,
    const PropBarState& state,
    const config::Config* cfg,
    const UiPalette* pal,
    const Platform* platform,
    Rect hover) noexcept {
    const draw::Surface s = surface(pixels, b->prop_rect, pal);
    const auto& palette = cfg->palette;
    const float scale = flt(b->button) / 30.0f;
    const float size = flt(b->button) * 0.75f;
    const int32_t inset = px(2.0f, scale);
    const Button button{ inset, 0.0f };
    for (size_t i = 0; i < b->sep_count; ++i) {
        draw::fill_rect(&s, b->sep_rects[i], pal->sep);
    }
    const uint32_t color = state.has_picked ? state.picked_color : palette[state.color_index];
    const uint32_t ink = (state.tool == ToolKind::mosaic || color == pal->preview_fallback_rgb) ? pal->ink : color;
    constexpr float radii[3] = { 2.2f, 3.6f, 5.4f };
    for (size_t i = 0; i < b->size_rects.size(); ++i) {
        const Rect r = b->size_rects[i];
        if (rect_is_empty(r)) break;
        const bool selected = (i == state.size_index && state.custom_size == 0);
        (void)button.paint(&s, r, pal->button_bg(ButtonState{ rect_equals(r, hover), selected, false }));
        draw::draw_disc(&s, flt(r.left + r.right) * 0.5f, flt(r.top + r.bottom) * 0.5f, radii[i] * scale, ink, 255);
    }
    if (!rect_is_empty(b->slider)) {
        const Rect r = b->slider;
        const bool lens = (state.tool == ToolKind::lens);
        const auto track = slider_track(r, lens);
        const float y = flt(r.top + r.bottom) * 0.5f;
        const auto range = state.size_range();
        const int32_t n = std::clamp(state.size_value(), range[0], range[1]);
        const float x = flt(track[0]) + flt(track[1] - track[0]) * flt(n - range[0]) / flt(std::max<int32_t>(1, range[1] - range[0]));
        const bool enabled = state.slider_enabled();
        draw::draw_line(&s, flt(track[0]), y, flt(track[1]), y, 2.0f * scale, pal->edge, 255);
        if (enabled) {
            draw::draw_line(&s, flt(track[0]), y, x, y, 2.0f * scale, pal->ink, 255);
        }
        draw::draw_disc(&s, enabled ? x : flt(track[0]), y, 5.0f * scale, enabled ? pal->ink : pal->disabled_ink, 255);
        if (lens) {
            char buf[40];
            const auto label = zoom_caption(buf, sizeof(buf), state);
            text_draw::render_native_text(
                &s,
                platform,
                (track[1] + r.right) / 2,
                static_cast<int32_t>(y),
                12.0f * scale,
                false,
                label,
                pal->ink,
                255,
                true);
        }
    }
    for (size_t i = 0; i < b->action_count; ++i) {
        const Rect r = b->action_rects[i];
        const PropActionId id = b->action_ids[i];
        bool selected = false;
        switch (id) {
            case PropActionId::outline:       selected = state.fill_style == FillStyle::outline; break;
            case PropActionId::solid:         selected = state.fill_style == FillStyle::solid; break;
            case PropActionId::bordered:      selected = state.fill_style == FillStyle::bordered; break;
            case PropActionId::text_bold:     selected = (state.text_style & editor::TEXT_BOLD) != 0; break;
            case PropActionId::text_italic:   selected = (state.text_style & editor::TEXT_ITALIC) != 0; break;
            case PropActionId::text_shadow:   selected = (state.text_style & editor::TEXT_SHADOW) != 0; break;
            case PropActionId::text_outline:  selected = (state.text_style & editor::TEXT_OUTLINE) != 0; break;
            case PropActionId::caption_frame: selected = state.caption_frame; break;
            case PropActionId::caption_tail:  selected = state.caption_frame && state.caption_tail; break;
            case PropActionId::random_mosaic: selected = state.random_mosaic; break;
            case PropActionId::color_sampler: selected = state.sampling_color; break;
            default:                          selected = false; break;
        }
        const bool disabled = state.disabled(id);
        // A disabled property can still show its selected background.
        (void)button.paint(&s, r, pal->button_bg(ButtonState{ !disabled && rect_equals(r, hover), selected, false }));
        const uint32_t fg = pal->button_ink(disabled, selected);
        std::optional<IconKind> glyph = std::nullopt;
        switch (id) {
            case PropActionId::bring_front:   glyph = IconKind::front; break;
            case PropActionId::send_back:     glyph = IconKind::back; break;
            case PropActionId::color_sampler: glyph = IconKind::sampler; break;
            case PropActionId::random_mosaic: glyph = IconKind::random_mosaic; break;
            default: break;
        }
        if (glyph.has_value()) {
            icon(&s, r, size, *glyph, fg);
        } else if (id == PropActionId::variants || id == PropActionId::select_font) {
            const float h = flt(rect_height(r));
            const float x = flt(r.right) - h * 0.32f;
            const float y = flt(r.top + r.bottom) * 0.5f;
            const float a = h * 0.094f;
            if (id == PropActionId::select_font) {
                const Rect label = box(r.left + px(0.17f, h), r.top, rect_width(r) - px(0.73f, h), rect_height(r));
                if (platform) {
                    family_label(&s, platform, label, h * 0.4f, state.font_name(cfg), fg);
                }
            } else {
                variant_preview(
                    &s,
                    box(r.left + px(0.23f, h), r.top, rect_width(r) - px(0.76f, h), rect_height(r)),
                    state,
                    state.variant(),
                    fg);
            }
            const float chev[6] = {
                x - a, y - a * 0.5f,
                x,     y + a * 0.5f,
                x + a, y - a * 0.5f,
            };
            draw::draw_polyline(&s, chev, 6, std::max(1.0f, a * 0.48f), fg, 255, false);
        } else {
            style_icon(&s, r, id, state.tool, fg, pal->bg);
        }
    }
    for (size_t i = 0; i < b->color_rects.size(); ++i) {
        const Rect r = b->color_rects[i];
        if (rect_is_empty(r)) break;
        (void)button.paint(&s, r, pal->button_bg(ButtonState{ rect_equals(r, hover), false, false }));
        if (i == state.color_index) {
            draw::draw_frame(&s, rect_inflate(r, -px(3.0f, scale)), std::max<int32_t>(1, inset), pal->accent_ink, 255);
        }
        const Rect swatch = rect_inflate(r, -px(7.0f, scale));
        draw::fill_rect(&s, swatch, palette[i]);
        draw::draw_frame(&s, swatch, 1, pal->swatch_edge, 255);
    }
}

void render_tooltip(
    uint32_t* pixels,
    int32_t box_w,
    int32_t box_h,
    std::string_view label,
    const Font* font,
    Size measured,
    const UiPalette* pal,
    const Platform* platform) noexcept {
    if (box_w <= 0 || box_h <= 0 || label.empty()) return;

    const Rect full{ 0, 0, box_w, box_h };
    draw::Surface surf{};
    surf.pixels = pixels;
    surf.stride = box_w;
    surf.clip = full;

    draw::fill_rect(&surf, full, pal->tip_bg);
    draw::draw_frame(&surf, full, 1, pal->tip_edge, 255);
    text_draw::render_styled_text(
        &surf,
        platform,
        box_w / 2,
        box_h / 2,
        font,
        measured,
        label,
        pal->tip_ink,
        255,
        true,
        {});
}

int32_t badge_width(
    const Platform* platform,
    int32_t sel_w,
    int32_t sel_h,
    std::string_view range,
    std::optional<int32_t> angle,
    float scale) noexcept {
    char buf[52];
    const auto text = badge_text(buf, sel_w, sel_h, range, angle);
    Font font{};
    font.pixel_size = 12.0f * scale;
    const int32_t padding = iroundf(6.0f * scale);
    if (platform && platform->text_measure) {
        const Size size = platform->text_measure(platform->context, &font, text.data(), text.size());
        if (size.width > 0) return size.width + 2 * padding;
    }
    return padding * (static_cast<int32_t>(text.size()) + 2);
}

void render_size_badge(
    uint32_t* pixels,
    int32_t box_w,
    int32_t box_h,
    int32_t sel_w,
    int32_t sel_h,
    std::string_view range,
    std::optional<int32_t> angle,
    float scale,
    const Platform* platform) noexcept {
    if (box_w <= 0 || box_h <= 0) return;
    std::memset(pixels, 0, static_cast<size_t>(box_w) * static_cast<size_t>(box_h) * sizeof(uint32_t));
    const Rect full{ 0, 0, box_w, box_h };
    draw::Surface surf{};
    surf.pixels = pixels;
    surf.stride = box_w;
    surf.clip = full;
    draw::fill_rect_alpha(&surf, full, 0x101010u, 225);
    char buf[52];
    const auto text = badge_text(buf, sel_w, sel_h, range, angle);
    text_draw::render_native_text(&surf, platform, box_w / 2, box_h / 2, 12.0f * scale, false, text, 0xFFFFFFu, 255, true);
}

// --- LongBar ---

std::string_view LongBar::caption(int32_t w, int32_t h, uint32_t lang, char* buf, size_t cap) const noexcept {
    const Locale l = Locale::from_id(lang);
    if (partial && hover != static_cast<int32_t>(Control::cancel)) return l.tr(StringId::wait_for_page);
    for (const auto& btn : kLongControls) {
        if (hover == static_cast<int32_t>(btn.control)) return l.tr(btn.label_id);
    }
    if (lost) return l.tr(StringId::scroll_back_to_reconnect);
    if (full) return l.tr(StringId::size_limit_reached);
    if (hover == static_cast<int32_t>(Control::auto_scroll)) {
        return l.tr(automatic == 2 ? StringId::pause_auto_scroll : StringId::start_auto_scroll);
    }
    if (automatic == 2) return l.tr(StringId::scrolling_automatically);
    if (automatic == 3) return l.tr(StringId::scroll_manually);
    if (rows == h) return l.tr(StringId::scroll_to_capture);
    const int n = std::snprintf(buf, cap, "%d \xC3\x97 %d", w, rows);
    if (n <= 0 || static_cast<size_t>(n) >= cap) return {};
    return std::string_view(buf, static_cast<size_t>(n));
}

int32_t LongBar::layout(
    int32_t x,
    int32_t y,
    uint32_t* pixels,
    const Platform* platform,
    bool dark,
    uint32_t lang,
    bool ocr,
    int32_t w,
    int32_t h) noexcept {
    const int32_t side = px(32.0f, scale);
    const int32_t pad = px(3.0f, scale);
    const int32_t left = pad + px(240.0f, scale);
    if (width == 0) {
        const int32_t btn_count = (features::ocr && ocr)
            ? static_cast<int32_t>(kLongControls.size())
            : static_cast<int32_t>(kLongControls.size() - 2);
        width = left + side * btn_count + pad;
        height = side + pad * 2;
    }
    const Rect status = box(pad, pad, left - pad, side);
    const UiPalette* pal = UiPalette::from_theme(dark);
    std::optional<draw::Surface> surf = std::nullopt;
    if (pixels) {
        surf = surface(pixels, box(0, 0, width, height), pal);
    }
    const bool is_auto = (automatic != 0) && !lost && !full;
    if (is_auto && rect_contains(status, x, y)) {
        return static_cast<int32_t>(Control::auto_scroll);
    }
    const Button face{ surf.has_value() ? px(2.0f, scale) : 0, 0.0f };
    int32_t next = left;
    for (const auto& btn : kLongControls) {
        const IconKind glyph = btn.icon_kind;
        if ((glyph == IconKind::ocr || glyph == IconKind::ocr_copy) &&
            (!features::ocr || left + side * static_cast<int32_t>(kLongControls.size()) + pad > width)) {
            continue;
        }
        const int32_t id = static_cast<int32_t>(btn.control);
        const Rect r = box(next, pad, side, side);
        next += side;
        if (rect_contains(r, x, y)) return id;
        if (surf.has_value()) {
            // Copy is highlighted by default, but hover replaces that highlight.
            const bool hot = (id == hover);
            (void)face.paint(&*surf, r, pal->button_bg(ButtonState{ hot, glyph == IconKind::ok && !hot, id == down }));
            icon(&*surf, r, 24.0f * scale, glyph, (glyph == IconKind::ok) ? pal->ok_green : pal->ink);
        }
    }
    if (surf.has_value()) {
        if (is_auto && hover == static_cast<int32_t>(Control::auto_scroll)) {
            (void)face.paint(&*surf, status, pal->button_bg(ButtonState{ true, false, down == hover }));
        }
        char buf[48];
        const auto label = caption(w, h, lang, buf, sizeof(buf));
        // Never paint a long translation over the copy button.
        draw::Surface caption_surface = *surf;
        caption_surface.clip.right = status.right - pad;
        text_draw::render_native_text(
            &caption_surface,
            platform,
            px(10.0f, scale),
            (height - px(16.0f, scale)) / 2,
            12.0f * scale,
            false,
            label,
            lost ? 0xDA6044u : pal->ink,
            255,
            false);
    }
    return 0;
}

} // namespace snip::ui::capture_bar
