#pragma once

//
// capture_bar.hpp
//
// Self-drawn capture UI replicating original sniplite's exact visual design:
// 12-tool toolbar, dynamic property bar, 8 handles, size badge, tooltip.
//

#include "core/action.hpp"
#include "core/config.hpp"
#include "core/i18n.hpp"
#include "editor/tools.hpp"
#include "features.hpp"
#include "graphics/draw.hpp"
#include "platform_types.hpp"
#include "ui/controls/button.hpp"
#include "ui/controls/scrollbar.hpp"
#include "ui/icons.hpp"
#include "ui/layout.hpp"
#include "ui/metrics.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace snip::ui::capture_bar {

enum class ToolbarButtonId : uint8_t {
    none = 0,
    tool_rect,
    tool_ellipse,
    tool_line,
    tool_arrow,
    tool_pen,
    tool_marker,
    tool_mosaic,
    tool_text,
    tool_number,
    tool_spot,
    tool_lens,
    tool_star,
    action_undo,
    action_redo,
    action_long,
    action_ocr,
    action_ocr_copy,
    action_rec,
    action_pin,
    action_save,
    action_close,
    action_ok,
};

// Visibility changes the layout. Disabled commands keep their place but
// cannot be invoked by pointer, keyboard or a local integration.
struct Actions {
    bool undo = false;
    bool redo = false;
    bool capture_region = false;
    const Platform* platform = nullptr;

    static bool visible(ToolbarButtonId id, bool pin, bool ocr) noexcept {
        switch (id) {
            case ToolbarButtonId::none:
                return false;
            case ToolbarButtonId::action_long:
                return !pin;
            case ToolbarButtonId::action_rec:
                return !pin && features::record;
            case ToolbarButtonId::action_ocr:
            case ToolbarButtonId::action_ocr_copy:
                return ocr && features::ocr;
            default:
                return true;
        }
    }

    bool enabled(ToolbarButtonId id) const noexcept {
        switch (id) {
            case ToolbarButtonId::none:
                return false;
            case ToolbarButtonId::action_undo:
                return undo;
            case ToolbarButtonId::action_redo:
                return redo;
            case ToolbarButtonId::action_rec:
                return capture_region && platform_can_record(platform);
            case ToolbarButtonId::action_long:
                return capture_region && platform != nullptr && platform->long_capture_start != nullptr;
            default:
                return true;
        }
    }
};

// Both rows use the same button metrics for painting and hit testing.
enum class PropActionId : uint8_t {
    none = 0,
    variants,
    outline,
    solid,
    bordered,
    opacity,
    random_mosaic,
    text_bold,
    text_italic,
    text_shadow,
    text_outline,
    bring_front,
    send_back,
    color_sampler,
    caption_frame,
    select_font,
    caption_tail,
};

// The command dispatcher and the localized hints share the same bindings.
inline constexpr std::array<actions::EditorAction, static_cast<size_t>(ToolbarButtonId::action_ok) + 1> button_keys = {{
    actions::EditorAction::none,
    actions::EditorAction::rect,
    actions::EditorAction::ellipse,
    actions::EditorAction::line,
    actions::EditorAction::arrow,
    actions::EditorAction::pen,
    actions::EditorAction::marker,
    actions::EditorAction::mosaic,
    actions::EditorAction::text,
    actions::EditorAction::number,
    actions::EditorAction::spot,
    actions::EditorAction::lens,
    actions::EditorAction::none,
    actions::EditorAction::undo,
    actions::EditorAction::redo,
    actions::EditorAction::long_shot,
    actions::EditorAction::ocr,
    actions::EditorAction::ocr_copy,
    actions::EditorAction::record,
    actions::EditorAction::pin,
    actions::EditorAction::save,
    actions::EditorAction::none,
    actions::EditorAction::copy,
}};

struct PropBarState;

enum class HoverKind : uint8_t {
    none = 0,
    button,
    size,
    slider,
    action,
    color,
    variant,
};

// A stationary control keeps its timer even when the pointer moves within it.
// Resolve localized text only when the timer fires.
struct Hover {
    Rect rect{};
    HoverKind kind = HoverKind::none;
    union Data {
        ToolbarButtonId button_id;
        uint8_t size_index;
        PropActionId action_id;
        uint8_t color_index;
        uint8_t variant_index;
        constexpr Data() noexcept : button_id(ToolbarButtonId::none) {}
    } data{};

