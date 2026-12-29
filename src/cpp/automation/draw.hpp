#pragma once

//
// draw.hpp
//
// Append automation draw commands using the same editable annotations and undo stack as pointer input.
//

#include "capture/session.hpp"
#include "platform_types.hpp"

namespace snip::automation {

bool append(capture::OverlaySession* s, const snip_draw_t* d);

} // namespace snip::automation
