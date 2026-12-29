#pragma once

//
// record_bar.hpp
//
// Recording control bar layout, hit-testing, tooltips, and rendering.
//

#include "core/config.hpp"
#include "core/i18n.hpp"
#include "platform_types.hpp"
#include "record/session.hpp"

#include <cstdint>

namespace snip::ui::record_bar {

struct Hint {
    const char* text = nullptr;
    int32_t center = 0;
    bool shortcut = false;
};

// A missing device changes the recorded track. A gap names the affected
// source even if it recovered before the encoder closed.
const char* saved(
    i18n::Locale l,
    char buf[256],
    bool interrupted,
    int32_t active,
    int32_t missing,
    int32_t lost) noexcept;

int32_t total_height(const record::Bar* b, float scale) noexcept;

int32_t layout(
    const record::Bar* b,
    float scale,
    int32_t x,
    int32_t y,
    uint32_t* pixels,
    const Platform* platform,
    const config::Config* cfg,
    bool click_effects,
    Hint* tip) noexcept;

} // namespace snip::ui::record_bar
