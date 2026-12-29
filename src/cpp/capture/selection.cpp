//
// selection.cpp
//
// Selection resize handles, cursors, and hit-testing.
//

#include "capture/selection.hpp"

#include <cmath>
#include <utility>

namespace snip::capture::selection {

namespace {

inline uint32_t abs_diff(int32_t a, int32_t b) noexcept {
    const int64_t d = static_cast<int64_t>(a) - static_cast<int64_t>(b);
    return static_cast<uint32_t>(d < 0 ? -d : d);
}

} // namespace

Cursor resize_cursor(ResizeHandle h, float radians) noexcept {
    static constexpr Cursor kAxes[4] = {
        SNIP_CURSOR_RESIZE_WE,
        SNIP_CURSOR_RESIZE_NWSE,
        SNIP_CURSOR_RESIZE_NS,
        SNIP_CURSOR_RESIZE_NESW,
    };
    constexpr float kFourOverPi = 4.0f / 3.14159265358979323846f;
    const int32_t step = static_cast<int32_t>(std::roundf(radians * kFourOverPi));
    const int32_t idx = (static_cast<int32_t>(static_cast<uint8_t>(h)) + step) & 3;
    return kAxes[idx];
}

Rect resize_box(Rect initial, ResizeHandle handle, int32_t dx, int32_t dy) noexcept {
    Rect r = initial;
    switch (handle) {
        case ResizeHandle::top_left:
            r.left += dx;
            r.top += dy;
            break;
        case ResizeHandle::top:
            r.top += dy;
            break;
        case ResizeHandle::top_right:
            r.right += dx;
            r.top += dy;
            break;
        case ResizeHandle::right:
            r.right += dx;
            break;
        case ResizeHandle::bottom_right:
            r.right += dx;
            r.bottom += dy;
            break;
        case ResizeHandle::bottom:
            r.bottom += dy;
            break;
        case ResizeHandle::bottom_left:
            r.left += dx;
            r.bottom += dy;
            break;
        case ResizeHandle::left:
            r.left += dx;
            break;
        case ResizeHandle::none:
            break;
    }
    if (r.left > r.right) std::swap(r.left, r.right);
    if (r.top > r.bottom) std::swap(r.top, r.bottom);
    return r;
}

ResizeHandle hit_handle(Rect r, int32_t x, int32_t y, uint32_t hit, bool corners_only) noexcept {
    const int32_t mx = (r.left + r.right) / 2;
    const int32_t my = (r.top + r.bottom) / 2;

    const bool near_l = abs_diff(x, r.left) <= hit;
    const bool near_r = abs_diff(x, r.right) <= hit;
    const bool near_t = abs_diff(y, r.top) <= hit;
    const bool near_b = abs_diff(y, r.bottom) <= hit;
    const bool near_mx = abs_diff(x, mx) <= hit;
    const bool near_my = abs_diff(y, my) <= hit;

    if (near_l && near_t) return ResizeHandle::top_left;
    if (near_r && near_t) return ResizeHandle::top_right;
    if (near_l && near_b) return ResizeHandle::bottom_left;
    if (near_r && near_b) return ResizeHandle::bottom_right;
    if (corners_only) return ResizeHandle::none;
    if (near_mx && near_t) return ResizeHandle::top;
    if (near_mx && near_b) return ResizeHandle::bottom;
    if (near_l && near_my) return ResizeHandle::left;
    if (near_r && near_my) return ResizeHandle::right;
    return ResizeHandle::none;
}

} // namespace snip::capture::selection
