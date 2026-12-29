#pragma once

//
// output.hpp
//
// One-shot capture sink callback and reply helper.
//

#include "platform_types.hpp"

#include <cstdint>
#include <span>

namespace snip::capture {

// A consumer borrows the pixels until return. A rejected copy keeps the selection.
// Only copy supplies pixels. Other actions report how the user finished.
using CaptureSink = snip_capture_sink_t;

struct CaptureReply {
    CaptureSink sink = nullptr;
    void* ctx = nullptr;
    int32_t display = 0;
    Rect region{};

    bool copy(const uint32_t* pixels, int32_t width, int32_t height) const noexcept {
        if (!sink) return false;
        Rect box = region;
        box.right = box.left + width;
        box.bottom = box.top + height;
        return sink(ctx, display, box, pixels, nullptr, 0, SNIP_CAPTURE_COPY, true);
    }

    bool copy(std::span<const uint32_t> pixels, int32_t width, int32_t height) const noexcept {
        return copy(pixels.data(), width, height);
    }

    template <typename ActionT>
    bool notify(ActionT action, bool scrolling = false) const noexcept {
        if (!sink) return false;
        return sink(ctx, display, region, nullptr, nullptr, 0,
                    static_cast<uint32_t>(action), scrolling);
    }
};

} // namespace snip::capture
