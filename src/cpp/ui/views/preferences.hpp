#pragma once

#include "core/action.hpp"
#include "core/config.hpp"
#include "core/i18n.hpp"
#include "core/update.hpp"
#include "graphics/draw.hpp"
#include "platform_types.hpp"
#include "ui/controls/glyphs.hpp"
#include "ui/controls/scrollbar.hpp"
#include "ui/layout.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace snip::ui::prefs_view {

inline constexpr double RIPPLE_MS = 320.0;

// OS host action codes returned by mouse clicks on native-action buttons.
enum class HostAction : uint32_t {
    none              = 0,
    open_github       = 1,
    open_config_dir   = 2,
    open_ini_file     = 3,
    check_update      = 8,
    choose_save_dir   = 9,
    choose_rec_dir    = 10,
    choose_config_dir = 11,
    install_update    = 12,
    manual_update     = 13,
    install_ocr       = 14,
    remove_ocr        = 15,
    apply_field       = 16,
    reset_field       = 17,
    mcp_copy_config   = 28,
    clear_history     = 29,
    ocr_space_key     = 30,
    ocr_vision_key    = 31,
    clear_ocr_key     = 32,
};

// Quantize before requesting a repaint. The status text remains visible
// while the host verifies and installs the completed file.
struct Download {
    bool known = false;
    uint32_t amount = 0;
    uint8_t step = 0;

    bool set(uint32_t received, uint32_t total, bool base) noexcept;
    std::string_view label(char* buf, size_t cap) const noexcept;
};

enum class WidgetKind : uint8_t {
    nav,
    title,
    heading,
    text,
    progress,
    checkbox,
    radio,
    combo,
    button,
    hotkey,
    help,
};

enum class WidgetId : uint16_t {
    none = 0,
    // Navigation pages 0..9
    nav_general     = 10,
    nav_capture     = 11,
    nav_pin         = 12,
    nav_record      = 13,
    nav_picker      = 14,
    nav_ocr         = 15,
    nav_hotkeys     = 16,
    nav_permissions = 17,
    nav_update      = 18,
    nav_about       = 19,
    // General
    lang_combo        = 100,
    theme_combo       = 101,
    show_tray         = 102,
    autostart         = 103,
    open_capture      = 104,
    open_cfg_dir      = 105,
    open_cfg_ini      = 106,
    choose_config_dir = 107,
    mcp_enabled,
    mcp_copy_config,
    // Capture
    also_save            = 200,
    name_rule            = 201,
    app_name             = 202,
    exit_ask             = 203,
    detect_mode          = 204,
    rotate_sel           = 205,
    remember_tools       = 206,
    uniform_arrow        = 207,
    engine_primary       = 208,
    engine_gdi           = 209,
    choose_save_dir      = 210,
    app_title            = 211,
    hdr_output           = 212,
    image_format         = 213,
    quick_save_selection = 214,
    // Pin
    pin_top    = 300,
    pin_text   = 301,
    pin_border = 302,
    pin_shadow = 303,
    keep_history,
    clear_history,
    // Record
    rec_follow          = 400,
    rec_custom          = 401,
    rec_format          = 402,
    rec_fps             = 403,
    rec_quality         = 404,
    rec_border          = 405,
    rec_cursor          = 406,
    rec_jump_keys       = 407,
    choose_rec_dir      = 408,
    rec_rate            = 409,
    rec_audio           = 410,
    rec_click_fx        = 411,
    rec_toolbar         = 412,
    rec_include_toolbar = 413,
    rec_hdr             = 414,
    // Color Picker
    pick_hex       = 500,
    pick_rgb       = 501,
    pick_live      = 502,
    pick_jump_keys = 503,
    // OCR
    ocr_enabled = 600,
    ocr_table   = 601,
    ocr_install,
    ocr_remove,
    ocr_engine,
    ocr_language,
    ocr_accurate,
    ocr_model,
    clear_ocr_key,
    // Hotkeys
    hk_slot_0  = 700,
    hk_slot_1  = 701,
    hk_slot_2  = 702,
    hk_slot_3  = 703,
    hk_slot_4  = 704,
    hk_slot_5  = 705,
    hk_slot_6  = 706,
    hk_slot_7  = 707,
    hk_slot_8  = 708,
    hk_slot_9  = 709,
    hk_slot_10 = 710,
    hk_slot_11,
    hk_slot_12,
    hk_copy,
    hk_save,
    hk_pin,
    hk_ocr,
    hk_ocr_copy,
    hk_long,
    hk_record,
    hk_gif,
    hk_size,
    hk_undo,
    hk_redo,
    hk_all,
    hk_rect,
    hk_ellipse,
    hk_line,
    hk_arrow,
    hk_pen,
    hk_marker,
    hk_mosaic,
    hk_text,
    hk_number,
    hk_spot,
    hk_lens,
    hk_color,
    hk_fullscreen = 740,
    field_apply,
    hk_priority,
    // Update & About
    upd_check = 900,
    upd_install,
    upd_auto,
    upd_manual,
    about_github     = 950,
    restore_defaults = 999,
};

