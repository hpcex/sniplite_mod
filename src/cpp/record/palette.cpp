#include "record/palette.hpp"

#include <algorithm>
#include <climits>
#include <cstring>

namespace snip::record {

namespace {

template <unsigned Shift>
inline int32_t component(uint32_t rgb) noexcept {
    return static_cast<int32_t>((rgb >> Shift) & 255u);
}

inline uint8_t nearest(const uint32_t colors[256], int32_t red, int32_t green, int32_t blue) noexcept {
    int32_t best = INT_MAX;
    uint8_t index = 0;
    for (size_t i = 0; i < 256; ++i) {
        uint32_t rgb = colors[i];
        int32_t dr = red - component<16>(rgb);
        int32_t dg = green - component<8>(rgb);
        int32_t db = blue - component<0>(rgb);
        int32_t dist = dr * dr + dg * dg + db * db;
        if (dist < best) {
            best = dist;
            index = static_cast<uint8_t>(i);
        }
    }
    return index;
}

inline uint8_t lookup(const uint8_t* map, int32_t r, int32_t g, int32_t b) noexcept {
    if (r == g && g == b) return map[32768 + r];
    return map[((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)];
}

inline uint8_t index_of(const uint32_t colors[256], const uint8_t* map, uint32_t pixel, size_t x, size_t y) noexcept {
    static constexpr uint8_t kThreshold[16] = {
        0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5,
    };
    const int32_t red = component<16>(pixel);
    const int32_t green = component<8>(pixel);
    const int32_t blue = component<0>(pixel);
    const uint8_t first = lookup(map, red, green, blue);
    const uint32_t one = colors[first];
    const int32_t dr = red - component<16>(one);
    const int32_t dg = green - component<8>(one);
    const int32_t db = blue - component<0>(one);
    if ((dr | dg | db) == 0) return first;
    const uint8_t other = lookup(
        map,
        std::clamp(red + dr, 0, 255),
        std::clamp(green + dg, 0, 255),
        std::clamp(blue + db, 0, 255)
    );
    const uint32_t two = colors[other];
    const int32_t vr = component<16>(two) - component<16>(one);
    const int32_t vg = component<8>(two) - component<8>(one);
    const int32_t vb = component<0>(two) - component<0>(one);
    const int32_t projection = dr * vr + dg * vg + db * vb;
    const int32_t length = vr * vr + vg * vg + vb * vb;
    const int32_t phase = kThreshold[(y & 3u) * 4u + (x & 3u)];
    return (projection * 32 > (phase * 2 + 1) * length) ? other : first;
}

} // namespace

void gif_palette(uint32_t colors[256], uint32_t samples, uint8_t* map) noexcept {
    size_t count = std::min<size_t>(108, samples);
    const uint32_t levels = (count <= 8) ? 6u : 5u;
    const uint32_t steps = levels - 1u;
    for (uint32_t r = 0; r < levels; ++r) {
        const uint32_t red = (r * 255u + steps / 2u) / steps;
        for (uint32_t g = 0; g < levels; ++g) {
            const uint32_t green = (g * 255u + steps / 2u) / steps;
            for (uint32_t b = 0; b < levels; ++b) {
                const uint32_t blue = (b * 255u + steps / 2u) / steps;
                colors[count++] = 0xFF000000u | (red << 16) | (green << 8) | blue;
            }
        }
    }
    const size_t space = 256 - count;
    for (size_t i = 1; i <= space; ++i) {
        uint32_t gray = static_cast<uint32_t>((i * 255u + (space + 1u) / 2u) / (space + 1u));
        colors[count++] = 0xFF000000u | (gray * 0x10101u);
    }
    for (int32_t v = 0; v < 32768; ++v) {
        map[v] = nearest(colors, (v >> 10) * 8 + 4, ((v >> 5) & 31) * 8 + 4, (v & 31) * 8 + 4);
    }
    for (int32_t v = 0; v < 256; ++v) {
        map[32768 + v] = nearest(colors, v, v, v);
    }
}

void gif_tile(const uint32_t colors[256],
              const uint8_t* map,
              const uint32_t* pixels,
              uint32_t stride,
              uint32_t left,
              uint32_t top,
              uint32_t width,
              uint32_t height,
              uint8_t* dst) noexcept {
    for (size_t j = 0; j < height; ++j) {
        const size_t y = static_cast<size_t>(top) + j;
        const uint32_t* row = pixels + y * static_cast<size_t>(stride) + left;
        uint8_t* out = dst + j * static_cast<size_t>(width);
        size_t i = 0;
        while (i < width) {
            if (i >= 4 && i + 4 <= width) {
                if (std::memcmp(row + i - 4, row + i, 4 * sizeof(uint32_t)) == 0) {
                    std::memcpy(out + i, out + i - 4, 4);
                    i += 4;
                    continue;
                }
            }
            const size_t end = std::min<size_t>(i + 4, width);
            while (i < end) {
                out[i] = index_of(colors, map, row[i], static_cast<size_t>(left) + i, y);
                ++i;
            }
        }
    }
}

} // namespace snip::record

extern "C" void snip_gif_palette(uint32_t colors[256], uint32_t samples, uint8_t* map) {
    snip::record::gif_palette(colors, samples, map);
}

extern "C" void snip_gif_tile(const uint32_t colors[256],
                              const uint8_t* map,
                              const uint32_t* pixels,
                              uint32_t stride,
                              uint32_t left,
                              uint32_t top,
                              uint32_t width,
                              uint32_t height,
                              uint8_t* dst) {
    snip::record::gif_tile(colors, map, pixels, stride, left, top, width, height, dst);
}
