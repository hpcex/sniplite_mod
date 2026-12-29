#pragma once

//
// session.hpp
//
// Multi-display interactive capture overlay state machine matching original sniplite:
// smart snap, 8-handle resize, 12 annotation tools, Shift constraints, endpoint grab,
// historical restyling, eyedropper sampling, full undo/redo, and zero-upload layers.
//

#include "capture/desktop.hpp"
#include "capture/image.hpp"
#include "capture/magnifier.hpp"
#include "capture/output.hpp"
#include "capture/pages.hpp"
#include "capture/picker.hpp"
#include "capture/recognition.hpp"
#include "capture/rotation.hpp"
#include "capture/selection.hpp"
#include "core/action.hpp"
#include "core/config.hpp"
#include "core/events.hpp"
#include "editor/annotation.hpp"
#include "editor/damage.hpp"
#include "editor/history.hpp"
#include "editor/text.hpp"
#include "platform_types.hpp"
#include "ui/views/capture_bar.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace snip::capture {

// An entry point chooses one purpose before the host presents frame one.
// Committing a selection consumes it. Interrupting a drag keeps it.
enum class Intent : uint8_t {
    edit,
    picker,
    copy,
    record,
    gif,
    long_shot,
    ocr_show,
    ocr_copy,
};

enum class Phase : uint8_t {
    idle,
    choosing,
    dragging_select,
    editing,
    moving_select,
    rotating,
    resizing_select,
    drawing_anno,
    moving_anno,
    grabbing_endpoint,
};

// Complete state for an active multi-display screenshot session.
struct OverlaySession {
    struct Modules {
        bool ocr = false;
    };

    struct CaptureTarget {
        enum class Kind : uint8_t { none, desktop, region };
        Kind kind = Kind::none;
        Rect region{};
    };

    struct BarGrab {
        Point offset{};
        std::optional<Point> before = std::nullopt;
        bool moved = false;
    };

    struct NumberEditor {
        uint32_t original = 0;
        bool replace = true;
    };

    struct DragImage {
        Rect frame{};
        Point start{};
    };

    struct HdrFrame {
        Display source{};
        Rect rect{};
        std::vector<uint32_t> marks;
    };

    const Platform* platform = nullptr;
    config::Config* cfg = nullptr;

    // Process-only bindings never enter the preferences document.
    config::TemporaryKeys temporary{};

    events::Stream stream{};
    Phase phase = Phase::idle;
    Intent intent = Intent::edit;
    Picker picker{};
    // Only completed module installations are exposed to the editor.
    Modules modules{};
    recognition::Panel ocr{};
    bool sampling_color = false;

    DisplayList displays{};
    std::unique_ptr<desktop::View> view{};
    int32_t active_display = 0;
    Rect last_region{};
    Rect last_screen{};

    std::array<Rect, MAX_SNAP_RECTS> snap_rects{};
    size_t snap_count = 0;
    size_t snap_index = 0;
    bool snap_manual = false;
    Point snap_point{};
    bool pin_edit = false;
    Point pin_offset{};
    Point pin_before_drag{};
    std::span<uint32_t> stitch_canvas{};
    bool suppress_first_frame = false;
    std::optional<Rect> requested_selection = std::nullopt;
    CaptureTarget capture_target{};
    CaptureSink sink = nullptr;
    void* sink_ctx = nullptr;
    bool sink_wants_png = true;
    // A scrolling screenshot outlives its overlay. Keep the original
    // selection and waiter separate from unrelated editor sessions.
    std::optional<CaptureReply> scroll_reply = std::nullopt;
    recognition::Recognition detached{};
    std::optional<ui::capture_bar::SizeEditor> size_editor = std::nullopt;
    Rect badge_rect{};
    Rect magnifier_rect{};
    std::optional<Point> bar_position = std::nullopt;
    std::optional<BarGrab> bar_grab = std::nullopt;
    rotation::Rotation rotation{};
    rotation::Rotation rotation_before_drag{};
    std::array<float, 2> resize_fraction{0.0f, 0.0f};

    Point cursor{};
    Point drag_anchor{};
    Rect selection{};
    Rect selection_before_drag{};
    selection::ResizeHandle active_handle = selection::ResizeHandle::none;

