#pragma once

#include "platform_types.hpp"
#include <array>
#include <cstdint>

namespace snip::editor {

enum class ToolKind : uint8_t {
    none    = 0,
    rect    = 1,
    ellipse = 2,
    line    = 3,
    arrow   = 4,
    pen     = 5,
    marker  = 6,
    mosaic  = 7,
    text    = 8,
    number  = 9,
    spot    = 10,
    lens    = 11,
    star    = 12,
};

inline bool is_segment(ToolKind t) noexcept {
    return t == ToolKind::line || t == ToolKind::arrow;
}

enum class FillStyle : uint8_t {
    outline  = 0,
    solid    = 1,
    bordered = 2,
};

enum class LineStyle : uint8_t {
    solid  = 0,
    dashed = 1,
    dotted = 2,
};

inline constexpr uint8_t TEXT_BOLD    = 1u << 0;
inline constexpr uint8_t TEXT_ITALIC  = 1u << 1;
inline constexpr uint8_t TEXT_SHADOW  = 1u << 2;
inline constexpr uint8_t TEXT_OUTLINE = 1u << 3;

inline constexpr std::array<uint32_t, PALETTE_SIZE> DEFAULT_PALETTE = {
    0xE53935, // Red
    0xFB8C00, // Orange
    0xFDD835, // Yellow
    0x43A047, // Green
    0x1E88E5, // Blue
    0x8E24AA, // Purple
    0x000000, // Black
    0xFFFFFF, // White
};

inline constexpr std::array<float, 3> STROKE_SIZES   = { 2.0f, 4.0f, 8.0f };
inline constexpr std::array<float, 3> MARKER_SIZES   = { 10.0f, 16.0f, 26.0f };
inline constexpr std::array<int32_t, 3> MOSAIC_BLOCKS = { 6, 10, 16 };
inline constexpr std::array<float, 3> FONT_SIZES     = { 16.0f, 24.0f, 36.0f };
inline constexpr std::array<float, 3> NUMBER_RADII   = { 10.0f, 13.0f, 18.0f };

enum class GrabPart : uint8_t {
    body        = 0,
    start_point = 1,
    end_point   = 2,
    bend        = 3,
};

} // namespace snip::editor
