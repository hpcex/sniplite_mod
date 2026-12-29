#pragma once

#include "platform_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace snip::graphics::transform {

struct Sample {
    int32_t x = 0;
    int32_t y = 0;
    float fx = 0.0f;
    float fy = 0.0f;

    std::array<size_t, 4> indices(size_t stride) const noexcept {
        const size_t tl = static_cast<size_t>(y) * stride + static_cast<size_t>(x);
        const size_t tr = tl + (fx > 0.0f ? 1u : 0u);
        const size_t dy = (fy > 0.0f) ? stride : 0u;
        return {tl, tr, tl + dy, tr + dy};
    }

    float interpolate(const std::array<float, 4>& v) const noexcept {
        const float t = v[0] + (v[1] - v[0]) * fx;
        const float b = v[2] + (v[3] - v[2]) * fx;
        return t + (b - t) * fy;
    }
};

struct Rotation {
    float radians = 0.0f;
    float c = 1.0f;
    float s = 0.0f;

    struct Snap {
        bool diagonal = false;
        bool precise = false;
    };

    static Rotation from_angle(float raw, Snap snap = {}) noexcept;
    static float angle(Rect rect, Point pt) noexcept;

    Point inverse(Point delta) const noexcept;
    Point map(Rect rect, Point pt, bool invert) const noexcept;
    std::array<Point, 4> corners(Rect rect) const noexcept;
    Rect bounds(Rect rect, Rect full) const noexcept;
    Sample sample(Rect rect, Rect area, int32_t x, int32_t y) const noexcept;

    void crop(Rect rect, Rect area, const uint32_t* input, uint32_t* output, size_t output_len) const noexcept;
    void crop_rows(Rect rect, Rect area, const uint32_t* input, size_t stride, uint32_t* output, size_t output_len) const noexcept;

    void crop(Rect rect, Rect area, std::span<const uint32_t> input, std::span<uint32_t> output) const noexcept {
        crop(rect, area, input.data(), output.data(), output.size());
    }
    void crop_rows(Rect rect, Rect area, std::span<const uint32_t> input, size_t stride, std::span<uint32_t> output) const noexcept {
        crop_rows(rect, area, input.data(), stride, output.data(), output.size());
    }

private:
    Sample sample_at(Rect rect, Rect area, float dx, float dy) const noexcept;
};

} // namespace snip::graphics::transform
