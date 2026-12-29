#include "ui/views/preferences.hpp"

#include "features.hpp"
#include "graphics/pixel.hpp"
#include "record/settings.hpp"
#include "ui/animation.hpp"
#include "ui/controls/check.hpp"
#include "ui/metrics.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace snip::ui::prefs_view {
namespace {

using graphics::draw::Surface;
using i18n::StringId;

inline constexpr int32_t kComboRowDip = 30;

inline constexpr std::array<std::string_view, 7> kOcrModels = {
    "PP-OCRv6 Tiny",
    "PP-OCRv6 Small",
    "PP-OCRv5 Korean",
#ifdef __APPLE__
    "Apple Vision",
#else
    "Windows OCR",
#endif
    "Umi-OCR",
    "OCR.space",
    "Google Cloud Vision",
};

inline constexpr std::array<std::string_view, 2> kOutputOpts = { "SDR", "HDR (PNG)" };
inline constexpr std::array<std::string_view, 2> kImageOpts  = { "PNG", "JPG" };
inline constexpr std::array<std::string_view, 7> kNameOpts   = {
    "sniplite_yyyy-MM-dd_HH-mm-ss",
    "sniplite_yyyyMMdd_HHmmss",
    "Screenshot_yyyy-MM-dd_HH-mm-ss",
    "Screenshot_yyyyMMdd_HHmmss",
    "yyyy-MM-dd_HH-mm-ss",
    "yyyyMMdd_HHmmss",
    "yyyyMMddHHmmss",
};
inline constexpr std::array<std::string_view, 7> kFpsOpts = {
    "10 FPS", "15 FPS", "24 FPS", "25 FPS", "30 FPS", "50 FPS", "60 FPS",
};
inline constexpr std::array<std::string_view, 3> kFmtOptsHdr = { "MP4 (HEVC)", "GIF", "WMV (WMV9)" };
inline constexpr std::array<std::string_view, 3> kFmtOptsSdr = { "MP4 (H.264)", "GIF", "WMV (WMV9)" };
inline constexpr std::array<std::string_view, 2> kRecHdrOpts = { "SDR", "HDR" };
inline constexpr std::array<std::string_view, 2> kOcrSpaceOpts  = { "Engine 2", "Engine 3" };
inline constexpr std::array<std::string_view, 2> kOcrVisionOpts = { "Text", "Document" };

struct FlatButton {
    int32_t inset = 0;
    float radius = 0.0f;

    Rect paint(const Surface* s, Rect bounds, std::optional<uint32_t> bg) const noexcept {
        const Rect face = rect_inflate(bounds, -inset);
        if (bg.has_value()) {
            if (radius == 0.0f) {
                graphics::draw::fill_rect(s, face, *bg);
            } else {
                graphics::draw::fill_rounded_rect(s, face, radius, *bg, 255);
            }
        }
        return face;
    }
};

// Rasterize UTF-8 label vertically centered (and optionally horizontally centered) inside box.
void draw_text_aligned(
    const Surface* surf,
    const Platform* platform,
    const Font* font,
    std::string_view text,
    Rect box,
    uint32_t color_rgb,
    bool center_x) noexcept {
    if (text.empty() || rect_is_empty(rect_intersect(box, surf->clip))) return;
    if (!platform || !platform->text_measure || !platform->text_rasterize) return;
    const auto measure_fn = platform->text_measure;
    const auto rast_fn = platform->text_rasterize;

    std::string_view label = text;
    Size sz = measure_fn(platform->context, font, label.data(), label.size());
    // Keep the filename and its nearest directories visible on long paths.
    char compact[1028];
    if (sz.width > rect_width(box) && text.size() <= 1024 &&
        (text[0] == '/' || text[0] == '\\' || (text.size() > 1 && text[1] == ':'))) {
        constexpr std::string_view dots = "\xE2\x80\xA6";
        std::memcpy(compact, dots.data(), dots.size());
        size_t lo = 0;
        size_t hi = text.size();
        const int32_t room = rect_width(box) - measure_fn(platform->context, font, dots.data(), dots.size()).width;
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            while (mid > lo && (static_cast<uint8_t>(text[mid]) & 0xC0u) == 0x80u) --mid;
            if (measure_fn(platform->context, font, text.data() + mid, text.size() - mid).width <= room) {
                hi = mid;
            } else {
                lo = mid + 1;
                while (lo < hi && (static_cast<uint8_t>(text[lo]) & 0xC0u) == 0x80u) ++lo;
            }
        }
        const size_t tail = text.size() - lo;
        std::memcpy(compact + dots.size(), text.data() + lo, tail);
        label = std::string_view(compact, dots.size() + tail);
        sz = measure_fn(platform->context, font, label.data(), label.size());
    }
    const int32_t max_w = std::min(sz.width, std::max(rect_width(box), 1));
    const int32_t max_h = std::min(sz.height, std::max(rect_height(box), 1));
    if (max_w <= 0 || max_h <= 0) return;

    uint8_t alpha_buf[64 * 1024];
    const size_t needed = static_cast<size_t>(max_w) * static_cast<size_t>(max_h);
    if (needed > sizeof(alpha_buf)) return;
    std::memset(alpha_buf, 0, needed);
    rast_fn(platform->context, font, label.data(), label.size(), alpha_buf, max_w, max_h, max_w);

    const int32_t tx = center_x ? (box.left + box.right - max_w) / 2 : box.left;
    const int32_t ty = (box.top + box.bottom - max_h) / 2;
    graphics::draw::draw_alpha_mask(surf, tx, ty, alpha_buf, max_w, max_h, max_w, color_rgb, 255);
}

} // namespace

bool Download::set(uint32_t received, uint32_t total, bool base) noexcept {
    const bool new_known = (total != 0 && received <= total);
    const uint32_t new_amount = new_known
        ? static_cast<uint32_t>((static_cast<uint64_t>(received) * 100u) / total)
        : (received / 1024u);
    const uint8_t new_step = base ? 1u : (step != 0u ? 2u : 0u);
    if (new_known == known && new_step == step) {
        if (new_amount == amount) return false;
        if (!new_known && new_amount >= 1024u && amount >= 1024u &&
            (new_amount * 10u) / 1024u == (amount * 10u) / 1024u) {
            return false;
        }
    }
    known = new_known;
    amount = new_amount;
    step = new_step;
    return true;
}

std::string_view Download::label(char* buf, size_t cap) const noexcept {
    const char* prefix = "";
    if (step == 1) prefix = "1/2   ";
    else if (step == 2) prefix = "2/2   ";
    int n = 0;
    if (known) {
        n = std::snprintf(buf, cap, "%s%u%%", prefix, amount);
    } else if (amount < 1024u) {
        n = std::snprintf(buf, cap, "%s%u KiB", prefix, amount);
    } else {
        n = std::snprintf(buf, cap, "%s%u.%u MiB", prefix, amount / 1024u, ((amount % 1024u) * 10u) / 1024u);
    }
    if (n <= 0) return {};
    const size_t len = std::min(static_cast<size_t>(n), cap > 0 ? cap - 1 : 0);
    return std::string_view(buf, len);
}

int32_t PrefsUi::dip(float scale, float v) noexcept {
    return ui::px(v, scale);
}

int32_t PrefsUi::rail_width(int32_t width, float scale) noexcept {
    return std::min(dip(scale, 146.0f), std::max(dip(scale, 84.0f), width / 4));
}

void PrefsUi::blur() noexcept {
    open_combo_id = WidgetId::none;
    hovered_id = WidgetId::none;
    hovered_combo_row = -1;
    hovered_help_idx = -1;
    recording_hk_slot = -1;
    dragging_scroll = false;
    editing_rate = false;
    hotkey_conflict = false;
    hotkey_reserved = false;
}

void PrefsUi::set_page(uint32_t page_index) noexcept {
    active_page = actions::page_available(page_index) ? std::min(page_index, 9u) : 0u;
    scroll_y = 0;
    blur();
}

Widget* PrefsUi::next_widget() noexcept {
    if (widget_count >= std::size(widgets)) return nullptr;
    Widget* w = &widgets[widget_count++];
    *w = Widget{};
    return w;
}

int32_t PrefsUi::measure_label_w(const Platform* platform, const Font* font, std::string_view label, float scale) noexcept {
    if (platform && platform->text_measure) {
        return platform->text_measure(platform->context, font, label.data(), label.size()).width;
    }
    return dip(scale, static_cast<float>(label.size()) * 8.0f);
}

