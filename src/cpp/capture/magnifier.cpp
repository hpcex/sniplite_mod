//
// magnifier.cpp
//
// Magnifier and color-picker loupe placement, color label formatting, and rendering.
//

#include "capture/magnifier.hpp"

#include "core/i18n.hpp"
#include "graphics/draw.hpp"
#include "graphics/pixel.hpp"
#include "graphics/text.hpp"
#include "ui/layout.hpp"
#include "ui/metrics.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace snip::capture::magnifier {

namespace draw = snip::graphics::draw;
namespace pixel = snip::graphics::pixel;
namespace text_draw = snip::graphics::text;

Rect place(Point cursor, Rect bounds, float scale, bool picker, bool sampling) noexcept {
    const int32_t cell = std::max<int32_t>(ui::px(picker ? 6.0f : 5.0f, scale), 3);
    const int32_t w = 25 * cell + 2;
    const int32_t h = 19 * cell + 2 + ui::px(picker ? 64.0f : 46.0f, scale);
    // The sampler points down and left. Keep its handle clear at either edge.
    const int32_t gap = ui::px((picker || sampling) ? 32.0f : 18.0f, scale);
    const int32_t x = (cursor.x + gap + w <= bounds.right)
        ? (cursor.x + gap)
        : std::max(bounds.left, cursor.x - gap - w);
    const int32_t y = (cursor.y + gap + h <= bounds.bottom)
        ? (cursor.y + gap)
        : std::max(bounds.top, cursor.y - gap - h);
    return ui::box(x, y, w, h);
}

std::string_view color_label(char* buf, size_t cap, uint32_t rgb, bool hex) noexcept {
    if (hex) {
        if (cap < 7) return {};
        buf[0] = '#';
        const auto h = pixel::hex_rgb(rgb);
        std::memcpy(buf + 1, h.data(), 6);
        return std::string_view(buf, 7);
    }
    const int n = std::snprintf(
        buf, cap, "%u, %u, %u",
        (rgb >> 16) & 255u,
        (rgb >> 8) & 255u,
        rgb & 255u);
    if (n <= 0 || static_cast<size_t>(n) >= cap) return {};
    return std::string_view(buf, static_cast<size_t>(n));
}

