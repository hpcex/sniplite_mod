#pragma once

#include "core/config.hpp"
#include "core/events.hpp"
#include "platform_types.hpp"
#include "record/settings.hpp"
#include "record/timeline.hpp"

#include <cstddef>
#include <cstdint>

namespace snip::record {

enum class Control : int32_t {
    format  = SNIP_REC_FORMAT,
    fps     = SNIP_REC_FPS,
    audio   = SNIP_REC_AUDIO,
    cursor  = SNIP_REC_CURSOR,
    click   = SNIP_REC_CLICK,
    timer   = SNIP_REC_TIMER,
    start   = SNIP_REC_START,
    cancel  = SNIP_REC_CANCEL,
    mute    = SNIP_REC_MUTE,
    pause   = SNIP_REC_PAUSE,
    discard = SNIP_REC_DISCARD,
    stop    = SNIP_REC_STOP,
    hdr     = SNIP_REC_HDR,
};

enum class Phase : uint8_t {
    idle       = SNIP_REC_IDLE,
    countdown  = SNIP_REC_COUNTDOWN,
    preparing  = SNIP_REC_PREPARING,
    recording  = SNIP_REC_RECORDING,
    paused     = SNIP_REC_PAUSED,
    finalizing = SNIP_REC_FINALIZING,
    recovering = SNIP_REC_RECOVERING,
};

enum class Effect : int32_t {
    ignore        = SNIP_FX_IGNORE,
    redraw        = SNIP_FX_REDRAW,
    layout        = SNIP_FX_LAYOUT,
    cursor        = SNIP_FX_CURSOR,
    mute          = SNIP_FX_MUTE,
    countdown     = SNIP_FX_COUNTDOWN,
    start         = SNIP_FX_START,
    start_counted = SNIP_FX_START_COUNTED,
    pause_stream  = SNIP_FX_PAUSE_STREAM,
    resume_stream = SNIP_FX_RESUME_STREAM,
    discard       = SNIP_FX_DISCARD,
    save          = SNIP_FX_SAVE,
};

enum class Status : int32_t {
    busy       = SNIP_REC_BUSY,
    can_pause  = SNIP_REC_CAN_PAUSE,
    can_resume = SNIP_REC_CAN_RESUME,
    stop_only  = SNIP_REC_STOP_ONLY,
};

enum class Tick : int32_t {
    idle    = SNIP_TICK_IDLE,
    redraw  = SNIP_TICK_REDRAW,
    measure = SNIP_TICK_MEASURE,
    begin   = SNIP_TICK_BEGIN,
};

using PointerResult = snip_record_pointer_t;

// Matches snip_record_bar_t layout exactly.
struct Bar {
    int32_t width = 0;
    int32_t height = 0;
    RecFormat format = RecFormat::mp4;
    int32_t fps = 0;
    int32_t audio = 0;
    int32_t seconds = 0;
    int32_t countdown = 0;
    int32_t hover = 0;
    bool cursor = false;
    bool clicks = false;
    bool live = false;
    Phase phase = Phase::idle;
    bool muted = false;
    bool pending = false;
    bool dim_dot = false;
    bool audio_lost = false;
    int32_t pressed = 0;
    int32_t missing_audio = 0;
    uint64_t file_bytes = 0;
    int32_t other_fps = 0;
    int32_t saved_countdown = 0;
    bool format_changed = false;
    bool hdr = false;
    bool hdr_available = false;
    bool hdr_requested = false;
    RecQuality quality = RecQuality::auto_q;
    int32_t kbps = 0;
    Timeline clock{};
};

static_assert(sizeof(Bar) == sizeof(snip_record_bar_t), "Bar must match snip_record_bar_t size");
static_assert(offsetof(Bar, phase) == offsetof(snip_record_bar_t, phase), "Bar::phase offset mismatch");
static_assert(offsetof(Bar, file_bytes) == offsetof(snip_record_bar_t, file_bytes), "Bar::file_bytes offset mismatch");
static_assert(offsetof(Bar, quality) == offsetof(snip_record_bar_t, quality), "Bar::quality offset mismatch");
static_assert(offsetof(Bar, clock) == offsetof(snip_record_bar_t, clock), "Bar::clock offset mismatch");

void init(Bar* bar, const config::Config* cfg, bool as_gif, bool click_effects) noexcept;
void set_hdr_support(Bar* bar, bool supported) noexcept;
bool remember(config::Config* cfg, const Bar* bar, bool click_effects) noexcept;
bool visible(const Bar* bar, Control id, bool click_effects) noexcept;
bool disabled(const Bar* bar, Control id) noexcept;
PointerResult pointer(Bar* bar, PointerKind kind, int32_t hit, bool click_effects) noexcept;
Effect dispatch(Bar* bar, int32_t control, uint64_t now, bool click_effects, events::Stream* stream) noexcept;
Status status(const Bar* bar) noexcept;
uint32_t bitrate(const Bar* bar) noexcept;
bool recovering(Bar* bar, bool lost) noexcept;
bool started(Bar* bar, uint64_t now) noexcept;
bool finish(Bar* bar) noexcept;
bool acknowledge(Bar* bar, bool ok, uint64_t now, events::Stream* stream) noexcept;
bool audio_changed(Bar* bar, int32_t active, int32_t interrupted) noexcept;
Tick tick(Bar* bar, uint64_t now) noexcept;

} // namespace snip::record