void PrefsUi::layout(
    const config::Config* cfg,
    const Platform* platform,
    int32_t width,
    int32_t height,
    float scale) noexcept {
    last_width = width;
    last_height = height;
    last_scale = scale;
    widget_count = 0;
    permission_rect = Rect{};
    field_rect = Rect{};
    field = HostAction::none;

    const i18n::Locale locale{cfg->active_language()};
    choice_count = 0;
    const int32_t rail_w = rail_width(width, scale);
    const int32_t nav_pad_x = dip(scale, 6.0f);
    const int32_t nav_slots = include_permissions_page ? 10 : 9;
    const int32_t nav_h = std::min(dip(scale, 39.0f), std::max(1, (height - dip(scale, 12.0f)) / nav_slots));

    int32_t ny = dip(scale, 6.0f);
    for (uint32_t page = 0; page < 10; ++page) {
        if (!actions::page_available(page) || (page == 7 && !include_permissions_page)) continue;
        if (Widget* w = next_widget()) {
            w->kind = WidgetKind::nav;
            w->id = static_cast<WidgetId>(static_cast<uint16_t>(WidgetId::nav_general) + page);
            w->rect = Rect{nav_pad_x, ny, rail_w - nav_pad_x, ny + nav_h};
            w->label = locale.tr(static_cast<StringId>(page));
            w->glyph = static_cast<controls::NavGlyph>(page);
            w->selected = (active_page == page);
            w->in_rail = true;
        }
        ny += nav_h;
    }

    // Right-hand scrollable paper pane layout matching preferences_pages.inc.
    const int32_t pad = dip(scale, 26.0f);
    const int32_t x0 = rail_w + pad;
    const int32_t pane_w = std::max(width - rail_w - pad * 2 - dip(scale, 17.0f), dip(scale, 240.0f));
    const int32_t gap = dip(scale, 5.0f);
    const int32_t row_h = dip(scale, 31.0f);
    const int32_t btn_w = std::min(pane_w, dip(scale, 230.0f));
    const int32_t split = std::min((pane_w * 46) / 100, dip(scale, 230.0f));
    const int32_t field_w = std::min(pane_w - split, dip(scale, 370.0f));
    int32_t y = dip(scale, 18.0f) - scroll_y;

    // Page title (23pt semibold).
    const std::string_view page_title = locale.tr(static_cast<StringId>(active_page));
    if (Widget* w = next_widget()) {
        w->kind = WidgetKind::title;
        w->rect = Rect{x0, y, x0 + pane_w, y + dip(scale, 36.0f)};
        w->label = page_title;
    }
    y += dip(scale, 41.0f);

    switch (active_page) {
        case 0: {
            // PG_GENERAL
            y += dip(scale, 12.0f);
            add_heading(x0, &y, pane_w, scale, locale.tr(StringId::interface));
            add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::lang_combo, locale.tr(StringId::language),
                      languages(locale), static_cast<size_t>(static_cast<int32_t>(cfg->language)));
            static constexpr StringId kThemeIds[] = { StringId::ui_auto, StringId::light, StringId::dark };
            add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::theme_combo, locale.tr(StringId::theme),
                      options(locale, kThemeIds), static_cast<size_t>(static_cast<int32_t>(cfg->theme)));

            y += dip(scale, 10.0f);
            add_heading(x0, &y, pane_w, scale, locale.tr(StringId::startup));
            add_check_help(
                platform, x0, &y, pane_w, row_h, gap, scale, WidgetId::show_tray,
                include_permissions_page ? locale.tr(StringId::show_menu_bar_icon) : locale.tr(StringId::show_tray_icon),
                cfg->show_tray_icon,
                include_permissions_page ? locale.tr(StringId::right_click_a_pin_to) : locale.tr(StringId::right_click_a_pin_to_other));
            add_check_help(
                platform, x0, &y, pane_w, row_h, gap, scale, WidgetId::autostart,
                locale.tr(StringId::launch_at_system_login), cfg->autostart,
                locale.tr(StringId::portable_autostart_hint));
            add_check_help(
                platform, x0, &y, pane_w, row_h, gap, scale, WidgetId::open_capture,
                locale.tr(StringId::start_capture_immediately_when_launched), cfg->open_capture_on_launch,
                locale.tr(StringId::launch_to_capture_login_starts));

            y += dip(scale, 10.0f);
            if constexpr (features::mcp) {
                int32_t row = y;
                add_check_help(
                    platform, x0, &y, pane_w, row_h, gap, scale, WidgetId::mcp_enabled,
                    locale.tr(StringId::mcp_enabled), cfg->mcp_enabled, locale.tr(StringId::mcp_hint));
                if (cfg->mcp_enabled) {
                    add_button(x0 + split, &row, field_w, row_h, gap, WidgetId::mcp_copy_config, locale.tr(StringId::mcp_copy_config));
                }
                y += dip(scale, 10.0f);
            }
            add_heading_help(platform, x0, &y, pane_w, scale, locale.tr(StringId::configuration), locale.tr(StringId::load_existing_settings_or_copy));
            if (config_path[0] != '\0') {
                add_path(x0, &y, pane_w, row_h, gap, scale, WidgetId::choose_config_dir,
                         std::string_view(config_path, strnlen(config_path, sizeof(config_path))), locale);
            }
            add_button_pair(x0, &y, pane_w, row_h, gap, scale,
                            WidgetId::open_cfg_dir, locale.tr(StringId::open_config_folder),
                            WidgetId::open_cfg_ini, locale.tr(StringId::open_config_file));
            break;
        }
        case 1: {
            // PG_CAPTURE
            add_path(x0, &y, pane_w, row_h, gap, scale, WidgetId::choose_save_dir, cfg->output_dir(false), locale);
            add_check_help(platform, x0, &y, pane_w, row_h, gap, scale, WidgetId::quick_save_selection,
                           locale.tr(StringId::quick_save_selection), cfg->quick_save_selection,
                           locale.tr(StringId::quick_save_hint));
            add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::also_save,
                       locale.tr(StringId::also_save_to_file_when), cfg->also_save_on_copy);
            add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::image_format,
                      locale.tr(StringId::pref_image_format), kImageOpts,
                      cfg->default_format == SNIP_FORMAT_JPEG ? 1u : 0u);
            add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::hdr_output,
                      locale.tr(StringId::hdr_output_mode), kOutputOpts, cfg->hdr_output ? 1u : 0u);

            y += dip(scale, 12.0f);
            add_heading(x0, &y, pane_w, scale, locale.tr(StringId::file_name));
            add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::name_rule,
                      locale.tr(StringId::file_naming), kNameOpts,
                      static_cast<size_t>(std::clamp(cfg->file_name_rule, 0, 6)));
            add_choice(WidgetKind::checkbox, x0, &y, split - gap, row_h, gap, WidgetId::app_name,
                       locale.tr(StringId::prefix_file_name_with), cfg->app_name_prefix);
            y -= row_h + gap;
            static constexpr StringId kAppTitleIds[] = { StringId::app_name, StringId::window_title };
            add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::app_title, "",
                      options(locale, kAppTitleIds), static_cast<size_t>(std::max(0, cfg->app_title_mode)));
            if (widget_count > 0) widgets[widget_count - 1].enabled = cfg->app_name_prefix;

            y += dip(scale, 10.0f);
            add_heading(x0, &y, pane_w, scale, locale.tr(StringId::capture_behavior));
            static constexpr StringId kExitAskIds[] = {
                StringId::never, StringId::ask_on_esc, StringId::ask_on_right_click, StringId::ask_on_both,
            };
            add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::exit_ask,
                      locale.tr(StringId::exit_confirmation), options(locale, kExitAskIds),
                      static_cast<size_t>(static_cast<int32_t>(cfg->exit_ask)));
            if (include_permissions_page) {
                const Font font{14.0f * scale, false, false, false, nullptr};
                const int32_t label_w = measure_label_w(platform, &font, locale.tr(StringId::auto_detection), scale);
                if (label_w + dip(scale, 32.0f) <= split) {
                    add_row_help(x0 + label_w + dip(scale, 4.0f), y, row_h, scale, locale.tr(StringId::detect_accessibility));
                }
            }
            static constexpr StringId kDetectIds[] = {
                StringId::windows_controls, StringId::whole_windows, StringId::smart_ui_elements,
            };
            add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::detect_mode,
                      locale.tr(StringId::auto_detection), options(locale, kDetectIds),
                      static_cast<size_t>(static_cast<int32_t>(cfg->detect_mode)));
            add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::rotate_sel,
                       locale.tr(StringId::allow_rotating_capture_selection), cfg->rotate_selection);
            add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::remember_tools,
                       locale.tr(StringId::remember_last_annotation_tool_styles), cfg->remember_tools);

            if (!include_permissions_page) {
                y += dip(scale, 10.0f);
                add_heading_help(platform, x0, &y, pane_w, scale, locale.tr(StringId::mode), locale.tr(StringId::use_fast_dxgi_by_default));
                add_radio_pair(x0, &y, pane_w, row_h, gap, scale,
                               WidgetId::engine_primary, locale.tr(StringId::fast_dxgi), !cfg->capture_gdi,
                               WidgetId::engine_gdi, locale.tr(StringId::low_memory_gdi), cfg->capture_gdi);
            }
            break;
        }
        case 2: {
            // PG_PIN
            add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::pin_top,
                       locale.tr(StringId::keep_pinned_windows_always_on), cfg->pin_always_on_top);
            add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::pin_text,
                       locale.tr(StringId::allow_pinning_plain_clipboard_text), cfg->pin_text_enabled);
            add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::pin_border,
                       locale.tr(StringId::pin_border), cfg->pin_border);
            add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::pin_shadow,
                       locale.tr(StringId::pin_shadow), cfg->pin_shadow);
            y += dip(scale, 10.0f);
            add_heading_help(platform, x0, &y, pane_w, scale, locale.tr(StringId::capture_history), locale.tr(StringId::history_hint));
            const std::string_view hint = locale.tr(cfg->cache_history_on_disk ? StringId::history_disk_hint : StringId::history_memory_hint);
            add_check_help(platform, x0, &y, pane_w, row_h, gap, scale, WidgetId::keep_history,
                           locale.tr(StringId::keep_history), cfg->keep_history, hint);
            add_button(x0, &y, dip(scale, 176.0f), row_h, gap, WidgetId::clear_history, locale.tr(StringId::clear_history));
            break;
        }
        case 3: {
            if constexpr (features::record) {
                // PG_RECORD
                add_heading(x0, &y, pane_w, scale, locale.tr(StringId::recording_folder));
                add_choice(WidgetKind::radio, x0, &y, pane_w, row_h, gap, WidgetId::rec_follow,
                           locale.tr(StringId::follow_screenshot_save_folder), cfg->rec_follow_save_dir);
                add_text(x0, &y, pane_w, scale, cfg->output_dir(false));
                add_choice(WidgetKind::radio, x0, &y, pane_w, row_h, gap, WidgetId::rec_custom,
                           locale.tr(StringId::use_custom_folder), !cfg->rec_follow_save_dir);

                if (!cfg->rec_follow_save_dir) {
                    add_path(x0, &y, pane_w, row_h, gap, scale, WidgetId::choose_rec_dir, cfg->output_dir(true), locale);
                }
                y += dip(scale, 8.0f);
                const bool hdr = rec_hdr_available && cfg->rec_hdr;
                const std::span<const std::string_view> fmt_opts(
                    hdr ? kFmtOptsHdr.data() : kFmtOptsSdr.data(), record::kRecFormatCount);
                add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::rec_format,
                          locale.tr(StringId::recording_format), fmt_opts,
                          static_cast<size_t>(static_cast<int32_t>(cfg->rec_format)));
                add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::rec_hdr,
                          locale.tr(StringId::hdr_video_format), kRecHdrOpts,
                          (hdr && cfg->rec_format == config::RecFormat::mp4) ? 1u : 0u);
                if (widget_count > 0) {
                    widgets[widget_count - 1].enabled = rec_hdr_available && cfg->rec_format == config::RecFormat::mp4;
                }
                if (!rec_hdr_available) {
                    add_text(x0, &y, pane_w, scale, locale.tr(StringId::hdr_record_unsupported));
                } else if (cfg->rec_format != config::RecFormat::mp4) {
                    add_text(x0, &y, pane_w, scale, locale.tr(StringId::hdr_record_mp4));
                }
                const auto rates = record::rec_format_rates(cfg->rec_format);
                add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::rec_fps,
                          locale.tr(StringId::frame_rate),
                          std::span<const std::string_view>(kFpsOpts.data(), rates.size()),
                          cfg->frame_rate_index());
                if (cfg->rec_format != config::RecFormat::gif) {
                    static constexpr StringId kQualityIds[] = {
                        StringId::ui_auto_other, StringId::compact, StringId::high, StringId::custom_bitrate,
                    };
                    add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::rec_quality,
                              locale.tr(StringId::quality), options(locale, kQualityIds),
                              static_cast<size_t>(static_cast<int32_t>(cfg->rec_quality)));
                    if (cfg->rec_quality == config::RecQuality::custom) {
                        if (!editing_rate) {
                            const int n = std::snprintf(rate_buf, sizeof(rate_buf), "%d", cfg->rec_kbps);
                            rate_len = (n > 0) ? std::min(static_cast<size_t>(n), sizeof(rate_buf) - 1) : 0;
                        }
                        if (Widget* w = next_widget()) {
                            w->kind = WidgetKind::hotkey;
                            w->id = WidgetId::rec_rate;
                            w->rect = Rect{x0 + split, y, x0 + split + field_w, y + row_h};
                            w->label = locale.tr(StringId::bitrate_kbps);
                            w->value_text = (editing_rate && rate_len == 0)
                                ? std::string_view("100 - 200000")
                                : std::string_view(rate_buf, rate_len);
                            w->selected = editing_rate;
                        }
                        y += row_h + gap;
                    }
                }
                if (cfg->rec_format == config::RecFormat::mp4) {
                    static constexpr StringId kAudioIds[] = {
                        StringId::silent, StringId::system_audio, StringId::microphone, StringId::system_and_microphone,
                    };
                    const auto audio = options(locale, kAudioIds);
                    add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::rec_audio,
                              locale.tr(StringId::audio), audio, static_cast<size_t>(std::max(0, cfg->rec_audio)));
                }
                add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::rec_border,
                           locale.tr(StringId::show_recording_area_border), cfg->rec_border);
                add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::rec_cursor,
                           locale.tr(StringId::capture_mouse_cursor), cfg->rec_cursor);
                if (cfg->rec_cursor && click_effects_available) {
                    if (record::rec_format_click_effects(cfg->rec_format, hdr)) {
                        add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::rec_click_fx,
                                   locale.tr(StringId::highlight_mouse_clicks), cfg->rec_click_fx);
                    } else {
                        add_check_help(platform, x0, &y, pane_w, row_h, gap, scale, WidgetId::rec_click_fx,
                                       locale.tr(StringId::highlight_mouse_clicks), false, locale.tr(StringId::hdr_click_hint));
                        if (widget_count >= 2) widgets[widget_count - 2].enabled = false;
                    }
                }
                add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::rec_toolbar,
                           locale.tr(StringId::show_recording_toolbar), cfg->rec_toolbar);
                add_check_help(platform, x0, &y, pane_w, row_h, gap, scale, WidgetId::rec_include_toolbar,
                               locale.tr(StringId::include_recording_toolbar), cfg->rec_include_toolbar,
                               locale.tr(StringId::include_recording_toolbar_hint));
                if (widget_count >= 2) widgets[widget_count - 2].enabled = cfg->rec_toolbar;
                y += dip(scale, 4.0f);
                add_button(x0, &y, btn_w, row_h, gap, WidgetId::rec_jump_keys, locale.tr(StringId::set_recording_hotkey));
            }
            break;
        }
        case 4: {
            // PG_PICKER
            add_heading_help(platform, x0, &y, pane_w, scale, locale.tr(StringId::copy_format), locale.tr(StringId::click_to_copy_tab_toggles));
            add_radio_pair(x0, &y, pane_w, row_h, gap, scale,
                           WidgetId::pick_hex, "HEX   #3A4651", cfg->picker_hex_default,
                           WidgetId::pick_rgb, "RGB   58, 70, 81", !cfg->picker_hex_default);
            y += dip(scale, 6.0f);
            add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::pick_live,
                       locale.tr(StringId::live_sampling_disable_over_remote), cfg->picker_live);
            y += dip(scale, 4.0f);
            add_button(x0, &y, btn_w, row_h, gap, WidgetId::pick_jump_keys, locale.tr(StringId::set_color_picker_hotkey));
            break;
        }
        case 5: {
            if constexpr (features::ocr) {
                // PG_OCR
                const uint8_t engine = cfg->ocr_engine;
                add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::ocr_engine,
                          locale.tr(StringId::ocr_provider), kOcrModels, engine);
                if (engine <= 2) {
                    if (engine == 1) add_text(x0, &y, pane_w, scale, locale.tr(StringId::ocr_japanese));
                    if (engine == 2) add_text(x0, &y, pane_w, scale, locale.tr(StringId::ocr_korean));
                    std::string_view status_text;
                    switch (ocr_state) {
                        case 1:
                        case 4: status_text = locale.tr(StringId::ocr_ready); break;
                        case 2: status_text = locale.tr(StringId::ocr_downloading); break;
                        case 3: status_text = locale.tr(StringId::ocr_failure); break;
                        default: status_text = locale.tr(StringId::ocr_missing); break;
                    }
                    add_text(x0, &y, pane_w, scale, status_text);
#ifdef __APPLE__
                    if (ocr_state != 1 && ocr_state != 4) {
                        add_text(x0, &y, pane_w, scale, locale.tr(StringId::ocr_vision_fallback));
                    }
#endif
                    if (ocr_state == 2) add_progress(x0, &y, pane_w, scale);
                    y += dip(scale, 6.0f);
                    if (ocr_state == 1) {
                        add_button(x0, &y, btn_w, row_h, gap, WidgetId::ocr_remove, locale.tr(StringId::ocr_uninstall));
                    } else if (ocr_state != 2 && ocr_state != 4) {
                        add_button(x0, &y, btn_w, row_h, gap, WidgetId::ocr_install, locale.tr(StringId::ocr_get));
                    }
                } else {
                    if (engine == 4) {
                        add_text(x0, &y, pane_w, scale, locale.tr(StringId::ocr_umi_hint));
                        if (cfg->umi_ocr_address.remote) {
                            const std::string_view dest = cfg->umi_ocr_address.slice();
                            const std::string_view prefix = locale.tr(StringId::ocr_umi_remote);
                            const int n = std::snprintf(
                                umi_notice, sizeof(umi_notice), "%.*s %.*s",
                                static_cast<int>(prefix.size()), prefix.data(),
                                static_cast<int>(dest.size()), dest.data());
                            const std::string_view message =
                                (n >= 0 && static_cast<size_t>(n) < sizeof(umi_notice))
                                    ? std::string_view(umi_notice, static_cast<size_t>(n))
                                    : dest;
                            add_text(x0, &y, pane_w, scale, message);
                        }
                    } else {
                        add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::ocr_language,
                                  locale.tr(StringId::ocr_lang), languages(locale), cfg->ocr_language);
                    }
                    if (engine >= 5) {
                        add_text(x0, &y, pane_w, scale, locale.tr(StringId::ocr_upload));
                        add_text(x0, &y, pane_w, scale, locale.tr(StringId::ocr_key_hint));
                        const int32_t key_w = std::min(pane_w / 3, dip(scale, 124.0f));
                        field = (engine == 5) ? HostAction::ocr_space_key : HostAction::ocr_vision_key;
                        field_rect = Rect{x0, y, x0 + pane_w - 2 * (key_w + gap), y + row_h};
                        int32_t row = y;
                        add_button(field_rect.right + gap, &row, key_w, row_h, gap, WidgetId::field_apply, locale.tr(StringId::ocr_key_save));
                        add_button(x0 + pane_w - key_w, &y, key_w, row_h, gap, WidgetId::clear_ocr_key, locale.tr(StringId::ocr_key_clear));
                    }
                    if (engine == 3 && include_permissions_page) {
                        add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::ocr_accurate,
                                   locale.tr(StringId::ocr_accuracy), cfg->ocr_accurate);
                    }
                    if (engine >= 5) {
                        add_combo(x0, &y, split, field_w, row_h, gap, WidgetId::ocr_model,
                                  locale.tr(StringId::ocr_model),
                                  (engine == 5) ? std::span<const std::string_view>(kOcrSpaceOpts)
                                                : std::span<const std::string_view>(kOcrVisionOpts),
                                  cfg->ocr_accurate ? 1u : 0u);
                    }
                }