void render_magnifier(
    uint32_t* pixels_buf,
    int32_t box_w,
    int32_t box_h,
    const Display* source,
    Point sample_point,
    Point display_point,
    float scale,
    bool show_hex,
    std::optional<PickerInfo> picker,
    const Platform* platform) noexcept {
    if (box_w <= 0 || box_h <= 0 || !pixels_buf || !source || !source->pixels_bgra) return;
    if (source->pixel_width <= 0 || source->pixel_height <= 0) return;
    const uint32_t* screen_pixels = source->pixels_bgra;
    const size_t screen_stride = static_cast<size_t>(source->stride_pixels);

    std::memset(pixels_buf, 0, static_cast<size_t>(box_w) * static_cast<size_t>(box_h) * sizeof(uint32_t));
    const Rect full_rect{ 0, 0, box_w, box_h };
    draw::Surface surf{};
    surf.pixels = pixels_buf;
    surf.stride = box_w;
    surf.clip = full_rect;

    const int32_t footer_h = iroundf((picker.has_value() ? 64.0f : 46.0f) * scale);
    const int32_t grid_h = std::max<int32_t>(box_h - footer_h - 2, 19);
    constexpr int32_t cells_x = 25;
    constexpr int32_t cells_y = 19;
    const int32_t cell_w = std::max<int32_t>((box_w - 2) / cells_x, 3);
    const int32_t cell_h = std::max<int32_t>(grid_h / cells_y, 3);
    constexpr int32_t half_x = cells_x / 2;
    constexpr int32_t half_y = cells_y / 2;

    for (int32_t cy = 0; cy < cells_y; ++cy) {
        const int32_t sy = std::clamp(sample_point.y + (cy - half_y), 0, source->pixel_height - 1);
        const uint32_t* src_row = screen_pixels + static_cast<size_t>(sy) * screen_stride;
        const int32_t py0 = 1 + cy * cell_h;
        if (py0 >= grid_h) break;

        for (int32_t cx = 0; cx < cells_x; ++cx) {
            const int32_t sx = std::clamp(sample_point.x + (cx - half_x), 0, source->pixel_width - 1);
            const uint32_t sample = src_row[static_cast<size_t>(sx)] | 0xFF000000u;
            const int32_t px0 = 1 + cx * cell_w;
            const int32_t span = std::min(cell_w, box_w - px0);
            if (span <= 0) break;
            pixel::fill_solid_span(surf.pixel_ptr(px0, py0), static_cast<size_t>(span), sample);
        }

        const uint32_t* first_row = surf.pixel_ptr(0, py0);
        const size_t row_bytes = static_cast<size_t>(box_w) * sizeof(uint32_t);
        for (int32_t ry = 1; ry < cell_h && py0 + ry <= grid_h; ++ry) {
            std::memcpy(surf.pixel_ptr(0, py0 + ry), first_row, row_bytes);
        }
    }

    const int32_t cx_left = 1 + half_x * cell_w;
    const int32_t cx_right = cx_left + cell_w;
    const int32_t cy_top = 1 + half_y * cell_h;
    const int32_t cy_bot = cy_top + cell_h;

    draw::fill_rect_alpha(&surf, Rect{ 0, cy_top, cx_left, cy_bot }, ui::selection_rgb, 110);
    draw::fill_rect_alpha(&surf, Rect{ cx_right, cy_top, box_w, cy_bot }, ui::selection_rgb, 110);
    draw::fill_rect_alpha(&surf, Rect{ cx_left, 0, cx_right, cy_top }, ui::selection_rgb, 110);
    draw::fill_rect_alpha(&surf, Rect{ cx_left, cy_bot, cx_right, grid_h }, ui::selection_rgb, 110);
    draw::draw_frame(&surf, Rect{ cx_left, cy_top, cx_right, cy_bot }, 1, 0xFFFFFFu, 255);

    const Rect footer_rect{ 0, grid_h + 1, box_w, box_h };
    draw::fill_rect(&surf, footer_rect, 0x1E1E1Eu);

    const int32_t c_y = std::clamp(sample_point.y, 0, source->pixel_height - 1);
    const int32_t c_x = std::clamp(sample_point.x, 0, source->pixel_width - 1);
    const uint32_t center_px = screen_pixels[static_cast<size_t>(c_y) * screen_stride + static_cast<size_t>(c_x)];
    const uint32_t sample_rgb = center_px & 0xFFFFFFu;

    const int32_t pad_x = iroundf(8.0f * scale);
    const int32_t line1_y = grid_h + iroundf(4.0f * scale);
    const int32_t line2_y = grid_h + iroundf(22.0f * scale);

    char pos_buf[32];
    std::string_view pos_str;
    if (picker.has_value()) {
        pos_str = color_label(pos_buf, sizeof(pos_buf), sample_rgb, true);
    } else {
        const int n = std::snprintf(pos_buf, sizeof(pos_buf), "%d, %d", display_point.x, display_point.y);
        if (n > 0 && static_cast<size_t>(n) < sizeof(pos_buf)) {
            pos_str = std::string_view(pos_buf, static_cast<size_t>(n));
        }
    }
    text_draw::render_native_text(
        &surf,
        platform,
        pad_x,
        line1_y,
        12.0f * scale,
        false,
        pos_str,
        (picker.has_value() && show_hex) ? 0x87C8FFu : 0xEAEAEAu,
        255,
        false);

    const int32_t sw_sz = iroundf(11.0f * scale);
    const Rect sw_box{ pad_x, line2_y + 2, pad_x + sw_sz, line2_y + 2 + sw_sz };
    draw::fill_rect(&surf, sw_box, sample_rgb);
    draw::draw_frame(&surf, sw_box, 1, 0xFFFFFFu, 220);

    char col_buf[32];
    const std::string_view prefix = picker.has_value() ? std::string_view("RGB  ") : std::string_view{};
    if (!prefix.empty()) std::memcpy(col_buf, prefix.data(), prefix.size());
    const auto value = color_label(col_buf + prefix.size(), sizeof(col_buf) - prefix.size(), sample_rgb, !picker.has_value() && show_hex);
    const std::string_view col_str(col_buf, prefix.size() + value.size());
    text_draw::render_native_text(
        &surf,
        platform,
        sw_box.right + iroundf(6.0f * scale),
        line2_y,
        12.0f * scale,
        false,
        col_str,
        (picker.has_value() && !show_hex) ? 0x87C8FFu : 0xEAEAEAu,
        255,
        false);

    if (picker.has_value()) {
        char msg[64];
        const i18n::Locale l = i18n::Locale::from_id(picker->lang);
        const auto copied = l.tr(i18n::StringId::copied);
        std::string_view hint;
        if (!picker->copied.empty()) {
            const int n = std::snprintf(
                msg, sizeof(msg), "%.*s  %.*s",
                static_cast<int>(copied.size()), copied.data(),
                static_cast<int>(picker->copied.size()), picker->copied.data());
            if (n > 0 && static_cast<size_t>(n) < sizeof(msg)) {
                hint = std::string_view(msg, static_cast<size_t>(n));
            }
        } else {
            hint = l.tr(i18n::StringId::click_to_copy_esc_to);
        }
        text_draw::render_native_text(&surf, platform, pad_x, grid_h + ui::px(40.0f, scale), 11.0f * scale, false, hint, 0xDDDDDDu, 255, false);
    }

    draw::draw_frame(&surf, full_rect, 1, 0x101010u, 255);
}

} // namespace snip::capture::magnifier