    editor::ToolKind active_tool = editor::ToolKind::none;
    ui::capture_bar::Groups groups{};
    std::array<int32_t, 13> custom_sizes{};
    uint32_t stroke_color = 0;
    ui::capture_bar::Popup popup{};
    bool sliding = false;
    uint64_t output_serial = 0;
    std::optional<bool> command_notices = std::nullopt;
    bool capture_notices = true;
    uint64_t revision = 1;
    int32_t handle_size = 0;
    int32_t handle_display = 0;
    float handle_angle = 0.0f;
    std::optional<size_t> recent_brush = std::nullopt;
    double brush_until_ms = 0.0;
    Point original_cursor{};
    selection::ResizeHandle resize_anno = selection::ResizeHandle::none;
    Rect canvas_area{};
    Rect canvas_bounds{};
    bool canvas_tracks_selection = false;
    std::optional<editor::Damage> damage = std::nullopt;
    uint8_t size_index = 1;
    uint8_t color_index = 0;
    editor::FillStyle fill_style = editor::FillStyle::outline;
    editor::LineStyle line_style = editor::LineStyle::solid;
    uint8_t marker_alpha = 230;
    bool random_mosaic = false;
    uint32_t mosaic_seed_counter = 1;
    uint8_t text_style = editor::TEXT_SHADOW;
    int32_t lens_zoom_milli = 3000;

    ui::capture_bar::Hover hover{};
    bool key_focus = false;
    bool tooltip_visible = false;
    std::optional<size_t> picked_anno = std::nullopt;
    bool typing_text = false;
    bool ime_active = false;
    editor::TextCursor text_cursor{};
    bool caption_frame = true;
    bool caption_tail = true;
    bool text_background = true;
    bool alt_held = false;
    bool alt_drag = false;
    bool dragging_caption = false;
    std::optional<NumberEditor> number_editor = std::nullopt;

    // Snapshots borrow the face name for the lifetime of this capture.
    std::vector<std::unique_ptr<char[]>> family_storage;
    std::vector<const char*> family_ptrs;
    const char* family = nullptr;
    editor::GrabPart grab_part = editor::GrabPart::body;
    std::optional<editor::Annotation> edit_snapshot = std::nullopt;
    std::optional<editor::Annotation> live_anno = std::nullopt;
    editor::AnnotationList annotations{};
    ui::capture_bar::ToolbarLayout tb_layout{};

    std::vector<uint32_t> canvas_buf;
    std::vector<uint32_t> drag_buf;
    std::optional<DragImage> drag_image = std::nullopt;
    std::vector<uint32_t> toolbar_buf;
    std::vector<uint32_t> propbar_buf;
    std::vector<uint32_t> handles_buf;
    std::vector<uint32_t> tooltip_buf;
    std::vector<uint32_t> magnifier_buf;
    std::vector<uint32_t> badge_buf;
    bool show_hex = false;

    bool dirty_layers = false;
    bool dirty_canvas = false;
    bool dirty_toolbar = false;
    bool hover_main = false;
    bool hover_prop = false;
    bool dirty_popup = false;
    bool dirty_tooltip = false;
    bool dirty_magnifier = false;
    bool dirty_badge = false;
    int32_t last_badge_w = -1;
    int32_t badge_width = 0;
    int32_t last_badge_h = -1;
    std::optional<int32_t> last_badge_angle = std::nullopt;
    desktop::SourceRange badge_range = desktop::SourceRange::sdr;
    float badge_scale = 0.0f;
    int32_t last_arrow_size = 0;

    OverlaySession() = default;
    OverlaySession(const Platform* plat, config::Config* config_ptr) noexcept
        : platform(plat), cfg(config_ptr) {}

    OverlaySession(const OverlaySession&) = delete;
    OverlaySession& operator=(const OverlaySession&) = delete;

    // Free all retained scratch buffers and annotation history.
    void deinit() noexcept;

    // Return true when an interactive capture overlay is open.
    bool is_active() const noexcept { return phase != Phase::idle; }

    // Native text composition and selection stay in the editing phase.
    // A delayed command must not commit or dismiss either interaction.
    bool settled(uint64_t session) const noexcept;

    bool has_ocr() const noexcept;
    void set_ocr_installed(bool ready_now);

    // Preselect an editable rectangle without presenting a hover preview first.
    bool begin_region(Rect box);

    // An interactive command may finish after the dispatch that opened it.
    // A later command has its own policy, independent of the current overlay.
    bool notices_enabled() const noexcept;

    // Start a new interactive capture session across all monitors.
    bool begin(Intent next_intent);

    // Present the pin and controls together, without a desktop capture or a dimmed first frame.
    bool begin_pin_edit(Rect frame);

    // Losing a monitor is different from a genuine gap in the desktop.
    bool requires_display(Rect bounds) const noexcept;

    bool quick_save_area(Rect area);
    bool capture_to(bool full, const Rect* requested, CaptureSink sink_fn, void* ctx, bool want_png);

    int32_t output_index() const noexcept;
    Rect output_rect() const noexcept;

