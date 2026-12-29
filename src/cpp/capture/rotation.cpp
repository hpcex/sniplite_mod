#include "capture/rotation.hpp"
#include "graphics/draw.hpp"
#include "graphics/pixel.hpp"

#include <algorithm>
#include <cmath>

namespace snip::capture::rotation {

namespace {

inline float f(int32_t x) noexcept {
    return static_cast<float>(x);
}

inline int32_t rounded(float x) noexcept {
    return static_cast<int32_t>(std::round(x));
}

} // namespace

Rotation from_angle(float raw, uint32_t mods) noexcept {
    return Rotation::from_angle(
        raw,
        Rotation::Snap{
            (mods & MOD_SHIFT) != 0,
            (mods & MOD_ALT) != 0,
        });
}

void rotate_label(
    Rotation rot,
    const uint32_t* src,
    int32_t w,
    int32_t h,
    uint32_t* dst,
    int32_t width,
    int32_t height) noexcept {
    const size_t stride = static_cast<size_t>(w);
    for (int32_t y = 0; y < height; ++y) {
        const float dy = f(2 * y + 1 - height) * 0.5f;
        for (int32_t x = 0; x < width; ++x) {
            const float dx = f(2 * x + 1 - width) * 0.5f;
            const float sx = f(w - 1) * 0.5f + rot.c * dx + rot.s * dy;
            const float sy = f(h - 1) * 0.5f - rot.s * dx + rot.c * dy;
            uint32_t& out = dst[static_cast<size_t>(y * width + x)];
            if (sx < -1.0f || sy < -1.0f || sx >= f(w) || sy >= f(h)) {
                out = 0;
                continue;
            }
            const int32_t ix = static_cast<int32_t>(std::floor(sx));
            const int32_t iy = static_cast<int32_t>(std::floor(sy));
            float col[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            const float fx = sx - f(ix);
            const float fy = sy - f(iy);
            for (int k = 0; k < 4; ++k) {
                const int32_t u = ix + (k % 2);
                const int32_t v = iy + (k / 2);
                if (u >= 0 && v >= 0 && u < w && v < h) {
                    const float alpha = ((k % 2 == 0) ? (1.0f - fx) : fx) * ((k < 2) ? (1.0f - fy) : fy);
                    const uint32_t px = src[static_cast<size_t>(v) * stride + static_cast<size_t>(u)];
                    col[0] += static_cast<float>(px & 0xFFu) * alpha;
                    col[1] += static_cast<float>((px >> 8) & 0xFFu) * alpha;
                    col[2] += static_cast<float>((px >> 16) & 0xFFu) * alpha;
                    col[3] += static_cast<float>((px >> 24) & 0xFFu) * alpha;
                }
            }
            const uint32_t b = static_cast<uint32_t>(std::round(col[0]));
            const uint32_t g = static_cast<uint32_t>(std::round(col[1]));
            const uint32_t r = static_cast<uint32_t>(std::round(col[2]));
            const uint32_t a = static_cast<uint32_t>(std::round(col[3]));
            out = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
}

Compass Compass::layout(Rotation rot, Rect sel, float scale, bool moving) noexcept {
    const float least = f(std::min(rect_width(sel), rect_height(sel)));
    const float r = std::min(
        least * 0.45f,
        moving ? std::clamp(least * 0.24f, 10.0f * scale, 24.0f * scale)
               : std::clamp(least * 0.16f, 8.0f * scale, 14.0f * scale));
    const float offset = moving ? 0.0f : std::max(0.0f, f(rect_height(sel)) * 0.5f - r - std::round(6.0f * scale));
    const float x = f(sel.left + sel.right) * 0.5f + offset * rot.s;
    const float y = f(sel.top + sel.bottom) * 0.5f - offset * rot.c;
    const int32_t half = static_cast<int32_t>(std::ceil(r) + 2.0f);
    const int32_t l = rounded(x) - half;
    const int32_t t = rounded(y) - half;
    return Compass{
        Rect{l, t, l + 2 * half, t + 2 * half},
        x - f(l),
        y - f(t),
        r,
        moving,
    };
}

void Compass::paint(Rotation rot, uint32_t* buf) const noexcept {
    const int32_t side = rect_width(frame);
    const float r = radius;
    const float inv = 1.0f / r;
    const float bg = moving ? 0.65f : 0.53f;
    const float fg = moving ? 0.96f : 0.88f;
    for (int32_t y = 0; y < side; ++y) {
        const float dy = f(y) + 0.5f - cy;
        for (int32_t x = 0; x < side; ++x) {
            const float dx = f(x) + 0.5f - cx;
            const float dist = std::sqrt(dx * dx + dy * dy) - r;
            const float u = std::fabs(dx * rot.c + dy * rot.s) * inv;
            const float v = (dy * rot.c - dx * rot.s) * inv;
            const float head = std::max({u - (v + 0.48f) * 0.92f, -0.48f - v, v - 0.02f});
            const float shaft = std::max({u - 0.15f, -v, v - 0.46f});
            const float ring = std::clamp(1.4f - std::fabs(dist + 0.5f), 0.0f, 1.0f) * 0.25f;
            const float ink = std::min(1.0f, std::clamp(0.5f - std::min(head, shaft) * r, 0.0f, 1.0f) * fg + ring);
            const float base = std::clamp(0.5f - dist, 0.0f, 1.0f) * bg * (1.0f - ink);
            const uint32_t a = static_cast<uint32_t>((ink + base) * 255.0f + 0.5f);
            const uint32_t c = static_cast<uint32_t>(ink * 255.0f + base * 24.0f + 0.5f);
            buf[static_cast<size_t>(y * side + x)] = (a << 24) | (c * 0x010101u);
        }
    }
}

void shade(
    const Point points[4],
    Rect band,
    uint32_t* output,
    size_t dst_pitch,
    float stroke,
    uint32_t color) noexcept {
    const size_t width = static_cast<size_t>(rect_width(band));
    for (int32_t y = band.top; y < band.bottom; ++y) {
        uint32_t* dst = output + static_cast<size_t>(y - band.top) * dst_pitch;
        int32_t l = band.right;
        int32_t r = band.left;
        for (size_t i = 0; i < 4; ++i) {
            const Point p = points[i];
            const Point q = points[(i + 1) % 4];
            if ((p.y > y) == (q.y > y)) continue;
            const int32_t ix = p.x + rounded((f(y - p.y) + 0.5f) * f(q.x - p.x) / f(q.y - p.y));
            l = std::min(l, ix);
            r = std::max(r, ix);
        }
        if (r <= band.left || l >= band.right || l >= r) {
            graphics::pixel::dim_row(dst, dst, width);
        } else {
            if (l > band.left) {
                graphics::pixel::dim_row(dst, dst, static_cast<size_t>(l - band.left));
            }
            if (r < band.right) {
                const size_t off = static_cast<size_t>(r - band.left);
                graphics::pixel::dim_row(dst + off, dst + off, width - off);
            }
        }
    }
    graphics::draw::Surface surf{};
    surf.pixels = output;
    surf.stride = static_cast<int32_t>(dst_pitch);
    surf.origin_x = band.left;
    surf.origin_y = band.top;
    surf.clip = band;
    for (size_t i = 0; i < 4; ++i) {
        const Point p = points[i];
        const Point q = points[(i + 1) % 4];
        graphics::draw::draw_line(&surf, f(p.x), f(p.y), f(q.x), f(q.y), stroke, color, 255);
    }
}

} // namespace snip::capture::rotation
