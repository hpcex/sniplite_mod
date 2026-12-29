#pragma once

#include "graphics/draw.hpp"
#include "platform_types.hpp"

#include <cstdint>

namespace snip::ui::controls {

enum class NavGlyph : uint8_t {
    general = 0,
    capture = 1,
    pin = 2,
    record = 3,
    picker = 4,
    ocr = 5,
    hotkeys = 6,
    permissions = 7,
    update = 8,
    about = 9,
    help = 10,
};

// Draw original sniplite's exact 24x24 Preferences nav & help icon centered in box.
void draw_nav_glyph(
    const graphics::draw::Surface* surf,
    NavGlyph glyph,
    Rect box,
    uint32_t color_rgb) noexcept;

} // namespace snip::ui::controls
