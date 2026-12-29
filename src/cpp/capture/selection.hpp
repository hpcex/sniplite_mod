#pragma once

//
// selection.hpp
//
// Selection resize handles, cursors, and hit-testing.
//

#include "platform_types.hpp"

#include <cstdint>

namespace snip::capture::selection {

enum class ResizeHandle : uint8_t {
    none = 0,
    top_left,
    top,
    top_right,
    right,
    bottom_right,
    bottom,
    bottom_left,
    left,
};

Cursor resize_cursor(ResizeHandle h, float radians) noexcept;
Rect resize_box(Rect initial, ResizeHandle handle, int32_t dx, int32_t dy) noexcept;
ResizeHandle hit_handle(Rect r, int32_t x, int32_t y, uint32_t hit, bool corners_only) noexcept;

} // namespace snip::capture::selection
