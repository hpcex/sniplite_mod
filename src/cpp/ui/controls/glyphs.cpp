#include "ui/controls/glyphs.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace snip::ui::controls {
namespace {

using graphics::draw::Surface;

// Helper drawing a scaled polyline on the 24-unit glyph grid.
void draw_gpoly(
    const Surface* surf,
    float ox,
    float oy,
    float u,
    float sw,
    const float* pts,
    size_t len,
    uint32_t color) noexcept {
    float scaled[32];
    const size_t n = std::min(len, std::size(scaled));
    for (size_t i = 0; i + 1 < n; i += 2) {
        scaled[i] = ox + pts[i] * u;
        scaled[i + 1] = oy + pts[i + 1] * u;
    }
    graphics::draw::draw_polyline(surf, scaled, n, sw, color, 255, false);
}

template <size_t N>
void draw_gpoly(
    const Surface* surf,
    float ox,
    float oy,
    float u,
    float sw,
    const float (&pts)[N],
    uint32_t color) noexcept {
    draw_gpoly(surf, ox, oy, u, sw, pts, N, color);
}

// Helper drawing a cubic Bezier stroke sampled into 10 smooth line segments.
void draw_gbezier(
    const Surface* surf,
    float ox,
    float oy,
    float u,
    float sw,
    float p0x,
    float p0y,
    float p1x,
    float p1y,
    float p2x,
    float p2y,
    float p3x,
    float p3y,
    uint32_t color) noexcept {
    float pts[22];
    for (size_t i = 0; i < 11; ++i) {
        const float t = static_cast<float>(i) / 10.0f;
        const float mt = 1.0f - t;
        const float mt2 = mt * mt;
        const float t2 = t * t;
        const float x = mt2 * mt * p0x + 3.0f * mt2 * t * p1x + 3.0f * mt * t2 * p2x + t2 * t * p3x;
        const float y = mt2 * mt * p0y + 3.0f * mt2 * t * p1y + 3.0f * mt * t2 * p2y + t2 * t * p3y;
        pts[i * 2] = ox + x * u;
        pts[i * 2 + 1] = oy + y * u;
    }
    graphics::draw::draw_polyline(surf, pts, 22, sw, color, 255, false);
}

// Helper drawing a rounded rectangle outline on the 24-unit glyph grid.
void draw_ground_outline(
    const Surface* surf,
    float ox,
    float oy,
    float u,
    float sw,
    float x0,
    float y0,
    float x1,
    float y1,
    float rad,
    uint32_t color) noexcept {
    const float r = rad;
    const float pts[] = {
        x0 + r,         y0,
        x1 - r,         y0,
        x1 - r * 0.29f, y0 + r * 0.29f,
        x1,             y0 + r,
        x1,             y1 - r,
        x1 - r * 0.29f, y1 - r * 0.29f,
        x1 - r,         y1,
        x0 + r,         y1,
        x0 + r * 0.29f, y1 - r * 0.29f,
        x0,             y1 - r,
        x0,             y0 + r,
        x0 + r * 0.29f, y0 + r * 0.29f,
        x0 + r,         y0,
    };
    draw_gpoly(surf, ox, oy, u, sw, pts, color);
}

void draw_gellipse(
    const Surface* surf,
    float ox,
    float oy,
    float u,
    float sw,
    float cx,
    float cy,
    float rx,
    float ry,
    uint32_t color) noexcept {
    graphics::draw::draw_ellipse(surf, ox + cx * u, oy + cy * u, rx * u, ry * u, sw, color, 255);
}

} // namespace

