#pragma once

#include "platform_types.hpp"

#include <cstdint>

namespace snip::record {

// Monotonic milliseconds, on the UI thread only. Media timestamps stay
// in the encoder's time base and never pass through the toolbar clock.
struct Timeline {
    uint64_t origin = 0;
    uint64_t paused_at = 0;
    uint64_t deadline = 0;
    int32_t remaining = 0;
    uint32_t next_ms = 0;

    void begin(uint64_t now, int32_t seconds) noexcept;
    bool countdown(uint64_t now) noexcept;
    void resume_clock(uint64_t now) noexcept;
};

uint16_t gif_delay(uint64_t* written_cs, double end_ms, bool flush) noexcept;

} // namespace snip::record
