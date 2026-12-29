#pragma once

#include "capture/rotation.hpp"
#include "platform_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace snip::graphics::hdr {

using Rotation = snip::capture::rotation::Rotation;

inline constexpr float reference_white = 203.0f / 80.0f;

std::array<uint16_t, 256> sdr_codes(float white) noexcept;

enum class Content {
    ordinary,
    wide,
    highlights,
};

struct Crop {
    Rect rect{};
    Rotation rotation{};

    Content inspect(const Display* disp, Rect box, Rect tile, bool for_pin) const noexcept;
};

Content range(const Display* disp, Rect box) noexcept;
bool extended(const Display* disp, Rect box, bool include_wide) noexcept;

void map_sdr(const Display* disp, Rect box, uint32_t* dst, size_t stride, bool fill) noexcept;
void map_tile(const Display* disp, Rect box, uint32_t* dst, size_t stride, bool fill, Content kind) noexcept;

bool render_pin(
    uint16_t* dst,
    const Display* disp,
    Rect rect,
    Rotation rotation,
    std::span<const uint32_t> overlay = {}) noexcept;

// Returns empty vector on error (no HDR, invalid crop/layer, or chunk overflow).
std::vector<uint8_t> encode(
    const Display* disp,
    Rect rect,
    Rotation rotation,
    std::span<const uint32_t> overlay = {});

// Expand tightly packed RGB16 PQ codes backwards in-place to RGBA16F linear scRGB.
void decode_pq(uint16_t* pixels, size_t count) noexcept;

} // namespace snip::graphics::hdr
