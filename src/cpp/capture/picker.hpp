#pragma once

//
// picker.hpp
//
// The fixed tile is shared by the magnifier, live sampling and color copy.
//

#include "platform_types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>

namespace snip::capture {

struct Picker {
    enum class Click : uint8_t {
        idle = 0,
        held,
        released,
    };

    Click click = Click::idle;
    std::array<uint32_t, 25 * 19> tile{};
    bool ready = false;
    std::array<char, 24> copied{};
    size_t length = 0;
    double until = 0.0;

    // The sampled tile uses local pixel coordinates. Keep the desktop point
    // intact on failure so CPU fallback samples the same pixel.
    std::optional<Display> sample(const Platform* platform, int32_t index, const Display* d, bool live, Point* point) noexcept {
        if (live || (d->pixels_bgra == nullptr && d->native_texture != nullptr)) {
            if (platform && platform->picker_sample) {
                const Rect tile_rect{
                    std::max<int32_t>(0, point->x - 12),
                    std::max<int32_t>(0, point->y - 9),
                    std::min<int32_t>(d->pixel_width, point->x + 13),
                    std::min<int32_t>(d->pixel_height, point->y + 10),
                };
                if (ready || platform->picker_sample(platform->context, index, tile_rect, tile.data())) {
                    ready = false;
                    point->x -= tile_rect.left;
                    point->y -= tile_rect.top;
                    Display out{};
                    out.scale_factor = 1.0f;
                    out.pixels_bgra = tile.data();
                    out.stride_pixels = rect_width(tile_rect);
                    out.pixel_width = rect_width(tile_rect);
                    out.pixel_height = rect_height(tile_rect);
                    return out;
                }
            }
        }
        return std::nullopt;
    }

    void confirm(const Platform* platform, std::string_view text) noexcept {
        if (!platform || !platform->now_ms) return;
        const size_t n = std::min(text.size(), copied.size());
        if (n > 0) std::memcpy(copied.data(), text.data(), n);
        length = n;
        until = platform->now_ms(platform->context) + 950.0;
    }

    std::string_view feedback(const Platform* platform) noexcept {
        if (length != 0) {
            if (platform && platform->now_ms) {
                if (platform->now_ms(platform->context) < until) {
                    return std::string_view(copied.data(), length);
                }
            }
            length = 0;
        }
        return {};
    }
};

} // namespace snip::capture
