#pragma once

#include "platform_types.hpp"
#include "record/session.hpp"

#include <cstdint>

namespace snip::record {

enum class Guide : int32_t {
    hidden    = SNIP_GUIDE_HIDDEN,
    editable  = SNIP_GUIDE_EDITABLE,
    waiting   = SNIP_GUIDE_WAITING,
    recording = SNIP_GUIDE_RECORDING,
    paused    = SNIP_GUIDE_PAUSED,
};

Guide guide(const Bar* bar, bool border, bool panning) noexcept;
Size dimensions(int32_t width, int32_t height, bool gif) noexcept;
Rect drag(const Bar* bar, Rect start, Rect screen, int32_t edges, int32_t dx, int32_t dy) noexcept;

} // namespace snip::record
