//
// record_bar.cpp
//
// Recording control bar layout, hit-testing, tooltips, and rendering.
//

#include "ui/views/record_bar.hpp"

#include "graphics/draw.hpp"
#include "graphics/text.hpp"
#include "record/settings.hpp"
#include "ui/controls/button.hpp"
#include "ui/icons.hpp"
#include "ui/layout.hpp"
#include "ui/metrics.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

namespace snip::ui::record_bar {
namespace {

namespace draw = snip::graphics::draw;
namespace text_draw = snip::graphics::text;

using i18n::Locale;
using i18n::StringId;
using icons::IconKind;
using record::Bar;
using record::Control;
using record::Phase;
using record::RecFormat;
using ui::controls::Button;
using ui::controls::icon;

std::string_view audio_label(Locale l, int32_t audio) noexcept {
    switch (audio) {
        case 0:  return l.tr(StringId::rec_aud_off);
        case 1:  return l.tr(StringId::rec_aud_sys);
        case 2:  return l.tr(StringId::rec_aud_mic);
        default: return l.tr(StringId::rec_aud_both);
    }
}

const char* audio_label_cstr(Locale l, int32_t audio) noexcept {
    switch (audio) {
        case 0:  return l.tr_cstr(StringId::rec_aud_off);
        case 1:  return l.tr_cstr(StringId::rec_aud_sys);
        case 2:  return l.tr_cstr(StringId::rec_aud_mic);
        default: return l.tr_cstr(StringId::rec_aud_both);
    }
}

std::string_view message(
    char* buf,
    size_t cap,
    std::string_view pattern,
    std::string_view first,
    std::string_view second) noexcept {
    if (cap == 0) return {};
    std::string_view p0 = pattern;
    std::string_view p1{};
    std::string_view p2{};
    const size_t pos1 = pattern.find("%s");
    if (pos1 != std::string_view::npos) {
        p0 = pattern.substr(0, pos1);
        const std::string_view rem = pattern.substr(pos1 + 2);
        const size_t pos2 = rem.find("%s");
        if (pos2 != std::string_view::npos) {
            p1 = rem.substr(0, pos2);
            p2 = rem.substr(pos2 + 2);
        } else {
            p1 = rem;
        }
    }
    const size_t total = p0.size() + first.size() + p1.size() + second.size() + p2.size();
    if (total >= cap) {
        buf[0] = '\0';
        return {};
    }
    char* dst = buf;
    const auto append = [&](std::string_view sv) {
        if (!sv.empty()) {
            std::memcpy(dst, sv.data(), sv.size());
            dst += sv.size();
        }
    };
    append(p0);
    append(first);
    append(p1);
    append(second);
    append(p2);
    *dst = '\0';
    return std::string_view(buf, total);
}

const char* control_hint(const Bar* b, Control id, Locale l, bool shortcut) noexcept {
    switch (id) {
        case Control::format:
            return record::rec_format_available(RecFormat::wmv) ? "MP4 / WMV / GIF" : "MP4 / GIF";
        case Control::hdr:
            return l.tr_cstr(StringId::rec_hdr_hint);
        case Control::fps:
            return "FPS";
        case Control::audio:
            return audio_label_cstr(l, b->audio);
        case Control::cursor:
            return l.tr_cstr(StringId::record_cursor);
        case Control::click:
            return l.tr_cstr(StringId::click_highlight);
        case Control::timer:
            return l.tr_cstr(StringId::countdown);
        case Control::start:
            return l.tr_cstr(shortcut ? StringId::start_enter : StringId::start);
        case Control::cancel:
            return l.tr_cstr(shortcut ? StringId::cancel_esc_other : StringId::ui_cancel);
        case Control::mute:
            return l.tr_cstr(b->muted ? StringId::unmute : StringId::mute);
        case Control::pause:
            if (!shortcut) {
                return l.tr_cstr(b->phase == Phase::paused ? StringId::resume_recording : StringId::pause_recording);
            }
            return l.tr_cstr(b->phase == Phase::paused ? StringId::rec_resume : StringId::rec_pause);
        case Control::discard:
            return l.tr_cstr(StringId::discard_recording);
        case Control::stop:
            return l.tr_cstr(StringId::stop_recording);
    }
    return "";
}

std::string_view size_text(char* buf, size_t cap, uint64_t bytes) noexcept {
    int n = 0;
    if (bytes < 1024ull) {
        n = std::snprintf(buf, cap, "%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ull * 1024ull) {
        n = std::snprintf(buf, cap, "%llu KB", static_cast<unsigned long long>((bytes + 512ull) >> 10));
    } else {
        const uint64_t tenths = ((bytes >> 10) * 10ull + 512ull) >> 10;
        n = std::snprintf(
            buf, cap, "%llu.%llu MB",
            static_cast<unsigned long long>(tenths / 10ull),
            static_cast<unsigned long long>(tenths % 10ull));
    }
    if (n <= 0 || static_cast<size_t>(n) >= cap) return {};
    return std::string_view(buf, static_cast<size_t>(n));
}

// Left-align a run but keep its baseline centered vertically. Reuse the
// measured width to place the following run without a second measurement.
int32_t label(
    const draw::Surface* s,
    const Platform* platform,
    float scale,
    int32_t x,
    int32_t cy,
    int32_t width,
    std::string_view text,
    uint32_t ink) noexcept {
    if (!platform || !platform->text_measure) return x;
    const auto measure = platform->text_measure;
    Font font{};
    font.pixel_size = 12.0f * scale;
    Size size = measure(platform->context, &font, text.data(), text.size());
    if (width <= 0) return x;
    if (size.width > width) {
        font.pixel_size *= flt(width) / flt(size.width);
        size = measure(platform->context, &font, text.data(), text.size());
    }
    text_draw::render_styled_text(s, platform, x, cy - (size.height / 2), &font, size, text, ink, 255, false, {});
    return x + size.width;
}

void status(
    const Bar* b,
    const draw::Surface* s,
    const Platform* platform,
    float scale,
    int32_t cy,
    std::string_view fmt,
    Locale l,
    const UiPalette* pal) noexcept {
    char buf[128];
    if (!b->live) {
        std::string_view dims;
        if (b->phase == Phase::preparing) {
            dims = l.tr(StringId::rec_starting);
        } else {
            const int n = std::snprintf(buf, sizeof(buf), "%dx%d", b->width, b->height);
            if (n > 0 && static_cast<size_t>(n) < sizeof(buf)) {
                dims = std::string_view(buf, static_cast<size_t>(n));
            }
        }
        (void)label(s, platform, scale, px(10.0f, scale), cy, px(76.0f, scale), dims, pal->ink);
        return;
    }
    const uint32_t note = pal->record_note;
    uint32_t dot = 0xFF453Au;
    if (b->phase == Phase::finalizing || b->phase == Phase::preparing) {
        dot = note;
    } else if (b->phase == Phase::paused) {
        dot = 0xF5A623u;
    } else if (b->dim_dot) {
        dot = 0x6E2628u;
    }
    draw::draw_disc(s, 15.0f * scale, flt(cy), 4.0f * scale, dot, 255);
    const int32_t x = px(26.0f, scale);
    const int32_t end = px(198.0f, scale);
    if (b->phase == Phase::finalizing || b->phase == Phase::preparing) {
        (void)label(
            s,
            platform,
            scale,
            x,
            cy,
            end - x,
            l.tr(b->phase == Phase::finalizing ? StringId::rec_saving : StringId::rec_starting),
            note);
        return;
    }
    const uint32_t sec = static_cast<uint32_t>(std::max<int32_t>(0, b->seconds));
    std::string_view clock;
    int cn = 0;
    if (sec < 3600u) {
        cn = std::snprintf(buf, sizeof(buf), "%02u:%02u", sec / 60u, sec % 60u);
    } else {
        cn = std::snprintf(buf, sizeof(buf), "%u:%02u:%02u", sec / 3600u, (sec / 60u) % 60u, sec % 60u);
    }
    if (cn > 0 && static_cast<size_t>(cn) < sizeof(buf)) {
        clock = std::string_view(buf, static_cast<size_t>(cn));
    }
    const int32_t sub = label(s, platform, scale, x, cy, end - x, clock, (b->phase == Phase::paused) ? dot : pal->ink) + px(7.0f, scale);
    char bytes_buf[32];
    std::string_view suffix;
    if (b->phase == Phase::paused) {
        suffix = l.tr(StringId::rec_paused);
    } else {
        const auto sz = size_text(bytes_buf, sizeof(bytes_buf), b->file_bytes);
        const int sn = std::snprintf(
            buf, sizeof(buf), "%.*s  %.*s",
            static_cast<int>(fmt.size()), fmt.data(),
            static_cast<int>(sz.size()), sz.data());
        if (sn > 0 && static_cast<size_t>(sn) < sizeof(buf)) {
            suffix = std::string_view(buf, static_cast<size_t>(sn));
        }
    }
    (void)label(s, platform, scale, sub, cy, end - sub, suffix, (b->phase == Phase::paused) ? dot : note);
}

} // namespace

const char* saved(
    i18n::Locale l,
    char buf[256],
    bool interrupted,
    int32_t active,
    int32_t missing,
    int32_t lost) noexcept {
    const StringId title_id = interrupted ? StringId::rec_interrupted : StringId::rec_saved;
    const char* title_cstr = l.tr_cstr(title_id);
    if (lost == 0 && missing == 0) return title_cstr;
    const auto pattern = l.tr(lost != 0 ? StringId::rec_saved_gap : StringId::rec_saved_audio);
    const auto text = message(buf, 256, pattern, l.tr(title_id), audio_label(l, lost != 0 ? lost : active));
    return text.empty() ? title_cstr : buf;
}

int32_t total_height(const record::Bar* b, float scale) noexcept {
    return px(30.0f, scale) + 2 * px(4.0f, scale) + (b->missing_audio != 0 ? px(22.0f, scale) : 0);
}

int32_t layout(
    const record::Bar* b,
    float scale,
    int32_t x,
    int32_t y,
    uint32_t* pixels,
    const Platform* platform,
    const config::Config* cfg,
    bool click_effects,
    Hint* tip) noexcept {
    std::string_view fmt;
    switch (b->format) {
        case RecFormat::gif: fmt = "GIF"; break;
        case RecFormat::wmv: fmt = "WMV"; break;
        case RecFormat::mp4:
        default:
            fmt = !b->live ? "MP4" : (b->hdr ? "MP4 HDR" : "MP4 SDR");
            break;
    }

    constexpr std::array<Control, 9> ready = {
        Control::format, Control::hdr, Control::fps, Control::audio,
        Control::cursor, Control::click, Control::timer, Control::start, Control::cancel,
    };
    constexpr std::array<Control, 5> live = {
        Control::cursor, Control::mute, Control::pause, Control::discard, Control::stop,
    };
    const std::span<const Control> controls = b->live
        ? std::span<const Control>(live)
        : std::span<const Control>(ready);

    const int32_t side = px(30.0f, scale);
    const int32_t pad = px(4.0f, scale);
    const int32_t h = side + 2 * pad;
    const int32_t caption = b->live ? px(188.0f, scale) : px(76.0f, scale);
    std::array<Rect, ready.size()> cells{};
    std::array<int32_t, 3> sep{};
    size_t n = 0;
    const Locale l{ cfg->active_language() };
    int32_t left = pad + px(6.0f, scale) + caption;
    for (size_t i = 0; i < controls.size(); ++i) {
        const Control id = controls[i];
        if (!record::visible(b, id, click_effects)) continue;
        if (i == 0 || id == Control::cursor || id == Control::start || id == Control::discard) {
            sep[n++] = left + px(4.0f, scale);
            left += px(9.0f, scale);
        }
        int32_t w = side;
        switch (id) {
            case Control::format: w = px(42.0f, scale); break;
            case Control::hdr:    w = px(38.0f, scale); break;
            case Control::fps:    w = px(50.0f, scale); break;
            case Control::audio:  w = px(76.0f, scale); break;
            default:              w = side; break;
        }
        cells[i] = box(left, pad, w, side);
        if (pixels == nullptr && rect_contains(cells[i], x, y)) {
            return static_cast<int32_t>(id);
        }
        if (tip != nullptr) {
            if (b->hover == static_cast<int32_t>(id) && !record::disabled(b, id)) {
                // Locale labels and fixed hints both use static, zero-terminated storage.
                const bool shortcut = tip->shortcut;
                *tip = Hint{ control_hint(b, id, l, shortcut), left + (w / 2), false };
                return 0;
            }
        }
        left += w;
    }
    const int32_t width = left + pad;
    if (pixels == nullptr) {
        return (x < 0 && y < 0) ? width : 0;
    }
    const UiPalette* pal = UiPalette::from_theme(cfg->is_dark());
    const int32_t height = total_height(b, scale);
    const draw::Surface s = surface(pixels, box(0, 0, width, height), pal);
    for (size_t i = 0; i < n; ++i) {
        draw::fill_rect(&s, box(sep[i], px(10.0f, scale), 1, px(18.0f, scale)), pal->sep);
    }
    status(b, &s, platform, scale, h / 2, fmt, l, pal);
    char buf[256];
    if (b->missing_audio != 0) {
        const StringId pat_id = !b->audio_lost
            ? StringId::rec_aud_missing
            : (((b->missing_audio & b->audio) != 0) ? StringId::rec_aud_gap : StringId::rec_aud_lost);
        const auto msg = message(buf, sizeof(buf), l.tr(pat_id), audio_label(l, b->missing_audio), audio_label(l, b->audio));
        (void)label(&s, platform, scale, pad, h + px(10.0f, scale), width - 2 * pad, msg, pal->record_warning);
    }
    const Button button{ px(2.0f, scale), 0.0f };
    for (size_t i = 0; i < controls.size(); ++i) {
        const Control id = controls[i];
        const Rect r = cells[i];
        if (rect_is_empty(r)) continue;
        const bool inactive = record::disabled(b, id);
        bool on = false;
        switch (id) {
            case Control::hdr:    on = b->hdr; break;
            case Control::cursor: on = b->cursor; break;
            case Control::click:  on = b->clicks; break;
            case Control::audio:  on = b->audio != 0; break;
            case Control::mute:   on = !b->muted; break;
            case Control::pause:  on = b->phase == Phase::paused; break;
            case Control::timer:  on = b->countdown > 0; break;
            default:              on = false; break;
        }
        if (!inactive) {
            // Active recording toggles retain their fill even while pressed.
            (void)button.paint(&s, r, pal->button_bg(ButtonState{
                b->hover == static_cast<int32_t>(id),
                on,
                !on && b->pressed == b->hover,
            }));
        }
        uint32_t ink = pal->disabled_ink;
        if (!inactive) {
            switch (id) {
                case Control::start: ink = pal->ok_green; break;
                case Control::stop:  ink = pal->record_stop; break;
                default:             ink = pal->button_ink(false, on); break;
            }
        }
        std::optional<IconKind> glyph = std::nullopt;
        switch (id) {
            case Control::cursor:  glyph = IconKind::cursor; break;
            case Control::start:   glyph = IconKind::play; break;
            case Control::cancel:  glyph = IconKind::close; break;
            case Control::mute:
                glyph = (b->audio == 1)
                    ? (b->muted ? IconKind::volume_off : IconKind::volume)
                    : (b->muted ? IconKind::mic_off : IconKind::mic);
                break;
            case Control::pause:   glyph = (b->phase == Phase::paused) ? IconKind::play : IconKind::pause; break;
            case Control::discard: glyph = IconKind::trash; break;
            case Control::stop:    glyph = IconKind::stop; break;
            default: break;
        }
        if (glyph.has_value()) {
            icon(&s, r, 18.0f * scale, *glyph, ink);
            continue;
        }
        const int32_t cx = (r.left + r.right) / 2;
        const int32_t cy = h / 2;
        if (id == Control::click) {
            draw::draw_disc(&s, flt(cx), flt(cy), 3.0f * scale, ink, 255);
            draw::draw_ellipse(&s, flt(cx), flt(cy), 7.0f * scale, 7.0f * scale, 1.5f * scale, ink, 255);
            continue;
        }
        if (id == Control::audio) {
            IconKind g = IconKind::volume;
            if (b->audio == 0) g = IconKind::volume_off;
            else if (b->audio == 2) g = IconKind::mic;
            icon(&s, box(r.left, r.top, px(25.0f, scale), side), 15.0f * scale, g, ink);
            (void)label(&s, platform, scale, r.left + px(23.0f, scale), cy, px(50.0f, scale), audio_label(l, b->audio), ink);
            continue;
        }
        std::string_view txt;
        switch (id) {
            case Control::format:
                txt = fmt;
                break;
            case Control::hdr:
                txt = b->hdr ? "HDR" : "SDR";
                break;
            case Control::fps: {
                const int fn = std::snprintf(buf, sizeof(buf), "%d fps", b->fps);
                if (fn > 0 && static_cast<size_t>(fn) < sizeof(buf)) {
                    txt = std::string_view(buf, static_cast<size_t>(fn));
                }
                break;
            }
            case Control::timer: {
                const int tn = std::snprintf(buf, sizeof(buf), "%ds", b->countdown);
                if (tn > 0 && static_cast<size_t>(tn) < sizeof(buf)) {
                    txt = std::string_view(buf, static_cast<size_t>(tn));
                }
                break;
            }
            default:
                break;
        }
        text_draw::render_native_text(&s, platform, cx, cy, 12.0f * scale, false, txt, ink, 255, true);
    }
    return width;
}

} // namespace snip::ui::record_bar
