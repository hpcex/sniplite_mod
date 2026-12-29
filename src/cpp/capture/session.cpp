//
// session.cpp
//
// Multi-display interactive capture overlay state machine matching original sniplite:
// smart snap, 8-handle resize, 12 annotation tools, Shift constraints, endpoint grab,
// historical restyling, eyedropper sampling, full undo/redo, and zero-upload layers.
//

#include "capture/session.hpp"

#include "core/i18n.hpp"
#include "graphics/draw.hpp"
#include "graphics/hdr.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

namespace snip::capture {

namespace {

inline constexpr uint32_t DIM_PREMUL_BGRA = 0x70000000u;
inline constexpr float kPi = 3.14159265358979323846f;

inline int32_t sat_add_i32(int32_t a, int32_t b) noexcept {
    const int64_t sum = static_cast<int64_t>(a) + static_cast<int64_t>(b);
    if (sum > std::numeric_limits<int32_t>::max()) return std::numeric_limits<int32_t>::max();
    if (sum < std::numeric_limits<int32_t>::min()) return std::numeric_limits<int32_t>::min();
    return static_cast<int32_t>(sum);
}

inline int64_t abs_diff(int32_t a, int32_t b) noexcept {
    const int64_t d = static_cast<int64_t>(a) - static_cast<int64_t>(b);
    return d < 0 ? -d : d;
}

inline bool opt_point_equals(std::optional<Point> a, std::optional<Point> b) noexcept {
    if (a.has_value() != b.has_value()) return false;
    return !a.has_value() || point_equals(*a, *b);
}

} // namespace

void OverlaySession::clear_families() noexcept {
    family = nullptr;
    family_ptrs.clear();
    family_ptrs.shrink_to_fit();
    family_storage.clear();
    family_storage.shrink_to_fit();
}

void OverlaySession::deinit() noexcept {
    set_hover({}, false);
    dismiss_ocr(true);
    clear_live_anno();
    clear_edit_snapshot();
    annotations.deinit();
    clear_families();
    release_surfaces();
}

// A host may present the last frame until the new one is uploaded.
// Preserve the old storage in `old` for release after rendering, including on resize.
bool OverlaySession::prepare_surface(std::vector<uint32_t>& buf, size_t size, std::vector<uint32_t>& old) noexcept {
    if (buf.size() >= size) return true;
    try {
        std::vector<uint32_t> fresh(size);
        old = std::move(buf);
        buf = std::move(fresh);
        return true;
    } catch (...) {
        return false;
    }
}

// Scratch layers are copied on upload and fully redrawn on reuse.
bool OverlaySession::prepare_scratch(std::vector<uint32_t>& buf, size_t size) noexcept {
    if (buf.size() < size) {
        try {
            buf.resize(size);
        } catch (...) {
            return false;
        }
    }
    return true;
}

void OverlaySession::release_surfaces() noexcept {
    leave_desktop();
    drag_image = std::nullopt;
    pages::release(stitch_canvas);
    stitch_canvas = {};
    auto free_vec = [](std::vector<uint32_t>& v) noexcept {
        v.clear();
        v.shrink_to_fit();
    };
    free_vec(canvas_buf);
    free_vec(drag_buf);
    free_vec(toolbar_buf);
    free_vec(propbar_buf);
    free_vec(handles_buf);
    free_vec(tooltip_buf);
    free_vec(magnifier_buf);
    free_vec(badge_buf);
}

bool OverlaySession::settled(uint64_t session) const noexcept {
    return ready(session) && !is_editing_text() && !text_cursor.dragging;
}

bool OverlaySession::ready(uint64_t session) const noexcept {
    return phase == Phase::editing &&
           session == stream.session &&
           !number_editor.has_value() &&
           !size_editor.has_value() &&
           !bar_grab.has_value() &&
           !sliding &&
           popup.count == 0 &&
           !sampling_color;
}

void OverlaySession::emit(events::Kind kind, uint32_t detail) noexcept {
    emit_input(kind, detail, 0, 0.0f);
}

void OverlaySession::emit_input(events::Kind kind, uint32_t detail, uint32_t modifiers, float wheel) noexcept {
    const uint32_t kind_bits = static_cast<uint32_t>(kind);
    if ((stream.mask & kind_bits) == 0) return;
    events::Event ev{};
    ev.kind = kind_bits;
    ev.detail = detail;
    ev.display = active_display;
    ev.point = cursor;
    ev.selection = selection;
    ev.tool = static_cast<uint32_t>(active_tool);
    ev.angle = rotation.radians;
    ev.modifiers = modifiers;
    ev.wheel = wheel;
    stream.push(ev);
}

bool OverlaySession::has_ocr() const noexcept {
    return features::ocr && modules.ocr && cfg && cfg->ocr_enabled &&
           platform && platform->ocr_recognize_async != nullptr;
}

void OverlaySession::set_ocr_installed(bool ready_now) {
    if (modules.ocr == ready_now) return;
    modules.ocr = ready_now;
    if (!is_active()) return;
    if (!ready_now) dismiss_ocr(true);
    set_hover({}, false);
    key_focus = false;
    bar_grab = std::nullopt;
    popup = {};
    dirty_popup = true;
    dirty_toolbar = true;
    dirty_layers = true;
    flush_layers();
}

ui::capture_bar::PropBarState OverlaySession::current_prop_state() const noexcept {
    using ui::capture_bar::PropBarState;
    if (picked_anno.has_value() && *picked_anno < annotations.items.size()) {
        const size_t idx = *picked_anno;
        const editor::Annotation& a = annotations.items[idx];
        const bool movable = (a.tool != editor::ToolKind::text) || !a.text_utf8.empty();
        PropBarState st{};
        st.tool = a.tool;
        st.groups = groups;
        st.pin_edit = pin_edit;
        st.show_ocr = has_ocr();
        st.custom_size = a.custom_size;
        st.zoom = a.lens_zoom_milli;
        st.zoom_limit = (a.tool == editor::ToolKind::lens) ? a.lens(selection).limit : 6000;
        st.can_front = movable && (idx + 1 < annotations.items.size());
        st.can_back = movable && (idx > 0);
        st.size_index = a.size_index;
        st.picked_color = a.color_rgb;
        // A custom swatch may have changed since this layer was drawn.
        st.color_index = (cfg->palette[color_index] == a.color_rgb)
            ? color_index
            : static_cast<uint8_t>(PALETTE_SIZE);
        st.fill_style = a.fill_style;
        st.line_style = a.line_style;
        st.uniform_arrow = a.uniform_arrow;
        st.random_mosaic = (a.mosaic_seed != 0);
        st.marker_alpha = a.alpha;
        st.text_style = a.text_style;
        st.family = a.family;
        st.caption_frame = a.caption_frame;
        st.caption_tail = a.caption_tail;
        st.has_picked = true;
        st.sampling_color = sampling_color;
        return st;
    }
    PropBarState st{};
    st.tool = active_tool;
    st.groups = groups;
    st.pin_edit = pin_edit;
    st.show_ocr = has_ocr();
    st.custom_size = custom_sizes[static_cast<size_t>(active_tool)];
    st.zoom = lens_zoom_milli;
    st.size_index = size_index;
    st.color_index = color_index;
    st.fill_style = fill_style;
    st.line_style = line_style;
    st.uniform_arrow = cfg->uniform_arrow;
    st.random_mosaic = random_mosaic;
    st.marker_alpha = marker_alpha;
    st.text_style = text_style;
    st.family = family;
    st.caption_frame = (active_tool == editor::ToolKind::number) ? caption_frame : text_background;
    st.caption_tail = caption_tail;
    st.has_picked = false;
    st.sampling_color = sampling_color;
    return st;
}

bool OverlaySession::locate_pointer(PointerEvent* event) const noexcept {
    for (int32_t i = 0; i < displays.count; ++i) {
        const Display& d = displays.displays[static_cast<size_t>(i)];
        if (!rect_contains(d.bounds, event->x, event->y)) continue;
        event->display_index = i;
        event->x -= d.bounds.left;
        event->y -= d.bounds.top;
        return true;
    }
    return false;
}

bool OverlaySession::begin_region(Rect box) {
    if (is_active() || requested_selection.has_value() || rect_is_empty(box)) return false;
    requested_selection = box;
    const bool ok = begin(Intent::edit);
    requested_selection = std::nullopt;
    return ok;
}

bool OverlaySession::notices_enabled() const noexcept {
    return command_notices.value_or(!is_active() || capture_notices);
}

bool OverlaySession::begin(Intent next_intent) {
    if (phase != Phase::idle) return false;
    if (!features::record && (next_intent == Intent::record || next_intent == Intent::gif)) return false;
    if ((next_intent == Intent::ocr_show || next_intent == Intent::ocr_copy) && !has_ocr()) return false;
    if (!platform || !platform->capture_begin) return false;

    // The native host can now choose a small live tile instead of a full capture.
    intent = next_intent;
    picker.click = Picker::Click::idle;
    picker.length = 0;
    picker.ready = false;
    displays = {};
    if (!platform->capture_begin(platform->context, &displays) || displays.count <= 0) {
        intent = Intent::edit;
        return false;
    }

    phase = Phase::choosing;
    capture_notices = command_notices.value_or(true);
    pin_edit = false;
    pin_offset = {};
    size_editor = std::nullopt;
    badge_rect = {};
    magnifier_rect = {};
    bar_position = std::nullopt;
    rotation = {};
    resize_fraction = {0.0f, 0.0f};
    last_arrow_size = 0;
    last_badge_angle = std::nullopt;
    snap_manual = false;
    if (cfg->remember_tools) {
        groups = ui::capture_bar::Groups{
            static_cast<editor::ToolKind>(cfg->shape_tool),
            static_cast<editor::ToolKind>(cfg->brush_tool),
            cfg->stroke_choice,
        };
    } else {
        groups = {};
    }
    line_style = static_cast<editor::LineStyle>(groups.stroke % 3);
    if (groups.stroke >= 3) cfg->uniform_arrow = (groups.stroke >= 6);
    popup = {};
    sliding = false;
    bar_grab = std::nullopt;
    recent_brush = std::nullopt;
    handle_size = 0;
    canvas_area = {};
    canvas_bounds = {};
    canvas_tracks_selection = false;
    damage = std::nullopt;
    custom_sizes.fill(0);
    text_style = cfg->remember_tools ? cfg->text_style : editor::TEXT_SHADOW;
    cursor = {};
    alt_held = false;
    alt_drag = false;
    resize_anno = selection::ResizeHandle::none;
    sampling_color = false;
    show_hex = cfg->picker_hex_default;
    active_display = 0;
    selection = {};
    snap_count = 0;
    snap_index = 0;
    active_tool = editor::ToolKind::none;
    picked_anno = std::nullopt;
    typing_text = false;
    key_focus = false;
    hover = {};
    tooltip_visible = false;
    clear_live_anno();
    clear_edit_snapshot();
    annotations.clear();
    clear_families();
    last_badge_w = -1;
    last_badge_h = -1;

    stream.session += 1;
    emit(events::Kind::begin, 0);
    if (suppress_first_frame) return true;
    setup_initial_layers();
    dirty_layers = true;
    // Snap before presenting when the host has a desktop cursor. Otherwise
    // let the first real pointer event supply the magnifier's coordinates.
    dirty_magnifier = false;
    if (requested_selection.has_value()) {
        if (choose_region(*requested_selection)) {
            accept_selection(true);
            flush_layers();
            return true;
        }
        cancel();
        return false;
    }
    if (displays.has_cursor) {
        const Point pt = displays.cursor;
        PointerEvent event{};
        event.x = pt.x;
        event.y = pt.y;
        if (locate_pointer(&event)) {
            active_display = event.display_index;
            on_pointer(&event);
            return true;
        }
    }
    flush_layers();
    return true;
}

bool OverlaySession::begin_pin_edit(Rect frame) {
    if (rect_is_empty(frame) || is_active()) return false;
    suppress_first_frame = true;
    const bool opened = begin(Intent::edit);
    suppress_first_frame = false;
    if (!opened) return false;
    const Display& disp = displays.displays[0];
    if (frame.left < 0 || frame.top < 0 || frame.right > disp.pixel_width || frame.bottom > disp.pixel_height) {
        cancel();
        return false;
    }
    pin_edit = true;
    phase = Phase::editing;
    selection = frame;
    setup_initial_layers();
    dirty_magnifier = false;
    emit(events::Kind::selection, 0);
    dirty_layers = true;
    dirty_toolbar = true;
    dirty_badge = true;
    flush_layers();
    return true;
}

bool OverlaySession::requires_display(Rect bounds) const noexcept {
    switch (capture_target.kind) {
        case CaptureTarget::Kind::none:    return false;
        case CaptureTarget::Kind::desktop: return true;
        case CaptureTarget::Kind::region:  return !rect_is_empty(rect_intersect(capture_target.region, bounds));
    }
    return false;
}

bool OverlaySession::begin_capture(bool full, const Rect* requested) {
    if (is_active() || (full && requested != nullptr)) return false;
    if (requested != nullptr) {
        capture_target = CaptureTarget{CaptureTarget::Kind::region, *requested};
    } else if (full) {
        capture_target = CaptureTarget{CaptureTarget::Kind::desktop, {}};
    } else {
        capture_target = CaptureTarget{CaptureTarget::Kind::none, {}};
    }
    suppress_first_frame = (capture_target.kind != CaptureTarget::Kind::none);
    const bool opened = begin(Intent::edit);
    capture_target = CaptureTarget{CaptureTarget::Kind::none, {}};
    suppress_first_frame = false;
    if (!opened) return false;
    if (full || requested != nullptr) {
        const Rect box = requested != nullptr ? *requested : desktop::bounds(&displays);
        if (!choose_region(box)) {
            cancel();
            return false;
        }
        emit(events::Kind::selection, 0);
    }
    return true;
}

bool OverlaySession::quick_save_area(Rect area) {
    if (!begin_capture(false, &area)) return false;
    const uint64_t session_id = stream.session;
    const bool saved = finish_quick_save();
    if (is_active() && stream.session == session_id) close_capture(actions::CaptureAction::failure);
    return saved;
}

bool OverlaySession::capture_to(bool full, const Rect* requested, CaptureSink sink_fn, void* ctx, bool want_png) {
    if (!begin_capture(full, requested)) return false;
    sink_wants_png = want_png;
    sink = sink_fn;
    sink_ctx = ctx;
    if (full || requested != nullptr) {
        const uint64_t session_id = stream.session;
        finish_copy(CopyMode::direct);
        if (is_active() && stream.session == session_id) close_capture(actions::CaptureAction::failure);
    }
    return true;
}

bool OverlaySession::choose_region(Rect box) {
    if (!desktop::valid(box) || !rect_equals(rect_intersect(box, desktop::bounds(&displays)), box)) return false;
    if (auto i = desktop::containing(&displays, box)) {
        active_display = *i;
    } else {
        if (!enter_desktop()) return false;
    }
    const Display& d = displays.displays[static_cast<size_t>(active_display)];
    const Rect r = desktop::move(box, -d.bounds.left, -d.bounds.top);
    if (r.right > d.pixel_width || r.bottom > d.pixel_height) return false;
    if (view) {
        if (!view->includes(r)) return false;
        for (int32_t i = 0; i < view->list.count; ++i) {
            if (!rect_is_empty(rect_intersect(view->screen(i), r))) {
                view->controls = i;
                break;
            }
        }
    }
    selection = r;
    return true;
}

bool OverlaySession::enter_desktop() {
    if (view) return true;
    if (displays.count < 2 || pin_edit) return false;
    const Rect all = desktop::bounds(&displays);
    if (!desktop::valid(all)) return false;
    std::unique_ptr<desktop::View> v;
    try {
        v = std::make_unique<desktop::View>();
    } catch (...) {
        return false;
    }
    v->list = displays;
    v->bounds = all;
    v->platform = platform;
    v->controls = active_display;
    view = std::move(v);

    const int32_t anchor = active_display;
    Display& d = displays.displays[static_cast<size_t>(anchor)];
    const float prev_scale = d.scale_factor;
    d = Display{};
    d.display_id = -1;
    d.bounds = all;
    d.scale_factor = prev_scale;
    d.pixel_width = rect_width(all);
    d.pixel_height = rect_height(all);
    d.stride_pixels = rect_width(all);

    if (phase != Phase::choosing && phase != Phase::dragging_select) {
        const Rect b = view->screen(anchor);
        selection = desktop::move(selection, b.left, b.top);
        selection_before_drag = desktop::move(selection_before_drag, b.left, b.top);
        annotations.rebase(b.left, b.top);
        if (bar_position.has_value()) bar_position = view->point(anchor, *bar_position);
        canvas_bounds = {};
        canvas_area = {};
        dirty_canvas = true;
        dirty_toolbar = true;
    }
    d.retained_layers = true;
    for (int32_t i = 0; i < view->list.count; ++i) {
        d.retained_layers = d.retained_layers && view->list.displays[static_cast<size_t>(i)].retained_layers;
    }
    drag_anchor = view->point(anchor, drag_anchor);
    cursor = view->point(anchor, cursor);
    snap_count = 0;
    snap_manual = false;
    handle_size = 0;
    dirty_layers = true;
    dirty_magnifier = true;
    dirty_badge = true;
    return true;
}

void OverlaySession::leave_desktop() {
    if (!view) return;
    std::unique_ptr<desktop::View> v = std::move(view);
    displays = v->list;
    active_display = v->at(cursor).value_or(active_display);
    const Rect screen = v->screen(active_display);
    cursor.x -= screen.left;
    cursor.y -= screen.top;
    v.reset();
    if (is_active()) {
        setup_initial_layers();
        dirty_magnifier = true;
    }
}

int32_t OverlaySession::output_index() const noexcept {
    return view ? -1 : active_display;
}

Rect OverlaySession::output_rect() const noexcept {
    return view ? view->global(selection) : selection;
}

void OverlaySession::cancel() {
    close_capture(actions::CaptureAction::cancel);
}

void OverlaySession::close_capture(actions::CaptureAction action) {
    if (phase == Phase::idle) return;
    set_hover({}, false);
    dismiss_ocr(true);
    emit(events::Kind::end, 0);
    phase = Phase::idle;
    intent = Intent::edit;
    sampling_color = false;
    bar_grab = std::nullopt;
    picked_anno = std::nullopt;
    recent_brush = std::nullopt;
    typing_text = false;
    ime_active = false;
    number_editor = std::nullopt;
    clear_live_anno();
    clear_edit_snapshot();
    annotations.clear();
    clear_families();
    if (platform && platform->capture_end) {
        platform->capture_end(platform->context);
    }
    const bool was_scroll_editor = !stitch_canvas.empty();
    const int32_t display = output_index();
    const Rect region = output_rect();
    release_surfaces();
    if (was_scroll_editor) finish_scroll(action);
    if (sink) {
        CaptureSink notify = sink;
        void* ctx = sink_ctx;
        sink = nullptr;
        sink_ctx = nullptr;
        (void)notify(ctx, display, region, nullptr, nullptr, 0, static_cast<uint32_t>(action), false);
    }
}

void OverlaySession::setup_initial_layers() noexcept {
    if (!platform || !platform->layer_get) return;
    const auto layer_get = platform->layer_get;
    const auto bind_tex = platform->layer_bind_texture;
    const auto set_solid = platform->layer_set_solid;
    const auto set_box = platform->layer_set_box;
    const uint32_t frame_bgra = 0xFF000000u | ui::UiPalette::from_theme(cfg->is_dark())->frame_blue;

    for (int32_t d_idx = 0; d_idx < displays.count; ++d_idx) {
        const Display& disp = displays.displays[static_cast<size_t>(d_idx)];
        const Rect local_full{0, 0, disp.pixel_width, disp.pixel_height};

        const LayerHandle bg = layer_get(platform->context, d_idx, SNIP_LAYER_BACKGROUND);
        if (bind_tex && disp.native_texture != nullptr) {
            bind_tex(platform->context, bg, disp.native_texture, disp.pixel_width, disp.pixel_height);
        }
        if (set_box) set_box(platform->context, bg, local_full, 255, true);

        constexpr LayerKind dim_kinds[4] = {
            SNIP_LAYER_DIM_TOP, SNIP_LAYER_DIM_BOTTOM, SNIP_LAYER_DIM_LEFT, SNIP_LAYER_DIM_RIGHT,
        };
        for (LayerKind k : dim_kinds) {
            const LayerHandle h = layer_get(platform->context, d_idx, k);
            if (set_solid) set_solid(platform->context, h, DIM_PREMUL_BGRA);
            if (set_box) {
                set_box(platform->context, h,
                        (k == SNIP_LAYER_DIM_TOP) ? local_full : Rect{},
                        255,
                        (k == SNIP_LAYER_DIM_TOP) && intent != Intent::picker && !pin_edit);
            }
        }

        constexpr LayerKind frame_kinds[4] = {
            SNIP_LAYER_FRAME_TOP, SNIP_LAYER_FRAME_BOTTOM, SNIP_LAYER_FRAME_LEFT, SNIP_LAYER_FRAME_RIGHT,
        };
        for (LayerKind k : frame_kinds) {
            const LayerHandle h = layer_get(platform->context, d_idx, k);
            if (set_solid) set_solid(platform->context, h, frame_bgra);
            if (set_box) set_box(platform->context, h, Rect{}, 255, false);
        }

        constexpr LayerKind hidden_kinds[9] = {
            SNIP_LAYER_CANVAS, SNIP_LAYER_HANDLES, SNIP_LAYER_TOOLBAR, SNIP_LAYER_PROPBAR,
            SNIP_LAYER_MAGNIFIER, SNIP_LAYER_SIZE_BADGE, SNIP_LAYER_TOOLTIP,
            SNIP_LAYER_DIRECTION, SNIP_LAYER_POPUP,
        };
        for (LayerKind k : hidden_kinds) {
            const LayerHandle h = layer_get(platform->context, d_idx, k);
            if (set_box) set_box(platform->context, h, Rect{}, 255, false);
        }
    }
}

bool OverlaySession::selectable(Rect r) noexcept {
    return rect_width(r) >= 4 && rect_height(r) >= 4;
}

Rect OverlaySession::snap_at(Point p) const noexcept {
    if (snap_count == 0) return {};
    // A window behind a different foreground window can still contain
    // the press point. Only accept a recent preview at the click position.
    if (platform->snap_query_async != nullptr && !snap_manual &&
        (abs_diff(snap_point.x, p.x) > 3 || abs_diff(snap_point.y, p.y) > 3)) {
        return {};
    }
    const Rect chosen = snap_rects[snap_index];
    return rect_contains(chosen, p.x, p.y) ? chosen : Rect{};
}

void OverlaySession::on_snap_result(int32_t display_index, const Rect* rects, int32_t count) {
    if (phase != Phase::choosing || size_editor.has_value() || intent == Intent::picker || display_index != active_display) return;
    const size_t limit = static_cast<size_t>(std::min<int32_t>(std::max<int32_t>(count, 0), static_cast<int32_t>(MAX_SNAP_RECTS)));
    size_t n = 0;
    for (size_t i = 0; i < limit; ++i) {
        const Rect r = rects[i];
        if (!selectable(r)) continue;
        // Overlapping siblings aren't parents. The wheel only expands the box.
        if (n > 0 && !rect_equals(rect_intersect(r, snap_rects[n - 1]), snap_rects[n - 1])) continue;
        snap_rects[n++] = r;
    }
    snap_point = cursor;
    snap_count = n;
    snap_index = 0;
    if (snap_manual) {
        snap_manual = false;
        for (size_t i = 0; i < n; ++i) {
            if (rect_equals(snap_rects[i], selection)) {
                snap_index = i;
                snap_manual = true;
                break;
            }
        }
    }
    // Keep the latest hit chain for clicks and the wheel. A move inside
    // the same target only updates the magnifier and its collision bounds.
    const Rect next = (n > 0) ? snap_rects[snap_index] : Rect{};
    if (rect_equals(selection, next)) return;
    selection = next;
    dirty_layers = true;
    dirty_badge = true;
    flush_layers();
}

void OverlaySession::clear_pressed() noexcept {
    if (!bar_grab.has_value()) return;
    bar_grab = std::nullopt;
    set_hover({}, false);
}

void OverlaySession::interrupt_pointer() {
    if (phase == Phase::idle) return;
    text_cursor.dragging = false;
    picker.click = Picker::Click::idle;
    popup.grab = std::nullopt;
    clear_pressed();
    if (sliding) end_slider();
    finish_drag(false);
    flush_layers();
}

void OverlaySession::on_pointer(const PointerEvent* input) {
    if (!input || phase == Phase::idle) return;
    PointerEvent normalized = *input;
    PointerEvent* event = &normalized;
    if (event->display_index < 0 || event->display_index >= displays.count) return;

    // A drag can arrive in either the press window or the target window.
    const bool dragging = (phase == Phase::dragging_select || phase == Phase::resizing_select || phase == Phase::moving_select);
    if (!view && displays.count > 1 && dragging &&
        (event->kind == SNIP_POINTER_MOVE || event->kind == SNIP_POINTER_UP) &&
        intent != Intent::record && intent != Intent::gif && intent != Intent::long_shot) {
        const Rect from = displays.displays[static_cast<size_t>(event->display_index)].bounds;
        const int32_t x = sat_add_i32(event->x, from.left);
        const int32_t y = sat_add_i32(event->y, from.top);
        const Rect origin = displays.displays[static_cast<size_t>(active_display)].bounds;
        const bool moving = (phase == Phase::moving_select);
        const Rect crop = moving ? desktop::move(selection_before_drag, x - drag_anchor.x, y - drag_anchor.y) : Rect{};
        if (!rect_contains(origin, x, y) || (moving && !rect_equals(rect_intersect(origin, crop), crop))) {
            for (int32_t i = 0; i < displays.count; ++i) {
                if (i == active_display) continue;
                const Display& other = displays.displays[static_cast<size_t>(i)];
                if (rect_contains(other.bounds, x, y) || (moving && !rect_is_empty(rect_intersect(other.bounds, crop)))) {
                    if (!enter_desktop()) return;
                    break;
                }
            }
        }
    }
    if (view) {
        const Point p = view->point(event->display_index, Point{event->x, event->y});
        normalized.x = p.x;
        normalized.y = p.y;
        normalized.display_index = active_display;
        if (dragging) view->controls = view->at(p).value_or(view->controls);
    }
    if (intent == Intent::picker && picker.click == Picker::Click::held &&
        (event->kind == SNIP_POINTER_MOVE || event->kind == SNIP_POINTER_UP)) {
        const Display& d = displays.displays[static_cast<size_t>(event->display_index)];
        if (event->x < 0 || event->y < 0 || event->x >= d.pixel_width || event->y >= d.pixel_height) {
            normalized.x = sat_add_i32(normalized.x, d.bounds.left);
            normalized.y = sat_add_i32(normalized.y, d.bounds.top);
            if (!locate_pointer(&normalized)) {
                if (event->kind == SNIP_POINTER_UP) picker.click = Picker::Click::idle;
                return;
            }
        }
    }

    alt_held = (event->modifiers & MOD_ALT) != 0;
    // A reused window can receive a double-click as the first press
    // of a new capture. Selection and controls still need that press.
    if (event->kind == SNIP_POINTER_DOUBLE_CLICK && intent != Intent::picker &&
        (phase == Phase::choosing || alt_held || continuing_brush() || (event->modifiers & MOD_CTRL) != 0 ||
         over_bar(Point{event->x, event->y}) || popup.count != 0 || size_editor.has_value())) {
        normalized.kind = SNIP_POINTER_DOWN;
    }

    // A new drag cannot release an earlier toolbar press.
    if (bar_grab.has_value() && event->kind == SNIP_POINTER_DOWN && event->button == SNIP_BUTTON_LEFT) {
        clear_pressed();
        if (event->display_index != active_display) flush_layers();
    }

    if (event->kind == SNIP_POINTER_DOWN) resize_fraction = {0.0f, 0.0f};
    if (phase == Phase::choosing && !size_editor.has_value() && event->display_index != active_display) {
        setup_initial_layers();
        selection = {};
        last_badge_w = -1;
        last_badge_h = -1;
        dirty_layers = true;
        active_display = event->display_index;
        picker.ready = false;
        snap_count = 0;
        snap_manual = false;
        snap_index = 0;
    }
    if (event->display_index != active_display) {
        if (event->kind == SNIP_POINTER_DOWN) text_cursor.dragging = false;
        if (event->kind == SNIP_POINTER_UP && event->button == SNIP_BUTTON_LEFT) {
            interrupt_pointer();
            return;
        }
        if (event->kind == SNIP_POINTER_MOVE &&
            (hover.kind != ui::capture_bar::HoverKind::none || popup.hover.has_value())) {
            if (popup.hover.has_value()) {
                popup.hover = std::nullopt;
                dirty_popup = true;
            }
            set_hover({}, false);
            flush_layers();
        }
        return;
    }

    original_cursor = cursor;
    cursor = Point{event->x, event->y};

    struct MotionEmitGuard {
        OverlaySession* s;
        PointerKind kind;
        uint32_t mods;
        ~MotionEmitGuard() noexcept {
            if (kind == SNIP_POINTER_MOVE && s->phase != Phase::idle) {
                s->emit_input(events::Kind::motion, 0, mods, 0.0f);
            }
        }
    } motion_guard{this, event->kind, event->modifiers};

    if (stream.mask != 0 && event->kind != SNIP_POINTER_MOVE) {
        const uint32_t detail = static_cast<uint32_t>(event->kind) | (static_cast<uint32_t>(event->button) << 8);
        emit_input(events::Kind::pointer, detail, event->modifiers, event->wheel_delta_y);
    }
    if (intent == Intent::picker) {
        // Sample on release. A double click from a reused window may
        // start a new session, so suppress only a completed pair here.
        if (event->button == SNIP_BUTTON_LEFT) {
            switch (event->kind) {
                case SNIP_POINTER_DOWN:
                    picker.click = Picker::Click::held;
                    break;
                case SNIP_POINTER_DOUBLE_CLICK:
                    picker.click = (picker.click == Picker::Click::released) ? Picker::Click::idle : Picker::Click::held;
                    break;
                case SNIP_POINTER_UP:
                    if (picker.click == Picker::Click::held) {
                        picker.click = Picker::Click::released;
                        copy_cursor_color();
                    }
                    break;
                default:
                    break;
            }
        } else if (event->kind == SNIP_POINTER_DOWN) {
            if (event->button == SNIP_BUTTON_RIGHT) {
                cancel();
                return;
            }
            if (event->button == SNIP_BUTTON_MIDDLE) copy_cursor_color();
        }
        dirty_magnifier = true;
        flush_layers();
        return;
    }
    if (number_editor.has_value()) {
        if (event->kind == SNIP_POINTER_WHEEL) return;
        if (event->kind == SNIP_POINTER_DOWN) {
            end_number(event->button != SNIP_BUTTON_RIGHT);
            if (event->button == SNIP_BUTTON_RIGHT) {
                flush_layers();
                return;
            }
        }
    }
    if (bar_grab.has_value()) {
        BarGrab& grab = *bar_grab;
        if (event->kind == SNIP_POINTER_DOWN && event->button == SNIP_BUTTON_RIGHT) {
            bar_position = grab.before;
            clear_pressed();
        } else if (event->kind == SNIP_POINTER_MOVE ||
                   (event->kind == SNIP_POINTER_UP && event->button == SNIP_BUTTON_LEFT)) {
            // A press anywhere on either bar can become a drag. Only a
            // release on the original control can invoke its action.
            if (!grab.moved && abs_diff(event->x, drag_anchor.x) < 4 && abs_diff(event->y, drag_anchor.y) < 4) {
                if (event->kind == SNIP_POINTER_MOVE) return;
                const ui::capture_bar::Hover hit = hover;
                clear_pressed();
                if (rect_contains(hit.rect, event->x, event->y)) activate_bar_item(hit);
                if (phase != Phase::idle) flush_layers();
                return;
            }
            if (!grab.moved) set_hover({}, false);
            grab.moved = true;
            bar_position = Point{event->x - grab.offset.x, event->y - grab.offset.y};
            if (event->kind == SNIP_POINTER_UP) bar_grab = std::nullopt;
        } else {
            return;
        }
        dirty_layers = true;
        flush_layers();
        return;
    }
    if (size_editor.has_value()) {
        auto& panel = *size_editor;
        if (event->kind == SNIP_POINTER_DOWN) {
            if (event->button != SNIP_BUTTON_LEFT || !rect_contains(panel.rect, event->x, event->y)) {
                close_size_editor(false);
            } else {
                for (size_t i = 0; i < 6; ++i) {
                    if (!rect_contains(panel.item(i), event->x, event->y)) continue;
                    if (i < 4) panel.select(i);
                    else close_size_editor(i == 5);
                    break;
                }
            }
            dirty_popup = true;
            flush_layers();
        }
        return;
    }
    if (popup.count > 0) {
        const auto prev = popup.hover;
        const uint16_t first = popup.first;
        const auto grab = popup.grab;
        if (popup.pointer(event)) {
            if (prev == popup.hover && first == popup.first && grab == popup.grab) return;
        } else {
            if (event->kind == SNIP_POINTER_UP) return;
            if (event->button == SNIP_BUTTON_LEFT) {
                if (auto i = popup.hit(event->x, event->y)) choose_popup(*i);
            }
            popup = {};
        }
        update_popup_hover(false);
        flush_layers();
        return;
    }
    if (sliding) {
        if (event->kind == SNIP_POINTER_MOVE || event->kind == SNIP_POINTER_UP) move_slider(event->x);
        if (event->kind == SNIP_POINTER_UP || (event->kind == SNIP_POINTER_DOWN && event->button == SNIP_BUTTON_RIGHT)) end_slider();
        flush_layers();
        return;
    }
    if (text_cursor.dragging) {
        text_cursor.dragging = (event->kind == SNIP_POINTER_MOVE);
        if ((event->kind == SNIP_POINTER_MOVE || event->kind == SNIP_POINTER_UP) && is_editing_text()) {
            place_text_cursor(true);
            flush_layers();
            return;
        }
    }

    switch (event->kind) {
        case SNIP_POINTER_MOVE:         handle_pointer_move(event); break;
        case SNIP_POINTER_DOWN:         handle_pointer_down(event); break;
        case SNIP_POINTER_UP:           handle_pointer_up(event); break;
        case SNIP_POINTER_DOUBLE_CLICK: handle_double_click(); break;
        case SNIP_POINTER_WHEEL:        handle_wheel(event); break;
    }

    if (phase != Phase::idle) flush_layers();
}

void OverlaySession::select_display() {
    if (pin_edit || (phase != Phase::choosing && phase != Phase::editing)) return;
    const Display& disp = displays.displays[static_cast<size_t>(active_display)];
    rotation = {};
    selection = Rect{0, 0, disp.pixel_width, disp.pixel_height};
    accept_selection(false);
}

void OverlaySession::quick_capture() {
    if (!begin(Intent::copy) || phase != Phase::choosing) return;
    select_display();
    if (phase == Phase::editing) flush_layers();
}

void OverlaySession::accept_selection(bool explicit_command) {
    phase = Phase::editing;
    emit(events::Kind::selection, 0);
    dirty_layers = true;
    dirty_toolbar = true;
    dirty_badge = true;
    const Intent current = intent;
    intent = Intent::edit;
    if (!explicit_command) run_selection(current);
}

void OverlaySession::run_selection(Intent next_intent) {
    switch (next_intent) {
        case Intent::edit:
        case Intent::picker:
            break;
        case Intent::copy:
            finish_copy(CopyMode::interactive);
            break;
        case Intent::gif:
        case Intent::record:
            finish_record(next_intent == Intent::gif || cfg->rec_format == record::RecFormat::gif);
            break;
        case Intent::long_shot:
            finish_long_capture();
            break;
        case Intent::ocr_show:
        case Intent::ocr_copy:
            finish_ocr(next_intent == Intent::ocr_copy);
            break;
    }
}

bool OverlaySession::accept_preview(bool explicit_command) {
    if (phase == Phase::editing) return true;
    if (phase != Phase::choosing) return false;
    const Rect r = snap_at(cursor);
    if (rect_is_empty(r)) return false;
    selection = r;
    accept_selection(explicit_command);
    return phase == Phase::editing;
}

void OverlaySession::begin_sized() {
    if (!begin(Intent::edit)) return;
    open_size_editor();
    flush_layers();
}

bool OverlaySession::recall(HistoryCommand cmd) noexcept {
    if (cmd == HistoryCommand::clear || (cmd == HistoryCommand::settings && !cfg->keep_history)) {
        last_region = {};
    }
    if (!platform || !platform->history) return false;
    return platform->history(platform->context, static_cast<int>(cmd), nullptr, 0, 0);
}

void OverlaySession::remember_capture(image::Image* img_ptr, HistoryCommand cmd, bool last_use) {
    (void)last_use; // Always pass borrowed buffer (without kHistoryOwned) to avoid std::vector / malloc allocator mismatch.
    if (sink != nullptr) return;
    if (pin_edit) {
        // A stitched page is a new capture, but its scaled preview is not a desktop region.
        if (stitch_canvas.empty() || scroll_reply.has_value()) return;
    } else if (is_active() && !rect_is_empty(selection)) {
        last_region = selection;
        last_screen = displays.displays[static_cast<size_t>(active_display)].bounds;
    }
    if (!cfg->keep_history) return;
    if (!platform || !platform->history) return;
    void* ctx = platform->context;
    // A direct HDR save has no clipboard bitmap. Give the host a chance
    // to store the frozen linear frame before making a compatibility copy.
    std::optional<image::Image> fallback;
    image::Image* img = img_ptr;
    if (!img) {
        if (platform->history(ctx, static_cast<int>(cmd), nullptr, rect_width(selection), rect_height(selection))) return;
        fallback = build_output_image();
        if (!fallback) return;
        img = &(*fallback);
    }
    // Pass borrowed buffer (no kHistoryOwned bit) so the host copies it cleanly.
    (void)platform->history(ctx, static_cast<int>(cmd), img->data(), img->width, img->height);
}

void OverlaySession::restore_region() {
    if (view) return;
    if (!rect_equals(desktop::bounds(&displays), last_screen) &&
        !desktop::containing(&displays, last_screen).has_value()) {
        return;
    }
    if (!choose_region(desktop::move(last_region, last_screen.left, last_screen.top))) return;
    accept_selection(true);
    flush_layers();
}

void OverlaySession::open_size_editor() {
    const Display& d = displays.displays[static_cast<size_t>(active_display)];
    const Rect full{0, 0, d.pixel_width, d.pixel_height};
    const Rect rect = (phase == Phase::choosing) ? snap_at(cursor) : selection;
    size_editor = ui::capture_bar::SizeEditor::open(rect_is_empty(rect) ? full : rect, full, d.scale_factor);
    dirty_popup = true;
}

void OverlaySession::close_size_editor(bool apply) {
    const auto panel = *size_editor;
    size_editor = std::nullopt;
    dirty_popup = true;
    if (apply) {
        const Display& d = displays.displays[static_cast<size_t>(active_display)];
        selection = panel.value(Rect{0, 0, d.pixel_width, d.pixel_height});
        rotation = {};
        dirty_canvas = true;
        accept_selection(false);
    } else if (phase == Phase::choosing) {
        PointerEvent ev{};
        ev.kind = SNIP_POINTER_MOVE;
        ev.display_index = active_display;
        ev.x = cursor.x;
        ev.y = cursor.y;
        handle_pointer_move(&ev);
    }
}

void OverlaySession::set_hover(ui::capture_bar::Hover next, bool immediate) noexcept {
    key_focus = false;
    if (hover == next) return;
    hover_main = hover_main || (hover.button() != next.button());
    hover_prop = hover_prop || hover.property() || next.property();
    hover = next;
    const bool enabled = (next.kind != ui::capture_bar::HoverKind::none) && !bar_grab.has_value();
    const bool show_now = enabled && (immediate || !platform || platform->tooltip_timer == nullptr);
    dirty_tooltip = dirty_tooltip || tooltip_visible || show_now;
    tooltip_visible = show_now;
    if (platform && platform->tooltip_timer) {
        platform->tooltip_timer(platform->context, (enabled && !show_now) ? 450u : 0u);
    }
}

void OverlaySession::update_popup_hover(bool immediate) noexcept {
    dirty_popup = true;
    // Opacity and command rows already show their labels.
    if (!popup.opacity && popup.commands[0] == ui::capture_bar::ToolbarButtonId::none && popup.families.empty()) {
        if (popup.hover.has_value()) {
            const uint16_t i = *popup.hover;
            set_hover(ui::capture_bar::Hover::from_variant(popup.item(i), static_cast<uint8_t>(i)), immediate);
            return;
        }
    }
    set_hover({}, false);
}

void OverlaySession::show_tooltip() {
    if (phase != Phase::editing || hover.kind == ui::capture_bar::HoverKind::none ||
        bar_grab.has_value() || tooltip_visible) {
        return;
    }
    tooltip_visible = true;
    dirty_tooltip = true;
    flush_layers();
}

ui::capture_bar::Actions OverlaySession::actions() const noexcept {
    ui::capture_bar::Actions a{};
    a.undo = annotations.can_undo();
    a.redo = annotations.can_redo();
    a.capture_region = capture_region().has_value();
    a.platform = platform;
    return a;
}

bool OverlaySession::accepts(ui::capture_bar::ToolbarButtonId id) const noexcept {
    if (!ui::capture_bar::Actions::visible(id, pin_edit, has_ocr())) return false;
    // Grouped tools and hosts without layers may have no button rectangle.
    return ui::capture_bar::button_to_tool(id).has_value() || actions().enabled(id);
}

void OverlaySession::step_focus(bool backwards) noexcept {
    const auto& bar = tb_layout;
    const auto state = current_prop_state();
    const auto available = actions();

    constexpr size_t kBtnCount = 18;
    constexpr size_t kTotal = 18 + 3 + 1 + 9 + PALETTE_SIZE;
    std::array<Rect, kTotal> rects{};
    size_t pos = 0;
    for (Rect r : bar.button_rects) rects[pos++] = r;
    for (Rect r : bar.size_rects) rects[pos++] = r;
    rects[pos++] = bar.slider;
    for (Rect r : bar.action_rects) rects[pos++] = r;
    for (Rect r : bar.color_rects) rects[pos++] = r;

    std::stable_sort(rects.begin() + static_cast<std::ptrdiff_t>(kBtnCount), rects.end(),
                     [](Rect a, Rect b) noexcept { return a.left < b.left; });

    size_t i = backwards ? 0 : (rects.size() - 1);
    if (key_focus) {
        for (size_t index = 0; index < rects.size(); ++index) {
            if (rect_equals(rects[index], hover.rect)) {
                i = index;
                break;
            }
        }
    }
    for (size_t step = 0; step < rects.size(); ++step) {
        i = (i + (backwards ? (rects.size() - 1) : 1)) % rects.size();
        const Rect r = rects[i];
        if (rect_is_empty(r)) continue;
        const auto h = bar.hover_at(r.left, r.top);
        switch (h.kind) {
            case ui::capture_bar::HoverKind::none:
                continue;
            case ui::capture_bar::HoverKind::button:
                if (!available.enabled(h.data.button_id)) continue;
                break;
            case ui::capture_bar::HoverKind::action:
                if (state.disabled(h.data.action_id)) continue;
                break;
            case ui::capture_bar::HoverKind::slider:
                if (!state.slider_enabled()) continue;
                break;
            default:
                break;
        }
        set_hover(h, true);
        key_focus = true;
        break;
    }
}

bool OverlaySession::focus_key(const KeyEvent* event) {
    const bool down = (event->key == SNIP_KEY_DOWN);
    const bool activate = (event->key == SNIP_KEY_ENTER || event->virtual_key == 32);
    if (hover.kind == ui::capture_bar::HoverKind::slider) {
        const auto state = current_prop_state();
        const auto limits = state.size_range();
        if (event->virtual_key == 36 || event->virtual_key == 35) {
            adjust_size(state, limits[event->virtual_key == 35 ? 1 : 0]);
        } else if (event->key == SNIP_KEY_LEFT || event->key == SNIP_KEY_RIGHT) {
            step_size(event->key == SNIP_KEY_LEFT ? -1 : 1);
        } else {
            return activate;
        }
        return true;
    }
    if (!activate && !down) return false;
    switch (hover.kind) {
        case ui::capture_bar::HoverKind::button: {
            const auto id = hover.data.button_id;
            if (!down) {
                trigger_toolbar_button(id);
                return true;
            }
            const auto tool_opt = ui::capture_bar::button_to_tool(id);
            if (!tool_opt) return false;
            ui::capture_bar::PropBarState target{};
            target.tool = *tool_opt;
            if (target.variant_count() == 0) return false;
            const auto current = current_prop_state().tool;
            bool matched = false;
            for (uint8_t i = 0; i < target.variant_count(); ++i) {
                if (target.variant_tool(i) == current) {
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                select_tool(*tool_opt);
                flush_layers();
            }
            trigger_prop_action(ui::capture_bar::PropActionId::variants);
            break;
        }
        case ui::capture_bar::HoverKind::action: {
            const auto id = hover.data.action_id;
            if (down && id != ui::capture_bar::PropActionId::variants &&
                id != ui::capture_bar::PropActionId::opacity &&
                id != ui::capture_bar::PropActionId::select_font) {
                return false;
            }
            trigger_prop_action(id);
            break;
        }
        case ui::capture_bar::HoverKind::size:
            if (activate) apply_size_preset(hover.data.size_index);
            else return false;
            break;
        case ui::capture_bar::HoverKind::color:
            if (activate) apply_color_swatch(hover.data.color_index);
            else return false;
            break;
        default:
            return false;
    }
    if (popup.count != 0) set_hover({}, false);
    return true;
}

std::string_view OverlaySession::hotkey(size_t slot) const noexcept {
    return cfg->effective_key(&temporary, slot);
}

config::Hotkey OverlaySession::pin_shortcut() const noexcept {
    return config::Hotkey::parse(hotkey(static_cast<size_t>(config::HotkeySlot::pin))).value_or(config::Hotkey{});
}

bool OverlaySession::matches(const KeyEvent* event, config::HotkeySlot slot) const noexcept {
    if (event->virtual_key == 0) return false;
    const auto key = config::Hotkey::parse(hotkey(static_cast<size_t>(slot)));
    if (!key) return false;
    return key->key == event->virtual_key && key->modifiers == event->modifiers;
}

void OverlaySession::on_key(const KeyEvent* event) {
    if (!event || phase == Phase::idle) return;
    alt_held = (event->modifiers & MOD_ALT) != 0;
    if (event->is_down) {
        emit_input(events::Kind::key, static_cast<uint32_t>(event->key), event->modifiers, 0.0f);
    } else if (phase != Phase::rotating) {
        return;
    }

    if (phase == Phase::rotating) {
        if (event->is_down && event->key == SNIP_KEY_ESCAPE) {
            rotation = rotation_before_drag;
            phase = Phase::editing;
            dirty_layers = true;
            dirty_badge = true;
        } else if (event->virtual_key == 0x10 || event->virtual_key == 0x12) {
            update_rotation(event->modifiers);
        } else {
            return;
        }
        flush_layers();
        return;
    }

    // Only the standalone picker remembers its format and stays open.
    if (!size_editor.has_value() &&
        (intent == Intent::picker || phase == Phase::choosing || phase == Phase::dragging_select)) {
        if (event->virtual_key == 0x10 || event->key == SNIP_KEY_TAB) {
            show_hex = !show_hex;
            if (intent == Intent::picker) cfg->picker_hex_default = show_hex;
            dirty_magnifier = true;
            flush_layers();
            return;
        }
        KeyEvent key = *event;
        // Shift can stay held for C, but Shift+F8 and F8 are distinct.
        if (key.modifiers == MOD_SHIFT && key.virtual_key <= 'Z') key.modifiers = 0;
        if ((intent == Intent::picker && (key.key == SNIP_KEY_ENTER || matches(event, config::HotkeySlot::pin))) ||
            cfg->editor_binding(&key) == actions::EditorAction::color) {
            copy_cursor_color();
            if (intent == Intent::picker) {
                dirty_magnifier = true;
                flush_layers();
            }
            return;
        }
        if (intent == Intent::picker) {
            if (event->key == SNIP_KEY_ESCAPE) cancel();
            return;
        }
    }

    const bool ctrl_or_cmd = (event->modifiers & (MOD_CTRL | MOD_SUPER)) != 0;
    const bool shift = (event->modifiers & MOD_SHIFT) != 0;

    if (number_editor.has_value()) {
        NumberEditor& editor = *number_editor;
        editor::Annotation& a = annotations.items[*picked_anno];
        switch (event->key) {
            case SNIP_KEY_ENTER:
            case SNIP_KEY_ESCAPE:
                end_number(event->key == SNIP_KEY_ENTER);
                break;
            case SNIP_KEY_A:
                if (ctrl_or_cmd) editor.replace = true;
                break;
            case SNIP_KEY_BACKSPACE:
            case SNIP_KEY_DELETE:
                a.number_value = (editor.replace || event->key == SNIP_KEY_DELETE) ? 0u : (a.number_value / 10u);
                editor.replace = false;
                break;
            default: {
                if (event->modifiers != 0) return;
                const auto digit = ui::capture_bar::decimal_digit(event->virtual_key);
                if (!digit) return;
                const uint32_t n = editor.replace ? 0u : a.number_value;
                if (n > (std::numeric_limits<uint32_t>::max() - *digit) / 10u) return;
                a.number_value = n * 10u + *digit;
                editor.replace = false;
                break;
            }
        }
        place_caption(&a);
        dirty_canvas = true;
        flush_layers();
        return;
    }

    if (bar_grab.has_value()) {
        if (event->key != SNIP_KEY_ESCAPE) return;
        const BarGrab grab = *bar_grab;
        const bool dragging = grab.moved || (hover.kind == ui::capture_bar::HoverKind::none);
        clear_pressed();
        if (dragging) {
            bar_position = grab.before;
            dirty_layers = true;
            flush_layers();
            return;
        }
    }
    if (size_editor.has_value()) {
        switch (event->key) {
            case SNIP_KEY_ENTER:
            case SNIP_KEY_ESCAPE:
                close_size_editor(event->key == SNIP_KEY_ENTER);
                break;
            default:
                size_editor->input(event->key, event->virtual_key, shift);
                break;
        }
        dirty_popup = true;
        flush_layers();
        return;
    }
    if (popup.count != 0) {
        switch (event->key) {
            case SNIP_KEY_ESCAPE:
                popup = {};
                break;
            case SNIP_KEY_UP:
            case SNIP_KEY_DOWN:
                step_popup(event->key == SNIP_KEY_DOWN);
                break;
            case SNIP_KEY_ENTER:
                choose_popup(popup.hover.value_or(popup.selected));
                popup = {};
                break;
            default:
                return;
        }
        update_popup_hover(true);
        flush_layers();
        return;
    }
    if (sliding) {
        if (event->key == SNIP_KEY_ESCAPE) end_slider();
        flush_layers();
        return;
    }
    if (sampling_color) {
        if (event->key == SNIP_KEY_ESCAPE) {
            sampling_color = false;
            dirty_toolbar = true;
            flush_layers();
        }
        return;
    }

    // Return still belongs to the selected text after moving it.
    // A bare number keeps the ordinary capture shortcuts.
    if (event->key == SNIP_KEY_ENTER && phase == Phase::editing) {
        if (picked_anno.has_value()) {
            const size_t idx = *picked_anno;
            const editor::Annotation& a = annotations.items[idx];
            if (a.has_text() && (ctrl_or_cmd || !empty_caption())) {
                if (ctrl_or_cmd) {
                    discard_draft();
                    typing_text = false;
                    picked_anno = std::nullopt;
                    dirty_canvas = true;
                    dirty_toolbar = true;
                    dirty_layers = true;
                    flush_layers();
                    return;
                }
                if (!typing_text) {
                    begin_typing(idx);
                    text_cursor.move(a.text_utf8.size(), false);
                }
                on_text_input("\n");
                return;
            }
        }
    }

    actions::EditorAction binding = cfg->editor_binding(event);
    if (binding == actions::EditorAction::none && phase == Phase::choosing && intent == Intent::edit && sink == nullptr) {
        if (event->modifiers == 0 && event->virtual_key == 'R' && !rect_is_empty(last_region)) {
            restore_region();
            return;
        }
        if (actions::history_direction(event->virtual_key, event->modifiers) < 0 && recall(HistoryCommand::available)) {
            cancel();
            (void)recall(HistoryCommand::latest);
            return;
        }
    }

    const bool typing = is_editing_text() && !(empty_caption() &&
        ((ctrl_or_cmd && binding != actions::EditorAction::none) ||
         event->key == SNIP_KEY_ENTER ||
         event->key == SNIP_KEY_DELETE ||
         matches(event, config::HotkeySlot::pin)));

    if (ctrl_or_cmd &&
        (binding == actions::EditorAction::undo || binding == actions::EditorAction::redo) &&
        is_editing_text()) {
        const size_t idx = *picked_anno;
        if (auto offset = annotations.text_history(idx, binding == actions::EditorAction::redo, text_cursor.offset)) {
            text_cursor = editor::TextCursor{};
            text_cursor.offset = *offset;
            text_cursor.anchor = *offset;
            match_swatch(annotations.items[idx].color_rgb);
            dirty_canvas = true;
            dirty_toolbar = true;
            dirty_layers = true;
            flush_layers();
            return;
        }
        if (typing) return;
    }

    if (typing && event->key != SNIP_KEY_ESCAPE && event->key != SNIP_KEY_ENTER) {
        const editor::Annotation& a = annotations.items[*picked_anno];
        const float scale = displays.displays[static_cast<size_t>(active_display)].scale_factor;
        const editor::TextCursor before = text_cursor;
        switch (text_cursor.key(a, event, platform, scale)) {
            case editor::TextCursor::Action::none:
                return;
            case editor::TextCursor::Action::move:
                dirty_canvas = true;
                break;
            case editor::TextCursor::Action::del:
                if (!replace_text("")) {
                    text_cursor = before;
                    return;
                }
                break;
        }
        flush_layers();
        return;
    }

    if (!typing && phase == Phase::editing && !bar_grab.has_value() && !ctrl_or_cmd && (event->modifiers & MOD_ALT) == 0) {
        if (event->virtual_key == 0x5d || (shift && event->virtual_key == 0x79)) {
            popup = tb_layout.more(control_bounds(), selection, current_prop_state(), actions(), cfg, platform);
            update_popup_hover(false);
            flush_layers();
            return;
        }
        if (event->key == SNIP_KEY_TAB && event->virtual_key != 0x10) {
            step_focus(shift);
            flush_layers();
            return;
        }
        if (key_focus && focus_key(event)) {
            flush_layers();
            return;
        }
    }

    if (binding == actions::EditorAction::none && !typing && !bar_grab.has_value()) {
        if (matches(event, config::HotkeySlot::pin)) {
            binding = actions::EditorAction::pin;
        } else if (pin_edit && stitch_canvas.empty() && matches(event, config::HotkeySlot::toggle_pins)) {
            toggle_pins();
            return;
        }
    }
    if (binding != actions::EditorAction::none) {
        set_hover({}, false);
        switch (binding) {
            case actions::EditorAction::all:
                select_display();
                break;
            case actions::EditorAction::size:
                if (!pin_edit && (phase == Phase::choosing || phase == Phase::editing)) open_size_editor();
                break;
            case actions::EditorAction::none:
            case actions::EditorAction::color:
                break;
            default: {
                if ((binding == actions::EditorAction::undo || binding == actions::EditorAction::redo) && phase != Phase::editing) return;
                if ((binding == actions::EditorAction::ocr || binding == actions::EditorAction::ocr_copy) && !has_ocr()) return;
                if ((binding == actions::EditorAction::record || binding == actions::EditorAction::gif) && !platform_can_record(platform)) return;
                if (!accept_preview(true)) return;
                if (binding == actions::EditorAction::copy) {
                    run_selection(Intent::copy);
                } else if (binding == actions::EditorAction::gif) {
                    run_selection(Intent::gif);
                } else {
                    for (size_t i = 0; i < ui::capture_bar::button_keys.size(); ++i) {
                        if (ui::capture_bar::button_keys[i] != binding) continue;
                        const auto id = static_cast<ui::capture_bar::ToolbarButtonId>(i);
                        // Repeating a tool shortcut keeps it selected.
                        if (auto tool = ui::capture_bar::button_to_tool(id)) {
                            if (active_tool != *tool) select_tool(*tool);
                        } else {
                            trigger_toolbar_button(id);
                        }
                        break;
                    }
                }
                break;
            }
        }
        flush_layers();
        return;
    }

    if (event->key == SNIP_KEY_ESCAPE || event->key == SNIP_KEY_ENTER) set_hover({}, false);
    switch (event->key) {
        case SNIP_KEY_ESCAPE:
            unwind_or_cancel(false);
            break;
        case SNIP_KEY_ENTER: {
            const bool auto_run = (phase == Phase::choosing && intent != Intent::edit && intent != Intent::picker);
            if (accept_preview(false) && !auto_run && !rect_is_empty(selection)) confirm_image();
            break;
        }
        case SNIP_KEY_A:
        case SNIP_KEY_S:
        case SNIP_KEY_D:
        case SNIP_KEY_W:
        case SNIP_KEY_LEFT:
        case SNIP_KEY_RIGHT:
        case SNIP_KEY_UP:
        case SNIP_KEY_DOWN: {
            const KeyCode key = event->key;
            if ((key == SNIP_KEY_A || key == SNIP_KEY_S || key == SNIP_KEY_D || key == SNIP_KEY_W) &&
                (ctrl_or_cmd || (event->modifiers & MOD_ALT) != 0)) {
                return;
            }
            const int32_t step = (shift && !ctrl_or_cmd) ? 10 : 1;
            const int32_t dx = (key == SNIP_KEY_LEFT || key == SNIP_KEY_A) ? -step
                             : ((key == SNIP_KEY_RIGHT || key == SNIP_KEY_D) ? step : 0);
            const int32_t dy = (key == SNIP_KEY_UP || key == SNIP_KEY_W) ? -step
                             : ((key == SNIP_KEY_DOWN || key == SNIP_KEY_S) ? step : 0);
            if (key_focus) set_hover({}, false);
            nudge_active(dx, dy, ctrl_or_cmd, shift);
            break;
        }
        case SNIP_KEY_BACKSPACE:
        case SNIP_KEY_DELETE:
            if (phase == Phase::editing && picked_anno.has_value()) {
                try {
                    annotations.remove_at(*picked_anno);
                } catch (...) {
                    return;
                }
                picked_anno = std::nullopt;
                typing_text = false;
                dirty_canvas = true;
                dirty_toolbar = true;
                dirty_layers = true;
            }
            break;
        default:
            break;
    }

    if (phase != Phase::idle) flush_layers();
}

void OverlaySession::measure_text(editor::Annotation* anno) const noexcept {
    const float scale = displays.displays[static_cast<size_t>(active_display)].scale_factor;
    anno->measure_text(platform, scale);
    place_caption(anno);
}

void OverlaySession::place_caption(editor::Annotation* a) const noexcept {
    if (a->tool == editor::ToolKind::number) {
        a->place_caption(selection, rotation, &displays.displays[static_cast<size_t>(active_display)]);
    }
}

bool OverlaySession::replace_text(std::string_view text) {
    const size_t idx = *picked_anno;
    const bool was_empty = annotations.items[idx].text_utf8.empty();
    const bool refresh = was_empty || annotations.can_redo() || !annotations.can_undo();
    if (!text_cursor.replace(annotations, idx, text)) return false;
    if (refresh || annotations.items[idx].text_utf8.empty()) dirty_toolbar = true;
    measure_text(&annotations.items[idx]);
    dirty_canvas = true;
    return true;
}

void OverlaySession::paste_text(std::string_view bytes) {
    text_cursor.group = editor::TextCursor::Group::none;
    on_text_input(bytes);
    text_cursor.group = editor::TextCursor::Group::none;
}

void OverlaySession::on_text_input(std::string_view text_utf8) {
    if (text_utf8.empty() || !is_editing_text() || sliding || size_editor.has_value() ||
        bar_grab.has_value() || popup.count != 0 || sampling_color || !utf8_valid(text_utf8)) {
        return;
    }
    if (!replace_text(text_utf8)) return;
    emit(events::Kind::text, 0);
    flush_layers();
}

void OverlaySession::toggle_pins() {
    if (!platform || !platform->pin_toggle_all) return;
    if (is_active() && pin_edit && stitch_canvas.empty()) {
        if (!ready(stream.session)) return;
        // Hiding all pins isn't an explicit request to discard an edit.
        if ((annotations.can_undo() || annotations.can_redo()) &&
            !confirm_leave(SNIP_EXIT_CLOSE, true)) {
            return;
        }
        cancel();
    }
    platform->pin_toggle_all(platform->context);
}

bool OverlaySession::confirm_leave(ExitSource source, bool editing) {
    if (!platform || !platform->confirm_exit) return false;
    const uint64_t session_id = stream.session;
    return platform->confirm_exit(platform->context, source, editing) && stream.session == session_id;
}

bool OverlaySession::can_leave(ExitSource source, bool editing) {
    const config::ExitAskMode ask = cfg->exit_ask;
    if (ask == config::ExitAskMode::both ||
        (source == SNIP_EXIT_ESC && ask == config::ExitAskMode::esc_only) ||
        (source == SNIP_EXIT_RIGHT && ask == config::ExitAskMode::right_only)) {
        return !platform || platform->confirm_exit == nullptr || confirm_leave(source, editing);
    }
    return true;
}

void OverlaySession::leave(ExitSource source) {
    if (can_leave(source, pin_edit)) cancel();
}

void OverlaySession::unwind_or_cancel(bool right) {
    // The confirmation dialog can consume the physical button release.
    clear_pressed();
    text_cursor.dragging = false;
    if (!right && ocr.open && phase == Phase::editing) {
        dismiss_ocr(true);
        return;
    }
    if (sampling_color) {
        sampling_color = false;
        dirty_toolbar = true;
        return;
    }
    if (!right && is_editing_text()) {
        select_tool(editor::ToolKind::none);
        return;
    }
    switch (phase) {
        case Phase::drawing_anno:
            clear_live_anno();
            break;
        case Phase::grabbing_endpoint:
        case Phase::moving_anno:
            if (picked_anno.has_value() && *picked_anno < annotations.items.size() && edit_snapshot.has_value()) {
                annotations.items[*picked_anno] = std::move(*edit_snapshot);
                edit_snapshot = std::nullopt;
            }
            clear_edit_snapshot();
            break;
        case Phase::moving_select:
        case Phase::resizing_select:
            if (pin_edit) move_pin(pin_before_drag);
            selection = selection_before_drag;
            break;
        case Phase::dragging_select:
            leave_desktop();
            phase = Phase::choosing;
            selection = snap_at(cursor);
            dirty_magnifier = true;
            dirty_layers = true;
            dirty_badge = true;
            return;
        default:
            leave(right ? SNIP_EXIT_RIGHT : SNIP_EXIT_ESC);
            return;
    }
    phase = Phase::editing;
    dirty_canvas = true;
    dirty_layers = true;
    dirty_badge = true;
    dirty_toolbar = true;
}

bool OverlaySession::is_editing_text() const noexcept {
    if (phase != Phase::editing || !typing_text) return false;
    if (!picked_anno.has_value()) return false;
    return *picked_anno < annotations.items.size() && annotations.items[*picked_anno].has_text();
}

bool OverlaySession::empty_caption() const noexcept {
    if (!picked_anno.has_value()) return false;
    const editor::Annotation& a = annotations.items[*picked_anno];
    return a.tool == editor::ToolKind::number && a.text_utf8.empty();
}

Point OverlaySession::constrain_end_point(editor::ToolKind tool, Point start, Point cur, bool shift) noexcept {
    if (!shift) return cur;
    const int32_t dx = cur.x - start.x;
    const int32_t dy = cur.y - start.y;
    switch (tool) {
        case editor::ToolKind::rect:
        case editor::ToolKind::ellipse:
        case editor::ToolKind::star:
        case editor::ToolKind::lens: {
            const int32_t side = static_cast<int32_t>(std::max(abs_diff(cur.x, start.x), abs_diff(cur.y, start.y)));
            return Point{
                start.x + (dx >= 0 ? side : -side),
                start.y + (dy >= 0 ? side : -side),
            };
        }
        case editor::ToolKind::line:
        case editor::ToolKind::arrow: {
            const float dxf = static_cast<float>(dx);
            const float dyf = static_cast<float>(dy);
            const float len = std::sqrt(dxf * dxf + dyf * dyf);
            const float angle = std::atan2(dyf, dxf);
            const float step = kPi / 4.0f;
            const float snapped = std::round(angle / step) * step;
            return Point{
                start.x + iroundf(std::cos(snapped) * len),
                start.y + iroundf(std::sin(snapped) * len),
            };
        }
        default:
            return cur;
    }
}

void OverlaySession::changed_annotation(editor::Damage before, const editor::Annotation* a, float scale) noexcept {
    if (!dirty_canvas) {
        const editor::Damage after = editor::Damage::of(*a, scale, phase == Phase::drawing_anno, canvas_area);
        damage = editor::Damage::combine(before, after);
    } else {
        damage = std::nullopt;
    }
    dirty_canvas = true;
}

void OverlaySession::update_rotation(uint32_t modifiers) noexcept {
    const int64_t dx = 2 * static_cast<int64_t>(cursor.x) - selection.left - selection.right;
    const int64_t dy = 2 * static_cast<int64_t>(cursor.y) - selection.top - selection.bottom;
    if (dx * dx + dy * dy < 16) return;
    const float delta = rotation::Rotation::angle(selection, cursor) - rotation::Rotation::angle(selection, drag_anchor);
    const rotation::Rotation next = rotation::from_angle(rotation_before_drag.radians + delta, modifiers);
    if (rotation.radians == next.radians) return;
    rotation = next;
    dirty_layers = true;
    dirty_badge = true;
}

void OverlaySession::move_pin(Point offset) noexcept {
    if (!platform || !platform->pin_move_editor) return;
    if (offset.x == pin_offset.x && offset.y == pin_offset.y) return;
    if (platform->pin_move_editor(platform->context, offset.x, offset.y)) {
        cursor.x += pin_offset.x - offset.x;
        cursor.y += pin_offset.y - offset.y;
        pin_offset = offset;
    }
}

int32_t OverlaySession::pin_axis(int32_t target, int32_t extent, int32_t start, int32_t end, int32_t controls) noexcept {
    const int32_t limit = std::max<int32_t>(0, extent - controls);
    return std::clamp(target, -std::min(start, limit), std::min(extent - end, limit));
}

Rect OverlaySession::control_bounds() const noexcept {
    if (view) return view->screen(view->controls);
    const Display& d = displays.displays[static_cast<size_t>(active_display)];
    const Point p = pin_offset;
    return Rect{
        std::max<int32_t>(0, -p.x),
        std::max<int32_t>(0, -p.y),
        d.pixel_width - std::max<int32_t>(0, p.x),
        d.pixel_height - std::max<int32_t>(0, p.y),
    };
}

void OverlaySession::handle_pointer_move(const PointerEvent* event) {
    const Display& disp = displays.displays[static_cast<size_t>(active_display)];
    const bool shift = (event->modifiers & MOD_SHIFT) != 0;

    switch (phase) {
        case Phase::choosing:
            dirty_magnifier = true;
            // Keep the wheel's choice on this control, not its siblings.
            if (snap_manual && snap_count > 0 && !rect_contains(snap_rects[0], cursor.x, cursor.y)) {
                snap_manual = false;
            }
            if (platform->snap_query_async) {
                platform->snap_query_async(platform->context, active_display, cursor, snap_trampoline, this);
            }
            break;
        case Phase::dragging_select:
            selection = rect_intersect(rect_from_corners(drag_anchor, cursor), Rect{0, 0, disp.pixel_width, disp.pixel_height});
            dirty_layers = true;
            dirty_magnifier = true;
            dirty_badge = true;
            break;
        case Phase::rotating:
            update_rotation(event->modifiers);
            break;
        case Phase::moving_select: {
            const int32_t dx = cursor.x - drag_anchor.x;
            const int32_t dy = cursor.y - drag_anchor.y;
            if (pin_edit) {
                const Rect box = selection;
                // Leave room for controls on the visible part of the window.
                const Rect bar = tb_layout.bar_rect;
                move_pin(Point{
                    pin_axis(pin_offset.x + dx, disp.pixel_width, box.left, box.right, rect_width(bar)),
                    pin_axis(pin_offset.y + dy, disp.pixel_height, box.top, box.bottom, rect_height(bar) * 4),
                });
                return;
            }
            const int32_t w = rect_width(selection_before_drag);
            const int32_t h = rect_height(selection_before_drag);
            const int32_t nx = std::max<int32_t>(0, std::min(selection_before_drag.left + dx, disp.pixel_width - w));
            const int32_t ny = std::max<int32_t>(0, std::min(selection_before_drag.top + dy, disp.pixel_height - h));
            selection = Rect{nx, ny, nx + w, ny + h};
            dirty_layers = true;
            break;
        }
        case Phase::resizing_select: {
            const Point delta = rotation.inverse(Point{cursor.x - drag_anchor.x, cursor.y - drag_anchor.y});
            Rect r = selection::resize_box(selection_before_drag, active_handle, delta.x, delta.y);
            if (rotation.radians != 0.0f) {
                const Rect base = selection_before_drag;
                const Point center{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
                const Point rotated = rotation.map(base, center, false);
                r.left += rotated.x - center.x;
                r.right += rotated.x - center.x;
                r.top += rotated.y - center.y;
                r.bottom += rotated.y - center.y;
            }
            selection = rect_intersect(r, Rect{0, 0, disp.pixel_width, disp.pixel_height});
            dirty_layers = true;
            dirty_magnifier = true;
            dirty_badge = true;
            break;
        }
        case Phase::drawing_anno:
            if (live_anno.has_value()) {
                editor::Annotation& anno = *live_anno;
                const editor::Damage before = editor::Damage::of(anno, disp.scale_factor, true, canvas_area);
                if (anno.tool == editor::ToolKind::pen || anno.tool == editor::ToolKind::marker) {
                    anno.append_point(cursor);
                } else {
                    anno.end = constrain_end_point(anno.tool, anno.start, cursor, shift);
                }
                changed_annotation(before, &anno, disp.scale_factor);
            }
            break;
        case Phase::moving_anno:
            if (picked_anno.has_value() && *picked_anno < annotations.items.size()) {
                editor::Annotation& a = annotations.items[*picked_anno];
                const editor::Damage before = editor::Damage::of(a, disp.scale_factor, false, canvas_area);
                const int32_t dx = cursor.x - drag_anchor.x;
                const int32_t dy = cursor.y - drag_anchor.y;
                if (resize_anno != selection::ResizeHandle::none && a.tool == editor::ToolKind::text) {
                    if (!scale_text(&a, dx, dy)) return;
                } else if (resize_anno != selection::ResizeHandle::none) {
                    if (!edit_snapshot.has_value()) return;
                    const editor::Annotation& old = *edit_snapshot;
                    const Rect r = selection::resize_box(rect_from_corners(old.start, old.end), resize_anno, dx, dy);
                    a.start = Point{r.left, r.top};
                    a.end = Point{r.right - 1, r.bottom - 1};
                } else if (a.tool == editor::ToolKind::lens) {
                    if (!edit_snapshot.has_value()) return;
                    a.drag_lens(*edit_snapshot, selection, drag_anchor, cursor);
                } else {
                    if (dragging_caption) {
                        a.move_caption(dx, dy);
                        a.caption_moved = true;
                    } else {
                        move_annotation(&a, dx, dy);
                    }
                    drag_anchor = cursor;
                }
                changed_annotation(before, &a, disp.scale_factor);
            }
            break;
        case Phase::grabbing_endpoint:
            if (picked_anno.has_value() && *picked_anno < annotations.items.size()) {
                editor::Annotation& a = annotations.items[*picked_anno];
                const editor::Damage before = editor::Damage::of(a, disp.scale_factor, false, canvas_area);
                if (grab_part == editor::GrabPart::bend) {
                    if (!edit_snapshot.has_value()) return;
                    const editor::Annotation& old = *edit_snapshot;
                    const Point bend{old.bend.x + cursor.x - drag_anchor.x, old.bend.y + cursor.y - drag_anchor.y};
                    const float dx = static_cast<float>(a.end.x - a.start.x);
                    const float dy = static_cast<float>(a.end.y - a.start.y);
                    const float cross = dx * static_cast<float>(bend.y) - dy * static_cast<float>(bend.x);
                    a.bend = (shift || std::fabs(cross) <= 3.0f * disp.scale_factor * std::sqrt(dx * dx + dy * dy))
                        ? Point{}
                        : bend;
                } else if (grab_part == editor::GrabPart::start_point) {
                    a.start = constrain_end_point(a.tool, a.end, cursor, shift);
                } else {
                    a.end = constrain_end_point(a.tool, a.start, cursor, shift);
                }
                changed_annotation(before, &a, disp.scale_factor);
            }
            break;
        case Phase::editing:
            if (sampling_color) {
                dirty_magnifier = true;
                return;
            }
            if (!rect_contains(hover.rect, event->x, event->y)) {
                set_hover(tb_layout.hover_at(event->x, event->y), false);
            }
            break;
        case Phase::idle:
            break;
    }
}

bool OverlaySession::over_bar(Point p) const noexcept {
    return rect_contains(tb_layout.prop_rect, p.x, p.y) || rect_contains(tb_layout.bar_rect, p.x, p.y);
}

std::optional<OverlaySession::Target> OverlaySession::annotation_target(Point p, bool text_only) const noexcept {
    if (annotations.items.empty()) return std::nullopt;
    const Display& disp = displays.displays[static_cast<size_t>(active_display)];
    const Rect area = rotation.bounds(selection, Rect{0, 0, disp.pixel_width, disp.pixel_height});
    const auto i_opt = annotations.pick(p.x, p.y, disp.scale_factor, area, text_only);
    if (!i_opt) return std::nullopt;
    const size_t i = *i_opt;
    if (active_tool == editor::ToolKind::text) {
        const editor::Annotation& a = annotations.items[i];
        if (a.tool == editor::ToolKind::text &&
            (alt_held || (typing_text && picked_anno.has_value() && i == *picked_anno && a.text_interior(p, disp.scale_factor)))) {
            Target t{};
            t.kind = Target::Kind::typing;
            t.index = i;
            return t;
        }
    }
    Target t{};
    t.kind = Target::Kind::item;
    t.index = i;
    return t;
}

bool OverlaySession::continuing_brush() const noexcept {
    if (!recent_brush.has_value() ||
        (active_tool != editor::ToolKind::pen && active_tool != editor::ToolKind::marker)) {
        return false;
    }
    if (!platform || !platform->now_ms) return false;
    return platform->now_ms(platform->context) < brush_until_ms;
}

OverlaySession::Target OverlaySession::canvas_target(Point p) const noexcept {
    const Display& disp = displays.displays[static_cast<size_t>(active_display)];
    const float scale = disp.scale_factor;
    const uint32_t radius = static_cast<uint32_t>(std::max<int32_t>(0, iroundf(7.0f * scale))) / 2u +
                            static_cast<uint32_t>(std::max<int32_t>(0, iroundf(3.0f * scale)));
    const Point local = rotation.map(selection, p, true);
    const bool inside = rect_contains(selection, local.x, local.y);

    // Resolve the gesture at press time. Alt can start a fresh stroke even
    // on a selected endpoint. With text it only places the caret.
    if (inside && alt_held) {
        if (active_tool != editor::ToolKind::none && active_tool != editor::ToolKind::text) {
            return Target{Target::Kind::draw};
        }
        if (auto hit = annotation_target(p, active_tool == editor::ToolKind::text)) return *hit;
    }
    if (picked_anno.has_value() && *picked_anno < annotations.items.size()) {
        const size_t idx = *picked_anno;
        const editor::Annotation& picked = annotations.items[idx];
        if (auto box = picked.handle_box(scale)) {
            const bool text = (picked.tool == editor::ToolKind::text);
            const auto h = selection::hit_handle(*box, p.x, p.y, text ? radius : picked.grab_radius(radius), text);
            if (h != selection::ResizeHandle::none) {
                if (!alt_held || !inside) {
                    Target t{};
                    t.kind = Target::Kind::box;
                    t.handle = h;
                    return t;
                }
                if (active_tool == editor::ToolKind::text) {
                    if (text) {
                        Target t{};
                        t.kind = Target::Kind::typing;
                        t.index = idx;
                        return t;
                    }
                    return Target{Target::Kind::draw};
                }
                Target t{};
                t.kind = Target::Kind::item;
                t.index = idx;
                return t;
            }
        }
        const auto part = picked.hit_endpoint(p.x, p.y, radius);
        if (part != editor::GrabPart::body) {
            if (!alt_held || !inside) {
                Target t{};
                t.kind = Target::Kind::endpoint;
                t.part = part;
                return t;
            }
            if (active_tool == editor::ToolKind::text) return Target{Target::Kind::draw};
            Target t{};
            t.kind = Target::Kind::item;
            t.index = idx;
            return t;
        }
    }

    if (alt_held && inside && active_tool == editor::ToolKind::text) return Target{Target::Kind::draw};
    if (alt_held && inside) {
        return (pin_edit && (!stitch_canvas.empty() || !platform || platform->pin_move_editor == nullptr))
            ? Target{Target::Kind::blank}
            : Target{Target::Kind::move};
    }
    if (!pin_edit) {
        const auto h = selection::hit_handle(selection, local.x, local.y, radius, false);
        if (h != selection::ResizeHandle::none) {
            Target t{};
            t.kind = Target::Kind::resize;
            t.handle = h;
            return t;
        }
        if (active_tool == editor::ToolKind::none) {
            const int64_t edge = std::max<int64_t>(0, iroundf(4.0f * scale));
            if (local.y >= selection.top && local.y < selection.bottom) {
                if (abs_diff(local.x, selection.left) <= edge) {
                    Target t{};
                    t.kind = Target::Kind::resize;
                    t.handle = selection::ResizeHandle::left;
                    return t;
                }
                if (abs_diff(local.x, selection.right) <= edge) {
                    Target t{};
                    t.kind = Target::Kind::resize;
                    t.handle = selection::ResizeHandle::right;
                    return t;
                }
            }
            if (local.x >= selection.left && local.x < selection.right) {
                if (abs_diff(local.y, selection.top) <= edge) {
                    Target t{};
                    t.kind = Target::Kind::resize;
                    t.handle = selection::ResizeHandle::top;
                    return t;
                }
                if (abs_diff(local.y, selection.bottom) <= edge) {
                    Target t{};
                    t.kind = Target::Kind::resize;
                    t.handle = selection::ResizeHandle::bottom;
                    return t;
                }
            }
        }
        if (!inside) {
            const Point label = rotation.map(badge_rect, p, true);
            if (rect_contains(badge_rect, label.x, label.y)) return Target{Target::Kind::badge};
        }
        if (cfg->rotate_selection && !inside) {
            const float dx = static_cast<float>(std::min(abs_diff(local.x, selection.left), abs_diff(local.x, selection.right)));
            const float dy = static_cast<float>(std::min(abs_diff(local.y, selection.top), abs_diff(local.y, selection.bottom)));
            if (active_tool == editor::ToolKind::none || dx * dx + dy * dy <= 484.0f * scale * scale) {
                return Target{Target::Kind::rotate};
            }
        }
    }

    if (!inside) return Target{Target::Kind::blank};
    if (continuing_brush()) return Target{Target::Kind::draw};
    if (auto hit = annotation_target(p, active_tool == editor::ToolKind::text)) return *hit;
    if (active_tool != editor::ToolKind::none) return Target{Target::Kind::draw};
    if (pin_edit && (!stitch_canvas.empty() || !platform || platform->pin_move_editor == nullptr)) {
        return Target{Target::Kind::blank};
    }
    return Target{Target::Kind::move};
}

Cursor OverlaySession::cursor_at(int32_t display, Point p) const noexcept {
    if (phase == Phase::idle || display < 0 || display >= displays.count) return SNIP_CURSOR_ARROW;
    if (intent == Intent::picker) return SNIP_CURSOR_PICKER;
    if (phase == Phase::choosing) return SNIP_CURSOR_CROSS;
    if (display != active_display) return SNIP_CURSOR_ARROW;
    if (sampling_color) return SNIP_CURSOR_PICKER;
    if (size_editor.has_value()) {
        for (size_t i = 0; i < 4; ++i) {
            if (rect_contains(size_editor->item(i), p.x, p.y)) return SNIP_CURSOR_TEXT;
        }
        return SNIP_CURSOR_ARROW;
    }
    if (bar_grab.has_value()) {
        return (hover.kind == ui::capture_bar::HoverKind::none) ? SNIP_CURSOR_MOVE : SNIP_CURSOR_ARROW;
    }
    if (sliding || popup.count > 0) return SNIP_CURSOR_ARROW;
    switch (phase) {
        case Phase::moving_select:
            return SNIP_CURSOR_MOVE;
        case Phase::grabbing_endpoint:
            return SNIP_CURSOR_ARROW;
        case Phase::moving_anno:
            return (resize_anno == selection::ResizeHandle::none) ? SNIP_CURSOR_MOVE : selection::resize_cursor(resize_anno, 0.0f);
        case Phase::resizing_select:
            return selection::resize_cursor(active_handle, rotation.radians);
        case Phase::rotating:
            return SNIP_CURSOR_ROTATE;
        case Phase::drawing_anno:
            return (active_tool == editor::ToolKind::marker) ? SNIP_CURSOR_MARKER : SNIP_CURSOR_CROSS;
        case Phase::editing:
            break;
        default:
            return SNIP_CURSOR_CROSS;
    }
    if (text_cursor.dragging) return SNIP_CURSOR_TEXT;
    if (over_bar(p)) {
        return (alt_held || tb_layout.background(p.x, p.y)) ? SNIP_CURSOR_MOVE : SNIP_CURSOR_ARROW;
    }
    const Target hit = canvas_target(p);
    switch (hit.kind) {
        case Target::Kind::move:
        case Target::Kind::item:
            return SNIP_CURSOR_MOVE;
        case Target::Kind::endpoint:
        case Target::Kind::badge:
            return SNIP_CURSOR_ARROW;
        case Target::Kind::box:
            return selection::resize_cursor(hit.handle, 0.0f);
        case Target::Kind::resize:
            return selection::resize_cursor(hit.handle, rotation.radians);
        case Target::Kind::rotate:
            return SNIP_CURSOR_ROTATE;
        case Target::Kind::typing:
            return SNIP_CURSOR_TEXT;
        case Target::Kind::blank:
            switch (active_tool) {
                case editor::ToolKind::none:
                case editor::ToolKind::marker:
                case editor::ToolKind::text:
                    return SNIP_CURSOR_ARROW;
                default:
                    return SNIP_CURSOR_CROSS;
            }
        case Target::Kind::draw:
            switch (active_tool) {
                case editor::ToolKind::text:   return SNIP_CURSOR_TEXT;
                case editor::ToolKind::marker: return SNIP_CURSOR_MARKER;
                default:                       return SNIP_CURSOR_CROSS;
            }
    }
    return SNIP_CURSOR_ARROW;
}

int32_t OverlaySession::marker_width() const noexcept {
    const float scale = displays.displays[static_cast<size_t>(active_display)].scale_factor;
    editor::Annotation marker{};
    marker.tool = editor::ToolKind::marker;
    marker.color_rgb = 0;
    marker.size_index = size_index;
    marker.custom_size = custom_sizes[static_cast<size_t>(editor::ToolKind::marker)];
    const editor::Annotation* stroke = live_anno.has_value() ? &(*live_anno) : &marker;
    return std::max<int32_t>(1, iroundf(stroke->effective_stroke_px(scale)));
}

std::optional<uint32_t> OverlaySession::choose_ink(uint32_t initial) {
    if (!platform || !platform->choose_color) return std::nullopt;
    const auto picked = picked_anno;
    const uint64_t session_id = stream.session;
    uint32_t color = initial;
    if (!platform->choose_color(platform->context, &color) ||
        phase != Phase::editing ||
        picked != picked_anno ||
        session_id != stream.session) {
        return std::nullopt;
    }
    return color;
}

void OverlaySession::activate_bar_item(ui::capture_bar::Hover hit) {
    switch (hit.kind) {
        case ui::capture_bar::HoverKind::button:
            if (accepts(hit.data.button_id)) trigger_toolbar_button(hit.data.button_id);
            break;
        case ui::capture_bar::HoverKind::size:
            apply_size_preset(hit.data.size_index);
            break;
        case ui::capture_bar::HoverKind::action:
            trigger_prop_action(hit.data.action_id);
            break;
        case ui::capture_bar::HoverKind::color:
            apply_color_swatch(hit.data.color_index);
            break;
        default:
            break;
    }
}

void OverlaySession::handle_pointer_down(const PointerEvent* event) {
    set_hover({}, false);
    if (event->button == SNIP_BUTTON_RIGHT) {
        if (phase == Phase::rotating) {
            rotation = rotation_before_drag;
            phase = Phase::editing;
            dirty_layers = true;
            return;
        }
        if (phase == Phase::editing && !sampling_color) {
            if (tb_layout.hit_prop_action(event->x, event->y) == ui::capture_bar::PropActionId::text_outline) {
                const uint32_t initial = picked_anno.has_value()
                    ? annotations.items[*picked_anno].stroke_color_rgb
                    : cfg->text_outline_color;
                const auto color = choose_ink(initial);
                if (!color) return;
                if (picked_anno.has_value()) {
                    const size_t idx = *picked_anno;
                    const editor::Annotation& old = annotations.items[idx];
                    if (old.stroke_color_rgb != *color || (old.text_style & editor::TEXT_OUTLINE) == 0) {
                        editor::Annotation* a = edit_layer(idx);
                        if (!a) return;
                        a->stroke_color_rgb = *color;
                        a->text_style |= editor::TEXT_OUTLINE;
                    }
                }
                cfg->text_outline_color = *color;
                text_style = current_prop_state().text_style | editor::TEXT_OUTLINE;
                if (cfg->remember_tools) cfg->text_style = text_style;
                dirty_toolbar = true;
                return;
            }
            if (auto slot = tb_layout.hit_color(event->x, event->y)) {
                const auto color = choose_ink(cfg->palette[*slot]);
                if (!color) return;
                cfg->palette[*slot] = *color;
                apply_color_swatch(*slot);
                return;
            }
        }
        unwind_or_cancel(true);
        return;
    }
    if (event->button == SNIP_BUTTON_MIDDLE) {
        if (!sampling_color && (!is_editing_text() || empty_caption()) &&
            accept_preview(true) && !rect_is_empty(selection)) {
            finish_pin();
        }
        return;
    }
    if (event->button != SNIP_BUTTON_LEFT) return;

    switch (phase) {
        case Phase::choosing:
            drag_anchor = cursor;
            phase = Phase::dragging_select;
            break;
        case Phase::editing: {
            if (sampling_color) {
                sample_color_into_swatch();
                return;
            }
            alt_drag = alt_held;
            if (over_bar(cursor)) {
                const ui::capture_bar::Hover hit = alt_drag ? ui::capture_bar::Hover{} : tb_layout.hover_at(event->x, event->y);
                if (hit.kind == ui::capture_bar::HoverKind::slider) {
                    if (!current_prop_state().slider_enabled()) return;
                    if (picked_anno.has_value() && !capture_edit_snapshot(*picked_anno)) return;
                    sliding = true;
                    move_slider(event->x);
                    return;
                }
                const Rect bar = tb_layout.bar_rect;
                drag_anchor = cursor;
                bar_grab = BarGrab{Point{event->x - bar.left, event->y - bar.top}, bar_position, false};
                if (hit.kind != ui::capture_bar::HoverKind::button || actions().enabled(hit.button())) {
                    set_hover(hit, false);
                }
                return;
            }

            resize_anno = selection::ResizeHandle::none;
            dragging_caption = false;
            discard_draft();
            // Ctrl can grab any annotation without switching tools.
            Target hit{};
            if (!alt_drag && (event->modifiers & MOD_CTRL) != 0) {
                if (!contains_cursor()) return;
                auto target = annotation_target(cursor, false);
                if (!target) return;
                hit = *target;
            } else {
                hit = canvas_target(cursor);
            }
            recent_brush = std::nullopt;
            switch (hit.kind) {
                case Target::Kind::badge:
                    open_size_editor();
                    return;
                case Target::Kind::typing: {
                    const size_t idx = hit.index;
                    if (!typing_text || !picked_anno.has_value() || *picked_anno != idx) {
                        begin_typing(idx);
                    } else {
                        place_text_cursor((event->modifiers & MOD_SHIFT) != 0);
                    }
                    text_cursor.dragging = true;
                    return;
                }
                case Target::Kind::rotate:
                    rotation_before_drag = rotation;
                    phase = Phase::rotating;
                    drag_anchor = cursor;
                    dirty_layers = true;
                    return;
                case Target::Kind::box:
                case Target::Kind::endpoint:
                    if (!picked_anno.has_value() || !capture_edit_snapshot(*picked_anno)) return;
                    if (hit.kind == Target::Kind::box) {
                        resize_anno = hit.handle;
                        drag_anchor = cursor;
                        phase = Phase::moving_anno;
                    } else {
                        drag_anchor = cursor;
                        grab_part = hit.part;
                        phase = Phase::grabbing_endpoint;
                    }
                    return;
                case Target::Kind::item: {
                    const size_t idx = hit.index;
                    if (!picked_anno.has_value() || *picked_anno != idx || active_tool != editor::ToolKind::text) {
                        typing_text = false;
                    }
                    picked_anno = idx;
                    const editor::Annotation& picked = annotations.items[idx];
                    dragging_caption = (picked.tool == editor::ToolKind::number) &&
                                       rect_contains(picked.caption_box(displays.displays[static_cast<size_t>(active_display)].scale_factor), cursor.x, cursor.y);
                    groups.remember(picked.tool, picked.line_style, picked.uniform_arrow);
                    match_swatch(picked.color_rgb);
                    drag_anchor = cursor;
                    if (capture_edit_snapshot(idx)) phase = Phase::moving_anno;
                    dirty_canvas = true;
                    dirty_toolbar = true;
                    dirty_layers = true;
                    return;
                }
                case Target::Kind::draw:
                    dirty_layers = true;
                    dirty_toolbar = true;
                    picked_anno = std::nullopt;
                    start_live_annotation();
                    return;
                case Target::Kind::blank:
                case Target::Kind::move:
                case Target::Kind::resize:
                    break;
            }
            if (picked_anno.has_value()) {
                picked_anno = std::nullopt;
                dirty_canvas = true;
                dirty_toolbar = true;
                dirty_layers = true;
            }
            if (hit.kind == Target::Kind::blank) return;
            drag_anchor = cursor;
            selection_before_drag = selection;
            if (hit.kind == Target::Kind::resize) {
                active_handle = hit.handle;
                phase = Phase::resizing_select;
                dirty_layers = true;
                dirty_magnifier = true;
                dirty_badge = true;
            } else {
                if (pin_edit) pin_before_drag = pin_offset;
                phase = Phase::moving_select;
            }
            break;
        }
        default:
            break;
    }
}

void OverlaySession::handle_pointer_up(const PointerEvent* event) {
    if (event->button != SNIP_BUTTON_LEFT) return;

    // The final move may have been coalesced by the native message queue.
    if (phase != Phase::editing && phase != Phase::choosing &&
        (event->x != original_cursor.x || event->y != original_cursor.y)) {
        handle_pointer_move(event);
    }
    finish_drag(true);
}

void OverlaySession::finish_drag(bool released) {
    switch (phase) {
        case Phase::dragging_select: {
            const bool moved = abs_diff(cursor.x, drag_anchor.x) > 3 || abs_diff(cursor.y, drag_anchor.y) > 3;
            if (released && !moved) selection = snap_at(drag_anchor);
            if (!released || !selectable(selection)) {
                leave_desktop();
                phase = Phase::choosing;
                selection = {};
                snap_count = 0;
                snap_manual = false;
                if (released) {
                    if (platform->snap_query_async) {
                        platform->snap_query_async(platform->context, active_display, cursor, snap_trampoline, this);
                    }
                } else {
                    dirty_badge = true;
                }
                dirty_layers = true;
            } else {
                // A drag can visit another display and finish back on the first.
                if (view) {
                    if (auto i = desktop::containing(&view->list, output_rect())) {
                        const Rect b = view->screen(*i);
                        selection = desktop::move(selection, -b.left, -b.top);
                        leave_desktop();
                        active_display = *i;
                    }
                }
                accept_selection(false);
            }
            break;
        }
        case Phase::moving_select:
        case Phase::resizing_select:
        case Phase::rotating:
            // Opposite handles can coincide for a frame while crossing.
            // Never leave the editor without a usable selection on release.
            if (phase == Phase::resizing_select && !selectable(selection)) selection = selection_before_drag;
            phase = Phase::editing;
            emit(events::Kind::selection, 0);
            dirty_layers = true;
            dirty_badge = true;
            break;
        case Phase::drawing_anno:
            phase = Phase::editing;
            damage = std::nullopt;
            dirty_layers = true;
            dirty_canvas = true;
            dirty_toolbar = true;
            if (live_anno.has_value()) {
                const editor::Annotation& anno = *live_anno;
                // Ignore a click before it creates a handle or clears redo.
                // A single brush point is still a valid mark.
                const bool brush = (anno.tool == editor::ToolKind::pen || anno.tool == editor::ToolKind::marker);
                if (!brush) {
                    const int64_t dx = abs_diff(anno.end.x, anno.start.x);
                    const int64_t dy = abs_diff(anno.end.y, anno.start.y);
                    const bool segment = editor::is_segment(anno.tool);
                    if (segment ? (dx + dy < 3) : (std::min(dx, dy) < 2)) {
                        clear_live_anno();
                        return;
                    }
                }
                try {
                    annotations.push(std::move(*live_anno));
                } catch (...) {
                    clear_live_anno();
                    return;
                }
                live_anno = std::nullopt;
                const size_t idx = annotations.items.size() - 1;
                if (brush) {
                    recent_brush = idx;
                    if (platform->now_ms) brush_until_ms = platform->now_ms(platform->context) + 1000.0;
                } else {
                    picked_anno = idx;
                }
            }
            break;
        case Phase::moving_anno:
        case Phase::grabbing_endpoint: {
            phase = Phase::editing;
            dirty_toolbar = true;
            if (!edit_snapshot.has_value()) return;
            if (!picked_anno.has_value() || *picked_anno >= annotations.items.size()) {
                clear_edit_snapshot();
                return;
            }
            const size_t idx = *picked_anno;
            const editor::Annotation& before = *edit_snapshot;
            editor::Annotation& a = annotations.items[idx];
            if (typing_text) dirty_canvas = true;
            if (point_equals(before.bend, a.bend) &&
                before.custom_size == a.custom_size &&
                point_equals(before.start, a.start) &&
                point_equals(before.end, a.end) &&
                opt_point_equals(before.lens_at, a.lens_at) &&
                opt_point_equals(before.number_at, a.number_at)) {
                const bool prev_caption_moved = before.caption_moved;
                clear_edit_snapshot();
                a.caption_moved = prev_caption_moved;
                if (released && !alt_drag && resize_anno == selection::ResizeHandle::none &&
                    a.has_text() && (active_tool == a.tool || dragging_caption)) {
                    begin_typing(idx);
                }
            } else {
                commit_edit_snapshot();
            }
            break;
        }
        default:
            break;
    }
}

bool OverlaySession::contains_cursor() const noexcept {
    const Point p = rotation.map(selection, cursor, true);
    return rect_contains(selection, p.x, p.y);
}

void OverlaySession::move_annotation(editor::Annotation* a, int32_t dx, int32_t dy) const noexcept {
    a->translate(dx, dy);
    place_caption(a);
}

void OverlaySession::end_number(bool accept) {
    if (!number_editor.has_value()) return;
    const NumberEditor edit = *number_editor;
    number_editor = std::nullopt;
    if (!picked_anno.has_value()) return;
    const size_t idx = *picked_anno;
    editor::Annotation& a = annotations.items[idx];
    const uint32_t value = a.number_value;
    a.number_value = edit.original;
    place_caption(&a);
    dirty_canvas = true;
    if (!accept || value == edit.original || !capture_edit_snapshot(idx)) return;
    a.number_value = value;
    place_caption(&a);
    commit_edit_snapshot();
    dirty_toolbar = true;
}

void OverlaySession::handle_double_click() {
    if (phase != Phase::editing || over_bar(cursor) || !contains_cursor()) return;
    const Target hit = canvas_target(cursor);
    switch (hit.kind) {
        case Target::Kind::item: {
            const size_t idx = hit.index;
            const editor::Annotation& a = annotations.items[idx];
            const float scale = displays.displays[static_cast<size_t>(active_display)].scale_factor;
            if (a.tool == editor::ToolKind::number &&
                rect_contains(rect_inflate(a.number_box(scale), 2), cursor.x, cursor.y)) {
                picked_anno = idx;
                typing_text = false;
                match_swatch(a.color_rgb);
                number_editor = NumberEditor{a.number_value, true};
                dirty_canvas = true;
                dirty_toolbar = true;
            } else if (a.has_text()) {
                begin_typing(idx);
            } else if (!is_editing_text() || empty_caption()) {
                finish_pin();
            }
            break;
        }
        case Target::Kind::blank:
        case Target::Kind::draw:
        case Target::Kind::move:
            if (!is_editing_text() || empty_caption()) finish_pin();
            break;
        default:
            break;
    }
}

void OverlaySession::handle_wheel(const PointerEvent* event) {
    if (phase == Phase::choosing && snap_count > 1) {
        snap_manual = true;
        if (event->wheel_delta_y > 0.0f) {
            snap_index = std::min(snap_index + 1, snap_count - 1);
        } else if (event->wheel_delta_y < 0.0f && snap_index > 0) {
            snap_index -= 1;
        }
        selection = snap_rects[snap_index];
        dirty_layers = true;
        dirty_badge = true;
    } else if (phase == Phase::editing) {
        const int32_t step = (event->wheel_delta_y > 0.0f) ? 1 : ((event->wheel_delta_y < 0.0f) ? -1 : 0);
        if (step == 0) return;
        step_size(step);
    }
}

bool OverlaySession::scale_text(editor::Annotation* a, int32_t dx, int32_t dy) {
    if (!edit_snapshot.has_value()) return false;
    const editor::Annotation& old = *edit_snapshot;
    const bool left = (resize_anno == selection::ResizeHandle::top_left || resize_anno == selection::ResizeHandle::bottom_left);
    const bool top = (resize_anno == selection::ResizeHandle::top_left || resize_anno == selection::ResizeHandle::top_right);
    const float w = static_cast<float>(old.end.x - old.start.x);
    const float h = static_cast<float>(old.end.y - old.start.y);
    const float x = static_cast<float>(left ? -dx : dx);
    const float y = static_cast<float>(top ? -dy : dy);
    const float size = old.effective_stroke_px(1.0f);
    const auto range = current_prop_state().size_range();
    const float denom = w * w + h * h;
    if (denom <= 0.0f) return false;
    const float next = std::round(size * (1.0f + (x * w + y * h) / denom));
    const int32_t custom = (next == size) ? old.custom_size : std::clamp(static_cast<int32_t>(next), range[0], range[1]);
    if (a->custom_size == custom) return false;
    a->custom_size = custom;
    a->start = old.start;
    measure_text(a);
    if (left || top) {
        a->translate(left ? (old.end.x - a->end.x) : 0, top ? (old.end.y - a->end.y) : 0);
    }
    dirty_toolbar = true;
    return true;
}

void OverlaySession::step_size(int32_t step) {
    const auto state = current_prop_state();
    if (state.tool == editor::ToolKind::none || state.tool == editor::ToolKind::spot) return;
    adjust_size(state, state.size_value() + step * (state.tool == editor::ToolKind::lens ? 100 : 1));
}

void OverlaySession::adjust_size(const ui::capture_bar::PropBarState& state, int32_t value) {
    const auto limits = state.size_range();
    const int32_t size = std::clamp(value, limits[0], limits[1]);
    if (size == state.size_value()) return;
    if (picked_anno.has_value() && !capture_edit_snapshot(*picked_anno)) return;
    set_size(state.tool, size);
    if (tooltip_visible && hover.kind == ui::capture_bar::HoverKind::slider) dirty_tooltip = true;
    commit_edit_snapshot();
}

void OverlaySession::set_size(editor::ToolKind tool, int32_t size) {
    if (tool == editor::ToolKind::lens) lens_zoom_milli = size;
    else custom_sizes[static_cast<size_t>(tool)] = size;
    if (picked_anno.has_value()) {
        editor::Annotation& a = annotations.items[*picked_anno];
        if (a.tool == editor::ToolKind::lens) a.lens_zoom_milli = size;
        else a.custom_size = size;
        measure_text(&a);
        dirty_canvas = true;
    }
    dirty_toolbar = true;
}

void OverlaySession::move_slider(int32_t x) {
    const auto state = current_prop_state();
    const auto range = state.size_range();
    const auto track = ui::capture_bar::slider_track(tb_layout.slider, state.tool == editor::ToolKind::lens);
    const int32_t distance = std::max<int32_t>(1, track[1] - track[0]);
    const int32_t offset = std::clamp(x - track[0], 0, distance);
    const int64_t val = static_cast<int64_t>(range[0]) +
                        (static_cast<int64_t>(offset) * (range[1] - range[0]) + (distance / 2)) / distance;
    set_size(state.tool, static_cast<int32_t>(val));
}

void OverlaySession::end_slider() {
    sliding = false;
    commit_edit_snapshot();
    dirty_toolbar = true;
}

void OverlaySession::step_popup(bool next) noexcept {
    const uint16_t i = popup.hover.value_or(popup.selected);
    popup.hover = next ? static_cast<uint16_t>((i + 1) % popup.count)
                       : static_cast<uint16_t>(i == 0 ? popup.count - 1 : i - 1);
    popup.reveal(*popup.hover);
}

void OverlaySession::discard_draft() noexcept {
    if (!annotations.discard_empty(picked_anno)) return;
    picked_anno = std::nullopt;
    typing_text = false;
    dirty_canvas = true;
    dirty_toolbar = true;
}

void OverlaySession::select_tool(editor::ToolKind tool) noexcept {
    recent_brush = std::nullopt;
    discard_draft();
    if (tool != editor::ToolKind::none) remember(tool);
    if (picked_anno.has_value()) dirty_canvas = true;
    active_tool = tool;
    emit(events::Kind::tool, static_cast<uint32_t>(tool));
    picked_anno = std::nullopt;
    typing_text = false;
    dirty_toolbar = true;
    dirty_layers = true;
}

void OverlaySession::remember(editor::ToolKind tool) noexcept {
    groups.remember(tool, line_style, cfg->uniform_arrow);
    if (cfg->remember_tools) {
        cfg->shape_tool = static_cast<uint8_t>(groups.shape);
        cfg->brush_tool = static_cast<uint8_t>(groups.brush);
        cfg->stroke_choice = groups.stroke;
    }
}

void OverlaySession::choose_popup(uint16_t row) {
    if (!popup.families.empty()) {
        if (row == popup.selected) return;
        const char* fam = (row == 0) ? nullptr : popup.families[row];
        if (picked_anno.has_value()) {
            editor::Annotation* a = edit_layer(*picked_anno);
            if (!a) return;
            a->family = fam;
            measure_text(a);
        }
        family = fam;
        dirty_toolbar = true;
        return;
    }
    const uint8_t index = static_cast<uint8_t>(row);
    const auto command = popup.commands[index];
    if (command != ui::capture_bar::ToolbarButtonId::none) {
        popup = {};
        trigger_toolbar_button(command);
        return;
    }
    const auto state = current_prop_state();
    const bool opacity = popup.opacity;
    const editor::ToolKind tool = opacity ? state.tool : state.variant_tool(index);
    if (opacity) marker_alpha = static_cast<uint8_t>(((static_cast<uint16_t>(index) + 1u) * 255u + 5u) / 10u);
    if (editor::is_segment(tool)) {
        line_style = static_cast<editor::LineStyle>(index % 3);
        if (tool == editor::ToolKind::arrow) cfg->uniform_arrow = (index >= 6);
    }
    const auto target = picked_anno.has_value() ? picked_anno : recent_brush;
    if (target.has_value() && *target < annotations.items.size()) {
        const size_t idx = *target;
        editor::Annotation& a = annotations.items[idx];
        const bool is_brush_pair = (a.tool == editor::ToolKind::pen || a.tool == editor::ToolKind::marker) &&
                                   (tool == editor::ToolKind::pen || tool == editor::ToolKind::marker);
        if ((picked_anno.has_value() || is_brush_pair) &&
            (a.tool != tool || (opacity && a.alpha != marker_alpha) ||
             (state.variant() != index && state.variant_count() == 9))) {
            if (!edit_layer(idx)) return;
            editor::Annotation& edited = annotations.items[idx];
            edited.tool = tool;
            edited.line_style = line_style;
            edited.uniform_arrow = cfg->uniform_arrow;
            edited.alpha = (tool == editor::ToolKind::marker) ? marker_alpha : 255u;
        }
    }
    active_tool = tool;
    emit(events::Kind::tool, static_cast<uint32_t>(tool));
    remember(tool);
    dirty_toolbar = true;
    dirty_layers = true;
}

editor::Annotation* OverlaySession::edit_layer(size_t idx) {
    if (idx >= annotations.items.size()) return nullptr;
    try {
        editor::Annotation before = annotations.items[idx].clone();
        if (annotations.can_redo() || !annotations.can_undo()) dirty_toolbar = true;
        annotations.record_edit(idx, std::move(before));
        dirty_canvas = true;
        return &annotations.items[idx];
    } catch (...) {
        return nullptr;
    }
}

void OverlaySession::apply_size_preset(uint8_t sz) {
    const auto state = current_prop_state();
    custom_sizes[static_cast<size_t>(state.tool)] = 0;
    size_index = sz;
    dirty_toolbar = true;
    if (picked_anno.has_value()) {
        if (state.size_index == sz && state.custom_size == 0) return;
        editor::Annotation* a = edit_layer(*picked_anno);
        if (!a) return;
        a->size_index = sz;
        a->custom_size = 0;
        measure_text(a);
    }
}

void OverlaySession::match_swatch(uint32_t color) noexcept {
    if (cfg->palette[color_index] == color) return;
    for (size_t i = 0; i < PALETTE_SIZE; ++i) {
        if (cfg->palette[i] == color) {
            color_index = static_cast<uint8_t>(i);
            return;
        }
    }
}

void OverlaySession::apply_color_swatch(uint8_t col_idx) {
    color_index = col_idx;
    dirty_toolbar = true;
    if (picked_anno.has_value()) {
        const uint32_t rgb = cfg->palette[col_idx];
        if (annotations.items[*picked_anno].color_rgb == rgb) return;
        editor::Annotation* a = edit_layer(*picked_anno);
        if (!a) return;
        a->color_rgb = rgb;
    }
}

void OverlaySession::add_family(void* ctx, const char* name) noexcept {
    if (!ctx || !name) return;
    OverlaySession* self = static_cast<OverlaySession*>(ctx);
    const std::string_view str(name);
    if (str.empty() || self->family_ptrs.size() == std::numeric_limits<uint16_t>::max()) return;
    size_t at = std::min<size_t>(1, self->family_ptrs.size());
    size_t end = self->family_ptrs.size();
    while (at < end) {
        const size_t mid = (at + end) / 2;
        const int cmp = ascii_icmp(str, std::string_view(self->family_ptrs[mid]));
        if (cmp < 0) end = mid;
        else if (cmp == 0) return;
        else at = mid + 1;
    }
    try {
        auto copy = std::make_unique<char[]>(str.size() + 1);
        std::memcpy(copy.get(), str.data(), str.size());
        copy[str.size()] = '\0';
        const char* raw = copy.get();
        self->family_storage.insert(self->family_storage.begin() + static_cast<std::ptrdiff_t>(at), std::move(copy));
        self->family_ptrs.insert(self->family_ptrs.begin() + static_cast<std::ptrdiff_t>(at), raw);
    } catch (...) {
        // Ignore OOM during font enumeration
    }
}

void OverlaySession::font_popup() {
    if (!platform || !platform->list_fonts) return;
    if (family_ptrs.empty()) {
        add_family(this, i18n::native(cfg->active_language(), "System default"));
        if (family_ptrs.empty()) return;
        platform->list_fonts(add_family, this);
    }
    const char* current = current_prop_state().family;
    ui::capture_bar::Popup menu{};
    menu.families = std::span<const char* const>(family_ptrs.data(), family_ptrs.size());
    menu.count = static_cast<uint16_t>(family_ptrs.size());
    for (size_t i = 0; i < family_ptrs.size(); ++i) {
        if (family_ptrs[i] == current) menu.selected = static_cast<uint16_t>(i);
    }
    const auto& bar = tb_layout;
    popup = bar.place_popup(
        control_bounds(),
        selection,
        bar.action_rect(ui::capture_bar::PropActionId::select_font).left,
        bar.button * 10,
        menu);
    dirty_popup = true;
}

void OverlaySession::trigger_prop_action(ui::capture_bar::PropActionId act) {
    using ui::capture_bar::PropActionId;
    const auto state = current_prop_state();
    if (state.disabled(act)) return;
    emit(events::Kind::property, static_cast<uint32_t>(act));
    dirty_toolbar = true;
    switch (act) {
        case PropActionId::select_font:
            font_popup();
            return;
        case PropActionId::caption_tail:
            caption_tail = !state.caption_tail;
            break;
        case PropActionId::caption_frame:
            if (state.tool == editor::ToolKind::number) caption_frame = !state.caption_frame;
            else text_background = !state.caption_frame;
            break;
        case PropActionId::variants:
        case PropActionId::opacity:
            popup = tb_layout.popup(control_bounds(), selection, state, act == PropActionId::opacity);
            dirty_popup = true;
            return;
        case PropActionId::bring_front:
        case PropActionId::send_back:
            if (picked_anno.has_value()) {
                try {
                    picked_anno = annotations.reorder(*picked_anno, act == PropActionId::bring_front);
                } catch (...) {
                    return;
                }
                dirty_canvas = true;
            }
            return;
        case PropActionId::color_sampler:
            sampling_color = !sampling_color;
            dirty_layers = true;
            dirty_magnifier = true;
            return;
        case PropActionId::text_bold:
        case PropActionId::text_italic:
        case PropActionId::text_shadow:
        case PropActionId::text_outline: {
            const uint8_t flag = (act == PropActionId::text_bold) ? editor::TEXT_BOLD
                               : (act == PropActionId::text_italic) ? editor::TEXT_ITALIC
                               : (act == PropActionId::text_outline) ? editor::TEXT_OUTLINE
                               : editor::TEXT_SHADOW;
            text_style = state.text_style ^ flag;
            if (cfg->remember_tools) cfg->text_style = text_style;
            break;
        }
        case PropActionId::outline:
        case PropActionId::solid:
        case PropActionId::bordered: {
            const bool bordered = (state.fill_style == editor::FillStyle::bordered);
            const editor::Annotation* picked = picked_anno.has_value() ? &annotations.items[*picked_anno] : nullptr;
            if (act == PropActionId::bordered) {
                const uint32_t initial = picked
                    ? (bordered ? picked->stroke_color_rgb : picked->color_rgb)
                    : (bordered ? stroke_color : cfg->palette[color_index]);
                if (!platform || platform->choose_color == nullptr) {
                    stroke_color = initial;
                } else {
                    auto chosen = choose_ink(initial);
                    if (!chosen) return;
                    stroke_color = *chosen;
                }
            }
            fill_style = (act == PropActionId::outline) ? editor::FillStyle::outline
                       : (act == PropActionId::solid) ? editor::FillStyle::solid
                       : editor::FillStyle::bordered;
            if (picked_anno.has_value()) {
                if (fill_style == state.fill_style &&
                    (!bordered || stroke_color == annotations.items[*picked_anno].stroke_color_rgb)) {
                    return;
                }
            }
            break;
        }
        case PropActionId::random_mosaic:
            random_mosaic = !state.random_mosaic;
            break;
        case PropActionId::none:
            return;
    }

    if (picked_anno.has_value()) {
        editor::Annotation* a = edit_layer(*picked_anno);
        if (!a) return;
        switch (act) {
            case PropActionId::caption_frame:
                a->caption_frame = !state.caption_frame;
                break;
            case PropActionId::caption_tail:
                a->caption_tail = caption_tail;
                break;
            case PropActionId::outline:
            case PropActionId::solid:
            case PropActionId::bordered:
                a->fill_style = fill_style;
                if (fill_style == editor::FillStyle::bordered) a->stroke_color_rgb = stroke_color;
                break;
            case PropActionId::text_bold:
            case PropActionId::text_italic:
            case PropActionId::text_shadow:
            case PropActionId::text_outline:
                a->text_style = text_style;
                measure_text(a);
                break;
            case PropActionId::random_mosaic:
                mosaic_seed_counter += 1;
                a->mosaic_seed = random_mosaic ? std::max<uint32_t>(mosaic_seed_counter, 1u) : 0u;
                break;
            default:
                break;
        }
    }
}

void OverlaySession::sample_color_into_swatch() {
    const auto px = cursor_color();
    if (!px) return;
    sampling_color = false;
    cfg->palette[color_index] = (*px) & 0x00ffffffu;
    apply_color_swatch(color_index);
    dirty_layers = true;
}

void OverlaySession::place_text_cursor(bool extend) noexcept {
    const editor::Annotation& a = annotations.items[*picked_anno];
    const float scale = displays.displays[static_cast<size_t>(active_display)].scale_factor;
    text_cursor.move(editor::TextCursor::hit(a, platform, scale, cursor.x, cursor.y), extend);
    dirty_canvas = true;
}

std::optional<Rect> OverlaySession::text_caret(int32_t display) const noexcept {
    if (display != active_display || phase != Phase::editing || size_editor.has_value() ||
        bar_grab.has_value() || popup.count != 0 || sampling_color || !is_editing_text()) {
        return std::nullopt;
    }
    return caret_rect(*picked_anno);
}

Rect OverlaySession::caret_rect(size_t idx) const noexcept {
    const editor::Annotation& a = annotations.items[idx];
    const float scale = displays.displays[static_cast<size_t>(active_display)].scale_factor;
    const int32_t x = a.text_x(platform, scale, text_cursor.offset);
    const int32_t y = a.line_y(scale, text_cursor.offset);
    return Rect{x, y, x + 2, y + a.row_height(scale)};
}

void OverlaySession::begin_typing(size_t idx) noexcept {
    picked_anno = idx;
    typing_text = true;
    active_tool = annotations.items[idx].tool;
    match_swatch(annotations.items[idx].color_rgb);
    text_cursor = {};
    place_text_cursor(false);
    dirty_toolbar = true;
    dirty_layers = true;
}

void OverlaySession::start_live_annotation() {
    clear_live_anno();
    uint32_t seed = 0;
    if (active_tool == editor::ToolKind::mosaic && random_mosaic) {
        mosaic_seed_counter += 1;
        if (mosaic_seed_counter == 0) mosaic_seed_counter = 1;
        seed = mosaic_seed_counter;
    }

    editor::Annotation anno{};
    anno.tool = active_tool;
    anno.color_rgb = cfg->palette[color_index];
    anno.stroke_color_rgb = (active_tool == editor::ToolKind::text) ? cfg->text_outline_color : stroke_color;
    anno.custom_size = custom_sizes[static_cast<size_t>(active_tool)];
    anno.size_index = size_index;
    anno.alpha = (active_tool == editor::ToolKind::marker) ? marker_alpha : 255u;
    anno.fill_style = fill_style;
    anno.line_style = line_style;
    anno.uniform_arrow = cfg->uniform_arrow;
    anno.text_style = (active_tool == editor::ToolKind::number) ? editor::TEXT_SHADOW : text_style;
    anno.caption_frame = (active_tool == editor::ToolKind::number) ? caption_frame : text_background;
    anno.caption_tail = caption_tail;
    anno.family = family;
    anno.lens_zoom_milli = lens_zoom_milli;
    anno.mosaic_seed = seed;
    anno.start = cursor;
    anno.end = cursor;

    if (active_tool == editor::ToolKind::number) {
        anno.number_at = cursor;
        anno.number_value = annotations.next_number;
        measure_text(&anno);
        try {
            annotations.push(std::move(anno));
        } catch (...) {
            return;
        }
        begin_typing(annotations.items.size() - 1);
        dirty_canvas = true;
        return;
    }

    if (active_tool == editor::ToolKind::text) {
        // Anchor the line at the center of the I-beam.
        const float scale = displays.displays[static_cast<size_t>(active_display)].scale_factor;
        const int32_t half = iroundf(anno.effective_stroke_px(scale) * 0.625f);
        anno.start.y -= half;
        anno.end = anno.start;
        measure_text(&anno);
        try {
            annotations.begin_text(std::move(anno));
        } catch (...) {
            return;
        }
        begin_typing(annotations.items.size() - 1);
        return;
    }

    if (active_tool == editor::ToolKind::pen || active_tool == editor::ToolKind::marker) {
        anno.append_point(cursor);
    }

    live_anno = std::move(anno);
    phase = Phase::drawing_anno;
    dirty_canvas = true;
}

void OverlaySession::trigger_toolbar_button(ui::capture_bar::ToolbarButtonId btn) {
    using ui::capture_bar::ToolbarButtonId;
    if (phase != Phase::editing || sliding || number_editor.has_value()) return;
    set_hover({}, false);
    recent_brush = std::nullopt;
    if (auto tool = ui::capture_bar::button_to_tool(btn)) {
        select_tool(active_tool == *tool ? editor::ToolKind::none : *tool);
        return;
    }
    switch (btn) {
        case ToolbarButtonId::action_undo:
        case ToolbarButtonId::action_redo: {
            if (btn == ToolbarButtonId::action_undo && !annotations.can_undo()) return;
            if (btn == ToolbarButtonId::action_redo && !annotations.can_redo()) return;
            discard_draft();
            const bool changed = (btn == ToolbarButtonId::action_undo) ? annotations.undo() : annotations.redo();
            if (changed) {
                picked_anno = std::nullopt;
                typing_text = false;
                dirty_canvas = true;
                dirty_toolbar = true;
                dirty_layers = true;
            }
            break;
        }
        case ToolbarButtonId::action_pin:
            finish_pin();
            break;
        case ToolbarButtonId::action_save:
            finish_save();
            break;
        case ToolbarButtonId::action_ocr:
            run_selection(Intent::ocr_show);
            break;
        case ToolbarButtonId::action_ocr_copy:
            run_selection(Intent::ocr_copy);
            break;
        case ToolbarButtonId::action_rec:
            run_selection(Intent::record);
            break;
        case ToolbarButtonId::action_long:
            run_selection(Intent::long_shot);
            break;
        case ToolbarButtonId::action_close:
            leave(SNIP_EXIT_CLOSE);
            break;
        case ToolbarButtonId::action_ok:
            confirm_image();
            break;
        default:
            break;
    }
}

void OverlaySession::nudge_active(int32_t dx, int32_t dy, bool ctrl, bool shift) {
    if (phase == Phase::choosing || phase == Phase::dragging_select) {
        if (platform && platform->nudge_cursor) {
            platform->nudge_cursor(platform->context, active_display, dx, dy);
        }
        return;
    }
    if (phase != Phase::editing) return;
    if (picked_anno.has_value()) {
        editor::Annotation* a = edit_layer(*picked_anno);
        if (!a) return;
        move_annotation(a, dx, dy);
        return;
    }
    if (pin_edit) return;
    const Display& disp = displays.displays[static_cast<size_t>(active_display)];
    Rect r = selection;
    if (ctrl) {
        if ((dx < 0) != shift) r.left += dx;
        else r.right += dx;
        if ((dy < 0) != shift) r.top += dy;
        else r.bottom += dy;
        if (rect_is_empty(r)) return;
        if (rotation.radians == 0.0f) {
            r = rect_intersect(r, Rect{0, 0, disp.pixel_width, disp.pixel_height});
        } else {
            if (rect_width(r) > disp.pixel_width || rect_height(r) > disp.pixel_height) return;
            // Each step moves the center half a pixel in the local axes.
            // Carry the subpixel part through repeats to avoid drift.
            const auto rot = rotation;
            const float x = static_cast<float>(dx);
            const float y = static_cast<float>(dy);
            resize_fraction[0] += ((rot.c - 1.0f) * x - rot.s * y) * 0.5f;
            resize_fraction[1] += (rot.s * x + (rot.c - 1.0f) * y) * 0.5f;
            const float sx = std::floor(resize_fraction[0] + 0.5f);
            const float sy = std::floor(resize_fraction[1] + 0.5f);
            resize_fraction[0] -= sx;
            resize_fraction[1] -= sy;
            const int32_t sxi = static_cast<int32_t>(sx);
            const int32_t syi = static_cast<int32_t>(sy);
            r.left += sxi;
            r.right += sxi;
            r.top += syi;
            r.bottom += syi;
        }
    }
    const int32_t w = rect_width(r);
    const int32_t h = rect_height(r);
    const int32_t nx = std::clamp(r.left + (ctrl ? 0 : dx), 0, disp.pixel_width - w);
    const int32_t ny = std::clamp(r.top + (ctrl ? 0 : dy), 0, disp.pixel_height - h);
    const Rect next{nx, ny, nx + w, ny + h};
    if (rect_equals(next, selection) || rect_is_empty(next)) return;
    selection = next;
    emit(events::Kind::selection, 0);
    dirty_badge = true;
    dirty_layers = true;
}

Display* OverlaySession::ensure_cpu_pixels() noexcept {
    Display* disp = &displays.displays[static_cast<size_t>(active_display)];
    if (view) return view->ensure_background(disp) ? disp : nullptr;
    if (disp->pixels_bgra == nullptr) {
        if (platform && platform->capture_map_cpu) {
            (void)platform->capture_map_cpu(platform->context, active_display, disp);
        }
    }
    if (disp->pixel_width <= 0 || disp->pixel_height <= 0 || disp->stride_pixels < disp->pixel_width) return nullptr;
    return disp->pixels_bgra != nullptr ? disp : nullptr;
}

image::Scene OverlaySession::scene() const noexcept {
    image::Scene sc{};
    sc.platform = platform;
    sc.annotations = &annotations;
    sc.selection = selection;
    sc.rotation = rotation;
    sc.view = view.get();
    return sc;
}

std::optional<image::Image> OverlaySession::build_output_image() {
    if (pin_edit && displays.pin_pixels != nullptr) {
        return scene().pin(displays.pin_pixels, displays.pin_size, displays.displays[0].scale_factor, std::nullopt);
    }
    return compose(false, std::nullopt);
}

bool OverlaySession::pin_marks(std::span<uint32_t> marks) {
    if (displays.pin_pixels != nullptr) {
        return scene().pin(displays.pin_pixels, displays.pin_size, displays.displays[0].scale_factor, marks).has_value();
    }
    return compose(true, marks).has_value();
}

Size OverlaySession::badge_size() const noexcept {
    if (pin_edit && displays.pin_pixels != nullptr) return displays.pin_size;
    return Size{rect_width(selection), rect_height(selection)};
}

std::optional<image::Image> OverlaySession::compose(bool transparent, std::optional<std::span<uint32_t>> target) {
    if (!transparent) output_serial += 1;
    const image::Scene sc = scene();
#if defined(__APPLE__)
    if (!transparent && view && source_range() != desktop::SourceRange::sdr) {
        const Display* disp = &displays.displays[static_cast<size_t>(active_display)];
        if (auto result = sc.read_region(-1, disp, target)) return result;
    }
#endif
    if (view || transparent) {
        const Display* source = annotations.needs_background(nullptr)
            ? ensure_cpu_pixels()
            : &displays.displays[static_cast<size_t>(active_display)];
        if (!source) return std::nullopt;
        return sc.render(source, transparent, target);
    }
    if (!transparent && !pin_edit) {
        const Display* disp = &displays.displays[static_cast<size_t>(active_display)];
#if defined(__APPLE__)
        const bool can_read = true;
#else
        const bool can_read = !disp->is_hdr || disp->hdr_rgba16f != nullptr;
#endif
        if (can_read) {
            if (auto result = sc.read_region(active_display, disp, target)) return result;
        }
    }
    const Display* cpu_disp = ensure_cpu_pixels();
    if (!cpu_disp) return std::nullopt;
    return sc.render(cpu_disp, transparent, target);
}

void OverlaySession::confirm_image() {
    if (pin_edit && stitch_canvas.empty()) finish_pin();
    else finish_copy(CopyMode::interactive);
}

void OverlaySession::finish_copy(CopyMode mode) {
    const bool scrolling = !stitch_canvas.empty() && scroll_reply.has_value();
    if (!scrolling && sink == nullptr) {
        (void)output(Destination::clipboard);
        return;
    }
    const uint64_t session_id = stream.session;
    auto img = build_output_image();
    if (!img) return;
    if (scrolling) {
        if (!send_scroll(img->pixels(), img->width, img->height)) return;
    } else {
        const int32_t idx = active_display;
        const Display* disp = &displays.displays[static_cast<size_t>(idx)];
        std::optional<std::vector<uint8_t>> png;
        if (sink_wants_png && cfg->hdr_output && prepare_hdr(disp)) {
            png = encode_hdr(disp);
            if (!png) return;
        }
        CaptureSink notify = sink;
        sink = nullptr;
        const bool accepted = notify(
            sink_ctx,
            output_index(),
            output_rect(),
            img->data(),
            png ? png->data() : nullptr,
            png ? png->size() : 0,
            SNIP_CAPTURE_COPY,
            false);
        if (!is_active() || session_id != stream.session) return;
        // A direct request has no editor in which the caller could retry.
        if (!accepted && mode == CopyMode::interactive) {
            sink = notify;
            return;
        }
        sink_ctx = nullptr;
    }
    if (is_active() && session_id == stream.session) end_output(Destination::clipboard);
}

bool OverlaySession::finish_quick_save() {
    return output(Destination::automatic);
}

void OverlaySession::finish_save() {
    (void)output(cfg->quick_save_selection ? Destination::automatic : Destination::dialog);
}

Rect OverlaySession::source_bounds(const Display* disp) const noexcept {
    return rotation.bounds(selection, Rect{0, 0, disp->pixel_width, disp->pixel_height});
}

bool OverlaySession::prepare_hdr(const Display* disp) {
    if (!pin_edit && !view && disp->is_hdr && disp->hdr_rgba16f == nullptr) {
        if (!ensure_cpu_pixels()) return false;
    }
    return has_hdr(disp);
}

bool OverlaySession::has_hdr(const Display* disp) const noexcept {
    if (view) return view->source_range(selection, rotation) != desktop::SourceRange::sdr;
    return disp->hdr_rgba16f != nullptr || displays.pin_hdr != nullptr;
}

desktop::SourceRange OverlaySession::source_range() const noexcept {
    if (view) return view->source_range(selection, rotation);
    const Display& d = displays.displays[static_cast<size_t>(active_display)];
    return (d.is_hdr || d.hdr_rgba16f != nullptr || displays.pin_hdr != nullptr)
        ? desktop::SourceRange::hdr
        : desktop::SourceRange::sdr;
}

float OverlaySession::pin_white() {
    const Display* d = &displays.displays[static_cast<size_t>(active_display)];
    const Rect area = source_bounds(d);
    const graphics::hdr::Crop crop{selection, rotation};
    if (view) {
        if (view->source_range(selection, rotation) == desktop::SourceRange::sdr) return 0.0f;
        const auto linear = view->linear(area, crop);
        if (!linear) return 0.0f;
        return linear->hdr_white;
    }
    return (crop.inspect(d, area, Rect{}, true) != graphics::hdr::Content::ordinary) ? d->hdr_white : 0.0f;
}

std::optional<OverlaySession::HdrFrame> OverlaySession::hdr_frame(const Display* disp) {
    HdrFrame frame{};
    frame.source = *disp;
    frame.rect = selection;
    if (view) {
        const Rect area = source_bounds(disp);
        auto lin = view->linear(area, std::nullopt);
        if (!lin) return std::nullopt;
        frame.source = *lin;
        frame.rect = desktop::move(selection, -area.left, -area.top);
    } else if (pin_edit) {
        const Size size = displays.pin_size;
        if (displays.pin_hdr == nullptr) return std::nullopt;
        frame.source.hdr_rgba16f = displays.pin_hdr;
        frame.source.pixel_width = size.width;
        frame.source.pixel_height = size.height;
        frame.source.hdr_stride_pixels = size.width;
        frame.rect = Rect{0, 0, size.width, size.height};
    }
    if (!annotations.items.empty()) {
        const size_t count = static_cast<size_t>(rect_width(frame.rect)) * static_cast<size_t>(rect_height(frame.rect));
        try {
            frame.marks.resize(count);
        } catch (...) {
            return std::nullopt;
        }
        if (!pin_marks(frame.marks)) return std::nullopt;
    }
    return frame;
}

std::optional<std::vector<uint8_t>> OverlaySession::encode_hdr(const Display* disp) {
    auto frame = hdr_frame(disp);
    if (!frame) return std::nullopt;
    auto png = graphics::hdr::encode(&frame->source, frame->rect, rotation, frame->marks);
    if (png.empty()) return std::nullopt;
    return png;
}

void OverlaySession::end_output(Destination dest) {
    const auto id = (dest == Destination::clipboard)
        ? ui::capture_bar::ToolbarButtonId::action_ok
        : ui::capture_bar::ToolbarButtonId::action_save;
    emit(events::Kind::output, static_cast<uint32_t>(id));
    close_capture(dest == Destination::clipboard ? actions::CaptureAction::copy : actions::CaptureAction::save);
}

bool OverlaySession::output(Destination dest) {
    const uint64_t session_id = stream.session;
    const auto panel = (dest == Destination::dialog) ? platform->save_panel : nullptr;
    if (panel) panel(platform->context, true);
    const bool ok = write_output(dest);
    if (is_active() && session_id == stream.session) {
        if (ok) end_output(dest);
        else if (panel) panel(platform->context, false);
    }
    return ok;
}

bool OverlaySession::write_output(Destination dest) {
    void* ctx = platform->context;
    const uint64_t session_id = stream.session;
    const bool also_save = cfg->also_save_on_copy;
    const ImageFormat format = cfg->default_format;
    const auto hdr = ((!pin_edit || displays.pin_hdr != nullptr) && cfg->hdr_output) ? platform->hdr_output : nullptr;
    const Display* disp = &displays.displays[static_cast<size_t>(active_display)];
    if (hdr != nullptr && prepare_hdr(disp)) {
        auto png = encode_hdr(disp);
        if (!png) {
            (void)hdr(ctx, nullptr, 0, 4, nullptr, 0, 0);
            return false;
        }
        std::optional<image::Image> sdr;
        if (dest == Destination::clipboard) {
            sdr = build_output_image();
            if (!sdr) return false;
        }
        const int32_t w = pin_edit ? displays.pin_size.width : rect_width(selection);
        const int32_t h = pin_edit ? displays.pin_size.height : rect_height(selection);
        if (!hdr(ctx, png->data(), png->size(), static_cast<int32_t>(dest), sdr ? sdr->data() : nullptr, w, h)) {
            return false;
        }
        if (!is_active() || stream.session != session_id) return true;
        remember_capture(sdr ? &(*sdr) : nullptr, HistoryCommand::add, true);
        if (dest != Destination::clipboard || !also_save) return true;
        end_output(dest);
        (void)hdr(ctx, png->data(), png->size(), static_cast<int32_t>(Destination::automatic), nullptr, w, h);
        return true;
    }

    auto img = build_output_image();
    if (!img) return false;
    switch (dest) {
        case Destination::clipboard:
            if (!platform->clipboard_write_image) return false;
            if (!platform->clipboard_write_image(ctx, img->data(), img->width, img->height, img->width)) return false;
            remember_capture(&(*img), HistoryCommand::add, !also_save);
            if (!also_save) return true;
            end_output(dest);
            break;
        case Destination::dialog: {
            if (!platform->image_save_dialog) return false;
            const bool ok = platform->image_save_dialog(ctx, "", img->data(), img->width, img->height, img->width);
            if (ok && is_active() && stream.session == session_id) {
                remember_capture(&(*img), HistoryCommand::add, true);
            }
            return ok;
        }
        case Destination::automatic:
            break;
    }
    if (!platform->image_save_file) return dest == Destination::clipboard;
    const bool ok = platform->image_save_file(ctx, "", format, img->data(), img->width, img->height, img->width);
    if (ok && dest == Destination::automatic) remember_capture(&(*img), HistoryCommand::add, true);
    return ok || dest == Destination::clipboard;
}

void OverlaySession::finish_pin() {
    if (!platform || !platform->pin_create) return;
    const uint64_t session_id = stream.session;
    const int32_t disp_idx = active_display;
    const bool replace = pin_edit && stitch_canvas.empty();
    const bool save = !replace && cfg->also_save_on_copy;
    const auto hdr = (save && cfg->hdr_output) ? platform->hdr_output : nullptr;
    const Display* disp = &displays.displays[static_cast<size_t>(disp_idx)];
    auto img = build_output_image();
    if (!img) return;
    std::optional<std::vector<uint8_t>> png;
    if (hdr != nullptr && prepare_hdr(disp)) {
        png = encode_hdr(disp);
        if (!png) {
            (void)hdr(platform->context, nullptr, 0, 4, nullptr, 0, 0);
            return;
        }
    }
    void* ctx = platform->context;
    if (!platform->pin_create(ctx, output_index(), output_rect(), img->data(), img->width, img->height, img->width)) return;
    if (!is_active() || session_id != stream.session) return;
    remember_capture(&(*img), HistoryCommand::add_pin, !save || png.has_value());
    emit(events::Kind::output, static_cast<uint32_t>(ui::capture_bar::ToolbarButtonId::action_pin));
    close_capture(actions::CaptureAction::pin);
    if (!save) return;
    if (png) {
        (void)hdr(ctx, png->data(), png->size(), 0, nullptr, img->width, img->height);
    } else if (platform->image_save_file) {
        (void)platform->image_save_file(ctx, "", cfg->default_format, img->data(), img->width, img->height, img->width);
    }
}

bool OverlaySession::usable_region(Rect area) noexcept {
    return rect_width(area) >= 16 && rect_height(area) >= 16;
}

std::optional<OverlaySession::ScreenRegion> OverlaySession::capture_region() const noexcept {
    if (pin_edit) return std::nullopt;
    const Display* disp = &displays.displays[static_cast<size_t>(active_display)];
    const Rect sel = source_bounds(disp);
    if (!usable_region(sel)) return std::nullopt;
    if (view) {
        const auto i = desktop::containing(&view->list, view->global(sel));
        if (!i) return std::nullopt;
        const Rect b = view->screen(*i);
        return ScreenRegion{*i, desktop::move(sel, -b.left, -b.top)};
    }
    return ScreenRegion{active_display, sel};
}

void OverlaySession::finish_record(bool as_gif) {
    if (!platform_can_record(platform)) return;
    const auto sel = capture_region();
    if (!sel) return;
    emit(events::Kind::output, static_cast<uint32_t>(ui::capture_bar::ToolbarButtonId::action_rec));
    const auto previous = command_notices;
    command_notices = notices_enabled();
    cancel();
    platform->record_start(platform->context, sel->index, sel->box, as_gif);
    command_notices = previous;
}

bool OverlaySession::send_scroll(std::span<const uint32_t> pixels, int32_t width, int32_t height) {
    if (!scroll_reply.has_value()) return false;
    const CaptureReply reply = *scroll_reply;
    scroll_reply = std::nullopt;
    if (reply.copy(pixels, width, height)) return true;
    scroll_reply = reply;
    return false;
}

void OverlaySession::finish_scroll(actions::CaptureAction action) {
    if (!scroll_reply.has_value()) return;
    const CaptureReply reply = *scroll_reply;
    scroll_reply = std::nullopt;
    (void)reply.sink(reply.ctx, reply.display, reply.region, nullptr, nullptr, 0, static_cast<uint32_t>(action), true);
}

void OverlaySession::finish_long_capture() {
    if (scroll_reply.has_value()) return;
    if (!platform || !platform->long_capture_start) return;
    const auto region = capture_region();
    if (!region) return;
    const int32_t index = region->index;
    const Rect sel = region->box;
    emit(events::Kind::output, static_cast<uint32_t>(ui::capture_bar::ToolbarButtonId::action_long));
    if (sink) {
        scroll_reply = CaptureReply{sink, sink_ctx, index, sel};
        sink = nullptr;
        sink_ctx = nullptr;
    }
    cancel();
    if (!platform->long_capture_start(platform->context, index, sel)) {
        finish_scroll(actions::CaptureAction::cancel);
    }
}

void OverlaySession::finish_ocr(bool copy_only) {
    if (!has_ocr()) return;
    emit(events::Kind::output, static_cast<uint32_t>(
        copy_only ? ui::capture_bar::ToolbarButtonId::action_ocr_copy
                  : ui::capture_bar::ToolbarButtonId::action_ocr));
    if (!copy_only && platform->ocr_panel != nullptr) {
        if (ocr.open) {
            dismiss_ocr(true);
            return;
        }
        ocr.open = true;
        dirty_toolbar = true;
        return;
    }
    if (ocr.busy) {
        ocr.copy_pending = true;
        ocr.open = true;
        return;
    }
    auto img = build_output_image();
    if (!img) return;
    if (recognize_output(img->data(), img->width, img->height, copy_only, !stitch_canvas.empty())) {
        cancel();
    }
}

void OverlaySession::ocr_copied() {
    if (ocr.open) close_capture(actions::CaptureAction::text);
}

bool OverlaySession::recognize_output(const uint32_t* px, int32_t width, int32_t height, bool copy, bool scrolling) {
    std::optional<CaptureReply> reply;
    if (scrolling) {
        reply = scroll_reply;
    } else if (sink) {
        reply = CaptureReply{sink, sink_ctx, output_index(), output_rect()};
    }
    if (!detached.submit(platform, reply, px, width, height, copy, scrolling)) return false;
    if (scrolling) {
        scroll_reply = std::nullopt;
    } else {
        sink = nullptr;
        sink_ctx = nullptr;
    }
    return true;
}

void OverlaySession::dismiss_ocr(bool notify) noexcept {
    if (features::ocr) ocr.dismiss(platform, notify);
}

void OverlaySession::follow_ocr() {
    if (!features::ocr) return;
    if (!ocr.open || ocr.busy || phase != Phase::editing || sliding ||
        is_editing_text() || rect_is_empty(selection)) {
        return;
    }
    if (!platform || !platform->ocr_panel) return;
    if (ocr.copy_pending) {
        ocr.copy_pending = false;
        finish_ocr(true);
        return;
    }
    if (ocr.current(stream.session, revision)) return;
    if (!platform->ocr_recognize_async) return;
    if (ocr.revision != 0) platform->ocr_panel(platform->context, -1, Rect{}, nullptr, 0);
    ocr.session = stream.session;
    ocr.revision = revision;
    auto img = build_output_image();
    if (!img) {
        dismiss_ocr(true);
        return;
    }
    ocr.busy = true;
    if (!platform->ocr_recognize_async(platform->context, img->data(), img->width, img->height, img->width, panel_result, this)) {
        panel_result("", 0, false, this);
    }
}

void OverlaySession::panel_result(const char* text, size_t len, bool ok, void* ctx) noexcept {
    if (!ctx) return;
    OverlaySession* self = static_cast<OverlaySession*>(ctx);
    const bool stable = (self->phase == Phase::editing && !self->sliding && !self->is_editing_text());
    switch (self->ocr.completed(stable, self->stream.session, self->revision)) {
        case recognition::Panel::Outcome::ignore:
            return;
        case recognition::Panel::Outcome::refresh:
            self->follow_ocr();
            return;
        case recognition::Panel::Outcome::copy:
            if (ok && len != 0 && self->platform->clipboard_write_text) {
                if (self->platform->clipboard_write_text(self->platform->context, text, len)) {
                    self->close_capture(actions::CaptureAction::text);
                    return;
                }
            }
            break;
        case recognition::Panel::Outcome::show:
            break;
    }
    const Display& display = self->displays.displays[static_cast<size_t>(self->active_display)];
    const Rect bounds = self->rotation.bounds(self->selection, Rect{0, 0, display.pixel_width, display.pixel_height});
    if (!self->platform->ocr_panel) return;
    if (self->view) {
        const Rect b = self->view->screen(self->view->controls);
        self->platform->ocr_panel(
            self->platform->context,
            self->view->controls,
            desktop::move(rect_intersect(bounds, b), -b.left, -b.top),
            text,
            ok ? len : 0);
    } else {
        self->platform->ocr_panel(self->platform->context, self->active_display, bounds, text, ok ? len : 0);
    }
}

Point OverlaySession::display_cursor() const noexcept {
    const Display& d = displays.displays[static_cast<size_t>(active_display)];
    return Point{
        std::clamp(cursor.x, 0, std::max<int32_t>(0, d.pixel_width - 1)),
        std::clamp(cursor.y, 0, std::max<int32_t>(0, d.pixel_height - 1)),
    };
}

std::optional<Display> OverlaySession::picker_source(Point* point) noexcept {
    const Display* d = &displays.displays[static_cast<size_t>(active_display)];
    *point = display_cursor();
    if (view) {
        const auto i = view->at(*point);
        if (!i) return std::nullopt;
        const Rect b = view->screen(*i);
        point->x -= b.left;
        point->y -= b.top;
        Display* panel = &view->list.displays[static_cast<size_t>(*i)];
        if (auto tile = picker.sample(platform, *i, panel, false, point)) return tile;
        if (panel->pixels_bgra == nullptr) {
            if (!platform->capture_map_cpu) return std::nullopt;
            if (!platform->capture_map_cpu(platform->context, *i, panel)) return std::nullopt;
        }
        return *panel;
    }
    if (auto tile = picker.sample(platform, active_display, d, intent == Intent::picker && cfg->picker_live, point)) {
        return tile;
    }
    Display* cpu = ensure_cpu_pixels();
    if (!cpu) return std::nullopt;
    return *cpu;
}

void OverlaySession::refresh_picker() {
    if (intent != Intent::picker || phase == Phase::idle) return;
    if (picker.length != 0 && picker.feedback(platform).empty()) dirty_magnifier = true;
    if (!cfg->picker_live || !platform->picker_sample) return;
    const auto previous = picker.tile;
    Point pt{};
    const auto d = picker_source(&pt);
    if (!d || d->pixels_bgra != picker.tile.data()) return;
    const size_t count = static_cast<size_t>(d->pixel_width) * static_cast<size_t>(d->pixel_height);
    if (std::memcmp(picker.tile.data(), previous.data(), count * sizeof(uint32_t)) != 0) {
        dirty_magnifier = true;
    }
    picker.ready = dirty_magnifier;
}

std::optional<uint32_t> OverlaySession::cursor_color() noexcept {
    Point pt{};
    const auto disp = picker_source(&pt);
    if (!disp || !disp->pixels_bgra) return std::nullopt;
    const size_t offset = static_cast<size_t>(pt.y) * static_cast<size_t>(disp->stride_pixels) + static_cast<size_t>(pt.x);
    return disp->pixels_bgra[offset];
}

void OverlaySession::copy_cursor_color() {
    const auto px = cursor_color();
    if (!px) return;
    char buf[32]{};
    const std::string_view text = magnifier::color_label(buf, sizeof(buf), *px, show_hex);
    if (platform && platform->clipboard_write_text) {
        if (platform->clipboard_write_text(platform->context, text.data(), text.size())) {
            if (intent != Intent::picker) {
                close_capture(actions::CaptureAction::text);
                return;
            }
            picker.confirm(platform, text);
        }
    }
}

bool OverlaySession::covers_text(Rect frame, float scale) const noexcept {
    if (rect_is_empty(rect_intersect(frame, canvas_bounds))) return false;
    for (const editor::Annotation& a : annotations.items) {
        if (!a.has_text()) continue;
        if (a.tool == editor::ToolKind::number && !rect_is_empty(rect_intersect(frame, a.number_box(scale)))) return true;
        if (!rect_is_empty(rect_intersect(frame, a.caption_box(scale)))) return true;
    }
    return false;
}

void OverlaySession::tilt_badge(Rect full, float scale, LayerHandle badge, LayerHandle direction, UploadFn upload, SetBoxFn set_box) {
    void* ctx = view ? static_cast<void*>(view.get()) : platform->context;
    const Rect sel = selection;
    const auto rot = rotation;
    const bool moving = (phase == Phase::rotating);
    const auto arrow = rotation::Compass::layout(rot, sel, scale, moving);
    const int32_t side = rect_width(arrow.frame);
    const int32_t degrees = iroundf(rot.radians * (1800.0f / kPi));
    const int32_t sel_w = rect_width(sel);
    const int32_t sel_h = rect_height(sel);
    const std::string_view range_label = desktop::label(badge_range);

    if (!last_badge_angle.has_value() || degrees != *last_badge_angle || sel_w != last_badge_w || sel_h != last_badge_h) {
        badge_width = ui::capture_bar::badge_width(platform, sel_w, sel_h, range_label, degrees, scale);
    }
    const int32_t w = badge_width;
    const int32_t h = iroundf(22.0f * scale);
    const float wf = static_cast<float>(w);
    const float hf = static_cast<float>(h);
    const int32_t rw = static_cast<int32_t>(std::ceil(std::fabs(rot.c) * wf + std::fabs(rot.s) * hf));
    const int32_t rh = static_cast<int32_t>(std::ceil(std::fabs(rot.s) * wf + std::fabs(rot.c) * hf));
    const int32_t gap = iroundf(4.0f * scale);
    const Point pos = rot.map(sel, Point{sel.left + w / 2, sel.top - gap - h / 2}, false);
    const int32_t x = std::clamp(pos.x - rw / 2, 0, std::max<int32_t>(0, full.right - rw));
    const int32_t y = std::clamp(pos.y - rh / 2, 0, std::max<int32_t>(0, full.bottom - rh));

    if (!last_badge_angle.has_value() || degrees != *last_badge_angle ||
        sel_w != last_badge_w || sel_h != last_badge_h ||
        side != std::abs(last_arrow_size) || moving != (last_arrow_size < 0)) {
        const size_t label_len = static_cast<size_t>(w) * static_cast<size_t>(h);
        const size_t rot_len = static_cast<size_t>(rw) * static_cast<size_t>(rh);
        const size_t side_len = static_cast<size_t>(side) * static_cast<size_t>(side);
        const size_t needed = std::max(label_len + rot_len, side_len);
        if (!prepare_scratch(badge_buf, needed)) return;
        ui::capture_bar::render_size_badge(badge_buf.data(), w, h, sel_w, sel_h, range_label, degrees, scale, platform);
        uint32_t* dest = badge_buf.data() + label_len;
        rotation::rotate_label(rot, badge_buf.data(), w, h, dest, rw, rh);
        upload(ctx, badge, Rect{0, 0, rw, rh}, dest, rw, rh, rw);
        arrow.paint(rot, badge_buf.data());
        upload(ctx, direction, Rect{0, 0, side, side}, badge_buf.data(), side, side, side);
        last_badge_w = sel_w;
        last_badge_h = sel_h;
        last_badge_angle = degrees;
        last_arrow_size = moving ? -side : side;
    }
    const int32_t bx = x + (rw - w) / 2;
    const int32_t by = y + (rh - h) / 2;
    badge_rect = Rect{bx, by, bx + w, by + h};
    set_box(ctx, badge, Rect{x, y, x + rw, y + rh}, 255, true);
    set_box(ctx, direction, arrow.frame, 255,
            std::min(sel_w, sel_h) >= 10 && (moving || !covers_text(arrow.frame, scale)));
}

bool OverlaySession::moving_image(float scale, void* ctx, LayerHandle layer, UploadFn upload, SetBoxFn set_box) {
    if (!picked_anno.has_value()) return false;
    const size_t idx = *picked_anno;
    if (phase != Phase::moving_anno || resize_anno != selection::ResizeHandle::none || pin_edit ||
        rotation.radians != 0.0f || typing_text || idx + 1 != annotations.items.size()) {
        return false;
    }
    const editor::Annotation& a = annotations.items[idx];
    switch (a.tool) {
        case editor::ToolKind::line:
        case editor::ToolKind::arrow:
        case editor::ToolKind::pen:
        case editor::ToolKind::rect:
        case editor::ToolKind::ellipse:
        case editor::ToolKind::star:
            break;
        case editor::ToolKind::text:
            if (a.line_height == 0) return false;
            break;
        default:
            return false;
    }
    if (drag_image.has_value() && damage.has_value()) {
        const Rect r = desktop::move(drag_image->frame, a.start.x - drag_image->start.x, a.start.y - drag_image->start.y);
        set_box(ctx, layer, r, 255, true);
        dirty_canvas = false;
        return true;
    }
    const Rect r = rect_inflate(a.bounds(scale), static_cast<int32_t>(std::ceil(8.0f * scale)));
    const int32_t rw = rect_width(r);
    const int32_t rh = rect_height(r);
    if (rect_is_empty(r) || static_cast<int64_t>(rw) * rh > 16LL * 1024LL * 1024LL) return false;
    const size_t count = static_cast<size_t>(rw) * static_cast<size_t>(rh);
    std::vector<uint32_t> old_drag;
    if (!prepare_surface(drag_buf, count, old_drag)) return false;
    std::memset(drag_buf.data(), 0, count * sizeof(uint32_t));
    graphics::draw::Surface surface{};
    surface.pixels = drag_buf.data();
    surface.stride = rw;
    surface.origin_x = r.left;
    surface.origin_y = r.top;
    surface.clip = r;
    surface.viewport = r;
    a.render(&surface, nullptr, scale, platform);
    a.render_pick_handles(&surface, scale);
    upload(ctx, layer, Rect{0, 0, rw, rh}, drag_buf.data(), rw, rh, rw);
    set_box(ctx, layer, r, 255, true);
    drag_image = DragImage{r, a.start};
    damage = std::nullopt;
    return true;
}

void OverlaySession::flush_layers() {
    if (phase == Phase::idle) return;
    if (drag_image.has_value() && phase != Phase::moving_anno) dirty_canvas = true;
    if (!dirty_layers && !dirty_canvas && !dirty_toolbar && !hover_main && !hover_prop &&
        !dirty_popup && !dirty_tooltip && !dirty_magnifier && !dirty_badge) {
        return;
    }

    if (platform->ime_set_caret) {
        if (auto caret = text_caret(active_display)) {
            if (!ime_active || dirty_canvas) {
                ime_active = true;
                if (view) {
                    const int32_t i = view->at(Point{caret->left, caret->top}).value_or(view->controls);
                    const Rect b = view->screen(i);
                    platform->ime_set_caret(platform->context, i, desktop::move(*caret, -b.left, -b.top));
                } else {
                    platform->ime_set_caret(platform->context, active_display, *caret);
                }
            }
        } else if (ime_active) {
            ime_active = false;
            platform->ime_set_caret(platform->context, active_display, Rect{});
        }
    }

    const int32_t disp_idx = active_display;
    const Display& disp = displays.displays[static_cast<size_t>(disp_idx)];
    const Rect full{0, 0, disp.pixel_width, disp.pixel_height};
    const float s = disp.scale_factor;
    const bool rotated = (rotation.radians != 0.0f);
    const Rect sel = rotation.bounds(selection, full);
    const bool has_sel = !rect_is_empty(sel);

    // Moving the crop invalidates snapshots, but ordinary marks stay in
    // display coordinates. Only the four dim layers need to follow it.
    const bool crop_changed = !rect_equals(sel, canvas_area);
    if (crop_changed) {
        if (canvas_tracks_selection || pin_edit || !has_sel || rect_is_empty(canvas_area)) dirty_canvas = true;
        if (usable_region(sel) != usable_region(canvas_area)) dirty_toolbar = true;
        if (!dirty_canvas) canvas_area = sel;
    }
    const bool updated = dirty_canvas || crop_changed;
    if (updated || dirty_badge) revision += 1;

    struct DamageReset {
        std::optional<editor::Damage>& dmg;
        ~DamageReset() noexcept { dmg = std::nullopt; }
    } dmg_guard{damage};

    if (platform->layer_get == nullptr || platform->layer_set_box == nullptr) {
        canvas_area = sel;
        finish_frame(updated);
        return;
    }

    void* layer_ctx = view ? static_cast<void*>(view.get()) : platform->context;
    const auto layer_get = view ? &desktop::View::layer : platform->layer_get;
    const auto set_box = view ? &desktop::View::box : platform->layer_set_box;
    const auto upload = (view && platform->layer_upload_dirty != nullptr) ? &desktop::View::upload : platform->layer_upload_dirty;
    const ui::UiPalette* pal = ui::UiPalette::from_theme(cfg->is_dark());
    const auto pstate = current_prop_state();

    // 1. Update 4 zero-upload dim rectangles, 4 frame borders, toolbar, propbar, and 8 handles.
    if (dirty_layers || dirty_toolbar) {
        const LayerHandle dim_t = layer_get(layer_ctx, disp_idx, SNIP_LAYER_DIM_TOP);
        const LayerHandle dim_b = layer_get(layer_ctx, disp_idx, SNIP_LAYER_DIM_BOTTOM);
        const LayerHandle dim_l = layer_get(layer_ctx, disp_idx, SNIP_LAYER_DIM_LEFT);
        const LayerHandle dim_r = layer_get(layer_ctx, disp_idx, SNIP_LAYER_DIM_RIGHT);

        if (has_sel && !rotated && !pin_edit) {
            set_box(layer_ctx, dim_t, Rect{0, 0, full.right, sel.top}, 255, sel.top > 0);
            set_box(layer_ctx, dim_b, Rect{0, sel.bottom, full.right, full.bottom}, 255, sel.bottom < full.bottom);
            set_box(layer_ctx, dim_l, Rect{0, sel.top, sel.left, sel.bottom}, 255, sel.left > 0);
            set_box(layer_ctx, dim_r, Rect{sel.right, sel.top, full.right, sel.bottom}, 255, sel.right < full.right);
        } else {
            set_box(layer_ctx, dim_t, full, 255, intent != Intent::picker && !pin_edit);
            set_box(layer_ctx, dim_b, Rect{}, 255, false);
            set_box(layer_ctx, dim_l, Rect{}, 255, false);
            set_box(layer_ctx, dim_r, Rect{}, 255, false);
        }

        const int32_t bw = std::max<int32_t>(iroundf(1.5f * s), 1);
        set_box(layer_ctx, layer_get(layer_ctx, disp_idx, SNIP_LAYER_FRAME_TOP), Rect{sel.left - bw, sel.top - bw, sel.right + bw, sel.top}, 255, has_sel && !rotated);
        set_box(layer_ctx, layer_get(layer_ctx, disp_idx, SNIP_LAYER_FRAME_BOTTOM), Rect{sel.left - bw, sel.bottom, sel.right + bw, sel.bottom + bw}, 255, has_sel && !rotated);
        set_box(layer_ctx, layer_get(layer_ctx, disp_idx, SNIP_LAYER_FRAME_LEFT), Rect{sel.left - bw, sel.top, sel.left, sel.bottom}, 255, has_sel && !rotated);
        set_box(layer_ctx, layer_get(layer_ctx, disp_idx, SNIP_LAYER_FRAME_RIGHT), Rect{sel.right, sel.top, sel.right + bw, sel.bottom}, 255, has_sel && !rotated);

        // Sampling must also expose the pixels underneath both bars.
        const bool show_tb = !sampling_color &&
            (phase == Phase::editing || phase == Phase::rotating || phase == Phase::drawing_anno ||
             phase == Phase::moving_anno || phase == Phase::grabbing_endpoint);
        const bool has_props = (active_tool != editor::ToolKind::none || picked_anno.has_value());
        // Grabbing the crop can deselect a mark while the bar is hidden.
        // Never paint the new tool into the previous tool's layout.
        if (phase == Phase::choosing || phase == Phase::dragging_select) {
            tb_layout = {};
        } else if (show_tb || dirty_toolbar) {
            tb_layout = ui::capture_bar::ToolbarLayout::compute(sel, control_bounds(), s, has_props, pstate, bar_position);
        }

        set_box(layer_ctx, layer_get(layer_ctx, disp_idx, SNIP_LAYER_TOOLBAR), tb_layout.bar_rect, 255, show_tb);
        set_box(layer_ctx, layer_get(layer_ctx, disp_idx, SNIP_LAYER_PROPBAR), tb_layout.prop_rect, 255,
                show_tb && has_props && !rect_is_empty(tb_layout.prop_rect));

        // All eight handles share one tiny tile. Moving or resizing the
        // selection only changes their layer positions.
        const int32_t edge = std::max<int32_t>(3, iroundf(7.0f * s) | 1);
        const bool tilt = (rotation.c != 0.0f && rotation.s != 0.0f);
        const float angle = tilt ? rotation.radians : 0.0f;
        const int32_t side = tilt ? (static_cast<int32_t>(std::ceil(1.414214f * static_cast<float>(edge))) | 1) : edge;
        const int32_t half = side / 2;
        const Rect tile{0, 0, side, side};
        const bool redraw = show_tb && (handle_size != edge || handle_display != disp_idx || handle_angle != angle);
        if (redraw) {
            const size_t len = static_cast<size_t>(side) * static_cast<size_t>(side);
            const size_t src_len = static_cast<size_t>(edge) * static_cast<size_t>(edge);
            const size_t needed = tilt ? (len + src_len) : len;
            if (!prepare_scratch(handles_buf, needed)) return;
            uint32_t* src = tilt ? (handles_buf.data() + len) : handles_buf.data();
            const Rect frame{0, 0, edge, edge};
            std::fill_n(src, src_len, 0xff000000u | pal->frame_blue);
            graphics::draw::Surface hsurf{};
            hsurf.pixels = src;
            hsurf.stride = edge;
            hsurf.clip = frame;
            graphics::draw::draw_frame(&hsurf, frame, 1, 0xffffffu, 255);
            if (tilt) rotation::rotate_label(rotation, src, edge, edge, handles_buf.data(), side, side);
            handle_size = edge;
            handle_display = disp_idx;
            handle_angle = angle;
        }
        const auto coords = editor::box_handles(selection);
        for (size_t i = 0; i < coords.size(); ++i) {
            const Point pt = rotation.map(selection, coords[i], false);
            const LayerHandle h = layer_get(layer_ctx, disp_idx, static_cast<LayerKind>(static_cast<int>(SNIP_LAYER_HANDLES) + static_cast<int>(i)));
            if (redraw && upload) {
                upload(layer_ctx, h, tile, handles_buf.data(), side, side, side);
            }
            set_box(layer_ctx, h, Rect{pt.x - half, pt.y - half, pt.x - half + side, pt.y - half + side}, 255, show_tb && has_sel && !pin_edit);
        }
    }

    // 2. Canvas layer: temporarily pop the dragged annotation out of annotations.items
    // without deep-copying, and restore it automatically on scope exit.
    {
        std::optional<editor::Annotation> hidden_last;
        struct RestoreLast {
            std::vector<editor::Annotation>& items;
            std::optional<editor::Annotation>& held;
            ~RestoreLast() noexcept {
                if (held.has_value()) {
                    items.push_back(std::move(*held));
                    held = std::nullopt;
                }
            }
        } restore_guard{annotations.items, hidden_last};

        if (dirty_canvas && disp.retained_layers && upload != nullptr &&
            (phase == Phase::moving_anno || drag_image.has_value())) {
            const LayerHandle layer = layer_get(layer_ctx, disp_idx, SNIP_LAYER_DRAG);
            if (moving_image(s, layer_ctx, layer, upload, set_box)) {
                hidden_last = std::move(annotations.items.back());
                annotations.items.pop_back();
            } else if (drag_image.has_value()) {
                drag_image = std::nullopt;
                damage = std::nullopt;
                set_box(layer_ctx, layer, Rect{}, 255, false);
            }
        }

        const editor::Annotation* live_ptr = live_anno.has_value() ? &(*live_anno) : nullptr;
        const Rect limit = pin_edit ? sel : full;
        Rect area{};
        if (dirty_canvas && has_sel) {
            const auto preview = annotations.preview_bounds(live_ptr, sel, limit, s);
            area = preview.bounds;
            canvas_tracks_selection = preview.tracks_selection;
        }
        // Reuse the canvas while an object shrinks or grows. Repacking a
        // large stroke at every grid boundary introduces periodic stalls.
        if (damage.has_value() && rect_equals(sel, canvas_area) && !rect_is_empty(area)) {
            if (rect_equals(rect_intersect(canvas_bounds, area), area)) {
                area = canvas_bounds;
            } else {
                area = rect_intersect(rect_inflate(rect_unite(area, canvas_bounds), 64), limit);
            }
        }
        if (dirty_canvas && rect_is_empty(area)) {
            set_box(layer_ctx, layer_get(layer_ctx, disp_idx, SNIP_LAYER_CANVAS), Rect{}, 255, false);
            canvas_area = sel;
            canvas_bounds = {};
            dirty_canvas = false;
        }
        if (dirty_canvas && has_sel && upload != nullptr) {
            const int32_t cw = rect_width(area);
            const int32_t ch = rect_height(area);
            const size_t needed = static_cast<size_t>(cw) * static_cast<size_t>(ch);
            if (canvas_buf.size() < needed) {
                try {
                    canvas_buf.resize(needed);
                } catch (...) {
                    return;
                }
            }
            if (canvas_buf.size() >= needed) {
                graphics::draw::Surface surf{};
                surf.pixels = canvas_buf.data();
                surf.stride = cw;
                surf.origin_x = area.left;
                surf.origin_y = area.top;
                surf.clip = area;
                surf.viewport = area;

                graphics::draw::Surface bg_surf_val{};
                const graphics::draw::Surface* bg_ptr = nullptr;
                const Display* source = (disp.pixels_bgra != nullptr || annotations.needs_background(live_ptr))
                    ? ensure_cpu_pixels()
                    : nullptr;
                if (source) {
                    bg_surf_val.pixels = const_cast<uint32_t*>(source->pixels_bgra);
                    bg_surf_val.stride = source->stride_pixels;
                    bg_surf_val.clip = full;
                    bg_ptr = &bg_surf_val;
                    surf.background = bg_ptr;
                }

                const LayerHandle layer = layer_get(layer_ctx, disp_idx, SNIP_LAYER_CANVAS);
                const bool reuse = rect_equals(area, canvas_bounds) && rect_equals(sel, canvas_area);
                editor::Damage full_dmg{};
                full_dmg.outer = area;
                const editor::Damage repaint = (reuse && damage.has_value()) ? *damage : full_dmg;
                editor::Damage::Patches patches{};
                const auto changed = repaint.patches(area, sel, annotations, patches);

                for (Rect clip : changed) {
                    if (rect_is_empty(clip)) continue;
                    surf.clip = clip;
                    annotations.render_all(live_ptr, &surf, bg_ptr, s, platform, sel);
                    if (picked_anno.has_value() && *picked_anno < annotations.items.size()) {
                        const size_t p_idx = *picked_anno;
                        const editor::Annotation& picked = annotations.items[p_idx];
                        if (number_editor.has_value()) {
                            const Rect frame = rect_inflate(picked.number_box(s), static_cast<int32_t>(std::ceil(3.0f * s)));
                            graphics::draw::draw_frame(&surf, frame, std::max<int32_t>(1, iroundf(2.0f * s)), ui::selection_rgb, 255);
                        } else {
                            picked.render_pick_handles(&surf, s);
                        }
                        // Editing feedback belongs only on the preview canvas.
                        if (is_editing_text()) {
                            const Rect caret = caret_rect(p_idx);
                            if (text_cursor.anchor != text_cursor.offset) {
                                size_t at = std::min(text_cursor.anchor, text_cursor.offset);
                                const size_t last = std::max(text_cursor.anchor, text_cursor.offset);
                                const int32_t height = picked.row_height(s);
                                int32_t top = picked.line_y(s, at);
                                while (at < last) {
                                    const size_t end = std::min(last, picked.line_end(at));
                                    const int32_t mark = (end < last) ? std::max<int32_t>(2, height / 4) : 0;
                                    graphics::draw::fill_rect_alpha(&surf, Rect{
                                        picked.text_x(platform, s, at),
                                        top,
                                        picked.text_x(platform, s, end) + mark,
                                        top + height,
                                    }, ui::selection_rgb, 96);
                                    at = end + 1;
                                    top += height;
                                }
                            } else if (platform->ime_set_caret != nullptr) {
                                // AppKit draws its own caret with the composition layer.
                                graphics::draw::fill_rect(&surf, caret, ui::selection_rgb);
                            }
                        }
                    }
                }
                // Finish the entire surface before a retained tile is
                // copied. Several narrow patches can share one tile.
                for (Rect clip : changed) {
                    if (rect_is_empty(clip)) continue;
                    if (view) {
                        view->patch(SNIP_LAYER_CANVAS, area, clip, canvas_buf.data());
                    } else {
                        upload(layer_ctx, layer, desktop::move(clip, -area.left, -area.top), canvas_buf.data(), cw, ch, cw);
                    }
                }
                canvas_bounds = area;
                canvas_area = sel;
                set_box(layer_ctx, layer, area, 255, true);
            }
        }
    }

    // 3. Upload toolbar & property bar only when UI state changes.
    if ((dirty_toolbar || hover_main || hover_prop) && phase != Phase::choosing && upload != nullptr) {
        const int32_t bw = rect_width(tb_layout.bar_rect);
        const int32_t bh = rect_height(tb_layout.bar_rect);
        if ((dirty_toolbar || hover_main) && bw > 0 && bh > 0) {
            const size_t needed = static_cast<size_t>(bw) * static_cast<size_t>(bh);
            std::vector<uint32_t> old_tb;
            if (prepare_surface(toolbar_buf, needed, old_tb)) {
                ui::capture_bar::render_toolbar(
                    toolbar_buf.data(),
                    &tb_layout,
                    active_tool,
                    hover.button(),
                    bar_grab.has_value() ? hover.button() : ui::capture_bar::ToolbarButtonId::none,
                    actions(),
                    pal);
                upload(layer_ctx, layer_get(layer_ctx, disp_idx, SNIP_LAYER_TOOLBAR), Rect{0, 0, bw, bh}, toolbar_buf.data(), bw, bh, bw);
            }
        }

        const int32_t pw = rect_width(tb_layout.prop_rect);
        const int32_t ph = rect_height(tb_layout.prop_rect);
        if ((dirty_toolbar || hover_prop) && pw > 0 && ph > 0) {
            const size_t needed = static_cast<size_t>(pw) * static_cast<size_t>(ph);
            std::vector<uint32_t> old_pb;
            if (prepare_surface(propbar_buf, needed, old_pb)) {
                ui::capture_bar::render_propbar(propbar_buf.data(), &tb_layout, pstate, cfg, pal, platform, hover.rect);
                upload(layer_ctx, layer_get(layer_ctx, disp_idx, SNIP_LAYER_PROPBAR), Rect{0, 0, pw, ph}, propbar_buf.data(), pw, ph, pw);
            }
        }
    }

    // 4. Retain the menu while its description appears on a separate layer.
    // The host copies each upload, so both use one scratch buffer.
    if (dirty_popup) {
        const LayerHandle layer = layer_get(layer_ctx, disp_idx, SNIP_LAYER_POPUP);
        const Rect r = size_editor.has_value() ? size_editor->rect : popup.rect;
        if (!rect_is_empty(r)) {
            const int32_t rw = rect_width(r);
            const int32_t rh = rect_height(r);
            const size_t needed = static_cast<size_t>(rw) * static_cast<size_t>(rh);
            if (!prepare_scratch(tooltip_buf, needed)) return;
            if (size_editor.has_value()) size_editor->render(tooltip_buf.data(), pal, s, platform);
            else ui::capture_bar::render_popup(tooltip_buf.data(), popup, pstate, pal, platform, cfg);
            if (upload) upload(layer_ctx, layer, Rect{0, 0, rw, rh}, tooltip_buf.data(), rw, rh, rw);
        }
        set_box(layer_ctx, layer, r, 255, !rect_is_empty(r));
    }
    if (dirty_tooltip) {
        const LayerHandle layer = layer_get(layer_ctx, disp_idx, SNIP_LAYER_TOOLTIP);
        Rect r{};
        if (tooltip_visible && phase == Phase::editing) {
            char buf[96]{};
            const std::string_view label = hover.label(cfg, pstate, buf, sizeof(buf));
            Font font{};
            font.pixel_size = 12.0f * s;
            const Size sz = platform->text_measure
                ? platform->text_measure(platform->context, &font, label.data(), label.size())
                : Size{};
            const int32_t w = sz.width + iroundf(14.0f * s);
            const int32_t h = sz.height + iroundf(8.0f * s);
            if (sz.width > 0 && sz.height > 0) {
                r = tb_layout.tooltip_rect(hover.rect, popup.rect, control_bounds(), w, h, iroundf(6.0f * s));
            }
            if (!rect_is_empty(r)) {
                const size_t needed = static_cast<size_t>(w) * static_cast<size_t>(h);
                if (!prepare_scratch(tooltip_buf, needed)) return;
                ui::capture_bar::render_tooltip(tooltip_buf.data(), w, h, label, &font, sz, pal, platform);
                if (upload) upload(layer_ctx, layer, Rect{0, 0, w, h}, tooltip_buf.data(), w, h, w);
            }
        }
        set_box(layer_ctx, layer, r, 255, !rect_is_empty(r));
    }

    // 5. Magnifier.
    const bool show_mag = !size_editor.has_value() &&
        (phase == Phase::choosing || phase == Phase::dragging_select ||
         phase == Phase::resizing_select || sampling_color);
    const LayerHandle mag_layer = layer_get(layer_ctx, disp_idx, SNIP_LAYER_MAGNIFIER);
    if (show_mag && dirty_magnifier) {
        const Rect bounds = view ? view->screen(view->at(cursor).value_or(view->controls)) : full;
        const Rect preview = magnifier::place(cursor, bounds, s, intent == Intent::picker, sampling_color);
        const int32_t mw = rect_width(preview);
        const int32_t mh = rect_height(preview);
        if (upload) {
            Point point{};
            if (auto cpu_d = picker_source(&point)) {
                const size_t needed = static_cast<size_t>(mw) * static_cast<size_t>(mh);
                std::vector<uint32_t> old_mag;
                if (prepare_surface(magnifier_buf, needed, old_mag)) {
                    std::optional<magnifier::PickerInfo> pinfo;
                    if (intent == Intent::picker) {
                        pinfo = magnifier::PickerInfo{
                            picker.feedback(platform),
                            static_cast<uint32_t>(cfg->active_language()),
                        };
                    }
                    magnifier::render_magnifier(
                        magnifier_buf.data(),
                        mw,
                        mh,
                        &(*cpu_d),
                        point,
                        display_cursor(),
                        s,
                        show_hex,
                        pinfo,
                        platform);
                    if (view) {
                        view->patch(SNIP_LAYER_MAGNIFIER, preview, preview, magnifier_buf.data());
                    } else {
                        upload(layer_ctx, mag_layer, Rect{0, 0, mw, mh}, magnifier_buf.data(), mw, mh, mw);
                    }
                }
            }
        }
        magnifier_rect = preview;
        set_box(layer_ctx, mag_layer, magnifier_rect, 255, true);
    } else if (!show_mag) {
        magnifier_rect = {};
        set_box(layer_ctx, mag_layer, Rect{}, 255, false);
    }

    // 6. Size badge & rotation direction cue.
    const LayerHandle badge_layer = layer_get(layer_ctx, disp_idx, SNIP_LAYER_SIZE_BADGE);
    const LayerHandle arrow_layer = layer_get(layer_ctx, disp_idx, SNIP_LAYER_DIRECTION);
    if (has_sel) {
        const auto range = source_range();
        if (range != badge_range || s != badge_scale) {
            badge_range = range;
            badge_scale = s;
            last_badge_w = -1;
            dirty_badge = true;
        }
    }
    if (size_editor.has_value()) {
        // The inline fields already show the size. Avoid a sliver of
        // the badge behind the editor near the top of the display.
        set_box(layer_ctx, badge_layer, Rect{}, 255, false);
        set_box(layer_ctx, arrow_layer, Rect{}, 255, false);
    } else if (has_sel && (rotated || phase == Phase::rotating)) {
        if (upload) tilt_badge(full, s, badge_layer, arrow_layer, upload, set_box);
    } else if (has_sel) {
        if (last_arrow_size != 0) {
            set_box(layer_ctx, arrow_layer, Rect{}, 255, false);
            last_arrow_size = 0;
            last_badge_angle = std::nullopt;
            last_badge_w = -1;
            dirty_badge = true;
        }
        const Size size = badge_size();
        const bool changed = (size.width != last_badge_w || size.height != last_badge_h);
        const std::string_view range_label = desktop::label(badge_range);
        if (changed) badge_width = ui::capture_bar::badge_width(platform, size.width, size.height, range_label, std::nullopt, s);
        const int32_t bw = badge_width;
        const int32_t bh = iroundf(22.0f * s);
        const int32_t gap = iroundf(4.0f * s);
        int32_t bx = std::max(gap, std::min(sel.left, full.right - bw - gap));
        int32_t by = (sel.top - bh - gap >= 0) ? (sel.top - bh - gap) : (sel.top + gap);

        // If toolbar or propbar flipped above selection and collides with badge, move badge clear of them.
        const Rect badge_cand{bx, by, bx + bw, by + bh};
        const bool hits_bar = !rect_is_empty(tb_layout.bar_rect) && !rect_is_empty(rect_intersect(badge_cand, tb_layout.bar_rect));
        const bool hits_prop = !rect_is_empty(tb_layout.prop_rect) && !rect_is_empty(rect_intersect(badge_cand, tb_layout.prop_rect));
        // A late snap can change the badge without a new pointer event.
        const Rect mag = magnifier_rect;
        if (show_mag && !rect_is_empty(rect_intersect(badge_cand, mag))) {
            if (mag.right + gap + bw <= full.right) {
                bx = mag.right + gap;
            } else if (mag.left >= bw + gap) {
                bx = mag.left - bw - gap;
            } else if (mag.top >= bh + gap) {
                by = mag.top - bh - gap;
            } else if (mag.bottom + gap + bh <= full.bottom) {
                by = mag.bottom + gap;
            }
        } else if (hits_bar || hits_prop) {
            int32_t top_bar = tb_layout.bar_rect.top;
            if (!rect_is_empty(tb_layout.prop_rect)) {
                top_bar = std::min(top_bar, tb_layout.prop_rect.top);
            }
            if (top_bar - bh - gap >= 0) {
                by = top_bar - bh - gap;
            } else if (sel.left - bw - gap >= 0) {
                bx = sel.left - bw - gap;
                by = std::max(gap, std::min(sel.top, full.bottom - bh - gap));
            }
        }

        if (changed && upload != nullptr) {
            const size_t needed = static_cast<size_t>(bw) * static_cast<size_t>(bh);
            if (prepare_scratch(badge_buf, needed)) {
                ui::capture_bar::render_size_badge(badge_buf.data(), bw, bh, size.width, size.height, range_label, std::nullopt, s, platform);
                upload(layer_ctx, badge_layer, Rect{0, 0, bw, bh}, badge_buf.data(), bw, bh, bw);
                last_badge_w = size.width;
                last_badge_h = size.height;
            }
        }
        badge_rect = Rect{bx, by, bx + bw, by + bh};
        set_box(layer_ctx, badge_layer, badge_rect, 255, true);
    } else {
        badge_rect = {};
        set_box(layer_ctx, badge_layer, Rect{}, 255, false);
        set_box(layer_ctx, arrow_layer, Rect{}, 255, false);
        last_arrow_size = 0;
    }

    if (platform->layer_commit) platform->layer_commit(platform->context);
    finish_frame(updated);
}

void OverlaySession::finish_frame(bool updated) {
    if (updated && phase == Phase::editing) {
        emit(events::Kind::edit, static_cast<uint32_t>(annotations.items.size()));
    }
    dirty_layers = false;
    dirty_canvas = false;
    dirty_toolbar = false;
    hover_main = false;
    hover_prop = false;
    dirty_popup = false;
    dirty_tooltip = false;
    dirty_magnifier = false;
    dirty_badge = false;
    if (ocr.open) follow_ocr();
}

bool OverlaySession::capture_edit_snapshot(size_t idx) {
    clear_edit_snapshot();
    if (idx >= annotations.items.size()) return false;
    try {
        edit_snapshot = annotations.items[idx].clone();
        return true;
    } catch (...) {
        return false;
    }
}

void OverlaySession::commit_edit_snapshot() {
    if (!edit_snapshot.has_value()) return;
    editor::Annotation snap = std::move(*edit_snapshot);
    edit_snapshot = std::nullopt;
    if (picked_anno.has_value()) {
        try {
            annotations.record_edit(*picked_anno, std::move(snap));
        } catch (...) {
            // The list restored the original annotation. Repaint over the drag preview.
            dirty_canvas = true;
        }
    }
}

void OverlaySession::clear_edit_snapshot() noexcept {
    if (edit_snapshot.has_value()) {
        edit_snapshot->deinit();
        edit_snapshot = std::nullopt;
    }
}

void OverlaySession::clear_live_anno() noexcept {
    if (live_anno.has_value()) {
        live_anno->deinit();
        live_anno = std::nullopt;
    }
}

void OverlaySession::snap_trampoline(int32_t display_index, const Rect* rects, int32_t rect_count, void* user_data) noexcept {
    if (!user_data) return;
    static_cast<OverlaySession*>(user_data)->on_snap_result(display_index, rects, rect_count);
}

} // namespace snip::capture
