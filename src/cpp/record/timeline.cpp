#include "record/timeline.hpp"

#include <algorithm>
#include <cmath>

namespace snip::record {

void Timeline::begin(uint64_t now, int32_t seconds) noexcept {
    deadline = now + static_cast<uint64_t>(seconds) * 1000ull;
    remaining = seconds;
    next_ms = 1000u;
}

bool Timeline::countdown(uint64_t now) noexcept {
    const uint64_t left = (deadline > now) ? (deadline - now) : 0ull;
    const int32_t value = static_cast<int32_t>((left + 999ull) / 1000ull);
    next_ms = (left == 0ull) ? 0u : static_cast<uint32_t>((left - 1ull) % 1000ull + 1ull);
    const bool changed = (remaining != value);
    remaining = value;
    return changed;
}

void Timeline::resume_clock(uint64_t now) noexcept {
    origin += (now > paused_at) ? (now - paused_at) : 0ull;
}

uint16_t gif_delay(uint64_t* written_cs, double end_ms, bool flush) noexcept {
    if (!written_cs || !std::isfinite(end_ms) || end_ms < 0.0 || end_ms >= 9007199254740992.0) {
        return 0;
    }
    const uint64_t end = static_cast<uint64_t>(end_ms / 10.0 + 0.5);
    const uint64_t left = (end > *written_cs) ? (end - *written_cs) : 0ull;
    uint16_t ticks = 0;
    if (left > 65535ull) {
        ticks = 60000u;
    } else if (flush) {
        ticks = static_cast<uint16_t>(std::max<uint64_t>(2ull, left));
    } else {
        return 0;
    }
    *written_cs += ticks;
    return ticks;
}

} // namespace snip::record

extern "C" uint16_t snip_gif_delay(uint64_t* written_cs, double end_ms, bool flush) {
    return snip::record::gif_delay(written_cs, end_ms, flush);
}
