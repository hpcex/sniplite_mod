#pragma once

#include "platform_types.hpp"

namespace snip::ui {

inline Rect box(int32_t x, int32_t y, int32_t w, int32_t h) noexcept {
    return Rect{x, y, x + w, y + h};
}

struct Rows {
    Rect bounds{};
    int32_t height = 1;

    int32_t index(int32_t y) const noexcept {
        int32_t diff = y - bounds.top;
        int32_t q = diff / height;
        int32_t r = diff % height;
        if (r != 0 && ((r < 0) != (height < 0))) --q;
        return q;
    }

    Rect item(int32_t i) const noexcept {
        int32_t top = bounds.top + i * height;
        return Rect{bounds.left, top, bounds.right, top + height};
    }
};

} // namespace snip::ui