#ifdef __APPLE__
                const bool show_ocr_toggles = true;
#else
                const bool show_ocr_toggles = (ocr_state == 1 || ocr_state == 4);
#endif
                if (show_ocr_toggles) {
                    y += dip(scale, 6.0f);
                    add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::ocr_enabled,
                               locale.tr(StringId::enable_ocr_recognition_and_quick), cfg->ocr_enabled);
                    if (engine <= 2 || (engine == 3 && include_permissions_page)) {
                        add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::ocr_table,
                                   locale.tr(StringId::preserve_table_columns_automatically_tab), cfg->ocr_preserve_table);
                    }
                }
            }
            break;
        }
        case 6: {
            // PG_HOTKEYS
            add_heading_help(platform, x0, &y, pane_w, scale, locale.tr(StringId::global_hotkeys), locale.tr(StringId::click_to_record_esc_or));
            add_check_help(platform, x0, &y, pane_w, row_h, gap, scale, WidgetId::hk_priority,
                           locale.tr(StringId::hotkey_priority), cfg->hotkey_priority, locale.tr(StringId::hotkey_priority_hint));
            add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::hk_fullscreen,
                       locale.tr(StringId::yield_global_hotkeys_while_a), cfg->yield_hotkey_fullscreen);
            add_heading_help(platform, x0, &y, pane_w, scale, locale.tr(StringId::yield_apps), locale.tr(StringId::yield_apps_hint));
            const int32_t apply_w = dip(scale, 110.0f);
            field = HostAction::apply_field;
            field_rect = Rect{x0, y, x0 + pane_w - apply_w - gap, y + row_h};
            add_button(x0 + pane_w - apply_w, &y, apply_w, row_h, gap, WidgetId::field_apply, locale.tr(StringId::apply));
            y += dip(scale, 8.0f);

            static constexpr std::array<StringId, actions::HOTKEY_COUNT> kHkLabels = {
                StringId::page_capture,
                StringId::capture_and_copy,
                StringId::save_full_screen,
                StringId::pin_clipboard,
                StringId::toggle_pins,
                StringId::color_picker,
                StringId::record_screen,
                StringId::ocr_text,
                StringId::ocr_copy,
                StringId::long_screenshot,
                StringId::save_active_window,
                StringId::selection_position_and_size,
                StringId::restore_pin,
            };
            for (size_t row = 0; row < actions::HOTKEY_COUNT + actions::EDITOR_COUNT; ++row) {
                // Preserve the 1.x display order without changing persisted slot numbers.
                const size_t i = (row == 9) ? 10 : ((row == 10) ? 9 : row);
                const bool global = (i < actions::HOTKEY_COUNT);
                if (i == actions::HOTKEY_COUNT) {
                    y += dip(scale, 10.0f);
                    add_heading_help(platform, x0, &y, pane_w, scale,
                                     locale.tr(StringId::in_capture_shortcuts),
                                     locale.tr(StringId::can_match_global_hotkeys_esc));
                }
                const size_t index = (i >= actions::HOTKEY_COUNT) ? (i - actions::HOTKEY_COUNT) : 0;
                if (global ? !actions::global_available(i) : !actions::editor_available(index)) continue;

                const std::string_view label = global
                    ? locale.tr(kHkLabels[i])
                    : locale.editor_name(static_cast<actions::EditorAction>(index + 1));
                const std::string_view shortcut = global
                    ? cfg->effective_key(temporary, i)
                    : cfg->editor_label(static_cast<actions::EditorAction>(index + 1), editor_labels[index]);
                const bool selected = (recording_hk_slot == static_cast<int32_t>(i));
                const bool required = actions::hotkey_slot_required(i);
                const std::string_view prompt = required
                    ? locale.tr(StringId::press_key_esc_cancels)
                    : locale.tr(StringId::press_key_esc_clears);
                const int32_t field_right = x0 + split + std::min(dip(scale, 220.0f), field_w - dip(scale, 28.0f));
                std::string_view val;
                if (selected) {
                    val = hotkey_conflict ? locale.tr(StringId::already_in_use)
                        : (hotkey_reserved ? locale.tr(StringId::choose_another_shortcut) : prompt);
                } else if (shortcut.empty() || shortcut == "None") {
                    val = locale.tr(StringId::none);
                } else {
                    val = shortcut;
                }
                if (Widget* w = next_widget()) {
                    w->kind = WidgetKind::hotkey;
                    w->id = static_cast<WidgetId>(static_cast<uint16_t>(WidgetId::hk_slot_0) + i);
                    w->rect = Rect{x0 + split, y, field_right, y + row_h};
                    w->label = label;
                    w->value_text = val;
                    w->enabled = !global || ((unavailable_hotkeys & (1u << static_cast<uint32_t>(i))) == 0u);
                    w->selected = selected;
                }
                if (required) add_row_help(field_right + dip(scale, 4.0f), y, row_h, scale, locale.tr(StringId::hotkey_required));
                y += row_h + gap;
            }

            y += dip(scale, 8.0f);
            y += dip(scale, 10.0f);
            add_heading(x0, &y, pane_w, scale, locale.tr(StringId::p_gestures));
            struct GestureRow {
                StringId name;
                std::string_view keys;
            };
            const GestureRow gestures[] = {
                { StringId::sc_window, locale.tr(StringId::k_click) },
                { StringId::copy, "Enter" },
                { StringId::page_pin, locale.tr(StringId::k_dbl) },
                { StringId::sc_toolbar_focus, "Tab / Shift+Tab" },
                { StringId::sc_toolbar_activate, locale.tr(StringId::k_enter_space) },
                { StringId::sc_cancel, "Esc" },
                { StringId::sc_pin_edit, locale.tr(StringId::k_space) },
                { StringId::sc_zoom, locale.tr(StringId::k_wheel) },
                { StringId::sc_opacity, locale.tr(StringId::k_ctrl_wheel) },
                { StringId::sc_close, locale.tr(StringId::k_dbl_esc) },
                { StringId::sc_grow, locale.tr(StringId::k_wheel_cap) },
                { StringId::sc_nudge, locale.tr(StringId::k_arrows) },
                { StringId::sc_nudge10, locale.tr(StringId::k_shift_same) },
            };
            for (const auto& gesture : gestures) {
                int32_t top = y;
                add_text(x0, &top, split - gap, scale, locale.tr(gesture.name));
                add_text(x0 + split, &y, pane_w - split, scale, gesture.keys);
            }
            add_text(x0, &y, pane_w, scale, locale.tr(StringId::shift_constrains_shapes_scroll_to));
            break;
        }
        case 7: {
            // AppKit owns the permission controls and their live status.
            permission_rect = Rect{x0, y, width - pad, height - pad};
            break;
        }
        case 8: {
            if constexpr (features::update) {
                // PG_UPDATE
                const std::string_view cur_ver = locale.tr(StringId::current_version);
                const int n = std::snprintf(
                    version_label, sizeof(version_label), "%.*s  %s",
                    static_cast<int>(cur_ver.size()), cur_ver.data(), config::kProduct);
                const std::string_view ver_sv =
                    (n >= 0 && static_cast<size_t>(n) < sizeof(version_label))
                        ? std::string_view(version_label, static_cast<size_t>(n))
                        : std::string_view(config::kProduct);
                add_heading_help(platform, x0, &y, pane_w, scale, ver_sv, locale.tr(StringId::only_checks_the_latest_version));
                add_button_pair(x0, &y, pane_w, row_h, gap, scale,
                                WidgetId::upd_check, locale.tr(StringId::check_now),
                                WidgetId::upd_install, locale.tr(StringId::update_now));
                if (widget_count >= 2) {
                    widgets[widget_count - 2].enabled = !update.running();
                    widgets[widget_count - 1].enabled = update.ready();
                }
                add_text(x0, &y, pane_w, scale, update.description(locale));
                if (update.status == update::Status::downloading) add_progress(x0, &y, pane_w, scale);
                add_choice(WidgetKind::checkbox, x0, &y, pane_w, row_h, gap, WidgetId::upd_auto,
                           locale.tr(StringId::pref_auto_update), cfg->auto_update);
                switch (update.status) {
                    case update::Status::network_error:
                    case update::Status::invalid:
                    case update::Status::install_error:
                        add_button(x0, &y, btn_w, row_h, gap, WidgetId::upd_manual, locale.tr(StringId::download_manually));
                        break;
                    default:
                        break;
                }
            }
            break;
        }
        case 9: {
            // PG_ABOUT
            add_heading_help(platform, x0, &y, pane_w, scale, config::kDisplayProduct,
                             locale.tr(StringId::louietang_cohenjikan_and_contributors));
            add_text(x0, &y, pane_w, scale, locale.tr(StringId::a_lightweight_fast_screenshot_and));
            add_text(x0, &y, pane_w, scale, locale.tr(StringId::license_mit));
            y += dip(scale, 10.0f);
            add_button(x0, &y, btn_w, row_h, gap, WidgetId::about_github, locale.tr(StringId::open_github_repository));
            break;
        }
        default:
            break;
    }

    // Bottom "恢复默认 / Restore Defaults" button matching preferences_pages.inc line 370.
    if (active_page <= 6 || active_page == 8) {
        y += dip(scale, 16.0f);
        add_button(x0, &y, btn_w, row_h, 0, WidgetId::restore_defaults, locale.tr(StringId::restore_defaults));
    }

    const int32_t content_bottom = y + scroll_y + pad;
    max_scroll = std::max(0, content_bottom - height);
    const int32_t clipped = std::clamp(scroll_y, 0, max_scroll);
    if (clipped != scroll_y) {
        const int32_t delta = scroll_y - clipped;
        for (size_t i = 0; i < widget_count; ++i) {
            if (widgets[i].in_rail) continue;
            widgets[i].rect.top += delta;
            widgets[i].rect.bottom += delta;
        }
        if (!rect_is_empty(field_rect)) {
            field_rect.top += delta;
            field_rect.bottom += delta;
        }
        scroll_y = clipped;
    }
}