    static Hover from_button(Rect r, ToolbarButtonId id) noexcept {
        Hover h{};
        h.rect = r;
        h.kind = HoverKind::button;
        h.data.button_id = id;
        return h;
    }

    static Hover from_size(Rect r, uint8_t idx) noexcept {
        Hover h{};
        h.rect = r;
        h.kind = HoverKind::size;
        h.data.size_index = idx;
        return h;
    }

    static Hover from_slider(Rect r) noexcept {
        Hover h{};
        h.rect = r;
        h.kind = HoverKind::slider;
        return h;
    }

    static Hover from_action(Rect r, PropActionId id) noexcept {
        Hover h{};
        h.rect = r;
        h.kind = HoverKind::action;
        h.data.action_id = id;
        return h;
    }

    static Hover from_color(Rect r, uint8_t idx) noexcept {
        Hover h{};
        h.rect = r;
        h.kind = HoverKind::color;
        h.data.color_index = idx;
        return h;
    }

    static Hover from_variant(Rect r, uint8_t idx) noexcept {
        Hover h{};
        h.rect = r;
        h.kind = HoverKind::variant;
        h.data.variant_index = idx;
        return h;
    }

    bool operator==(const Hover& o) const noexcept {
        if (!rect_equals(rect, o.rect) || kind != o.kind) return false;
        switch (kind) {
            case HoverKind::none:
            case HoverKind::slider:
                return true;
            case HoverKind::button:
                return data.button_id == o.data.button_id;
            case HoverKind::size:
                return data.size_index == o.data.size_index;
            case HoverKind::action:
                return data.action_id == o.data.action_id;
            case HoverKind::color:
                return data.color_index == o.data.color_index;
            case HoverKind::variant:
                return data.variant_index == o.data.variant_index;
        }
        return true;
    }

    ToolbarButtonId button() const noexcept {
        return kind == HoverKind::button ? data.button_id : ToolbarButtonId::none;
    }

    bool property() const noexcept {
        switch (kind) {
            case HoverKind::size:
            case HoverKind::slider:
            case HoverKind::action:
            case HoverKind::color:
                return true;
            default:
                return false;
        }
    }

    std::string_view label(const config::Config* cfg, const PropBarState& state, char* buf, size_t cap) const noexcept;

    std::string_view label(const config::Config* cfg, const PropBarState& state, std::span<char> buf) const noexcept {
        return label(cfg, state, buf.data(), buf.size());
    }
};

struct Groups {
    editor::ToolKind shape = editor::ToolKind::rect;
    editor::ToolKind brush = editor::ToolKind::pen;
    uint8_t stroke = 0;

    void remember(editor::ToolKind tool, editor::LineStyle pattern, bool uniform) noexcept;
};

struct PropBarState {
    editor::ToolKind tool = editor::ToolKind::none;
    Groups groups{};
    bool show_ocr = true;
    bool pin_edit = false;
    uint8_t size_index = 1;
    int32_t custom_size = 0;
    int32_t zoom = 3000;
    int32_t zoom_limit = 6000;
    uint8_t color_index = 0;
    uint32_t picked_color = 0;
    editor::FillStyle fill_style = editor::FillStyle::outline;
    editor::LineStyle line_style = editor::LineStyle::solid;
    bool uniform_arrow = false;
    bool random_mosaic = false;
    uint8_t marker_alpha = 230;
    uint8_t text_style = 0;
    const char* family = nullptr;
    bool caption_frame = true;
    bool caption_tail = true;
    bool has_picked = false;
    bool sampling_color = false;
    bool can_front = false;
    bool can_back = false;

    std::string_view font_name(const config::Config* cfg) const noexcept;
    uint8_t variant_count() const noexcept;
    uint8_t variant() const noexcept;
    editor::ToolKind variant_tool(uint8_t index) const noexcept;
    bool slider_enabled() const noexcept;
    std::array<int32_t, 2> size_range() const noexcept;
    bool disabled(PropActionId id) const noexcept;
    int32_t size_value() const noexcept;
};

