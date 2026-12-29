#pragma once

#include "graphics/draw.hpp"
#include "platform_types.hpp"
#include "ui/theme.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace snip::ui::controls {

inline bool inside_check_segment(float x, float y, float ax, float ay, float bx, float by) noexcept {
    const float dx = bx - ax;
    const float dy = by - ay;
    const float t = std::clamp(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
    const float rx = x - (ax + t * dx);
    const float ry = y - (ay + t * dy);
    return rx * rx + ry * ry <= 0.85f * 0.85f;
}

inline void draw_selection_mark(
    const graphics::draw::Surface* surf,
    Rect b,
    bool is_radio,
    bool checked,
    uint32_t fg_rgb,
    uint32_t muted_rgb,
    uint32_t tick_bg_rgb
) noexcept {
    const Rect clipped = rect_intersect(b, surf->clip);
    if (rect_is_empty(clipped)) return;
    const float side_f = static_cast<float>(std::max(rect_width(b), 1));
    const uint32_t stroke_rgb = checked ? fg_rgb : muted_rgb;

    for (int32_t y = clipped.top; y < clipped.bottom; ++y) {
        const float ly = static_cast<float>(y - b.top);
        uint32_t* row = surf->pixel_ptr(clipped.left, y);
        for (int32_t x = clipped.left; x < clipped.right; ++x) {
            const float lx = static_cast<float>(x - b.left);
            uint32_t edge_hits = 0;
            uint32_t tick_hits = 0;

            for (int j = 0; j < 4; ++j) {
                const float sy = (4.0f * ly + static_cast<float>(j) + 0.5f) * 4.0f / side_f;
                for (int i = 0; i < 4; ++i) {
                    const float sx = (4.0f * lx + static_cast<float>(i) + 0.5f) * 4.0f / side_f;
                    const float dx0 = std::fabs(sx - 8.0f);
                    const float dy0 = std::fabs(sy - 8.0f);
                    if (is_radio) {
                        const float r2 = dx0 * dx0 + dy0 * dy0;
                        const bool ring = (r2 <= 7.5f * 7.5f && r2 > 6.2f * 6.2f);
                        if (checked) {
                            if (ring || r2 <= 3.65f * 3.65f) ++edge_hits;
                        } else {
                            if (ring) ++edge_hits;
                        }
                    } else {
                        const float dx = std::max(dx0 - 4.4f, 0.0f);
                        const float dy = std::max(dy0 - 4.4f, 0.0f);
                        const float corner = dx * dx + dy * dy;
                        const bool square = (corner <= 3.1f * 3.1f);
                        if (checked) {
                            if (square) ++edge_hits;
                            if (inside_check_segment(sx, sy, 4.1f, 8.1f, 6.9f, 10.8f) ||
                                inside_check_segment(sx, sy, 6.9f, 10.8f, 12.1f, 5.2f)) {
                                ++tick_hits;
                            }
                        } else {
                            if (square && corner > 1.85f * 1.85f) ++edge_hits;
                        }
                    }
                }
            }

            if (edge_hits > 0) {
                const size_t idx = static_cast<size_t>(x - clipped.left);
                const uint32_t ea = (edge_hits * 255u + 8u) / 16u;
                const uint32_t ta = (tick_hits * 255u + 8u) / 16u;
                const uint32_t under = row[idx] & 0x00FFFFFFu;
                uint32_t c = tone_rgb(under, stroke_rgb, ea);
                if (ta > 0) c = tone_rgb(c, tick_bg_rgb, ta);
                row[idx] = 0xFF000000u | c;
            }
        }
    }
}

} // namespace snip::ui::controls