struct Widget {
    WidgetKind kind = WidgetKind::text;
    WidgetId id = WidgetId::none;
    Rect rect{};
    std::string_view label{};
    std::string_view value_text{};
    std::string_view hint{};
    controls::NavGlyph glyph = controls::NavGlyph::general;
    bool checked = false;
    bool selected = false;
    bool enabled = true;
    std::span<const std::string_view> choices{};
    size_t choice_idx = 0;
    bool in_rail = false;
};

struct RippleState {
    bool active = false;
    WidgetId widget_id = WidgetId::none;
    float click_x = 0.0f;
    float click_y = 0.0f;
    double began_ms = 0.0;
};

// Complete state for the shared custom-drawn Preferences canvas.
struct PrefsUi {
    uint32_t active_page = 0;
    int32_t scroll_y = 0;
    int32_t max_scroll = 0;
    WidgetId hovered_id = WidgetId::none;
    int32_t hovered_help_idx = -1;
    WidgetId open_combo_id = WidgetId::none;
    int32_t hovered_combo_row = -1;
    int32_t recording_hk_slot = -1;
    config::TemporaryKeys* temporary = nullptr;
    bool hotkey_conflict = false;
    bool hotkey_reserved = false;
    char editor_labels[actions::EDITOR_COUNT][32]{};
    uint32_t unavailable_hotkeys = 0;
    bool dragging_scroll = false;
    int32_t drag_offset = 0;
    char version_label[96]{};
    char umi_notice[128]{};
    std::string_view choice_labels[24]{};
    size_t choice_count = 0;
    bool editing_rate = false;
    char rate_buf[8]{};
    size_t rate_len = 0;
    char config_path[1024]{};
    RippleState ripple{};
    int ocr_state = 0;
    Download ocr_progress{};
    Download update_progress{};
#ifdef __APPLE__
    bool include_permissions_page = true;
#else
    bool include_permissions_page = false;
#endif
    bool click_effects_available = true;
#ifdef _WIN32
    bool rec_hdr_available = true;
#else
    bool rec_hdr_available = false;
#endif
    int32_t last_width = 740;
    int32_t last_height = 520;
    float last_scale = 1.0f;
    Rect permission_rect{};
    Rect field_rect{};
    HostAction field = HostAction::none;
    update::State update{};
    Widget widgets[96]{};
    size_t widget_count = 0;

    // Dismiss temporary input modes when the host window loses focus.
    void blur() noexcept;

    // Switch active page and reset scroll/dropdown state.
    void set_page(uint32_t page_index) noexcept;

    // Rebuild the exact 1:1 widget tree for the current page, viewport, and DPI scale.
    void layout(
        const config::Config* cfg,
        const Platform* platform,
        int32_t width,
        int32_t height,
        float scale) noexcept;

    // Native text controls are on top of the canvas. Hide a covered field
    // without discarding the uncommitted text in the host.
    Rect native_field_rect() const noexcept;

    Cursor cursor_at(int32_t x, int32_t y) const noexcept;

    // Handle pointer move, down, up, or scroll wheel; returns optional OS host action.
    HostAction on_mouse(
        config::Config* cfg,
        PointerKind kind,
        int32_t x,
        int32_t y,
        float wheel_y,
        double now_ms,
        bool* out_config_changed) noexcept;

