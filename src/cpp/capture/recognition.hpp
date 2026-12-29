#pragma once

//
// recognition.hpp
//
// An attached panel follows the latest revision. Detached requests retain
// their own destination even if another capture replaces the selection.
//

#include "capture/output.hpp"
#include "core/action.hpp"
#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace snip::capture::recognition {

struct Recognition {
    struct Job {
        const Platform* platform = nullptr;
        std::optional<CaptureReply> reply = std::nullopt;
        bool scrolling = false;
        bool copy = false;
    };

    std::optional<Job> job = std::nullopt;

    bool submit(
        const Platform* platform,
        std::optional<CaptureReply> dest,
        const uint32_t* px,
        int32_t width,
        int32_t height,
        bool copy,
        bool scrolling) noexcept;

private:
    static void recognition_done(const char* text, size_t len, bool ok, void* ctx) noexcept;
};

struct Panel {
    enum class Outcome : uint8_t {
        ignore,
        refresh,
        copy,
        show,
    };

    bool open = false;
    bool busy = false;
    bool copy_pending = false;
    uint64_t session = 0;
    uint64_t revision = 0;

    void dismiss(const Platform* platform, bool notify) noexcept;
    bool current(uint64_t session_id, uint64_t revision_id) const noexcept;
    Outcome completed(bool stable, uint64_t session_id, uint64_t revision_id) noexcept;
};

} // namespace snip::capture::recognition