void PrefsUi::add_heading(int32_t x, int32_t* y, int32_t w, float scale, std::string_view label) noexcept {
    const int32_t h = dip(scale, 24.0f);
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::heading;
        wd->rect = Rect{x, *y, x + w, *y + h};
        wd->label = label;
    }
    *y += h + dip(scale, 6.0f);
}

void PrefsUi::add_heading_help(
    const Platform* platform,
    int32_t x,
    int32_t* y,
    int32_t w,
    float scale,
    std::string_view label,
    std::string_view hint) noexcept {
    const int32_t h = dip(scale, 24.0f);
    const Font font_head{14.0f * scale, true, false, false, nullptr};
    const int32_t lw = measure_label_w(platform, &font_head, label, scale);
    const int32_t side = dip(scale, 24.0f);
    const int32_t hx = x + std::min(lw + dip(scale, 6.0f), w - side);
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::heading;
        wd->rect = Rect{x, *y, hx - dip(scale, 2.0f), *y + h};
        wd->label = label;
    }
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::help;
        wd->rect = Rect{hx, *y, hx + side, *y + side};
        wd->hint = hint;
        wd->glyph = controls::NavGlyph::help;
    }
    *y += h + dip(scale, 8.0f);
}

void PrefsUi::add_progress(int32_t x, int32_t* y, int32_t w, float scale) noexcept {
    const int32_t h = dip(scale, 20.0f);
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::progress;
        wd->rect = Rect{x, *y, x + w, *y + h};
        wd->enabled = false;
    }
    *y += h + dip(scale, 8.0f);
}

void PrefsUi::add_text(int32_t x, int32_t* y, int32_t w, float scale, std::string_view label) noexcept {
    const int32_t h = dip(scale, 24.0f);
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::text;
        wd->rect = Rect{x, *y, x + w, *y + h};
        wd->label = label;
    }
    *y += h + dip(scale, 4.0f);
}

void PrefsUi::add_choice(
    WidgetKind kind,
    int32_t x,
    int32_t* y,
    int32_t w,
    int32_t row_h,
    int32_t gap,
    WidgetId id,
    std::string_view label,
    bool checked) noexcept {
    if (Widget* wd = next_widget()) {
        wd->kind = kind;
        wd->id = id;
        wd->rect = Rect{x, *y, x + w, *y + row_h};
        wd->label = label;
        wd->checked = checked;
    }
    *y += row_h + gap;
}

