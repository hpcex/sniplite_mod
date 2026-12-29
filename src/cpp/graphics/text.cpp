#include "graphics/text.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace snip::graphics::text {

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
    bool centered) {
    Font font{};
    font.pixel_size = pixel_size;
    font.bold = bold;
    render_styled_text(dst, platform_opt, x, y, &font, Size{0, 0}, text, color_rgb, alpha, centered, TextEffects{});
}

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
    TextEffects effects) {
    if (!platform_opt || !platform_opt->text_measure || !platform_opt->text_rasterize) return;
    if (text.empty()) return;

    const Size sz = (measured.width > 0 && measured.height > 0)
                        ? measured
                        : platform_opt->text_measure(platform_opt->context, font, text.data(), text.size());
    if (sz.width <= 0 || sz.height <= 0) return;

    const Rect ext = dst->extent();
    const int32_t max_w = std::max<int32_t>(1, centered ? rect_width(ext) : (ext.right - x + effects.radius));
    const int32_t w_i = std::min(sz.width, max_w);
    const int32_t h_i = centered ? std::min(sz.height, rect_height(ext)) : sz.height;
    if (w_i <= 0 || h_i <= 0) return;

    const size_t w_u = static_cast<size_t>(w_i);
    const size_t h_u = static_cast<size_t>(h_i);
    if (w_u > 32768 || h_u > 4096) return;

    const int32_t draw_x = centered ? (x - w_i / 2) : x;
    const int32_t draw_y = centered ? (y - h_i / 2) : y;
    const int32_t pad = effects.radius + effects.shadow;
    if (draw_x >= dst->clip.right + pad || draw_x + w_i + pad <= dst->clip.left ||
        draw_y >= dst->clip.bottom + pad || draw_y + h_i + pad <= dst->clip.top) {
        return;
    }

    uint8_t local[128 * 64];
    const size_t count = w_u * h_u;
    std::vector<uint8_t> heap_mask;
    uint8_t* mask_ptr = local;
    if (count <= sizeof(local)) {
        std::memset(local, 0, count);
    } else {
        heap_mask.assign(count, 0);
        mask_ptr = heap_mask.data();
    }

    platform_opt->text_rasterize(
        platform_opt->context, font, text.data(), text.size(), mask_ptr, w_i, h_i, w_i);
    if (effects.shadow > 0) {
        const int32_t offset = effects.shadow + effects.radius;
        draw::draw_alpha_mask(dst, draw_x + offset, draw_y + offset, mask_ptr, w_i, h_i, w_i, 0, 170);
    }
    if (effects.radius > 0) {
        draw::draw_text_outline(dst, draw_x, draw_y, mask_ptr, w_i, h_i, effects.radius, effects.color, alpha);
    }
    draw::draw_alpha_mask(dst, draw_x, draw_y, mask_ptr, w_i, h_i, w_i, color_rgb, alpha);
}

} // namespace snip::graphics::text
