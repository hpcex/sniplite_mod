#pragma once

#include <cstddef>
#include <cstdint>

namespace snip::graphics::composite {

// Blend one clipped premultiplied BGRA layer. Strides are in pixels.
// A null source is a uniform premultiplied color and has no backing bitmap.
void layer(
    uint32_t* dst,
    size_t pitch,
    const uint32_t* src,
    size_t stride,
    size_t w,
    size_t h,
    uint32_t color,
    uint8_t opacity) noexcept;

} // namespace snip::graphics::composite