void PrefsUi::add_check_help(
    const Platform* platform,
    int32_t x,
    int32_t* y,
    int32_t w,
    int32_t row_h,
    int32_t gap,
    float scale,
    WidgetId id,
    std::string_view label,
    bool checked,
    std::string_view hint) noexcept {
    const int32_t side = dip(scale, 24.0f);
    const Font font_body{14.0f * scale, false, false, false, nullptr};
    const int32_t lw = measure_label_w(platform, &font_body, label, scale);
    const int32_t inset = dip(scale, 36.0f);
    const int32_t cw = std::min(lw + inset + dip(scale, 8.0f), w - side - dip(scale, 4.0f));
    int32_t row = *y;
    add_choice(WidgetKind::checkbox, x, &row, cw, row_h, gap, id, label, checked);
    add_row_help(x + cw + dip(scale, 2.0f), *y, row_h, scale, hint);
    *y = row;
}

void PrefsUi::add_row_help(int32_t hx, int32_t y, int32_t row_h, float scale, std::string_view hint) noexcept {
    const int32_t side = dip(scale, 24.0f);
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::help;
        wd->rect = Rect{hx, y + (row_h - side) / 2, hx + side, y + (row_h + side) / 2};
        wd->hint = hint;
        wd->glyph = controls::NavGlyph::help;
    }
}

void PrefsUi::add_radio_pair(
    int32_t x,
    int32_t* y,
    int32_t w,
    int32_t row_h,
    int32_t gap,
    float scale,
    WidgetId id1,
    std::string_view l1,
    bool c1,
    WidgetId id2,
    std::string_view l2,
    bool c2) noexcept {
    const int32_t half = std::min((w - dip(scale, 12.0f)) / 2, dip(scale, 196.0f));
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::radio;
        wd->id = id1;
        wd->rect = Rect{x, *y, x + half, *y + row_h};
        wd->label = l1;
        wd->checked = c1;
    }
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::radio;
        wd->id = id2;
        wd->rect = Rect{x + half + dip(scale, 12.0f), *y, x + half * 2 + dip(scale, 12.0f), *y + row_h};
        wd->label = l2;
        wd->checked = c2;
    }
    *y += row_h + gap;
}

std::span<const std::string_view> PrefsUi::options(i18n::Locale locale, std::span<const StringId> labels) noexcept {
    const size_t first = choice_count;
    for (StringId id : labels) {
        if (choice_count >= std::size(choice_labels)) break;
        choice_labels[choice_count++] = locale.tr(id);
    }
    return std::span<const std::string_view>(choice_labels + first, choice_count - first);
}

std::span<const std::string_view> PrefsUi::languages(i18n::Locale locale) noexcept {
    const size_t first = choice_count;
    std::string_view rest = locale.tr(StringId::language_choices);
    while (choice_count < std::size(choice_labels)) {
        const size_t bar = rest.find('|');
        if (bar == std::string_view::npos) {
            choice_labels[choice_count++] = rest;
            break;
        }
        choice_labels[choice_count++] = rest.substr(0, bar);
        rest.remove_prefix(bar + 1);
    }
    return std::span<const std::string_view>(choice_labels + first, choice_count - first);
}

void PrefsUi::add_combo(
    int32_t x,
    int32_t* y,
    int32_t split,
    int32_t field_w,
    int32_t row_h,
    int32_t gap,
    WidgetId id,
    std::string_view label,
    std::span<const std::string_view> choices,
    size_t cur) noexcept {
    const size_t idx = !choices.empty() ? std::min(cur, choices.size() - 1) : 0;
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::combo;
        wd->id = id;
        wd->rect = Rect{x + split, *y, x + split + field_w, *y + row_h};
        wd->label = label;
        wd->value_text = !choices.empty() ? choices[idx] : std::string_view{};
        wd->choices = choices;
        wd->choice_idx = idx;
    }
    *y += row_h + gap;
}

void PrefsUi::add_button(
    int32_t x,
    int32_t* y,
    int32_t w,
    int32_t row_h,
    int32_t gap,
    WidgetId id,
    std::string_view label) noexcept {
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::button;
        wd->id = id;
        wd->rect = Rect{x, *y, x + w, *y + row_h};
        wd->label = label;
    }
    *y += row_h + gap;
}

void PrefsUi::add_path(
    int32_t x,
    int32_t* y,
    int32_t w,
    int32_t row_h,
    int32_t gap,
    float scale,
    WidgetId id,
    std::string_view path,
    i18n::Locale locale) noexcept {
    const int32_t bw = dip(scale, 84.0f);
    int32_t left = x;
    if (id == WidgetId::choose_save_dir) {
        const int32_t label_w = dip(scale, 120.0f);
        if (Widget* wd = next_widget()) {
            wd->kind = WidgetKind::text;
            wd->rect = Rect{left, *y, left + label_w, *y + row_h};
            wd->label = locale.tr(StringId::save_folder);
        }
        left += label_w;
    }
    Rect area{left, *y, x + w - bw - gap, *y + row_h};
    if (id == WidgetId::choose_config_dir) {
        if (Widget* wd = next_widget()) {
            wd->kind = WidgetKind::text;
            wd->rect = area;
            wd->label = path;
        }
    } else {
        field = (id == WidgetId::choose_rec_dir) ? HostAction::choose_rec_dir : HostAction::choose_save_dir;
        const int32_t apply_w = dip(scale, 100.0f);
        area.right -= apply_w + gap;
        field_rect = area;
        int32_t row = *y;
        add_button(area.right + gap, &row, apply_w, row_h, gap, WidgetId::field_apply, locale.tr(StringId::apply));
    }
    add_button(x + w - bw, y, bw, row_h, gap, id, locale.tr(StringId::change));
}

void PrefsUi::add_button_pair(
    int32_t x,
    int32_t* y,
    int32_t w,
    int32_t row_h,
    int32_t gap,
    float scale,
    WidgetId id1,
    std::string_view l1,
    WidgetId id2,
    std::string_view l2) noexcept {
    const int32_t bw = std::min((w - dip(scale, 10.0f)) / 2, dip(scale, 170.0f));
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::button;
        wd->id = id1;
        wd->rect = Rect{x, *y, x + bw, *y + row_h};
        wd->label = l1;
    }
    if (Widget* wd = next_widget()) {
        wd->kind = WidgetKind::button;
        wd->id = id2;
        wd->rect = Rect{x + bw + dip(scale, 10.0f), *y, x + bw * 2 + dip(scale, 10.0f), *y + row_h};
        wd->label = l2;
    }
    *y += row_h + gap;
}

void PrefsUi::start_ripple(WidgetId id, int32_t x, int32_t y, double now_ms) noexcept {
    ripple = RippleState{
        .active = true,
        .widget_id = id,
        .click_x = static_cast<float>(x),
        .click_y = static_cast<float>(y),
        .began_ms = now_ms,
    };
}

Rows PrefsUi::combo_rows(Rect pop, float scale) noexcept {
    return Rows{rect_inflate(pop, -dip(scale, 3.0f)), dip(scale, static_cast<float>(kComboRowDip))};
}

Rect PrefsUi::combo_popup_rect(const Widget* w) const noexcept {
    // Round the full vertical padding independently of the row inset.
    const int32_t item_h = dip(last_scale, static_cast<float>(kComboRowDip));
    const int32_t total_h = item_h * static_cast<int32_t>(w->choices.size()) + dip(last_scale, 6.0f);
    const int32_t top = (w->rect.bottom + total_h <= last_height - 4)
        ? (w->rect.bottom + dip(last_scale, 2.0f))
        : std::max(4, w->rect.top - total_h - dip(last_scale, 2.0f));
    return Rect{w->rect.left, top, w->rect.right, top + total_h};
}

Rect PrefsUi::native_field_rect() const noexcept {
    const Rect r = field_rect;
    if (r.bottom <= 0 || r.top >= last_height) return Rect{};
    if (open_combo_id != WidgetId::none) {
        for (size_t i = 0; i < widget_count; ++i) {
            const Widget& w = widgets[i];
            if (w.id == open_combo_id && !rect_is_empty(rect_intersect(combo_popup_rect(&w), r))) {
                return Rect{};
            }
        }
    }
    return r;
}

controls::Scrollbar PrefsUi::scrollbar() const noexcept {
    const int32_t margin = dip(last_scale, 8.0f);
    return controls::Scrollbar{
        .track = Rect{
            last_width - dip(last_scale, 11.0f),
            margin,
            last_width - dip(last_scale, 5.0f),
            last_height - margin,
        },
        .visible = last_height,
        .total = last_height + max_scroll,
        .minimum = dip(last_scale, 32.0f),
    };
}

std::optional<size_t> PrefsUi::widget_at(int32_t x, int32_t y) const noexcept {
    for (size_t i = 0; i < widget_count; ++i) {
        if (rect_contains(widgets[i].rect, x, y)) return i;
    }
    return std::nullopt;
}

Cursor PrefsUi::cursor_at(int32_t x, int32_t y) const noexcept {
    if (dragging_scroll || (max_scroll > 0 && x >= last_width - dip(last_scale, 17.0f))) {
        return SNIP_CURSOR_ARROW;
    }
    if (open_combo_id != WidgetId::none) {
        for (size_t i = 0; i < widget_count; ++i) {
            const Widget& w = widgets[i];
            if (w.id == open_combo_id && rect_contains(combo_popup_rect(&w), x, y)) {
                return SNIP_CURSOR_ARROW;
            }
        }
    }
    const auto idx = widget_at(x, y);
    if (!idx) return SNIP_CURSOR_ARROW;
    const Widget& w = widgets[*idx];
    switch (w.kind) {
        case WidgetKind::help: return SNIP_CURSOR_HELP;
        case WidgetKind::hotkey: return (w.id == WidgetId::rec_rate) ? SNIP_CURSOR_TEXT : SNIP_CURSOR_HAND;
        default: return SNIP_CURSOR_ARROW;
    }
}

