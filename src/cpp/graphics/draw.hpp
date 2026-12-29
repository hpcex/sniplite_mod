#pragma once

#include "graphics/pixel.hpp"
#include "platform_types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

namespace snip::graphics::draw {

inline constexpr size_t MAX_SCAN_WIDTH = 8192;
inline constexpr uint8_t spotlight_alpha = 112;

struct Surface {
    uint32_t* pixels = nullptr;
    const Surface* background = nullptr;
    int32_t stride = 0;
    int32_t origin_x = 0;
    int32_t origin_y = 0;
    Rect clip{};
    std::optional<Rect> viewport = std::nullopt;

    Rect extent() const noexcept {
        return viewport.value_or(clip);
    }

    uint32_t* pixel_ptr(int32_t x, int32_t y) const noexcept {
        const size_t row_offset = static_cast<size_t>(y - origin_y);
        const size_t col_offset = static_cast<size_t>(x - origin_x);
        const size_t stride_u = static_cast<size_t>(stride);
        return pixels + row_offset * stride_u + col_offset;
    }

    void clear(Rect rect, uint32_t bgra) const noexcept {
        const Rect r = rect_intersect(rect, clip);
        if (rect_is_empty(r)) return;
        const size_t width = static_cast<size_t>(rect_width(r));
        if (rect_width(r) == stride) {
            pixel::fill_solid_span(pixel_ptr(r.left, r.top), width * static_cast<size_t>(rect_height(r)), bgra);
            return;
        }
        for (int32_t y = r.top; y < r.bottom; ++y) {
            pixel::fill_solid_span(pixel_ptr(r.left, y), width, bgra);
        }
    }
};

void fill_rect(const Surface* surf, Rect rect, uint32_t color_rgb) noexcept;
void fill_rect_alpha(const Surface* surf, Rect rect, uint32_t color_rgb, uint8_t alpha) noexcept;
void fill_rounded_rect(const Surface* surf, Rect rect, float radius, uint32_t color_rgb, uint8_t alpha) noexcept;
void draw_frame(const Surface* surf, Rect rect, int32_t thickness, uint32_t color_rgb, uint8_t alpha) noexcept;

inline float point_to_segment_dist_sq(float px, float py, float x0, float y0, float x1, float y1) noexcept {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len_sq = dx * dx + dy * dy;
    if (len_sq <= 1e-6f) {
        const float vx = px - x0;
        const float vy = py - y0;
        return vx * vx + vy * vy;
    }
    const float t = std::clamp(((px - x0) * dx + (py - y0) * dy) / len_sq, 0.0f, 1.0f);
    const float cx = x0 + t * dx - px;
    const float cy = y0 + t * dy - py;
    return cx * cx + cy * cy;
}

void draw_line(
    const Surface* surf,
    float x0,
    float y0,
    float x1,
    float y1,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha) noexcept;

void draw_polyline(
    const Surface* surf,
    const float* xy,
    size_t xy_len,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha,
    bool multiply) noexcept;

inline void draw_polyline(
    const Surface* surf,
    std::span<const float> xy,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha,
    bool multiply) noexcept {
    draw_polyline(surf, xy.data(), xy.size(), stroke_width, color_rgb, alpha, multiply);
}

void draw_ellipse(
    const Surface* surf,
    float cx,
    float cy,
    float rx,
    float ry,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha) noexcept;

void draw_disc(
    const Surface* surf,
    float cx,
    float cy,
    float radius,
    uint32_t color_rgb,
    uint8_t alpha) noexcept;

void draw_convex_polygon(
    const Surface* surf,
    const float* xy,
    size_t xy_len,
    uint32_t color_rgb,
    uint8_t alpha) noexcept;

inline void draw_convex_polygon(
    const Surface* surf,
    std::span<const float> xy,
    uint32_t color_rgb,
    uint8_t alpha) noexcept {
    draw_convex_polygon(surf, xy.data(), xy.size(), color_rgb, alpha);
}

float arrow_head_length(float len, float width) noexcept;

enum class StrokeKind {
    line,
    tapered_arrow,
    uniform_arrow,
};

struct StrokeShape {
    static constexpr float slope = 0.46f;
    static constexpr float back = 0.24f / slope;

    float len = 0.0f;
    float notch = 0.0f;
    float shaft = 0.0f;
    float half = 0.0f;
    float tail = 0.0f;
    float taper = 0.0f;
    bool uniform = true;
    uint8_t pattern = 0;
    float count = 0.0f;
    float step = 0.0f;
    float dash = 0.0f;
    float pad = 0.0f;

