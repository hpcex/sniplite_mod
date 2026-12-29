#include "ui/preferences.hpp"

#include "core/action.hpp"
#include "core/i18n.hpp"
#include "features.hpp"

#include <cstddef>

namespace snip::ui::prefs_schema {

PrefSchema SchemaBuilder::build(const config::Config* cfg) noexcept {
    using i18n::StringId;
    const config::Language lang = cfg->active_language();

    page_titles[0] = i18n::text(lang, StringId::page_general);
    page_titles[1] = i18n::text(lang, StringId::page_capture);
    page_titles[2] = i18n::text(lang, StringId::page_pin);
    page_titles[3] = i18n::text(lang, StringId::page_record);
    page_titles[4] = i18n::text(lang, StringId::page_picker);
    page_titles[5] = i18n::text(lang, StringId::page_ocr);
    page_titles[6] = i18n::text(lang, StringId::page_hotkeys);
    page_titles[7] = i18n::text(lang, StringId::page_permissions);
    page_titles[8] = i18n::text(lang, StringId::page_update);
    page_titles[9] = i18n::text(lang, StringId::page_about);

    const PrefItem raw[22] = {
        // Page 0: General
        PrefItem{
            .item_id = PREF_ID_LANGUAGE,
            .page_index = PAGE_GENERAL,
            .kind = SNIP_PREF_CHOICE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_language),
            .hint_utf8 = nullptr,
            .int_value = static_cast<int32_t>(cfg->language),
            .bool_value = false,
            .text_value = i18n::text(lang, StringId::language_choices),
        },
        PrefItem{
            .item_id = PREF_ID_THEME,
            .page_index = PAGE_GENERAL,
            .kind = SNIP_PREF_CHOICE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_theme),
            .hint_utf8 = nullptr,
            .int_value = static_cast<int32_t>(cfg->theme),
            .bool_value = false,
            .text_value = i18n::text(lang, StringId::theme_choices),
        },
        PrefItem{
            .item_id = PREF_ID_LOW_MEMORY,
            .page_index = PAGE_CAPTURE,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_WINDOWS,
            .label_utf8 = i18n::text(lang, StringId::pref_low_memory),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->capture_gdi,
            .text_value = nullptr,
        },
        // Page 1: Capture
        PrefItem{
            .item_id = PREF_ID_AUTO_COPY,
            .page_index = PAGE_CAPTURE,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_auto_copy),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->auto_copy_on_double_click,
            .text_value = nullptr,
        },
        PrefItem{
            .item_id = PREF_ID_ALSO_SAVE,
            .page_index = PAGE_CAPTURE,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_also_save),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->also_save_on_copy,
            .text_value = nullptr,
        },
        PrefItem{
            .item_id = PREF_ID_IMAGE_FORMAT,
            .page_index = PAGE_CAPTURE,
            .kind = SNIP_PREF_CHOICE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_image_format),
            .hint_utf8 = nullptr,
            .int_value = static_cast<int32_t>(cfg->default_format),
            .bool_value = false,
            .text_value = "PNG|JPG",
        },
        PrefItem{
            .item_id = PREF_ID_UNIFORM_ARROW,
            .page_index = PAGE_CAPTURE,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_uniform_arrow),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->uniform_arrow,
            .text_value = nullptr,
        },
        // Page 2: Pin
        PrefItem{
            .item_id = PREF_ID_PIN_TOP,
            .page_index = PAGE_PIN,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_pin_top),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->pin_always_on_top,
            .text_value = nullptr,
        },
        PrefItem{
            .item_id = PREF_ID_PIN_TEXT,
            .page_index = PAGE_PIN,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_pin_text),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->pin_text_enabled,
            .text_value = nullptr,
        },
        PrefItem{
            .item_id = PREF_ID_PIN_BORDER,
            .page_index = PAGE_PIN,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pin_border),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->pin_border,
            .text_value = nullptr,
        },
        PrefItem{
            .item_id = PREF_ID_PIN_SHADOW,
            .page_index = PAGE_PIN,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pin_shadow),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->pin_shadow,
            .text_value = nullptr,
        },
        // Page 3: Record
        PrefItem{
            .item_id = 301,
            .page_index = PAGE_RECORD,
            .kind = SNIP_PREF_SECTION,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_record_hint),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = false,
            .text_value = nullptr,
        },
        // Page 4: Color Picker
        PrefItem{
            .item_id = PREF_ID_PICKER_HEX,
            .page_index = PAGE_PICKER,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_picker_hex),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->picker_hex_default,
            .text_value = nullptr,
        },
        // Page 5: OCR
        PrefItem{
            .item_id = PREF_ID_OCR_ENABLED,
            .page_index = PAGE_OCR,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_ocr_enabled),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->ocr_enabled,
            .text_value = nullptr,
        },
        // Page 6: Hotkeys
        PrefItem{
            .item_id = PREF_ID_HOTKEY_PRIORITY,
            .page_index = PAGE_HOTKEYS,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::hotkey_priority),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->hotkey_priority,
            .text_value = nullptr,
        },
        PrefItem{
            .item_id = PREF_ID_YIELD_FULLSCREEN,
            .page_index = PAGE_HOTKEYS,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_WINDOWS,
            .label_utf8 = i18n::text(lang, StringId::pref_yield_fullscreen),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->yield_hotkey_fullscreen,
            .text_value = nullptr,
        },
        PrefItem{
            .item_id = 201,
            .page_index = PAGE_HOTKEYS,
            .kind = SNIP_PREF_HOTKEY,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_hotkey_capture),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = false,
            .text_value = cfg->hotkeys[0].data(),
        },
        PrefItem{
            .item_id = 202,
            .page_index = PAGE_HOTKEYS,
            .kind = SNIP_PREF_HOTKEY,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_hotkey_pin),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = false,
            .text_value = cfg->hotkeys[3].data(),
        },
        PrefItem{
            .item_id = 203,
            .page_index = PAGE_HOTKEYS,
            .kind = SNIP_PREF_HOTKEY,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_hotkey_ocr),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = false,
            .text_value = cfg->hotkeys[7].data(),
        },
        // Page 8: Update
        PrefItem{
            .item_id = 701,
            .page_index = PAGE_UPDATE,
            .kind = SNIP_PREF_ACTION,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_update_check),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = false,
            .text_value = nullptr,
        },
        PrefItem{
            .item_id = PREF_ID_AUTO_UPDATE,
            .page_index = PAGE_UPDATE,
            .kind = SNIP_PREF_TOGGLE,
            .platform_mask = PLAT_ALL,
            .label_utf8 = i18n::text(lang, StringId::pref_auto_update),
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = cfg->auto_update,
            .text_value = nullptr,
        },
        // Page 9: About
        PrefItem{
            .item_id = 801,
            .page_index = PAGE_ABOUT,
            .kind = SNIP_PREF_SECTION,
            .platform_mask = PLAT_ALL,
            .label_utf8 = config::kDisplayProduct,
            .hint_utf8 = nullptr,
            .int_value = 0,
            .bool_value = false,
            .text_value = nullptr,
        },
    };

    size_t count = 0;
    for (const auto& item : raw) {
        if (!actions::page_available(item.page_index) || (!features::ocr && item.item_id == 203)) {
            continue;
        }
        items[count++] = item;
    }
    for (size_t page = 0; page < 10; ++page) {
        if (!actions::page_available(page)) {
            page_titles[page] = "";
        }
    }
    return PrefSchema{
        .page_count = 10,
        .page_titles_utf8 = page_titles,
        .item_count = static_cast<uint32_t>(count),
        .items = items,
    };
}