HostAction PrefsUi::on_mouse(
    config::Config* cfg,
    PointerKind kind,
    int32_t x,
    int32_t y,
    float wheel_y,
    double now_ms,
    bool* out_config_changed) noexcept {
    *out_config_changed = false;

    if (kind == SNIP_POINTER_UP) dragging_scroll = false;
    if (max_scroll > 0 && (dragging_scroll || (kind == SNIP_POINTER_DOWN && x >= last_width - dip(last_scale, 17.0f)))) {
        const Rect thumb = scrollbar().thumb(scroll_y);
        if (kind == SNIP_POINTER_DOWN) {
            blur();
            dragging_scroll = true;
            drag_offset = (y >= thumb.top && y < thumb.bottom) ? (y - thumb.top) : (rect_height(thumb) / 2);
        }
        scroll_y = scrollbar().drag(y, drag_offset, scroll_y, false);
        return HostAction::none;
    }
    if (kind == SNIP_POINTER_WHEEL) {
        open_combo_id = WidgetId::none;
        hovered_combo_row = -1;
        hovered_help_idx = -1;
        const int32_t delta = static_cast<int32_t>(std::lround(-wheel_y * 24.0f * last_scale));
        scroll_y = std::max(0, std::min(scroll_y + delta, max_scroll));
        return HostAction::none;
    }

    // If a dropdown popup is open, intercept hover/click inside it first.
    if (open_combo_id != WidgetId::none) {
        for (size_t i = 0; i < widget_count; ++i) {
            const Widget& w = widgets[i];
            if (w.id != open_combo_id) continue;
            // The owner's second press closes the popup even in a cramped
            // viewport where the list and the field can overlap.
            if (kind == SNIP_POINTER_DOWN && rect_contains(w.rect, x, y)) {
                open_combo_id = WidgetId::none;
                hovered_combo_row = -1;
                return HostAction::none;
            }
            const Rect pop = combo_popup_rect(&w);
            if (rect_contains(pop, x, y)) {
                const int32_t row = combo_rows(pop, last_scale).index(y);
                if (row < 0 || row >= static_cast<int32_t>(w.choices.size())) return HostAction::none;
                if (kind == SNIP_POINTER_MOVE) {
                    hovered_combo_row = row;
                    return HostAction::none;
                }
                if (kind == SNIP_POINTER_DOWN) {
                    apply_combo_choice(cfg, w.id, static_cast<size_t>(row));
                    open_combo_id = WidgetId::none;
                    hovered_combo_row = -1;
                    *out_config_changed = true;
                    return HostAction::none;
                }
            } else {
                hovered_combo_row = -1;
                if (kind == SNIP_POINTER_DOWN) open_combo_id = WidgetId::none;
            }
            break;
        }
    }

    if (kind == SNIP_POINTER_MOVE) {
        hovered_id = WidgetId::none;
        hovered_help_idx = -1;
        if (const auto idx = widget_at(x, y)) {
            const Widget& w = widgets[*idx];
            if (w.kind == WidgetKind::help) hovered_help_idx = static_cast<int32_t>(*idx);
            else hovered_id = w.id;
        }
        return HostAction::none;
    }

    if (kind != SNIP_POINTER_DOWN) return HostAction::none;
    recording_hk_slot = -1;
    hotkey_conflict = false;
    hotkey_reserved = false;
    if (editing_rate) commit_rate(cfg, out_config_changed);

    for (size_t idx = 0; idx < widget_count; ++idx) {
        const Widget& w = widgets[idx];
        if (!rect_contains(w.rect, x, y)) continue;
        if (w.kind == WidgetKind::help) {
            hovered_help_idx = static_cast<int32_t>(idx);
            return HostAction::none;
        }
        if (w.id == WidgetId::none || (!w.enabled && w.kind != WidgetKind::hotkey)) continue;
        hovered_help_idx = -1;

        // Keep feedback local to the clicked control.
        start_ripple(w.id, x, y, now_ms);

        switch (w.kind) {
            case WidgetKind::nav: {
                const uint32_t page = static_cast<uint32_t>(static_cast<uint16_t>(w.id) - static_cast<uint16_t>(WidgetId::nav_general));
                set_page(page);
                return HostAction::none;
            }
            case WidgetKind::combo: {
                open_combo_id = w.id;
                hovered_combo_row = -1;
                return HostAction::none;
            }
            case WidgetKind::hotkey: {
                if (w.id == WidgetId::rec_rate) {
                    editing_rate = true;
                    rate_len = 0;
                    return HostAction::none;
                }
                recording_hk_slot = static_cast<int32_t>(static_cast<uint16_t>(w.id) - static_cast<uint16_t>(WidgetId::hk_slot_0));
                return HostAction::none;
            }
            case WidgetKind::checkbox:
            case WidgetKind::radio: {
                apply_toggle(cfg, w.id);
                *out_config_changed = true;
                return HostAction::none;
            }
            case WidgetKind::button: {
                return apply_button(cfg, w.id, out_config_changed);
            }
            default:
                break;
        }
    }
    return HostAction::none;
}

bool PrefsUi::on_key(config::Config* cfg, uint32_t key, uint32_t mods, bool* out_config_changed) noexcept {
    *out_config_changed = false;
    if (editing_rate) {
        if (key == 27) {
            editing_rate = false;
        } else if (key == 13) {
            commit_rate(cfg, out_config_changed);
        } else if (key == 8) {
            if (rate_len > 0) --rate_len;
        } else if ((key >= '0' && key <= '9') || (key >= 0x60 && key <= 0x69)) {
            if (rate_len < 6) {
                rate_buf[rate_len++] = static_cast<char>('0' + (key & 15u));
            }
        } else {
            return false;
        }
        return true;
    }
    if (recording_hk_slot >= 0) {
        if (key == 0 || (key >= 16 && key <= 18) || key == 91 || key == 92) return false;
        const bool clear = (mods == MOD_NONE) && (key == 27 || key == 8);
        const size_t slot = static_cast<size_t>(recording_hk_slot);
        hotkey_conflict = false;
        hotkey_reserved = false;
        if (clear && actions::hotkey_slot_required(slot)) {
            recording_hk_slot = -1;
            return true;
        }
        if (slot >= actions::HOTKEY_COUNT) {
            const size_t index = slot - actions::HOTKEY_COUNT;
            if (clear) {
                cfg->editor_keys[index] = actions::Hotkey{};
            } else {
                const auto local = actions::editor_key(key, mods);
                if (!local) {
                    hotkey_reserved = true;
                    return true;
                }
                for (size_t j = 0; j < actions::EDITOR_COUNT; ++j) {
                    if (j != index && actions::editor_available(j) && (*local == cfg->editor_keys[j])) {
                        hotkey_conflict = true;
                        return true;
                    }
                }
                cfg->editor_keys[index] = *local;
            }
        } else {
            const actions::Hotkey hk{key, mods};
            char buf[32]{};
            std::string_view text;
            if (clear) {
                text = "None";
            } else {
                const auto rec = hk.record_global(buf);
                if (!rec) {
                    hotkey_reserved = true;
                    return true;
                }
                text = *rec;
                for (size_t i = 0; i < actions::HOTKEY_COUNT; ++i) {
                    // Reject both a current conflict and one that would only
                    // surface on the next launch after an override expires.
                    if (i != slot && actions::global_available(i) &&
                        (cfg->effective_key(temporary, i) == text || cfg->hotkey_slice(i) == text)) {
                        hotkey_conflict = true;
                        return true;
                    }
                }
            }
            if (temporary) (*temporary)[slot][0] = '\0';
            cfg->set_hotkey(slot, text);
        }
        recording_hk_slot = -1;
        *out_config_changed = true;
        return true;
    }
    if (open_combo_id != WidgetId::none) {
        if (key == 27) {
            open_combo_id = WidgetId::none;
            hovered_combo_row = -1;
            return true;
        }
        for (size_t i = 0; i < widget_count; ++i) {
            const Widget& w = widgets[i];
            if (w.id != open_combo_id || w.choices.empty()) continue;
            const int32_t row = (hovered_combo_row < 0) ? static_cast<int32_t>(w.choice_idx) : hovered_combo_row;
            const int32_t last = static_cast<int32_t>(w.choices.size() - 1);
            switch (key) {
                case 38:
                    hovered_combo_row = std::max(0, row - 1);
                    break;
                case 40:
                    hovered_combo_row = std::min(last, row + 1);
                    break;
                case 13:
                    apply_combo_choice(cfg, w.id, static_cast<size_t>(std::min(last, row)));
                    open_combo_id = WidgetId::none;
                    hovered_combo_row = -1;
                    *out_config_changed = true;
                    break;
                default:
                    return false;
            }
            return true;
        }
    }
    return false;
}

void PrefsUi::commit_rate(config::Config* cfg, bool* changed) noexcept {
    editing_rate = false;
    int32_t n = 0;
    const auto res = std::from_chars(rate_buf, rate_buf + rate_len, n, 10);
    if (res.ec != std::errc{} || res.ptr != rate_buf + rate_len) return;
    if (n >= 100 && n <= 200000) {
        cfg->rec_kbps = n;
        *changed = true;
    }
}

void PrefsUi::apply_toggle(config::Config* cfg, WidgetId id) noexcept {
    switch (id) {
        case WidgetId::mcp_enabled: cfg->mcp_enabled = !cfg->mcp_enabled; break;
        case WidgetId::show_tray: cfg->show_tray_icon = !cfg->show_tray_icon; break;
        case WidgetId::autostart: cfg->autostart = !cfg->autostart; break;
        case WidgetId::upd_auto: cfg->auto_update = !cfg->auto_update; break;
        case WidgetId::open_capture: cfg->open_capture_on_launch = !cfg->open_capture_on_launch; break;
        case WidgetId::quick_save_selection: cfg->quick_save_selection = !cfg->quick_save_selection; break;
        case WidgetId::also_save: cfg->also_save_on_copy = !cfg->also_save_on_copy; break;
        case WidgetId::app_name: cfg->app_name_prefix = !cfg->app_name_prefix; break;
        case WidgetId::rotate_sel: cfg->rotate_selection = !cfg->rotate_selection; break;
        case WidgetId::remember_tools: cfg->remember_tools = !cfg->remember_tools; break;
        case WidgetId::uniform_arrow: cfg->uniform_arrow = !cfg->uniform_arrow; break;
        case WidgetId::engine_primary: cfg->capture_gdi = false; break;
        case WidgetId::engine_gdi: cfg->capture_gdi = true; break;
        case WidgetId::pin_top: cfg->pin_always_on_top = !cfg->pin_always_on_top; break;
        case WidgetId::pin_text: cfg->pin_text_enabled = !cfg->pin_text_enabled; break;
        case WidgetId::pin_border: cfg->pin_border = !cfg->pin_border; break;
        case WidgetId::keep_history: cfg->keep_history = !cfg->keep_history; break;
        case WidgetId::pin_shadow: cfg->pin_shadow = !cfg->pin_shadow; break;
        case WidgetId::rec_follow: cfg->rec_follow_save_dir = true; break;
        case WidgetId::rec_custom: cfg->rec_follow_save_dir = false; break;
        case WidgetId::rec_border: cfg->rec_border = !cfg->rec_border; break;
        case WidgetId::rec_cursor: cfg->rec_cursor = !cfg->rec_cursor; break;
        case WidgetId::rec_click_fx: cfg->rec_click_fx = !cfg->rec_click_fx; break;
        case WidgetId::rec_toolbar: cfg->rec_toolbar = !cfg->rec_toolbar; break;
        case WidgetId::rec_include_toolbar: cfg->rec_include_toolbar = !cfg->rec_include_toolbar; break;
        case WidgetId::pick_hex: cfg->picker_hex_default = true; break;
        case WidgetId::pick_rgb: cfg->picker_hex_default = false; break;
        case WidgetId::pick_live: cfg->picker_live = !cfg->picker_live; break;
        case WidgetId::ocr_enabled: cfg->ocr_enabled = !cfg->ocr_enabled; break;
        case WidgetId::ocr_accurate: cfg->ocr_accurate = !cfg->ocr_accurate; break;
        case WidgetId::ocr_table: cfg->ocr_preserve_table = !cfg->ocr_preserve_table; break;
        case WidgetId::hk_priority: cfg->hotkey_priority = !cfg->hotkey_priority; break;
        case WidgetId::hk_fullscreen: cfg->yield_hotkey_fullscreen = !cfg->yield_hotkey_fullscreen; break;
        default: break;
    }
}

