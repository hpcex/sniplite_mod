#pragma once

#include "platform_types.hpp"
#include <algorithm>
#include <cstdint>

namespace snip::ui::controls {

struct Scrollbar {
    Rect track{};
    int32_t visible = 0;
    int32_t total = 0;
    int32_t minimum = 0;

    int32_t length() const noexcept {
        const int32_t h = rect_height(track);
        return std::min(h, std::max(minimum, (h * visible) / total));
    }

    Rect thumb(int32_t offset) const noexcept {
        if (total <= visible || rect_is_empty(track)) return Rect{};
        const int32_t size = length();
        const int32_t top = track.top + ((rect_height(track) - size) * offset) / (total - visible);
        return Rect{track.left, top, track.right, top + size};
    }

    int32_t drag(int32_t y, int32_t grab, int32_t current, bool rows) const noexcept {
        if (total <= visible || rect_is_empty(track)) return current;
        const int32_t travel = rect_height(track) - length();
        if (travel <= 0) return current;
        const int32_t pos = std::clamp(y - track.top - grab, 0, travel);
        const int32_t bias = rows ? (travel / 2) : 0;
        return (pos * (total - visible) + bias) / travel;
    }
};

} // namespace snip::ui::controls
