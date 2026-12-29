#include "record/region.hpp"

#include <algorithm>
#include <climits>

namespace snip::record {

namespace {

constexpr int32_t kEdgeLeft   = 1;
constexpr int32_t kEdgeTop    = 2;
constexpr int32_t kEdgeRight  = 4;
constexpr int32_t kEdgeBottom = 8;
constexpr int32_t kEdgeMove   = kEdgeLeft | kEdgeTop | kEdgeRight | kEdgeBottom;

inline int32_t sat_add(int32_t a, int32_t b) noexcept {
    int64_t sum = static_cast<int64_t>(a) + static_cast<int64_t>(b);
    if (sum > INT32_MAX) return INT32_MAX;
    if (sum < INT32_MIN) return INT32_MIN;
    return static_cast<int32_t>(sum);
}

} // namespace

Guide guide(const Bar* bar, bool border, bool panning) noexcept {
    if (!border && !panning && bar->phase != Phase::idle) return Guide::hidden;
    switch (bar->phase) {
        case Phase::countdown:
        case Phase::preparing:  return Guide::waiting;
        case Phase::recording:
        case Phase::recovering: return Guide::recording;
        case Phase::paused:     return Guide::paused;
        case Phase::finalizing: return Guide::hidden;
        case Phase::idle:       return Guide::editable;
    }
    return Guide::hidden;
}

Size dimensions(int32_t width, int32_t height, bool gif) noexcept {
    const int32_t mask = gif ? -1 : -2;
    return Size{ width & mask, height & mask };
}

Rect drag(const Bar* bar, Rect start, Rect screen, int32_t edges, int32_t dx, int32_t dy) noexcept {
    if (bar->phase == Phase::finalizing || rect_is_empty(start) ||
        rect_width(screen) < rect_width(start) || rect_height(screen) < rect_height(start)) {
        return start;
    }
    if (edges == kEdgeMove) {
        const int32_t x = std::clamp(dx, screen.left - start.left, screen.right - start.right);
        const int32_t y = std::clamp(dy, screen.top - start.top, screen.bottom - start.bottom);
        return Rect{ start.left + x, start.top + y, start.right + x, start.bottom + y };
    }
    if (bar->phase != Phase::idle) return start;
    Rect r = start;
    if ((edges & kEdgeLeft) != 0) {
        r.left = std::clamp(sat_add(start.left, dx), screen.left, std::max(screen.left, start.right - 32));
    }
    if ((edges & kEdgeRight) != 0) {
        r.right = std::clamp(sat_add(start.right, dx), std::min(screen.right, start.left + 32), screen.right);
    }
    if ((edges & kEdgeTop) != 0) {
        r.top = std::clamp(sat_add(start.top, dy), screen.top, std::max(screen.top, start.bottom - 32));
    }
    if ((edges & kEdgeBottom) != 0) {
        r.bottom = std::clamp(sat_add(start.bottom, dy), std::min(screen.bottom, start.top + 32), screen.bottom);
    }
    return r;
}

} // namespace snip::record
