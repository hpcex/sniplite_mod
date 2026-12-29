#pragma once

#include "graphics/draw.hpp"
#include "platform_types.hpp"
#include <optional>

namespace snip::ui {

inline constexpr uint32_t tone_rgb(uint32_t a, uint32_t b, uint32_t alpha) noexcept {
    const uint32_t inv = 255u - alpha;
    const uint32_t ar = (a >> 16) & 0xFFu;
    const uint32_t ag = (a >> 8) & 0xFFu;
    const uint32_t ab = a & 0xFFu;
    const uint32_t br = (b >> 16) & 0xFFu;
    const uint32_t bg = (b >> 8) & 0xFFu;
    const uint32_t bb = b & 0xFFu;
    const uint32_t r = (ar * inv + br * alpha) / 255u;
    const uint32_t g = (ag * inv + bg * alpha) / 255u;
    const uint32_t bl = (ab * inv + bb * alpha) / 255u;
    return (r << 16) | (g << 8) | bl;
}

struct PrefPalette {
    uint32_t paper;
    uint32_t rail;
    uint32_t ink;
    uint32_t muted;
    uint32_t disabled_ink;
    uint32_t selected;
    uint32_t field;
    uint32_t field_hover;
    uint32_t rail_hover;
    uint32_t paper_hover;
    uint32_t thumb;
    uint32_t thumb_drag;
    uint32_t popup_edge;
    uint32_t tip_bg;

    static constexpr PrefPalette make(uint32_t paper, uint32_t rail, uint32_t ink, uint32_t tip_bg) noexcept {
        const uint32_t field = tone_rgb(paper, ink, 16);
        const uint32_t hover = 14;
        return PrefPalette{
            paper,
            rail,
            ink,
            tone_rgb(paper, ink, 171),
            tone_rgb(paper, ink, 92),
            tone_rgb(rail, ink, 25),
            field,
            tone_rgb(field, ink, hover),
            tone_rgb(rail, ink, hover),
            tone_rgb(paper, ink, hover),
            tone_rgb(paper, ink, 75),
            tone_rgb(paper, ink, 130),
            tone_rgb(paper, ink, 45),
            tip_bg,
        };
    }

    static const PrefPalette* from_theme(bool is_dark) noexcept {
        static constexpr PrefPalette kLight = make(0xFFFFFF, 0xF4F5F4, 0x202221, 0x242625);
        static constexpr PrefPalette kDark  = make(0x222323, 0x1B1C1C, 0xEEEFEE, 0x343535);
        return is_dark ? &kDark : &kLight;
    }

    uint32_t field_bg(bool hovered) const noexcept {
        return hovered ? field_hover : field;
    }
};

inline constexpr uint32_t selection_rgb = 0x1A8CFFu;

struct ButtonState {
    bool hovered = false;
    bool selected = false;
    bool pressed = false;
};

struct UiPalette {
    uint32_t bg;
    uint32_t edge;
    uint32_t sep;
    uint32_t sel_bg;
    uint32_t hover_bg;
    uint32_t down_bg;
    uint32_t ink;
    uint32_t accent_ink;
    uint32_t disabled_ink;
    uint32_t ok_green;
    uint32_t swatch_edge;
    uint32_t tip_bg;
    uint32_t tip_edge;
    uint32_t tip_ink;
    uint32_t frame_blue;
    uint32_t preview_fallback_rgb;
    uint32_t record_note;
    uint32_t record_warning;
    uint32_t record_stop;

    static const UiPalette* from_theme(bool is_dark) noexcept {
        static constexpr UiPalette kLight = {
            0xF7F7F7, 0xBDBDBD, 0xD0D0D0, 0xCCE4F7, 0xE5E5E5, 0xD4D4D4,
            0x333333, 0x005FB8, 0xB4B4B4, 0x107C10, 0x9E9E9E, 0xFFFFFF,
            0x8C8C8C, 0x1F1F1F, selection_rgb, 0xFFFFFF, 0x666666, 0x9D5400, 0xD93025,
        };
        static constexpr UiPalette kDark = {
            0x2B2B2B, 0x4F4F4F, 0x4A4A4A, 0x1F4E79, 0x3D3D3D, 0x4A4A4A,
            0xE4E4E4, 0x8CC8FF, 0x6A6A6A, 0x6CCB5F, 0x7A7A7A, 0x2B2B2B,
            0x5A5A5A, 0xF0F0F0, 0x60B0FF, 0x000000, 0xB0B0B0, 0xFFBB55, 0xFF6065,
        };
        return is_dark ? &kDark : &kLight;
    }

    std::optional<uint32_t> button_bg(ButtonState st) const noexcept {
        if (st.hovered && st.pressed) return down_bg;
        if (st.selected) return sel_bg;
        if (st.hovered) return hover_bg;
        return std::nullopt;
    }

    uint32_t button_ink(bool disabled, bool selected) const noexcept {
        return disabled ? disabled_ink : (selected ? accent_ink : ink);
    }
};

inline graphics::draw::Surface surface(uint32_t* pixels, Rect r, const UiPalette* pal) noexcept {
    graphics::draw::Surface surf{};
    surf.pixels = pixels;
    surf.stride = rect_width(r);
    surf.origin_x = r.left;
    surf.origin_y = r.top;
    surf.clip = r;
    graphics::draw::fill_rect(&surf, r, pal->bg);
    graphics::draw::draw_frame(&surf, r, 1, pal->edge, 255);
    return surf;
}

} // namespace snip::ui
