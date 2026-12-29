#pragma once

#include "graphics/draw.hpp"
#include "platform_types.hpp"
#include "ui/icons.hpp"
#include "ui/metrics.hpp"

#include <cstdint>
#include <optional>

namespace snip::ui::controls {

inline void icon(
    const graphics::draw::Surface* s,
    Rect r,
    float size,
    icons::IconKind id,
    uint32_t ink) noexcept {
    icons::draw_icon(
        s,
        id,
        (flt(r.left + r.right) - size) * 0.5f,
        (flt(r.top + r.bottom) - size) * 0.5f,
        size,
        ink,
        255);
}

struct Button {
    int32_t inset = 0;
    float radius = 0.0f;

    Rect paint(const graphics::draw::Surface* s, Rect bounds, std::optional<uint32_t> bg) const noexcept {
        const Rect face = rect_inflate(bounds, -inset);
        if (bg.has_value()) {
            if (radius == 0.0f) {
                graphics::draw::fill_rect(s, face, *bg);
            } else {
                graphics::draw::fill_rounded_rect(s, face, radius, *bg, 255);
            }
        }
        return face;
    }
};

} // namespace snip::ui::controls
