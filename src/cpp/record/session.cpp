#include "record/session.hpp"

#include <cstring>
#include <optional>
#include <utility>

namespace snip::record {

namespace {

std::optional<Control> enabled(const Bar* bar, int32_t control, bool click_effects) noexcept {
    if (control < static_cast<int32_t>(Control::format) || control > static_cast<int32_t>(Control::hdr)) {
        return std::nullopt;
    }
    const Control id = static_cast<Control>(control);
    if (bar->phase == Phase::countdown && id != Control::cancel && id != Control::start) {
        return std::nullopt;
    }
    const bool live_control = (control >= static_cast<int32_t>(Control::mute) &&
                               control <= static_cast<int32_t>(Control::stop));
    if (id != Control::cursor && bar->live != live_control) return std::nullopt;
    if (!visible(bar, id, click_effects) || disabled(bar, id)) return std::nullopt;
    return id;
}

} // namespace

void init(Bar* bar, const config::Config* cfg, bool as_gif, bool click_effects) noexcept {
    std::memset(bar, 0, sizeof(Bar));
    bar->format = as_gif ? RecFormat::gif : (rec_format_available(cfg->rec_format) ? cfg->rec_format : RecFormat::mp4);
    bar->hdr_requested = cfg->rec_hdr;
    const int32_t video_fps = RECORD_FPS[cfg->rec_fps_index];
    const int32_t gif_fps = RECORD_FPS[rec_format_rate_index(RecFormat::gif, cfg->rec_fps_index)];
    bar->fps = (bar->format == RecFormat::gif) ? gif_fps : video_fps;
    bar->other_fps = (bar->format == RecFormat::gif) ? video_fps : gif_fps;
    bar->quality = cfg->rec_quality;
    bar->kbps = cfg->rec_kbps;
    bar->audio = cfg->rec_audio & 3;
    bar->cursor = cfg->rec_cursor;
    bar->clicks = click_effects && cfg->rec_click_fx;
    bar->countdown = cfg->rec_countdown;
    bar->saved_countdown = cfg->rec_countdown;
}

void set_hdr_support(Bar* bar, bool supported) noexcept {
    if (bar->phase != Phase::idle) return;
    bar->hdr_available = supported;
    bar->hdr = supported && bar->format == RecFormat::mp4 && bar->hdr_requested;
    if (bar->hover != 0 && !enabled(bar, bar->hover, true).has_value()) bar->hover = 0;
    if (bar->pressed != 0 && !enabled(bar, bar->pressed, true).has_value()) bar->pressed = 0;
}

bool remember(config::Config* cfg, const Bar* bar, bool click_effects) noexcept {
    const RecFormat format = bar->format_changed ? bar->format : cfg->rec_format;
    const int32_t audio = (bar->format == RecFormat::mp4) ? bar->audio : cfg->rec_audio;
    const bool clicks = click_effects ? bar->clicks : cfg->rec_click_fx;
    size_t idx = cfg->rec_fps_index;
    if (bar->format != RecFormat::gif ||
        bar->fps != RECORD_FPS[rec_format_rate_index(bar->format, cfg->rec_fps_index)]) {
        for (size_t i = 0; i < RECORD_FPS.size(); ++i) {
            if (RECORD_FPS[i] == bar->fps) idx = i;
        }
    }
    if (cfg->rec_format == format && cfg->rec_fps_index == idx && cfg->rec_countdown == bar->countdown &&
        cfg->rec_cursor == bar->cursor && cfg->rec_click_fx == clicks && cfg->rec_audio == audio) {
        return false;
    }
    cfg->rec_format = format;
    cfg->rec_fps_index = idx;
    cfg->rec_countdown = bar->countdown;
    cfg->rec_cursor = bar->cursor;
    cfg->rec_click_fx = clicks;
    cfg->rec_audio = audio;
    return true;
}

bool visible(const Bar* bar, Control id, bool click_effects) noexcept {
    switch (id) {
        case Control::click: return click_effects;
        case Control::audio:
        case Control::hdr:   return bar->format == RecFormat::mp4;
        case Control::mute:  return bar->audio != 0;
        default:             return true;
    }
}

bool disabled(const Bar* bar, Control id) noexcept {
    if (id == Control::hdr) return !bar->hdr_available || bar->phase != Phase::idle;
    if (bar->phase == Phase::finalizing) return true;
    if (bar->phase == Phase::recovering) return id != Control::stop && id != Control::discard;
    if (bar->pending && id == Control::pause) return true;
    if (bar->phase == Phase::preparing) return bar->live ? (id == Control::pause) : (id != Control::cancel);
    return id == Control::click && (!bar->cursor || !rec_format_click_effects(bar->format, bar->hdr));
}

PointerResult pointer(Bar* bar, PointerKind kind, int32_t hit, bool click_effects) noexcept {
    const int32_t target = enabled(bar, hit, click_effects).has_value() ? hit : 0;
    const int32_t before = bar->pressed;
    const bool changed = (bar->hover != target);
    int32_t action = 0;
    switch (kind) {
        case SNIP_POINTER_MOVE:
            break;
        case SNIP_POINTER_DOWN:
            bar->pressed = target;
            break;
        case SNIP_POINTER_UP:
            if (before == target) action = target;
            bar->pressed = 0;
            break;
        default:
            return PointerResult{ 0, false, false };
    }
    bar->hover = target;
    return PointerResult{ action, changed, changed || bar->pressed != before };
}

Effect dispatch(Bar* bar, int32_t control, uint64_t now, bool click_effects, events::Stream* stream) noexcept {
    auto id_opt = enabled(bar, control, click_effects);
    if (!id_opt) return Effect::ignore;
    const Control id = *id_opt;
    const bool counting = (bar->phase == Phase::countdown);
    if (id == Control::pause) {
        Effect effect = Effect::ignore;
        switch (status(bar)) {
            case Status::can_pause:  effect = Effect::pause_stream; break;
            case Status::can_resume: effect = Effect::resume_stream; break;
            default:                 return Effect::ignore;
        }
        if (bar->pressed == control) bar->pressed = 0;
        bar->pending = true;
        return effect;
    }

    if ((!counting || id != Control::start) && stream) {
        events::Event ev{};
        ev.kind = SNIP_EVENT_RECORD;
        ev.detail = static_cast<uint32_t>(control);
        stream->push(ev);
    }

    switch (id) {
        case Control::format: {
            const bool was_gif = (bar->format == RecFormat::gif);
            bar->format = rec_format_next(bar->format);
            set_hdr_support(bar, bar->hdr_available);
            if (was_gif != (bar->format == RecFormat::gif)) {
                std::swap(bar->fps, bar->other_fps);
            }
            bar->format_changed = true;
            bar->hover = 0;
            return Effect::layout;
        }
        case Control::hdr:
            bar->hdr_requested = !bar->hdr_requested;
            bar->hdr = bar->hdr_requested;
            bar->hover = 0;
            break;
        case Control::fps: {
            int32_t next_fps = RECORD_FPS[0];
            for (int32_t rate : rec_format_rates(bar->format)) {
                if (rate > bar->fps) {
                    next_fps = rate;
                    break;
                }
            }
            bar->fps = next_fps;
            break;
        }
        case Control::audio:
            bar->audio = (bar->audio + 1) & 3;
            break;
        case Control::cursor:
            bar->cursor = !bar->cursor;
            return Effect::cursor;
        case Control::click:
            bar->clicks = !bar->clicks;
            break;
        case Control::timer:
            bar->countdown = (bar->countdown != 0) ? 0 : (bar->saved_countdown != 0 ? bar->saved_countdown : 3);
            break;
        case Control::mute:
            bar->muted = !bar->muted;
            return Effect::mute;
        case Control::pause:
            return Effect::ignore;
        case Control::start:
            if (bar->format != RecFormat::mp4) bar->audio = 0;
            if (!counting && bar->countdown != 0) {
                bar->phase = Phase::countdown;
                bar->clock.begin(now, bar->countdown);
                return Effect::countdown;
            }
            bar->phase = Phase::preparing;
            bar->pressed = 0;
            bar->hover = 0;
            return counting ? Effect::start_counted : Effect::start;
        case Control::cancel:
        case Control::discard:
            return Effect::discard;
        case Control::stop:
            return Effect::save;
    }
    return Effect::redraw;
}

Status status(const Bar* bar) noexcept {
    switch (bar->phase) {
        case Phase::recording:  return Status::can_pause;
        case Phase::paused:     return Status::can_resume;
        case Phase::recovering: return Status::stop_only;
        default:                return Status::busy;
    }
}

uint32_t bitrate(const Bar* bar) noexcept {
    return calc_bitrate(Encoder::media_foundation, bar->width, bar->height, bar->fps, bar->quality, bar->kbps);
}

bool recovering(Bar* bar, bool lost) noexcept {
    if (bar->pending || bar->phase != (lost ? Phase::recording : Phase::recovering)) return false;
    bar->phase = lost ? Phase::recovering : Phase::recording;
    if (lost && !enabled(bar, bar->pressed, true).has_value()) bar->pressed = 0;
    return true;
}

bool started(Bar* bar, uint64_t now) noexcept {
    if (bar->phase != Phase::preparing) return false;
    bar->clock.origin = now;
    if (!bar->live) {
        bar->hover = 0;
        bar->pressed = 0;
        bar->live = true;
    }
    bar->phase = Phase::recording;
    return true;
}

bool finish(Bar* bar) noexcept {
    if (bar->phase == Phase::finalizing) return false;
    bar->pending = false;
    bar->phase = Phase::finalizing;
    return true;
}

bool acknowledge(Bar* bar, bool ok, uint64_t now, events::Stream* stream) noexcept {
    if (!bar->pending) return false;
    bar->pending = false;
    if (!ok) return false;
    switch (bar->phase) {
        case Phase::recording:
            bar->clock.paused_at = now;
            bar->phase = Phase::paused;
            break;
        case Phase::paused:
            bar->clock.resume_clock(now);
            bar->phase = Phase::recording;
            break;
        default:
            return false;
    }
    if (stream) {
        events::Event ev{};
        ev.kind = SNIP_EVENT_RECORD;
        ev.detail = static_cast<uint32_t>(Control::pause);
        stream->push(ev);
    }
    return true;
}

bool audio_changed(Bar* bar, int32_t active, int32_t interrupted) noexcept {
    if (bar->phase == Phase::finalizing) return false;
    const int32_t avail = active & bar->audio;
    const int32_t gap = interrupted & bar->audio;
    const int32_t missing = (gap != 0) ? gap : (bar->audio & ~avail);
    if (avail == bar->audio && (missing == 0 || (bar->audio_lost && (missing & ~bar->missing_audio) == 0))) {
        return false;
    }
    if (gap != 0 && !bar->audio_lost) bar->missing_audio = 0;
    bar->missing_audio |= missing;
    bar->audio_lost = bar->audio_lost || (gap != 0);
    bar->audio = avail;
    bar->pressed = 0;
    return true;
}

Tick tick(Bar* bar, uint64_t now) noexcept {
    if (bar->phase == Phase::countdown) {
        if (!bar->clock.countdown(now)) return Tick::idle;
        return (bar->clock.remaining == 0) ? Tick::begin : Tick::redraw;
    }
    if (bar->phase != Phase::recording && bar->phase != Phase::recovering) return Tick::idle;
    const uint64_t elapsed = (now > bar->clock.origin) ? (now - bar->clock.origin) : 0ull;
    const int32_t seconds = static_cast<int32_t>(elapsed / 1000ull);
    const bool dim = (elapsed % 1000ull) >= 500ull;
    const bool measure = (bar->seconds != seconds);
    if (!measure && bar->dim_dot == dim) return Tick::idle;
    bar->seconds = seconds;
    bar->dim_dot = dim;
    return measure ? Tick::measure : Tick::redraw;
}

} // namespace snip::record
