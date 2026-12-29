#pragma once

//
// pin.hpp
//
// Pixel-exact image transforms and wheel zoom shared by floating pin windows.
//

#include <cstddef>
#include <cstdint>

namespace snip::capture::pin {

enum class Transform : uint32_t {
    clockwise = 1,
    counterclockwise = 2,
    horizontal = 3,
    vertical = 4,
};

// Turns swap dimensions without resampling the image.
void transform(uint32_t* dst, const uint32_t* src, size_t width, size_t height, Transform op) noexcept;

// With zero steps, clamp a drag or pinch without snapping it to 1:1.
float zoom(float current, int32_t steps, int32_t longest, float initial_fit) noexcept;

} // namespace snip::capture::pin
