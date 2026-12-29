#pragma once

#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace snip::record {

// Streaming animated GIF89a encoder accumulating frames into a byte buffer.
struct GifEncoder {
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t delay_cs = 2;
    std::vector<uint8_t> out;
    size_t frame_count = 0;
    size_t delay_offset = 0;
    uint64_t written_cs = 0;
    bool finished = false;

    static std::optional<GifEncoder> init(uint16_t width, uint16_t height, uint16_t fps) noexcept;
    void deinit() noexcept;

    bool hold_until(double end_ms) noexcept;
    bool add_frame(const uint32_t* bgra, size_t stride_pixels) noexcept;
    bool add_delta(const uint32_t* bgra, size_t stride_pixels, const uint32_t* previous, size_t previous_stride) noexcept;
    std::optional<std::span<const uint8_t>> finish() noexcept;

private:
    void write_u16(uint16_t v);
    void append_bytes(const uint8_t* data, size_t len);
    static uint8_t quantize_bgra(uint32_t px) noexcept;
};

} // namespace snip::record