inline std::optional<uint32_t> decimal_digit(uint32_t vk) noexcept {
    if (vk >= 0x30u && vk <= 0x39u) return vk - 0x30u;
    if (vk >= 0x60u && vk <= 0x69u) return vk - 0x60u;
    return std::nullopt;
}

// Inline physical-pixel editor. Keep pending values separate until confirmation.
struct SizeEditor {
    Rect rect{};
    std::array<int32_t, 4> values{};
    size_t field = 0;
    bool replace = true;

    static SizeEditor open(Rect sel, Rect screen, float scale) noexcept;
    Rect value(Rect full) const noexcept;
    Rect item(size_t i) const noexcept;
    void select(size_t i) noexcept;
    void input(KeyCode key, uint32_t vk, bool shift) noexcept;
    void render(uint32_t* pixels, const UiPalette* pal, float scale, const Platform* platform) const noexcept;
};

struct Popup {
    Rect rect{};
    int32_t row = 0;
    uint16_t count = 0;
    uint16_t rows = 0;
    uint16_t first = 0;
    uint16_t selected = 0;
    std::optional<uint16_t> hover = std::nullopt;
    std::optional<int32_t> grab = std::nullopt;
    bool opacity = false;
    std::span<const char* const> families{};
    std::array<ToolbarButtonId, 11> commands{};

    int32_t edge() const noexcept;
    Rows list() const noexcept;
    std::optional<uint16_t> hit(int32_t x, int32_t y) const noexcept;
    Rect item(uint16_t index) const noexcept;
    void reveal(uint16_t i) noexcept;
    controls::Scrollbar scrollbar() const noexcept;
    Rect thumb() const noexcept;
    bool pointer(const PointerEvent* e) noexcept;
};

inline ToolbarButtonId tool_button(editor::ToolKind t) noexcept {
    return static_cast<ToolbarButtonId>(static_cast<uint8_t>(t));
}

inline std::optional<editor::ToolKind> button_to_tool(ToolbarButtonId id) noexcept {
    switch (id) {
        case ToolbarButtonId::tool_rect:    return editor::ToolKind::rect;
        case ToolbarButtonId::tool_ellipse: return editor::ToolKind::ellipse;
        case ToolbarButtonId::tool_line:    return editor::ToolKind::line;
        case ToolbarButtonId::tool_arrow:   return editor::ToolKind::arrow;
        case ToolbarButtonId::tool_pen:     return editor::ToolKind::pen;
        case ToolbarButtonId::tool_marker:  return editor::ToolKind::marker;
        case ToolbarButtonId::tool_mosaic:  return editor::ToolKind::mosaic;
        case ToolbarButtonId::tool_text:    return editor::ToolKind::text;
        case ToolbarButtonId::tool_number:  return editor::ToolKind::number;
        case ToolbarButtonId::tool_spot:    return editor::ToolKind::spot;
        case ToolbarButtonId::tool_lens:    return editor::ToolKind::lens;
        case ToolbarButtonId::tool_star:    return editor::ToolKind::star;
        default:                            return std::nullopt;
    }
}

// Compute the property runs twice, once to measure and once to place. No separate
// table of widths can get out of sync with the hit regions.
struct ToolbarLayout {
    Rect bar_rect{};
    Rect prop_rect{};
    std::array<ToolbarButtonId, 18> buttons{};
    std::array<Rect, 18> button_rects{};
    std::array<Rect, 6> sep_rects{};
    size_t sep_count = 0;
    std::array<Rect, 3> size_rects{};
    std::array<Rect, PALETTE_SIZE> color_rects{};
    Rect slider{};
    std::array<Rect, 9> action_rects{};
    std::array<PropActionId, 9> action_ids{};
    size_t action_count = 0;
    uint8_t stroke = 0;
    int32_t button = 32;
    int32_t pad = 3;
    int32_t sep = 7;

    static ToolbarLayout compute(
        Rect sel,
        Rect bounds,
        float scale,
        bool show_props,
        const PropBarState& state,
        std::optional<Point> position) noexcept;

