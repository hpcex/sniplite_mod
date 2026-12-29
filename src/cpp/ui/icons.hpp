#pragma once

//
// icons.hpp
//
// Pixel-exact 20x20 vector toolbar and recording icons ported directly from
// sniplite's draw_icons.inc float programs.
//

#include "graphics/draw.hpp"
#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace snip::ui::icons {

enum class IconKind : uint8_t {
    rect,
    ellipse,
    line,
    arrow,
    pen,
    marker,
    mosaic,
    text,
    number,
    spot,
    lens,
    star,
    undo,
    redo,
    long_shot,
    ocr,
    ocr_copy,
    rec,
    gif,
    pin,
    save,
    close,
    ok,
    front,
    back,
    sampler,
    fill_outline,
    fill_solid,
    fill_bordered,
    arrow_uniform,
    random_mosaic,
    more,
    play,
    pause,
    stop,
    trash,
    cursor,
    volume,
    volume_off,
    mic,
    mic_off,
};

// Rasterize a 20x20 vector icon at (ox, oy) with size and exact original sniplite weights.
void draw_icon(
    const graphics::draw::Surface* surf,
    IconKind kind,
    float ox,
    float oy,
    float side,
    uint32_t color_rgb,
    uint8_t global_alpha) noexcept;

// Trace both arrowheads and the arc as one path so their joins share a coverage mask.
void rotation_cursor(uint32_t* pixels, size_t side) noexcept;

inline void rotation_cursor(std::span<uint32_t> pixels, size_t side) noexcept {
    rotation_cursor(pixels.data(), side);
}

// A two-tone ring centered on the hotspot shows the actual stroke diameter.
void marker_cursor(uint32_t* pixels, size_t side) noexcept;

inline void marker_cursor(std::span<uint32_t> pixels, size_t side) noexcept {
    marker_cursor(pixels.data(), side);
}

} // namespace snip::ui::icons