void PrefsUi::apply_combo_choice(config::Config* cfg, WidgetId id, size_t idx) noexcept {
    switch (id) {
        case WidgetId::lang_combo:
            cfg->language = i18n::language(static_cast<uint32_t>(idx));
            break;
        case WidgetId::theme_combo:
            cfg->theme = static_cast<config::Theme>(static_cast<int32_t>(std::min<size_t>(idx, 2)));
            break;
        case WidgetId::name_rule:
            cfg->file_name_rule = static_cast<int32_t>(std::min<size_t>(idx, 6));
            break;
        case WidgetId::app_title:
            cfg->app_title_mode = static_cast<int32_t>(std::min<size_t>(idx, 1));
            break;
        case WidgetId::hdr_output:
            cfg->hdr_output = (idx == 1);
            break;
        case WidgetId::image_format:
            cfg->default_format = (idx == 1) ? SNIP_FORMAT_JPEG : SNIP_FORMAT_PNG;
            break;
        case WidgetId::exit_ask:
            cfg->exit_ask = static_cast<config::ExitAskMode>(static_cast<int32_t>(std::min<size_t>(idx, 3)));
            break;
        case WidgetId::detect_mode:
            cfg->detect_mode = static_cast<config::DetectMode>(static_cast<int32_t>(std::min<size_t>(idx, 2)));
            break;
        case WidgetId::rec_format: {
            const auto fmt = record::rec_format_from_index(idx);
            if (fmt) cfg->rec_format = *fmt;
            break;
        }
        case WidgetId::rec_hdr:
            if (rec_hdr_available && cfg->rec_format == config::RecFormat::mp4) {
                cfg->rec_hdr = (idx == 1);
            }
            break;
        case WidgetId::ocr_model:
            cfg->ocr_accurate = (idx != 0);
            break;
        case WidgetId::ocr_engine:
            cfg->ocr_engine = static_cast<uint8_t>(std::min<size_t>(idx, 6));
            break;
        case WidgetId::ocr_language:
            cfg->ocr_language = static_cast<uint8_t>(std::min<size_t>(idx, 8));
            break;
        case WidgetId::rec_audio:
            cfg->rec_audio = static_cast<int32_t>(std::min<size_t>(idx, 3));
            break;
        case WidgetId::rec_fps:
            cfg->rec_fps_index = record::rec_format_rate_index(cfg->rec_format, idx);
            break;
        case WidgetId::rec_quality:
            cfg->rec_quality = static_cast<config::RecQuality>(static_cast<int32_t>(std::min<size_t>(idx, 3)));
            break;
        default:
            break;
    }
}

HostAction PrefsUi::apply_button(config::Config* cfg, WidgetId id, bool* out_changed) noexcept {
    switch (id) {
        case WidgetId::choose_save_dir: return HostAction::choose_save_dir;
        case WidgetId::choose_rec_dir: return HostAction::choose_rec_dir;
        case WidgetId::choose_config_dir: return HostAction::choose_config_dir;
        case WidgetId::open_cfg_dir: return HostAction::open_config_dir;
        case WidgetId::open_cfg_ini: return HostAction::open_ini_file;
        case WidgetId::rec_jump_keys:
        case WidgetId::pick_jump_keys:
            set_page(6);
            recording_hk_slot = static_cast<int32_t>(
                id == WidgetId::rec_jump_keys ? actions::HotkeySlot::record : actions::HotkeySlot::color_pick);
            return HostAction::none;
        case WidgetId::upd_check: return HostAction::check_update;
        case WidgetId::upd_install: return HostAction::install_update;
        case WidgetId::ocr_install: return HostAction::install_ocr;
        case WidgetId::ocr_remove: return HostAction::remove_ocr;
        case WidgetId::upd_manual: return HostAction::manual_update;
        case WidgetId::about_github: return HostAction::open_github;
        case WidgetId::mcp_copy_config: return HostAction::mcp_copy_config;
        case WidgetId::clear_history: return HostAction::clear_history;
        case WidgetId::clear_ocr_key: return HostAction::clear_ocr_key;
        case WidgetId::field_apply: return HostAction::apply_field;
        case WidgetId::restore_defaults:
            cfg->restore_page_defaults(active_page);
            *out_changed = true;
            if (active_page == 6 && temporary) {
                for (auto& slot : *temporary) slot.fill('\0');
            }
            return (field != HostAction::none) ? HostAction::reset_field : HostAction::none;
        default:
            return HostAction::none;
    }
}

bool PrefsUi::render(
    const config::Config* cfg,
    const Platform* platform,
    uint32_t* out_bgra,
    int32_t width,
    int32_t height,
    float scale,
    double now_ms) noexcept {
    return render_frame(cfg, platform, out_bgra, width, height, scale, now_ms, nullptr);
}