void draw_nav_glyph(
    const Surface* surf,
    NavGlyph glyph,
    Rect box,
    uint32_t color_rgb) noexcept {
    const float w = static_cast<float>(rect_width(box));
    const float h = static_cast<float>(rect_height(box));
    const float side = std::min(w, h);
    if (side < 8.0f) return;

    const float u = side / 24.0f;
    const float ox = static_cast<float>(box.left) + (w - side) * 0.5f;
    const float oy = static_cast<float>(box.top) + (h - side) * 0.5f;
    // Exact 17 / 240 stroke ratio from preferences_style.inc ExtCreatePen(..., 17).
    const float sw = std::max(1.7f * u, 1.3f);

    switch (glyph) {
        case NavGlyph::general: {
            static constexpr float p0[] = { 3, 5, 8, 5 };
            static constexpr float p1[] = { 12, 5, 21, 5 };
            static constexpr float p2[] = { 3, 12, 14, 12 };
            static constexpr float p3[] = { 18, 12, 21, 12 };
            static constexpr float p4[] = { 3, 19, 6, 19 };
            static constexpr float p5[] = { 10, 19, 21, 19 };
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p1, color_rgb);
            draw_gellipse(surf, ox, oy, u, sw, 10.0f, 5.0f, 2.0f, 2.0f, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p2, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p3, color_rgb);
            draw_gellipse(surf, ox, oy, u, sw, 16.0f, 12.0f, 2.0f, 2.0f, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p4, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p5, color_rgb);
            draw_gellipse(surf, ox, oy, u, sw, 8.0f, 19.0f, 2.0f, 2.0f, color_rgb);
            break;
        }
        case NavGlyph::capture: {
            static constexpr float p0[] = { 3, 9, 3, 4, 8, 4 };
            static constexpr float p1[] = { 16, 4, 21, 4, 21, 9 };
            static constexpr float p2[] = { 21, 15, 21, 20, 16, 20 };
            static constexpr float p3[] = { 8, 20, 3, 20, 3, 15 };
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p1, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p2, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p3, color_rgb);
            break;
        }
        case NavGlyph::pin: {
            static constexpr float p0[] = {
                7, 4, 17, 4, 16, 6, 16, 10, 19, 13, 19, 15,
                5, 15, 5, 13, 8, 10, 8, 6, 7, 4,
            };
            static constexpr float p1[] = { 12, 15, 12, 21 };
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p1, color_rgb);
            break;
        }
        case NavGlyph::record: {
            static constexpr float p0[] = { 15, 10, 21, 7, 21, 17, 15, 14 };
            draw_ground_outline(surf, ox, oy, u, sw, 2.5f, 6.0f, 15.0f, 18.2f, 1.5f, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            break;
        }
        case NavGlyph::picker: {
            static constexpr float p0[] = { 4, 16, 13, 7, 17, 11, 8, 20, 3, 21, 4, 16 };
            static constexpr float p1[] = { 12, 5, 19, 12 };
            static constexpr float p2[] = { 14, 7, 17, 4, 19, 3, 21, 5, 20, 7, 17, 10 };
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p1, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p2, color_rgb);
            break;
        }
        case NavGlyph::ocr: {
            static constexpr float p0[] = { 3, 8, 3, 4, 7, 4 };
            static constexpr float p1[] = { 17, 4, 21, 4, 21, 8 };
            static constexpr float p2[] = { 3, 16, 3, 20, 7, 20 };
            static constexpr float p3[] = { 17, 20, 21, 20, 21, 16 };
            static constexpr float p4[] = { 8, 9, 16, 9 };
            static constexpr float p5[] = { 12, 9, 12, 16 };
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p1, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p2, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p3, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p4, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p5, color_rgb);
            break;
        }
        case NavGlyph::hotkeys: {
            static constexpr float p0[] = { 6, 10, 7, 10 };
            static constexpr float p1[] = { 10, 10, 11, 10 };
            static constexpr float p2[] = { 14, 10, 15, 10 };
            static constexpr float p3[] = { 18, 10, 19, 10 };
            static constexpr float p4[] = { 6, 14, 7, 14 };
            static constexpr float p5[] = { 10, 14, 17, 14 };
            draw_ground_outline(surf, ox, oy, u, sw, 2.0f, 5.5f, 22.0f, 18.7f, 1.6f, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p1, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p2, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p3, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p4, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p5, color_rgb);
            break;
        }
        case NavGlyph::permissions: {
            static constexpr float p0[] = {
                12.0f, 3.0f, 20.0f, 6.0f, 20.0f, 12.2f, 17.0f, 17.5f, 12.0f, 21.0f,
                7.0f, 17.5f, 4.0f, 12.2f, 4.0f, 6.0f, 12.0f, 3.0f,
            };
            static constexpr float p1[] = { 8.6f, 12.2f, 11.0f, 14.6f, 15.6f, 9.8f };
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p1, color_rgb);
            break;
        }
        case NavGlyph::update: {
            static constexpr float p0[] = { 15, 10, 20, 10, 20, 5 };
            draw_gbezier(surf, ox, oy, u, sw, 19.9f, 10.0f, 18.6f, 5.4f, 14.6f, 3.1f, 10.3f, 4.2f, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 10.3f, 4.2f, 6.2f, 5.1f, 3.6f, 8.7f, 3.9f, 13.0f, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 3.9f, 13.0f, 4.4f, 17.9f, 7.9f, 20.7f, 12.3f, 20.7f, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 12.3f, 20.7f, 14.9f, 20.7f, 17.0f, 19.6f, 18.5f, 17.9f, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            break;
        }
        case NavGlyph::about: {
            static constexpr float p0[] = { 12.0f, 11.0f, 12.0f, 17.0f };
            static constexpr float p1[] = { 12.0f, 7.0f, 12.0f, 7.8f };
            draw_gellipse(surf, ox, oy, u, sw, 12.05f, 12.05f, 8.95f, 8.95f, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p1, color_rgb);
            break;
        }
        case NavGlyph::help: {
            static constexpr float p0[] = { 12.1f, 17.0f, 12.1f, 17.3f };
            draw_gellipse(surf, ox, oy, u, sw, 12.05f, 12.05f, 9.45f, 9.45f, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 8.6f, 10.0f, 8.8f, 7.8f, 10.3f, 7.0f, 12.2f, 7.0f, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 12.2f, 7.0f, 14.4f, 7.0f, 15.5f, 8.2f, 15.5f, 9.8f, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 15.5f, 9.8f, 15.5f, 11.9f, 12.1f, 12.4f, 12.1f, 14.6f, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, p0, color_rgb);
            break;
        }
    }
}

} // namespace snip::ui::controls