void apply_change(config::Config* cfg, uint32_t item_id, bool bool_value, int32_t int_value) noexcept {
    switch (item_id) {
        case PREF_ID_AUTO_COPY:
            cfg->auto_copy_on_double_click = bool_value;
            break;
        case PREF_ID_AUTO_UPDATE:
            cfg->auto_update = features::update && bool_value;
            break;
        case PREF_ID_ALSO_SAVE:
            cfg->also_save_on_copy = bool_value;
            break;
        case PREF_ID_IMAGE_FORMAT:
            cfg->default_format = (int_value == 1) ? SNIP_FORMAT_JPEG : SNIP_FORMAT_PNG;
            break;
        case PREF_ID_PIN_TOP:
            cfg->pin_always_on_top = bool_value;
            break;
        case PREF_ID_PIN_TEXT:
            cfg->pin_text_enabled = bool_value;
            break;
        case PREF_ID_PIN_BORDER:
            cfg->pin_border = bool_value;
            break;
        case PREF_ID_PIN_SHADOW:
            cfg->pin_shadow = bool_value;
            break;
        case PREF_ID_HOTKEY_PRIORITY:
            cfg->hotkey_priority = bool_value;
            break;
        case PREF_ID_YIELD_FULLSCREEN:
            cfg->yield_hotkey_fullscreen = bool_value;
            break;
        case PREF_ID_LOW_MEMORY:
            cfg->capture_gdi = bool_value;
            break;
        case PREF_ID_OCR_ENABLED:
            cfg->ocr_enabled = features::ocr && bool_value;
            break;
        case PREF_ID_UNIFORM_ARROW:
            cfg->uniform_arrow = bool_value;
            break;
        case PREF_ID_PICKER_HEX:
            cfg->picker_hex_default = bool_value;
            break;
        case PREF_ID_LANGUAGE:
            cfg->language = i18n::language(static_cast<uint32_t>(int_value));
            break;
        case PREF_ID_THEME:
            switch (int_value) {
                case 1: cfg->theme = config::Theme::light; break;
                case 2: cfg->theme = config::Theme::dark; break;
                default: cfg->theme = config::Theme::auto_t; break;
            }
            break;
        default:
            break;
    }
}

} // namespace snip::ui::prefs_schema
