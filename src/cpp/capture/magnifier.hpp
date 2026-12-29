#pragma once

//
// magnifier.hpp
//
// Magnifier and color-picker loupe placement, color label formatting, and rendering.
//

#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace snip::capture::magnifier {

struct PickerInfo {
    std::string_view copied{};
    uint32_t lang = 0;
};

Rect place(Point cursor, Rect bounds, float scale, bool picker, bool sampling) noexcept;

std::string_view color_label(char* buf, size_t cap, uint32_t rgb, bool hex) noexcept;

inline std::string_view color_label(std::span<char> buf, uint32_t rgb, bool hex) noexcept {
    return color_label(buf.data(), buf.size(), rgb, hex);
}

// The picker shares the magnifier grid and adds both color codes and copy feedback.
void render_magnifier(
    uint32_t* pixels_buf,
    int32_t box_w,
    int32_t box_h,
    const Display* source,
    Point sample_point,
    Point display_point,
    float scale,
    bool show_hex,
    std::optional<PickerInfo> picker,
    const Platform* platform) noexcept;

inline void render_magnifier(
    std::span<uint32_t> pixels_buf,
    int32_t box_w,
    int32_t box_h,
    const Display* source,
    Point sample_point,
    Point display_point,
    float scale,
    bool show_hex,
    std::optional<PickerInfo> picker,
    const Platform* platform) noexcept {
    render_magnifier(pixels_buf.data(), box_w, box_h, source, sample_point, display_point, scale, show_hex, picker, platform);
}

} // namespace snip::capture::magnifier
