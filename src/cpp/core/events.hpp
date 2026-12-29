#pragma once

#include "platform_types.hpp"
#include <array>
#include <optional>

namespace snip::events {

enum class Kind : uint32_t {
    action     = SNIP_EVENT_ACTION,
    begin      = SNIP_EVENT_BEGIN,
    motion     = SNIP_EVENT_MOTION,
    selection  = SNIP_EVENT_SELECTION,
    tool       = SNIP_EVENT_TOOL,
    edit       = SNIP_EVENT_EDIT,
    output     = SNIP_EVENT_OUTPUT,
    end        = SNIP_EVENT_END,
    preference = SNIP_EVENT_PREFERENCE,
    pointer    = SNIP_EVENT_POINTER,
    key        = SNIP_EVENT_KEY,
    text       = SNIP_EVENT_TEXT,
    long_frame = SNIP_EVENT_LONG_FRAME,
    record     = SNIP_EVENT_RECORD,
    property   = SNIP_EVENT_PROPERTY,
    hotkey     = SNIP_EVENT_HOTKEY,
};

using Event = snip_event_t;

struct Stream {
    uint32_t mask = 0;
    uint64_t session = 0;
    uint64_t sequence = 0;
    size_t head = 0;
    size_t len = 0;
    std::array<Event, 64> ring{};

    void subscribe(uint32_t m) noexcept {
        mask = m;
        head = 0;
        len = 0;
    }

    void push(Event e) noexcept {
        if ((mask & e.kind) == 0) return;
        ++sequence;
        e.sequence = sequence;
        e.session = session;
        size_t tail = (head + len) % ring.size();
        if (len > 0 && (e.kind == SNIP_EVENT_MOTION || e.kind == SNIP_EVENT_LONG_FRAME)) {
            size_t prev = (tail + ring.size() - 1) % ring.size();
            if (ring[prev].kind == e.kind && ring[prev].session == e.session) {
                ring[prev] = e;
                return;
            }
        }
        ring[tail] = e;
        if (len == ring.size()) {
            head = (head + 1) % ring.size();
        } else {
            ++len;
        }
    }

    std::optional<Event> poll() noexcept {
        if (len == 0) return std::nullopt;
        Event res = ring[head];
        head = (head + 1) % ring.size();
        --len;
        return res;
    }
};

} // namespace snip::events
