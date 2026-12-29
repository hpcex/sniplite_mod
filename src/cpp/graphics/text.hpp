#pragma once

#include "graphics/draw.hpp"
#include "platform_types.hpp"

#include <cstdint>
#include <string_view>

namespace snip::graphics::text {

struct TextEffects {
    int32_t shadow = 0;
    int32_t radius = 0;
    uint32_t color = 0;
};

void render_native_text(
    const draw::Surface* dst,
    const Platform* platform_opt,
    int32_t x,
    int32_t y,
    float pixel_size,
    bool bold,
    std::string_view text,
    uint32_t color_rgb,
    uint8_t alpha,
    bool centered);

void render_styled_text(
    const draw::Surface* dst,
    const Platform* platform_opt,
    int32_t x,
    int32_t y,
    const Font* font,
    Size measured,
    std::string_view text,
    uint32_t color_rgb,
    uint8_t alpha,
    bool centered,
    TextEffects effects = {});

} // namespace snip::graphics::text