    // Cancel and close the active capture overlay, releasing capture memory.
    void cancel();

    // Receive asynchronous window/element snap rectangles from platform backend.
    void on_snap_result(int32_t display_index, const Rect* rects, int32_t count);

    // Losing capture is not a click. Finish edits at the last valid
    // canvas point without confirming a selection or a toolbar action.
    void interrupt_pointer();

    // Handle normalized pointer events from any per-display overlay window.
    void on_pointer(const PointerEvent* input);

    void quick_capture();
    void begin_sized();

    bool recall(HistoryCommand cmd) noexcept;

    void show_tooltip();
    bool accepts(ui::capture_bar::ToolbarButtonId id) const noexcept;

    std::string_view hotkey(size_t slot) const noexcept;
    config::Hotkey pin_shortcut() const noexcept;

    // Handle normalized keyboard events while capturing or editing.
    void on_key(const KeyEvent* event);

    void paste_text(std::string_view bytes);
    void on_text_input(std::string_view text_utf8);

    void toggle_pins();
    bool can_leave(ExitSource source, bool editing);

    Cursor cursor_at(int32_t display, Point p) const noexcept;
    int32_t marker_width() const noexcept;

    std::optional<Rect> text_caret(int32_t display) const noexcept;

    void trigger_toolbar_button(ui::capture_bar::ToolbarButtonId btn);

    std::optional<image::Image> build_output_image();
    bool pin_marks(std::span<uint32_t> marks);
    std::optional<image::Image> compose(bool transparent, std::optional<std::span<uint32_t>> target);

    bool finish_quick_save();
    void finish_save();

    bool prepare_hdr(const Display* disp);
    bool has_hdr(const Display* disp) const noexcept;
    desktop::SourceRange source_range() const noexcept;
    float pin_white();
    std::optional<HdrFrame> hdr_frame(const Display* disp);
    std::optional<std::vector<uint8_t>> encode_hdr(const Display* disp);

    void finish_record(bool as_gif);
    bool send_scroll(std::span<const uint32_t> pixels, int32_t width, int32_t height);
    void finish_scroll(actions::CaptureAction action);
    void finish_long_capture();

    void ocr_copied();
    bool recognize_output(const uint32_t* px, int32_t width, int32_t height, bool copy, bool scrolling);
    void dismiss_ocr(bool notify) noexcept;

    void refresh_picker();

    void flush_layers();

private:
    struct Target {
        enum class Kind : uint8_t {
            blank,
            badge,
            typing,
            move,
            resize,
            rotate,
            draw,
            box,
            endpoint,
            item,
        };
        Kind kind = Kind::blank;
        size_t index = 0;
        selection::ResizeHandle handle = selection::ResizeHandle::none;
        editor::GrabPart part = editor::GrabPart::body;
    };

    struct ScreenRegion {
        int32_t index = 0;
        Rect box{};
    };

    enum class Destination : int32_t {
        automatic = 0,
        dialog = 1,
        clipboard = 2,
    };

    enum class CopyMode : uint8_t {
        direct,
        interactive,
    };

    void clear_families() noexcept;
    bool prepare_surface(std::vector<uint32_t>& buf, size_t size, std::vector<uint32_t>& old) noexcept;
    bool prepare_scratch(std::vector<uint32_t>& buf, size_t size) noexcept;
    void release_surfaces() noexcept;
    bool ready(uint64_t session) const noexcept;

    void emit(events::Kind kind, uint32_t detail) noexcept;
    void emit_input(events::Kind kind, uint32_t detail, uint32_t modifiers, float wheel) noexcept;

    ui::capture_bar::PropBarState current_prop_state() const noexcept;
    bool locate_pointer(PointerEvent* event) const noexcept;
    bool begin_capture(bool full, const Rect* requested);
    bool choose_region(Rect box);
    bool enter_desktop();
    void leave_desktop();
    void close_capture(actions::CaptureAction action);
    void setup_initial_layers() noexcept;

    static bool selectable(Rect r) noexcept;
    Rect snap_at(Point p) const noexcept;
    void clear_pressed() noexcept;

    void select_display();
    void accept_selection(bool explicit_command);
    void run_selection(Intent next_intent);
    bool accept_preview(bool explicit_command);
    void remember_capture(image::Image* img, HistoryCommand cmd, bool last_use);
    void restore_region();
    void open_size_editor();
    void close_size_editor(bool apply);

    void set_hover(ui::capture_bar::Hover next, bool immediate) noexcept;
    void update_popup_hover(bool immediate) noexcept;
    ui::capture_bar::Actions actions() const noexcept;
    void step_focus(bool backwards) noexcept;
    bool focus_key(const KeyEvent* event);
    bool matches(const KeyEvent* event, config::HotkeySlot slot) const noexcept;

