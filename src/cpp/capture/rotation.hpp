#pragma once

#include "graphics/transform.hpp"
#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace snip::capture::rotation {

using Rotation = snip::graphics::transform::Rotation;

Rotation from_angle(float raw, uint32_t mods) noexcept;

void rotate_label(
    Rotation rot,
    const uint32_t* src,
    int32_t w,
    int32_t h,
    uint32_t* dst,
    int32_t width,
    int32_t height) noexcept;

struct Compass {
    Rect frame{};
    float cx = 0.0f;
    float cy = 0.0f;
    float radius = 0.0f;
    bool moving = false;

    static Compass layout(Rotation rot, Rect sel, float scale, bool moving) noexcept;
    void paint(Rotation rot, uint32_t* buf) const noexcept;
    void paint(Rotation rot, std::span<uint32_t> buf) const noexcept { paint(rot, buf.data()); }
};

void shade(
    const Point points[4],
    Rect band,
    uint32_t* output,
    size_t dst_pitch,
    float stroke,
    uint32_t color) noexcept;

} // namespace snip::capture::rotation
