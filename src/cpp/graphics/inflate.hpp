#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" {
bool snip_inflate(const uint8_t* src, size_t len, uint8_t* dst, size_t capacity);
}

namespace snip::graphics::inflate {

bool inflate(const uint8_t* input, size_t input_len, uint8_t* out, size_t out_len) noexcept;

inline bool inflate(std::span<const uint8_t> input, std::span<uint8_t> out) noexcept {
    return inflate(input.data(), input.size(), out.data(), out.size());
}

} // namespace snip::graphics::inflate