    void measure_text(editor::Annotation* anno) const noexcept;
    void place_caption(editor::Annotation* a) const noexcept;
    bool replace_text(std::string_view text);
    bool confirm_leave(ExitSource source, bool editing);
    void leave(ExitSource source);
    void unwind_or_cancel(bool right);
    bool is_editing_text() const noexcept;
    bool empty_caption() const noexcept;

    static Point constrain_end_point(editor::ToolKind tool, Point start, Point cur, bool shift) noexcept;
    void changed_annotation(editor::Damage before, const editor::Annotation* a, float scale) noexcept;
    void update_rotation(uint32_t modifiers) noexcept;
    void move_pin(Point offset) noexcept;
    static int32_t pin_axis(int32_t target, int32_t extent, int32_t start, int32_t end, int32_t controls) noexcept;
    Rect control_bounds() const noexcept;

    void handle_pointer_move(const PointerEvent* event);
    bool over_bar(Point p) const noexcept;
    std::optional<Target> annotation_target(Point p, bool text_only) const noexcept;
    bool continuing_brush() const noexcept;
    Target canvas_target(Point p) const noexcept;

    std::optional<uint32_t> choose_ink(uint32_t initial);
    void activate_bar_item(ui::capture_bar::Hover hit);
    void handle_pointer_down(const PointerEvent* event);
    void handle_pointer_up(const PointerEvent* event);
    void finish_drag(bool released);
    bool contains_cursor() const noexcept;
    void move_annotation(editor::Annotation* a, int32_t dx, int32_t dy) const noexcept;
    void end_number(bool accept);
    void handle_double_click();
    void handle_wheel(const PointerEvent* event);

    bool scale_text(editor::Annotation* a, int32_t dx, int32_t dy);
    void step_size(int32_t step);
    void adjust_size(const ui::capture_bar::PropBarState& state, int32_t value);
    void set_size(editor::ToolKind tool, int32_t size);
    void move_slider(int32_t x);
    void end_slider();
    void step_popup(bool next) noexcept;
    void discard_draft() noexcept;
    void select_tool(editor::ToolKind tool) noexcept;
    void remember(editor::ToolKind tool) noexcept;
    void choose_popup(uint16_t row);

    editor::Annotation* edit_layer(size_t idx);
    void apply_size_preset(uint8_t sz);
    void match_swatch(uint32_t color) noexcept;
    void apply_color_swatch(uint8_t col_idx);

    static void add_family(void* ctx, const char* name) noexcept;
    void font_popup();
    void trigger_prop_action(ui::capture_bar::PropActionId act);
    void sample_color_into_swatch();
    void place_text_cursor(bool extend) noexcept;
    Rect caret_rect(size_t idx) const noexcept;
    void begin_typing(size_t idx) noexcept;
    void start_live_annotation();
    void nudge_active(int32_t dx, int32_t dy, bool ctrl, bool shift);

    Display* ensure_cpu_pixels() noexcept;
    image::Scene scene() const noexcept;
    Size badge_size() const noexcept;

    void confirm_image();
    void finish_copy(CopyMode mode);
    Rect source_bounds(const Display* disp) const noexcept;
    void end_output(Destination dest);
    bool output(Destination dest);
    bool write_output(Destination dest);
    void finish_pin();

    static bool usable_region(Rect area) noexcept;
    std::optional<ScreenRegion> capture_region() const noexcept;
    void finish_ocr(bool copy_only);
    void follow_ocr();
    static void panel_result(const char* text, size_t len, bool ok, void* ctx) noexcept;

    Point display_cursor() const noexcept;
    std::optional<Display> picker_source(Point* point) noexcept;
    std::optional<uint32_t> cursor_color() noexcept;
    void copy_cursor_color();
    bool covers_text(Rect frame, float scale) const noexcept;

    using UploadFn = decltype(Platform::layer_upload_dirty);
    using SetBoxFn = decltype(Platform::layer_set_box);
    void tilt_badge(Rect full, float scale, LayerHandle badge, LayerHandle direction, UploadFn upload, SetBoxFn set_box);
    bool moving_image(float scale, void* ctx, LayerHandle layer, UploadFn upload, SetBoxFn set_box);
    void finish_frame(bool updated);

    bool capture_edit_snapshot(size_t idx);
    void commit_edit_snapshot();
    void clear_edit_snapshot() noexcept;
    void clear_live_anno() noexcept;

    static void snap_trampoline(int32_t display_index, const Rect* rects, int32_t rect_count, void* user_data) noexcept;
};

} // namespace snip::capture