bool PrefsUi::render_frame(
    const config::Config* cfg,
    const Platform* platform,
    uint32_t* out_bgra,
    int32_t width,
    int32_t height,
    float scale,
    double now_ms,
    Rect* pulse) noexcept {
    if (width <= 0 || height <= 0) return false;
    const Rect full{0, 0, width, height};
    Rect clip = full;
    if (pulse != nullptr) {
        if (last_width == width && last_height == height && last_scale == scale) {
            for (size_t i = 0; i < widget_count; ++i) {
                const Widget& w = widgets[i];
                const bool active = ripple.active ? (w.id == ripple.widget_id) : (w.kind == WidgetKind::progress);
                if (active) {
                    clip = rect_intersect(w.rect, full);
                    break;
                }
            }
        }
        *pulse = clip;
    }
    if (rect_equals(clip, full)) layout(cfg, platform, width, height, scale);

    const PrefPalette* pal = PrefPalette::from_theme(cfg->is_dark());
    const int32_t rail_w = rail_width(width, scale);
    Surface surf{};
    surf.pixels = out_bgra;
    surf.stride = width;
    surf.clip = clip;

    // 1. Fill left rail (#F4F5F4 / #1B1C1C) and right paper (#FFFFFF / #222323).
    graphics::draw::fill_rect(&surf, Rect{0, 0, rail_w, height}, pal->rail);
    graphics::draw::fill_rect(&surf, Rect{rail_w, 0, width, height}, pal->paper);

    // Check active 320ms ink ripple progress.
    bool ripple_still_running = false;
    double ripple_progress = 1.0;
    if (ripple.active) {
        const double p = (now_ms - ripple.began_ms) / RIPPLE_MS;
        if (p >= 0.0 && p < 1.0) {
            ripple_progress = p;
            ripple_still_running = true;
        } else {
            ripple.active = false;
        }
    }

    const Font font_body{14.0f * scale, false, false, false, nullptr};
    const Font font_head{14.0f * scale, true, false, false, nullptr};
    const Font font_title{23.0f * scale, true, false, false, nullptr};

    const int32_t pad = dip(scale, 26.0f);
    const int32_t x0 = rail_w + pad;
    Surface pane_surf{};
    pane_surf.pixels = out_bgra;
    pane_surf.stride = width;
    pane_surf.clip = rect_intersect(clip, Rect{rail_w, 0, width, height});

    // 2. Render all laid-out widgets (rail + right paper pane).
    const FlatButton button{dip(scale, 1.0f), 6.0f * scale};
    const FlatButton field_btn{0, 5.0f * scale};
    if (!rect_is_empty(field_rect)) {
        (void)field_btn.paint(&pane_surf, field_rect, pal->field);
    }

    for (size_t idx = 0; idx < widget_count; ++idx) {
        const Widget& w = widgets[idx];
        if (rect_is_empty(rect_intersect(w.rect, clip))) continue;
        const Surface* target = w.in_rail ? &surf : &pane_surf;
        const bool is_hover = (w.id != WidgetId::none && w.id == hovered_id);
        const bool has_ripple = (ripple_still_running && w.id != WidgetId::none && w.id == ripple.widget_id);

        switch (w.kind) {
            case WidgetKind::nav: {
                const std::optional<uint32_t> bg = w.selected
                    ? std::optional<uint32_t>(pal->selected)
                    : (is_hover ? std::optional<uint32_t>(pal->rail_hover) : std::nullopt);
                const Rect face = button.paint(target, w.rect, bg);
                if (has_ripple) {
                    paint_ripple(target, face, pal->ink, ripple_progress, scale);
                }
                // Exact alignment from preferences_style.inc: left=10, icon=19x19, text at left+27.
                const int32_t icon_side = dip(scale, 19.0f);
                const int32_t ix = face.left + dip(scale, 10.0f);
                const int32_t iy = (face.top + face.bottom - icon_side) / 2;
                controls::draw_nav_glyph(target, w.glyph, Rect{ix, iy, ix + icon_side, iy + icon_side}, pal->ink);
                if (w.id == WidgetId::nav_update && update.ready() && !w.selected) {
                    graphics::draw::draw_disc(
                        target,
                        static_cast<float>(face.right - dip(scale, 13.0f)),
                        static_cast<float>((face.top + face.bottom) / 2),
                        3.0f * scale,
                        pal->ink,
                        255);
                }
                draw_text_aligned(
                    target, platform, w.selected ? &font_head : &font_body, w.label,
                    Rect{ix + dip(scale, 27.0f), face.top, face.right - dip(scale, 6.0f), face.bottom},
                    pal->ink, false);
                break;
            }
            case WidgetKind::title: {
                draw_text_aligned(target, platform, &font_title, w.label, w.rect, pal->ink, false);
                break;
            }
            case WidgetKind::heading: {
                draw_text_aligned(target, platform, &font_head, w.label, w.rect, pal->ink, false);
                break;
            }
            case WidgetKind::text: {
                draw_text_aligned(target, platform, &font_body, w.label, w.rect, pal->muted, false);
                break;
            }
            case WidgetKind::progress: {
                const Download& transfer = (active_page == 5) ? ocr_progress : update_progress;
                char buf[32];
                const std::string_view label = transfer.label(buf, sizeof(buf));
                Rect box = w.rect;
                if (transfer.known) {
                    // Keep the track fixed as the percentage gains digits.
                    const int32_t label_width = measure_label_w(platform, &font_body, label, scale);
                    const int32_t reserved = dip(scale, transfer.step == 0 ? 44.0f : 78.0f);
                    box.left = std::max(box.left, box.right - label_width - dip(scale, 2.0f));
                    const int32_t h = std::max(2, dip(scale, 4.0f));
                    const int32_t top = w.rect.top + (rect_height(w.rect) - h) / 2;
                    Rect bar{w.rect.left, top, std::min(box.left, box.right - reserved) - dip(scale, 10.0f), top + h};
                    const float radius = static_cast<float>(h) * 0.5f;
                    if (rect_width(bar) > 0) {
                        graphics::draw::fill_rounded_rect(target, bar, radius, pal->selected, 255);
                        bar.right = bar.left + (rect_width(bar) * static_cast<int32_t>(transfer.amount)) / 100;
                        if (rect_width(bar) > 0) {
                            graphics::draw::fill_rounded_rect(target, bar, radius, pal->ink, 255);
                        }
                    }
                }
                draw_text_aligned(target, platform, &font_body, label, box, pal->ink, false);
                break;
            }
            case WidgetKind::checkbox:
            case WidgetKind::radio: {
                const bool hover = is_hover && w.enabled;
                const uint32_t ink = w.enabled ? pal->ink : pal->disabled_ink;
                const Rect face = button.paint(target, w.rect, hover ? std::optional<uint32_t>(pal->paper_hover) : std::nullopt);
                const uint32_t bg = hover ? pal->paper_hover : pal->paper;
                if (has_ripple) {
                    paint_ripple(target, face, pal->ink, ripple_progress, scale);
                }
                const int32_t side = dip(scale, 16.0f);
                const int32_t mx = face.left + dip(scale, 8.0f);
                const int32_t my = (face.top + face.bottom - side) / 2;
                controls::draw_selection_mark(
                    target, Rect{mx, my, mx + side, my + side},
                    w.kind == WidgetKind::radio, w.checked,
                    ink, w.enabled ? pal->muted : pal->disabled_ink, bg);
                draw_text_aligned(
                    target, platform, &font_body, w.label,
                    Rect{mx + side + dip(scale, 9.0f), face.top, face.right - dip(scale, 4.0f), face.bottom},
                    ink, false);
                break;
            }
            case WidgetKind::button: {
                const Rect face = button.paint(target, w.rect, pal->field_bg(is_hover && w.enabled));
                if (has_ripple) {
                    paint_ripple(target, face, pal->ink, ripple_progress, scale);
                }
                draw_text_aligned(target, platform, &font_body, w.label, face, w.enabled ? pal->ink : pal->disabled_ink, true);
                break;
            }
            case WidgetKind::combo: {
                const uint32_t ink = w.enabled ? pal->ink : pal->muted;
                // Left label
                draw_text_aligned(
                    target, platform, &font_body, w.label,
                    Rect{x0, w.rect.top, w.rect.left - dip(scale, 8.0f), w.rect.bottom},
                    ink, false);
                // Right flat rounded dropdown face matching combo_face() in preferences_style.inc
                const uint32_t bg = pal->field_bg(w.enabled && (is_hover || open_combo_id == w.id));
                (void)field_btn.paint(target, w.rect, bg);
                if (has_ripple) {
                    paint_ripple(target, w.rect, pal->ink, ripple_progress, scale);
                }
                draw_text_aligned(
                    target, platform, &font_body, w.value_text,
                    Rect{w.rect.left + dip(scale, 10.0f), w.rect.top, w.rect.right - dip(scale, 24.0f), w.rect.bottom},
                    ink, false);
                // Crisp chevron arrow
                const float cx = static_cast<float>(w.rect.right - dip(scale, 14.0f));
                const float cy = static_cast<float>((w.rect.top + w.rect.bottom) / 2);
                const float d = std::max(3.5f * scale, 3.0f);
                const float chev[6] = { cx - d, cy - d * 0.5f, cx, cy + d * 0.5f, cx + d, cy - d * 0.5f };
                graphics::draw::draw_polyline(target, chev, 6, std::max(1.2f * scale, 1.1f), ink, 255, false);
                break;
            }
            case WidgetKind::hotkey: {
                draw_text_aligned(
                    target, platform, &font_body, w.label,
                    Rect{x0, w.rect.top, w.rect.left - dip(scale, 8.0f), w.rect.bottom},
                    pal->ink, false);
                const uint32_t bg = w.selected ? pal->selected : pal->field_bg(is_hover);
                (void)field_btn.paint(target, w.rect, bg);
                if (has_ripple) {
                    paint_ripple(target, w.rect, pal->ink, ripple_progress, scale);
                }
                draw_text_aligned(
                    target, platform, &font_body, w.value_text, w.rect,
                    (w.enabled || w.selected) ? pal->ink : 0xDA4949u, true);
                break;
            }
            case WidgetKind::help: {
                const bool hot = (hovered_help_idx == static_cast<int32_t>(idx));
                if (hot) {
                    graphics::draw::fill_rounded_rect(target, w.rect, static_cast<float>(rect_height(w.rect)) * 0.5f, pal->selected, 255);
                }
                const int32_t side = dip(scale, 19.0f);
                const int32_t gx = (w.rect.left + w.rect.right - side) / 2;
                const int32_t gy = (w.rect.top + w.rect.bottom - side) / 2;
                controls::draw_nav_glyph(
                    target, controls::NavGlyph::help,
                    Rect{gx, gy, gx + side, gy + side},
                    hot ? pal->ink : pal->muted);
                break;
            }
        }
    }

    // Draw subtle scrollbar indicator if content overflows vertically.
    if (max_scroll > 0) {
        graphics::draw::fill_rounded_rect(
            &surf, scrollbar().thumb(scroll_y), 3.0f * scale,
            dragging_scroll ? pal->thumb_drag : pal->thumb, 255);
    }

    // 3. Draw active Combo popup menu on top of everything.
    if (open_combo_id != WidgetId::none) {
        for (size_t i = 0; i < widget_count; ++i) {
            const Widget& w = widgets[i];
            if (w.id != open_combo_id) continue;
            const Rect pop = combo_popup_rect(&w);
            if (rect_is_empty(rect_intersect(pop, clip))) break;
            graphics::draw::fill_rounded_rect(&surf, pop, 6.0f * scale, pal->paper, 255);
            graphics::draw::draw_frame(&surf, pop, std::max(dip(scale, 1.0f), 1), pal->popup_edge, 255);
            const Rows rows = combo_rows(pop, scale);
            for (size_t ci = 0; ci < w.choices.size(); ++ci) {
                const Rect row_r = rows.item(static_cast<int32_t>(ci));
                const bool highlight = (hovered_combo_row >= 0)
                    ? (hovered_combo_row == static_cast<int32_t>(ci))
                    : (ci == w.choice_idx);
                if (highlight) {
                    graphics::draw::fill_rounded_rect(&surf, row_r, 4.0f * scale, pal->selected, 255);
                }
                draw_text_aligned(
                    &surf, platform, &font_body, w.choices[ci],
                    Rect{row_r.left + dip(scale, 8.0f), row_r.top, row_r.right - dip(scale, 6.0f), row_r.bottom},
                    pal->ink, false);
            }
            break;
        }
    }

    // 4. Draw floating help tooltip when hovering a '?' icon.
    if (hovered_help_idx >= 0 && hovered_help_idx < static_cast<int32_t>(widget_count)) {
        const Widget& hw = widgets[static_cast<size_t>(hovered_help_idx)];
        if (!hw.hint.empty()) {
            const int32_t tw = std::min(measure_label_w(platform, &font_body, hw.hint, scale) + dip(scale, 22.0f),
                                        width - rail_w - dip(scale, 24.0f));
            const int32_t th = dip(scale, 34.0f);
            const int32_t tx = std::max(rail_w + dip(scale, 8.0f),
                                        std::min(hw.rect.left - tw + rect_width(hw.rect), width - tw - dip(scale, 10.0f)));
            // Keep the hint clear of the native editor above the canvas.
            const int32_t below = hw.rect.bottom + dip(scale, 4.0f);
            const bool over_edit = !rect_is_empty(field_rect) && below < field_rect.bottom && below + th > field_rect.top;
            const int32_t ty = (below + th < height && !over_edit)
                ? below
                : std::max(0, hw.rect.top - th - dip(scale, 4.0f));
            const Rect tip_r{tx, ty, tx + tw, ty + th};
            graphics::draw::fill_rounded_rect(&surf, tip_r, 5.0f * scale, pal->tip_bg, 245);
            draw_text_aligned(
                &surf, platform, &font_body, hw.hint,
                Rect{tip_r.left + dip(scale, 10.0f), tip_r.top, tip_r.right - dip(scale, 10.0f), tip_r.bottom},
                0xF5F5F5u, false);
        }
    }

    return ripple_still_running;
}

void PrefsUi::paint_ripple(
    const Surface* surf,
    Rect box,
    uint32_t ink_rgb,
    double progress,
    float scale) const noexcept {
    const double left = 1.0 - progress;
    const uint8_t alpha = static_cast<uint8_t>(std::lround(42.0 * left));
    const float dx_l = ripple.click_x - static_cast<float>(box.left);
    const float dx_r = static_cast<float>(box.right) - ripple.click_x;
    const float dy_t = ripple.click_y - static_cast<float>(box.top);
    const float dy_b = static_cast<float>(box.bottom) - ripple.click_y;
    const float dx = std::max(dx_l, dx_r);
    const float dy = std::max(dy_t, dy_b);
    const float max_r = std::sqrt(dx * dx + dy * dy);
    const float radius = 1.0f + max_r * static_cast<float>(1.0 - left * left);
    ui::draw_clipped_ripple(
        surf, box, dip(scale, 1.0f), 6.0f * scale,
        ripple.click_x, ripple.click_y, radius, ink_rgb, alpha);
}

} // namespace snip::ui::prefs_view
