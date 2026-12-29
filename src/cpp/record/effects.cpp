#include "record/effects.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace snip::record {

namespace {

inline int32_t floor_i32(float value) noexcept {
    int32_t i = static_cast<int32_t>(value);
    return i - (static_cast<float>(i) > value ? 1 : 0);
}

inline int32_t ceil_i32(float value) noexcept {
    return -floor_i32(-value);
}

inline uint32_t div_255(uint32_t value) noexcept {
    uint32_t shifted = value + 128u;
    return (shifted + (shifted >> 8)) >> 8;
}

inline uint8_t unit_cov(float v) noexcept {
    float c = std::clamp(v, 0.0f, 1.0f);
    return static_cast<uint8_t>(c * 255.0f + 0.5f);
}

void blend_mask_span(uint32_t* dst, const uint8_t* coverage, size_t count, uint32_t color_rgb, uint8_t global_alpha) noexcept {
    if (count == 0 || global_alpha == 0) return;
    const uint32_t src_b = color_rgb & 0xFFu;
    const uint32_t src_g = (color_rgb >> 8) & 0xFFu;
    const uint32_t src_r = (color_rgb >> 16) & 0xFFu;
    const uint32_t ga = global_alpha;

    size_t i = 0;
    while (i < count) {
        if (i + 8 <= count) {
            uint64_t word = 0;
            std::memcpy(&word, coverage + i, 8);
            if (word == 0) {
                i += 8;
                continue;
            }
        }
        uint32_t cov = coverage[i];
        if (cov != 0) {
            uint32_t eff_alpha = div_255(cov * ga);
            if (eff_alpha != 0) {
                uint32_t inv_alpha = 255u - eff_alpha;
                uint32_t d = dst[i];
                uint32_t out_b = div_255(src_b * eff_alpha + (d & 0xFFu) * inv_alpha);
                uint32_t out_g = div_255(src_g * eff_alpha + ((d >> 8) & 0xFFu) * inv_alpha);
                uint32_t out_r = div_255(src_r * eff_alpha + ((d >> 16) & 0xFFu) * inv_alpha);
                uint32_t out_a = div_255(255u * eff_alpha + ((d >> 24) & 0xFFu) * inv_alpha);
                dst[i] = (out_a << 24) | (out_r << 16) | (out_g << 8) | out_b;
            }
        }
        ++i;
    }
}

void draw_disc(uint32_t* pixels, int32_t w, int32_t h, float cx, float cy, float radius, uint32_t color_rgb, uint8_t alpha) noexcept {
    if (radius <= 0.0f || alpha == 0) return;
    const float pad = radius + 1.5f;
    const Rect clip{ 0, 0, w, h };
    const Rect bounds = rect_intersect(Rect{
        static_cast<int32_t>(std::floor(cx - pad)),
        static_cast<int32_t>(std::floor(cy - pad)),
        static_cast<int32_t>(std::ceil(cx + pad)),
        static_cast<int32_t>(std::ceil(cy + pad)),
    }, clip);
    if (rect_is_empty(bounds)) return;

    uint8_t mask_row[256];
    for (int32_t y = bounds.top; y < bounds.bottom; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f) - cy;
        const float dy2 = dy * dy;
        uint32_t* row_dst = pixels + static_cast<size_t>(y) * static_cast<size_t>(w);
        int32_t begin = bounds.left;
        while (begin < bounds.right) {
            int32_t end = std::min(bounds.right, begin + 256);
            size_t n = static_cast<size_t>(end - begin);
            for (size_t i = 0; i < n; ++i) {
                float dx = (static_cast<float>(begin + static_cast<int32_t>(i)) + 0.5f) - cx;
                float dist = std::sqrt(dx * dx + dy2) - radius;
                mask_row[i] = unit_cov(0.5f - dist);
            }
            blend_mask_span(row_dst + begin, mask_row, n, color_rgb, alpha);
            begin = end;
        }
    }
}

