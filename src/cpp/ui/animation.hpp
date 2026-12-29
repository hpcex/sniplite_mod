#pragma once

#include "graphics/draw.hpp"
#include "graphics/pixel.hpp"
#include "platform_types.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace snip::ui {

inline float sdf_round_rect(float px, float py, Rect b, float rad) noexcept {
    const float cx = static_cast<float>(b.left + b.right) * 0.5f;
    const float cy = static_cast<float>(b.top + b.bottom) * 0.5f;
    const float hw = std::max(static_cast<float>(rect_width(b)) * 0.5f - rad, 0.0f);
    const float hh = std::max(static_cast<float>(rect_height(b)) * 0.5f - rad, 0.0f);
    const float dx = std::max(std::fabs(px - cx) - hw, 0.0f);
    const float dy = std::max(std::fabs(py - cy) - hh, 0.0f);
    return std::sqrt(dx * dx + dy * dy) - rad;
}

inline void draw_clipped_ripple(
    const graphics::draw::Surface* surf,
    Rect b,
    int32_t inset,
    float corner_radius,
    float cx,
    float cy,
    float radius,
    uint32_t color_rgb,
    uint8_t alpha
) noexcept {
    if (alpha == 0 || radius <= 0.5f) return;
    const Rect inner = rect_intersect(Rect{b.left + inset, b.top + inset, b.right - inset, b.bottom - inset}, surf->clip);
    if (rect_is_empty(inner)) return;

    const Rect rbox{
        std::max(inner.left, static_cast<int32_t>(std::floor(cx - radius - 1.0f))),
        std::max(inner.top, static_cast<int32_t>(std::floor(cy - radius - 1.0f))),
        std::min(inner.right, static_cast<int32_t>(std::ceil(cx + radius + 1.0f))),
        std::min(inner.bottom, static_cast<int32_t>(std::ceil(cy + radius + 1.0f))),
    };
    if (rect_is_empty(rbox)) return;

    const size_t span_w = std::min(static_cast<size_t>(rbox.right - rbox.left), static_cast<size_t>(4096));
    uint8_t cov_buf[4096];
    const float rad = std::min(corner_radius, static_cast<float>(std::min(rect_width(inner), rect_height(inner))) * 0.5f);

    for (int32_t y = rbox.top; y < rbox.bottom; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        const float dy = py - cy;
        for (size_t i = 0; i < span_w; ++i) {
            const float px = static_cast<float>(rbox.left + static_cast<int32_t>(i)) + 0.5f;
            const float d_rect = sdf_round_rect(px, py, inner, rad);
            if (d_rect >= 0.75f) {
                cov_buf[i] = 0;
                continue;
            }
            const float dx = px - cx;
            const float d_circ = std::sqrt(dx * dx + dy * dy) - radius;
            const float d = std::max(d_rect, d_circ);
            if (d <= -0.5f) cov_buf[i] = 255;
            else if (d >= 0.5f) cov_buf[i] = 0;
            else cov_buf[i] = static_cast<uint8_t>(std::lround((0.5f - d) * 255.0f));
        }
        graphics::pixel::blend_mask_span(surf->pixel_ptr(rbox.left, y), cov_buf, span_w, color_rgb, alpha);
    }
}

} // namespace snip::ui
