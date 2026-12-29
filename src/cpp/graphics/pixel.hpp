#pragma once

#include "graphics/cpu.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace snip::graphics::pixel {

inline uint32_t pack_bgra(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept {
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) |
           static_cast<uint32_t>(b);
}

inline std::array<char, 6> hex_rgb(uint32_t rgb) noexcept {
    constexpr char kHex[] = "0123456789ABCDEF";
    std::array<char, 6> out{};
    uint32_t value = rgb;
    for (size_t i = 0; i < 6; ++i) {
        out[5 - i] = kHex[value & 15u];
        value >>= 4;
    }
    return out;
}

inline uint32_t color_to_bgra(uint32_t color_rgb, uint8_t alpha) noexcept {
    const uint32_t b = color_rgb & 0xFFu;
    const uint32_t g = (color_rgb >> 8) & 0xFFu;
    const uint32_t r = (color_rgb >> 16) & 0xFFu;
    return (static_cast<uint32_t>(alpha) << 24) | (r << 16) | (g << 8) | b;
}

inline uint32_t div_255(uint32_t value) noexcept {
    const uint32_t shifted = value + 128u;
    return (shifted + (shifted >> 8)) >> 8;
}

void fill_solid_span(uint32_t* dst, size_t count, uint32_t bgra) noexcept;

void blend_solid_span(uint32_t* dst, size_t count, uint32_t color_rgb, uint8_t alpha) noexcept;

inline void blend_mask_span(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_rgb,
    uint8_t global_alpha) noexcept {
    cpu::kernels()->blend_mask_span(dst, coverage, count, color_rgb, global_alpha);
}

void blend_multiply_mask_span(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_rgb,
    uint8_t global_alpha,
    const uint32_t* background) noexcept;

inline void dim_row(uint32_t* dst, const uint32_t* src, size_t count) noexcept {
    cpu::kernels()->dim_row(dst, src, count);
}

inline void bgra_to_rgb24(uint8_t* dst, const uint32_t* src, size_t count) noexcept {
    cpu::kernels()->bgra_to_rgb24(dst, src, count);
}

inline uint32_t row_hash_strip(const uint32_t* pixels, size_t count) noexcept {
    return cpu::kernels()->row_hash_strip(pixels, count);
}

void hdr_scrgb_to_bgra(
    uint32_t* dst,
    const float* src_rgba_f32,
    size_t count,
    float sdr_white_scale) noexcept;

} // namespace snip::graphics::pixel