    static StrokeShape init(float len, float width, StrokeKind kind, uint8_t pattern) noexcept;
    float coverage_px(float along, float side) const noexcept;
};

struct StrokePath {
    struct Segment {
        float x = 0.0f;
        float y = 0.0f;
        float end_x = 0.0f;
        float end_y = 0.0f;
        float ux = 0.0f;
        float uy = 0.0f;
        float len = 0.0f;
        float offset = 0.0f;
        float start_cut = 0.0f;
        float end_cut = 0.0f;

        float coverage(const StrokeShape& shape, float px, float py) const noexcept;
    };

    Segment segments[128]{};
    size_t count = 0;
    float length = 0.0f;

    static StrokePath init(Point a, Point b, Point bend) noexcept;
    bool hit(float x, float y, float width, StrokeKind kind, uint8_t pattern, float tol) const noexcept;
    void paint(
        const Surface* surf,
        Rect bounds,
        float width,
        uint32_t color,
        uint8_t alpha,
        StrokeKind kind,
        uint8_t pattern) const noexcept;
};

void draw_arrow(
    const Surface* surf,
    float x0,
    float y0,
    float x1,
    float y1,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha,
    bool uniform_shaft,
    uint8_t pattern) noexcept;

void draw_mosaic(const Surface* dst, const Surface* src, Rect area, int32_t block_size) noexcept;
void draw_random_mosaic(const Surface* dst, Rect area, int32_t block_size, uint32_t seed) noexcept;

void draw_alpha_mask(
    const Surface* surf,
    int32_t x,
    int32_t y,
    const uint8_t* alpha_buf,
    int32_t width,
    int32_t height,
    int32_t stride_bytes,
    uint32_t color_rgb,
    uint8_t alpha) noexcept;

void draw_text_outline(
    const Surface* dst,
    int32_t x,
    int32_t y,
    const uint8_t* mask,
    int32_t width,
    int32_t height,
    int32_t radius,
    uint32_t rgb,
    uint8_t alpha) noexcept;

void draw_styled_line(
    const Surface* surf,
    float x0,
    float y0,
    float x1,
    float y1,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha,
    uint8_t style) noexcept;

void patterned_line(
    const Surface* surf,
    float x0,
    float y0,
    float x1,
    float y1,
    float w0,
    float w1,
    uint32_t color,
    uint8_t alpha,
    uint8_t style) noexcept;

void fill_ellipse(
    const Surface* surf,
    float cx,
    float cy,
    float rx,
    float ry,
    uint32_t color_rgb,
    uint8_t alpha) noexcept;

void star_vertices(Rect area, float out_xy[20]) noexcept;

void draw_star(
    const Surface* surf,
    Rect area,
    float stroke_width,
    uint32_t fill_color,
    uint32_t stroke_color,
    uint8_t alpha,
    uint8_t fill_mode) noexcept;

void draw_lens(
    const Surface* dst,
    const Surface* src,
    Rect sample,
    Rect display,
    int32_t border,
    uint32_t color) noexcept;

// Reuse one mask until a hole starts or ends. HoleIter provides next() -> std::optional<Rect>.
template <typename HoleIter>
void draw_spotlight(const Surface* surf, HoleIter holes) noexcept {
    const Rect clip = surf->clip;
    uint8_t mask[MAX_SCAN_WIDTH];
    int32_t x = clip.left;
    while (x < clip.right) {
        const int32_t right = std::min(x + static_cast<int32_t>(MAX_SCAN_WIDTH), clip.right);
        const size_t n = static_cast<size_t>(right - x);
        int32_t y = clip.top;
        while (y < clip.bottom) {
            int32_t bottom = clip.bottom;
            std::memset(mask, 255, n);
            HoleIter it = holes;
            while (const auto hole_opt = it.next()) {
                const Rect hole = *hole_opt;
                const int32_t l = std::max(x, hole.left);
                const int32_t r = std::min(right, hole.right);
                if (l >= r || hole.bottom <= y) continue;
                if (hole.top > y) {
                    bottom = std::min(bottom, hole.top);
                } else {
                    std::memset(mask + static_cast<size_t>(l - x), 0, static_cast<size_t>(r - l));
                    bottom = std::min(bottom, hole.bottom);
                }
            }
            while (y < bottom) {
                pixel::blend_mask_span(surf->pixel_ptr(x, y), mask, n, 0, spotlight_alpha);
                ++y;
            }
        }
        x = right;
    }
}

inline void draw_spotlight(const Surface* surf, std::span<const Rect> holes) noexcept {
    struct SpanIter {
        std::span<const Rect> items;
        size_t index = 0;
        std::optional<Rect> next() noexcept {
            if (index >= items.size()) return std::nullopt;
            return items[index++];
        }
    };
    draw_spotlight(surf, SpanIter{holes, 0});
}

} // namespace snip::graphics::draw
