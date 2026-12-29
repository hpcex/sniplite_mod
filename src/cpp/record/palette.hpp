#pragma once

#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>

namespace snip::record {

inline constexpr size_t kGifMapSize = SNIP_GIF_MAP_SIZE;

void gif_palette(uint32_t colors[256], uint32_t samples, uint8_t* map) noexcept;
void gif_tile(const uint32_t colors[256],
              const uint8_t* map,
              const uint32_t* pixels,
              uint32_t stride,
              uint32_t left,
              uint32_t top,
              uint32_t width,
              uint32_t height,
              uint8_t* dst) noexcept;

} // namespace snip::record
