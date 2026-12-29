#pragma once

#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace snip::record {

std::optional<Rect> bounds(const uint32_t* a,
                           size_t stride_a,
                           const uint32_t* b,
                           size_t stride_b,
                           size_t width,
                           size_t height) noexcept;

} // namespace snip::record
