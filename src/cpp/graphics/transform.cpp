#include "graphics/transform.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace snip::graphics::transform {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTau = 2.0f * kPi;
constexpr float kQuarter = kPi * 0.5f;

inline float f(int32_t x) noexcept {
    return static_cast<float>(x);
}

inline int32_t rounded(float x) noexcept {
    return static_cast<int32_t>(std::round(x));
}

inline int32_t div_floor(int32_t a, int32_t b) noexcept {
    const int32_t q = a / b;
    const int32_t r = a % b;
    return (r < 0) ? (q - 1) : q;
}

} // namespace

Rotation Rotation::from_angle(float raw, Snap snap) noexcept {
    float a = std::fmod(raw + kPi, kTau);
    if (a < 0.0f) a += kTau;
    a -= kPi;
    const float q = std::round(a / kQuarter);
    if (snap.diagonal) {
        a = std::round(a / (kQuarter * 0.5f)) * (kQuarter * 0.5f);
    }
    const float tol = !snap.precise ? (kPi / 36.0f) : 0.000001f;
    if (std::fabs(a - q * kQuarter) <= tol) {
        if (q == 0.0f) return Rotation{};
        if (std::fabs(q) == 2.0f) return Rotation{kPi, -1.0f, 0.0f};
        return Rotation{q * kQuarter, 0.0f, q};
    }
    return Rotation{a, std::cos(a), std::sin(a)};
}

float Rotation::angle(Rect rect, Point pt) noexcept {
    return std::atan2(f(2 * pt.y - rect.top - rect.bottom), f(2 * pt.x - rect.left - rect.right));
}

Point Rotation::inverse(Point delta) const noexcept {
    return Point{
        rounded(c * f(delta.x) + s * f(delta.y)),
        rounded(-s * f(delta.x) + c * f(delta.y)),
    };
}

Point Rotation::map(Rect rect, Point pt, bool invert) const noexcept {
    if (radians == 0.0f) return pt;
    const float cx = f(rect.left + rect.right) * 0.5f;
    const float cy = f(rect.top + rect.bottom) * 0.5f;
    const float x = f(pt.x) - cx;
    const float y = f(pt.y) - cy;
    const float sv = invert ? -s : s;
    return Point{
        rounded(cx + x * c - y * sv),
        rounded(cy + x * sv + y * c),
    };
}

std::array<Point, 4> Rotation::corners(Rect rect) const noexcept {
    return {
        map(rect, Point{rect.left, rect.top}, false),
        map(rect, Point{rect.right, rect.top}, false),
        map(rect, Point{rect.right, rect.bottom}, false),
        map(rect, Point{rect.left, rect.bottom}, false),
    };
}

Rect Rotation::bounds(Rect rect, Rect full) const noexcept {
    if (radians == 0.0f) return rect_intersect(rect, full);
    const int32_t rw = rect_width(rect);
    const int32_t rh = rect_height(rect);
    if (c == 0.0f) {
        const int32_t x = div_floor(rect.left + rect.right - rh + 1, 2);
        const int32_t y = div_floor(rect.top + rect.bottom - rw + 1, 2);
        const Rect r{x, y, x + rh, y + rw};
        return rect_intersect(r, full);
    }
    const float dx = std::fabs(c) * f(rw) + std::fabs(s) * f(rh);
    const float dy = std::fabs(s) * f(rw) + std::fabs(c) * f(rh);
    const float cx = f(rect.left + rect.right);
    const float cy = f(rect.top + rect.bottom);
    const Rect r{
        static_cast<int32_t>(std::floor((cx - dx) * 0.5f)),
        static_cast<int32_t>(std::floor((cy - dy) * 0.5f)),
        static_cast<int32_t>(std::ceil((cx + dx) * 0.5f)),
        static_cast<int32_t>(std::ceil((cy + dy) * 0.5f)),
    };
    return rect_intersect(r, full);
}

Sample Rotation::sample(Rect rect, Rect area, int32_t x, int32_t y) const noexcept {
    const float dx = f(2 * x + 1 - rect_width(rect)) * 0.5f;
    const float dy = f(2 * y + 1 - rect_height(rect)) * 0.5f;
    return sample_at(rect, area, dx, dy);
}

Sample Rotation::sample_at(Rect rect, Rect area, float dx, float dy) const noexcept {
    const float sx = f(rect.left + rect.right - 1) * 0.5f + c * dx - s * dy;
    const float sy = f(rect.top + rect.bottom - 1) * 0.5f + s * dx + c * dy;
    if (s == 0.0f || c == 0.0f) {
        const int32_t x0 = static_cast<int32_t>(sx + std::copysign(0.5f, sx));
        const int32_t y0 = static_cast<int32_t>(sy + std::copysign(0.5f, sy));
        return Sample{
            std::clamp(x0, area.left, area.right - 1) - area.left,
            std::clamp(y0, area.top, area.bottom - 1) - area.top,
            0.0f,
            0.0f,
        };
    }
    const float u = std::clamp(sx, f(area.left), f(area.right - 1));
    const float v = std::clamp(sy, f(area.top), f(area.bottom - 1));
    const int32_t l = static_cast<int32_t>(std::floor(u));
    const int32_t t = static_cast<int32_t>(std::floor(v));
    return Sample{l - area.left, t - area.top, u - f(l), v - f(t)};
}

void Rotation::crop(Rect rect, Rect area, const uint32_t* input, uint32_t* output, size_t output_len) const noexcept {
    crop_rows(rect, area, input, static_cast<size_t>(rect_width(area)), output, output_len);
}

void Rotation::crop_rows(Rect rect, Rect area, const uint32_t* input, size_t stride, uint32_t* output, size_t output_len) const noexcept {
    const int32_t rw = rect_width(rect);
    const int32_t rh = rect_height(rect);
    if (rw <= 0) return;
    const size_t w = static_cast<size_t>(rw);

    size_t pos = 0;
    int32_t y = 0;
    while (pos < output_len) {
        const size_t row_len = std::min(w, output_len - pos);
        const float dy = f(2 * y + 1 - rh) * 0.5f;
        float dx = f(1 - rw) * 0.5f;
        for (size_t i = 0; i < row_len; ++i) {
            const Sample p = sample_at(rect, area, dx, dy);
            dx += 1.0f;
            const auto a = p.indices(stride);
            if (p.fx == 0.0f && p.fy == 0.0f) {
                output[pos + i] = input[a[0]];
                continue;
            }
            const uint32_t p0 = input[a[0]];
            const uint32_t p1 = input[a[1]];
            const uint32_t p2 = input[a[2]];
            const uint32_t p3 = input[a[3]];
            uint32_t out_px = 0;
            for (int ch = 0; ch < 4; ++ch) {
                const int shift = ch * 8;
                const float v0 = static_cast<float>((p0 >> shift) & 0xFFu);
                const float v1 = static_cast<float>((p1 >> shift) & 0xFFu);
                const float v2 = static_cast<float>((p2 >> shift) & 0xFFu);
                const float v3 = static_cast<float>((p3 >> shift) & 0xFFu);
                const float top = v0 + (v1 - v0) * p.fx;
                const float bottom = v2 + (v3 - v2) * p.fx;
                const float val = top + (bottom - top) * p.fy;
                const int32_t twice = static_cast<int32_t>(val + val);
                const uint32_t byte = static_cast<uint32_t>((twice + 1) >> 1);
                out_px |= (byte << shift);
            }
            output[pos + i] = out_px;
        }
        pos += row_len;
        ++y;
    }
}

} // namespace snip::graphics::transform
