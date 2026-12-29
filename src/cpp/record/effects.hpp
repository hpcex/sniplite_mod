#pragma once

#include "platform_types.hpp"

#include <cstdint>

namespace snip::record {

void click_ring(uint32_t* pixels,
                int32_t w,
                int32_t h,
                float x,
                float y,
                float age_ms,
                float scale,
                bool right) noexcept;

} // namespace snip::record
