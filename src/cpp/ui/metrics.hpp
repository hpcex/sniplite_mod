#pragma once

#include <cmath>
#include <cstdint>

namespace snip::ui {

inline int32_t px(float value, float scale) noexcept {
    return static_cast<int32_t>(std::lround(value * scale));
}

inline float flt(int32_t n) noexcept {
    return static_cast<float>(n);
}

} // namespace snip::ui