    Popup popup(Rect bounds, Rect sel, const PropBarState& state, bool opacity) const noexcept;
    Popup more(
        Rect bounds,
        Rect sel,
        const PropBarState& state,
        const Actions& actions,
        const config::Config* cfg,
        const Platform* host) const noexcept;
    Popup place_popup(Rect bounds, Rect sel, int32_t left, int32_t width, const Popup& options) const noexcept;

    bool background(int32_t x, int32_t y) const noexcept;
    ToolbarButtonId hit_button(int32_t x, int32_t y) const noexcept;
    std::optional<Rect> button_rect(ToolbarButtonId id) const noexcept;
    Rect action_rect(PropActionId id) const noexcept;
    std::optional<uint8_t> hit_size(int32_t x, int32_t y) const noexcept;
    PropActionId hit_prop_action(int32_t x, int32_t y) const noexcept;
    std::optional<uint8_t> hit_color(int32_t x, int32_t y) const noexcept;
    Hover hover_at(int32_t x, int32_t y) const noexcept;
    Rect tooltip_rect(Rect anchor, Rect menu, Rect bounds, int32_t w, int32_t h, int32_t gap) const noexcept;

private:
    int32_t property_row(const PropBarState& state, int32_t x, int32_t y) noexcept;
};

void render_toolbar(
    uint32_t* pixels,
    const ToolbarLayout* b,
    editor::ToolKind active,
    ToolbarButtonId hovered,
    ToolbarButtonId pressed,
    const Actions& actions,
    const UiPalette* pal) noexcept;

void render_popup(
    uint32_t* pixels,
    const Popup& menu,
    const PropBarState& state,
    const UiPalette* pal,
    const Platform* platform,
    const config::Config* cfg) noexcept;

std::array<int32_t, 2> slider_track(Rect r, bool lens) noexcept;

void render_propbar(
    uint32_t* pixels,
    const ToolbarLayout* b,
    const PropBarState& state,
    const config::Config* cfg,
    const UiPalette* pal,
    const Platform* platform,
    Rect hover) noexcept;

void render_tooltip(
    uint32_t* pixels,
    int32_t box_w,
    int32_t box_h,
    std::string_view label,
    const Font* font,
    Size measured,
    const UiPalette* pal,
    const Platform* platform) noexcept;

int32_t badge_width(
    const Platform* platform,
    int32_t sel_w,
    int32_t sel_h,
    std::string_view range,
    std::optional<int32_t> angle,
    float scale) noexcept;

void render_size_badge(
    uint32_t* pixels,
    int32_t box_w,
    int32_t box_h,
    int32_t sel_w,
    int32_t sel_h,
    std::string_view range,
    std::optional<int32_t> angle,
    float scale,
    const Platform* platform) noexcept;

// A long capture uses the same controls as the selection bar. Freeze its
// dimensions after the native host allocates the backing buffer.
// Matches snip_long_bar_t C ABI layout exactly.
struct LongBar {
    float scale = 1.0f;
    int32_t width = 0;
    int32_t height = 0;
    int32_t hover = 0;
    int32_t down = 0;
    int32_t automatic = 0;
    int32_t rows = 0;
    int32_t position = 0;
    bool lost = false;
    bool full = false;
    uint8_t paint_revision = 0;
    bool partial = false;

    enum class Control : int32_t {
        copy = 1,
        save,
        pin,
        ocr,
        text,
        edit,
        cancel,
        auto_scroll,
    };

    int32_t layout(
        int32_t x,
        int32_t y,
        uint32_t* pixels,
        const Platform* platform,
        bool dark,
        uint32_t lang,
        bool ocr,
        int32_t width,
        int32_t height) noexcept;

private:
    std::string_view caption(int32_t w, int32_t h, uint32_t lang, char* buf, size_t cap) const noexcept;
};

static_assert(sizeof(LongBar) == sizeof(snip_long_bar_t), "LongBar must match snip_long_bar_t size");
static_assert(offsetof(LongBar, rows) == offsetof(snip_long_bar_t, rows), "LongBar::rows offset mismatch");
static_assert(offsetof(LongBar, lost) == offsetof(snip_long_bar_t, lost), "LongBar::lost offset mismatch");
static_assert(offsetof(LongBar, partial) == offsetof(snip_long_bar_t, partial), "LongBar::partial offset mismatch");

} // namespace snip::ui::capture_bar