    // Handle normalized A-Z, 0-9 and function keys while editing a shortcut.
    bool on_key(
        config::Config* cfg,
        uint32_t key,
        uint32_t mods,
        bool* out_config_changed) noexcept;

    void commit_rate(config::Config* cfg, bool* changed) noexcept;

    // Render the entire Preferences window into a top-down BGRA buffer.
    // Returns true if a 320ms ink ripple is still animating and needs another frame.
    bool render(
        const config::Config* cfg,
        const Platform* platform,
        uint32_t* out_bgra,
        int32_t width,
        int32_t height,
        float scale,
        double now_ms) noexcept;

    // A timer tick can repaint only the animated widget on the previous frame.
    // All input, size and theme changes still request a complete layout.
    bool render_frame(
        const config::Config* cfg,
        const Platform* platform,
        uint32_t* out_bgra,
        int32_t width,
        int32_t height,
        float scale,
        double now_ms,
        Rect* pulse) noexcept;

private:
    static int32_t dip(float scale, float v) noexcept;
    static int32_t rail_width(int32_t width, float scale) noexcept;
    static int32_t measure_label_w(const Platform* platform, const Font* font, std::string_view label, float scale) noexcept;
    static Rows combo_rows(Rect pop, float scale) noexcept;

    Widget* next_widget() noexcept;
    void add_heading(int32_t x, int32_t* y, int32_t w, float scale, std::string_view label) noexcept;
    void add_heading_help(const Platform* platform, int32_t x, int32_t* y, int32_t w, float scale, std::string_view label, std::string_view hint) noexcept;
    void add_progress(int32_t x, int32_t* y, int32_t w, float scale) noexcept;
    void add_text(int32_t x, int32_t* y, int32_t w, float scale, std::string_view label) noexcept;
    void add_choice(WidgetKind kind, int32_t x, int32_t* y, int32_t w, int32_t row_h, int32_t gap, WidgetId id, std::string_view label, bool checked) noexcept;
    void add_check_help(const Platform* platform, int32_t x, int32_t* y, int32_t w, int32_t row_h, int32_t gap, float scale, WidgetId id, std::string_view label, bool checked, std::string_view hint) noexcept;
    void add_row_help(int32_t hx, int32_t y, int32_t row_h, float scale, std::string_view hint) noexcept;
    void add_radio_pair(int32_t x, int32_t* y, int32_t w, int32_t row_h, int32_t gap, float scale, WidgetId id1, std::string_view l1, bool c1, WidgetId id2, std::string_view l2, bool c2) noexcept;
    std::span<const std::string_view> options(i18n::Locale locale, std::span<const i18n::StringId> labels) noexcept;
    std::span<const std::string_view> languages(i18n::Locale locale) noexcept;
    void add_combo(int32_t x, int32_t* y, int32_t split, int32_t field_w, int32_t row_h, int32_t gap, WidgetId id, std::string_view label, std::span<const std::string_view> choices, size_t cur) noexcept;
    void add_button(int32_t x, int32_t* y, int32_t w, int32_t row_h, int32_t gap, WidgetId id, std::string_view label) noexcept;
    void add_path(int32_t x, int32_t* y, int32_t w, int32_t row_h, int32_t gap, float scale, WidgetId id, std::string_view path, i18n::Locale locale) noexcept;
    void add_button_pair(int32_t x, int32_t* y, int32_t w, int32_t row_h, int32_t gap, float scale, WidgetId id1, std::string_view l1, WidgetId id2, std::string_view l2) noexcept;

    void start_ripple(WidgetId id, int32_t x, int32_t y, double now_ms) noexcept;
    Rect combo_popup_rect(const Widget* w) const noexcept;
    controls::Scrollbar scrollbar() const noexcept;
    std::optional<size_t> widget_at(int32_t x, int32_t y) const noexcept;

    void apply_toggle(config::Config* cfg, WidgetId id) noexcept;
    void apply_combo_choice(config::Config* cfg, WidgetId id, size_t idx) noexcept;
    HostAction apply_button(config::Config* cfg, WidgetId id, bool* out_changed) noexcept;
    void paint_ripple(const graphics::draw::Surface* surf, Rect box, uint32_t ink_rgb, double progress, float scale) const noexcept;
};

} // namespace snip::ui::prefs_view