void draw_ellipse(uint32_t* pixels, int32_t w, int32_t h, float cx, float cy, float rx, float ry, float stroke_width, uint32_t color_rgb, uint8_t alpha) noexcept {
    if (rx <= 0.5f || ry <= 0.5f || alpha == 0) return;
    const float half_w = std::max(stroke_width * 0.5f, 0.5f);
    const float pad = half_w + 1.5f;
    const Rect clip{ 0, 0, w, h };
    const Rect bounds = rect_intersect(Rect{
        static_cast<int32_t>(std::floor(cx - rx - pad)),
        static_cast<int32_t>(std::floor(cy - ry - pad)),
        static_cast<int32_t>(std::ceil(cx + rx + pad)),
        static_cast<int32_t>(std::ceil(cy + ry + pad)),
    }, clip);
    if (rect_is_empty(bounds)) return;

    const float inv_rx2 = 1.0f / (rx * rx);
    const float inv_ry2 = 1.0f / (ry * ry);
    const float q = 2.0f * pad * pad * inv_rx2;
    uint8_t mask_row[256];

    for (int32_t y = bounds.top; y < bounds.bottom; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f) - cy;
        const float dy2_term = dy * dy * inv_ry2;
        const float gy = 2.0f * dy * inv_ry2;
        const float m = 1.0f - dy2_term;
        const float disc = std::sqrt(std::max(0.0f, q * (q + 2.0f * m) + pad * pad * gy * gy));
        const float extent = rx * std::sqrt(std::max(0.0f, m + q + disc)) + 1.0f;
        const float outer = (extent < rx + pad) ? extent : (rx + pad);
        const float inner = std::max(0.0f, rx * std::sqrt(std::max(0.0f, m + q - disc)) - 1.0f);
        const int32_t left = std::max(bounds.left, floor_i32(cx - outer));
        const int32_t right = std::min(bounds.right, ceil_i32(cx + outer));
        const int32_t gap_left = ceil_i32(cx - inner);
        const int32_t gap_right = floor_i32(cx + inner);

        uint32_t* row_dst = pixels + static_cast<size_t>(y) * static_cast<size_t>(w);
        int32_t begin = left;
        while (begin < right) {
            if (begin >= gap_left && begin < gap_right) {
                begin = gap_right;
                continue;
            }
            int32_t edge = (begin < gap_left && gap_left < gap_right) ? std::min(gap_left, right) : right;
            int32_t end = std::min(edge, begin + 256);
            size_t n = static_cast<size_t>(end - begin);
            for (size_t i = 0; i < n; ++i) {
                float dx = (static_cast<float>(begin + static_cast<int32_t>(i)) + 0.5f) - cx;
                float f = dx * dx * inv_rx2 + dy2_term - 1.0f;
                float gx = 2.0f * dx * inv_rx2;
                float grad = std::sqrt(gx * gx + gy * gy);
                float dist = (grad > 1e-6f) ? (std::fabs(f) / grad) : (half_w + 2.0f);
                mask_row[i] = unit_cov((half_w + 0.5f) - dist);
            }
            blend_mask_span(row_dst + begin, mask_row, n, color_rgb, alpha);
            begin = end;
        }
    }
}

} // namespace

void click_ring(uint32_t* pixels,
                int32_t w,
                int32_t h,
                float x,
                float y,
                float age_ms,
                float scale,
                bool right) noexcept {
    if (!pixels || w <= 0 || h <= 0) return;
    const float t = std::clamp(age_ms / 360.0f, 0.0f, 1.0f);
    const float ease = 1.0f - (1.0f - t) * (1.0f - t);
    const float r = (6.0f + 22.0f * ease) * scale;
    const float weight = 2.2f * scale;
    const uint32_t color = right ? 0xFF8C24u : 0x1A8CFFu;
    const uint8_t alpha = static_cast<uint8_t>((1.0f - t) * 225.0f);
    draw_disc(pixels, w, h, x, y, r, color, static_cast<uint8_t>(alpha / 4));
    draw_ellipse(pixels, w, h, x, y, r, r, weight, color, alpha);
}

} // namespace snip::record

extern "C" void snip_core_click_ring(uint32_t* pixels,
                                     int32_t w,
                                     int32_t h,
                                     float x,
                                     float y,
                                     float age_ms,
                                     float scale,
                                     bool right) {
    snip::record::click_ring(pixels, w, h, x, y, age_ms, scale, right);
}
