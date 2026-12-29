#pragma once

#include "core/config.hpp"
#include "platform_types.hpp"

#include <cstdint>

namespace snip::ui::prefs_schema {

inline constexpr uint32_t PREF_ID_AUTO_COPY        = 101;
inline constexpr uint32_t PREF_ID_ALSO_SAVE        = 102;
inline constexpr uint32_t PREF_ID_PIN_TOP          = 103;
inline constexpr uint32_t PREF_ID_YIELD_FULLSCREEN = 104;
inline constexpr uint32_t PREF_ID_LOW_MEMORY       = 105;
inline constexpr uint32_t PREF_ID_OCR_ENABLED      = 106;
inline constexpr uint32_t PREF_ID_UNIFORM_ARROW    = 107;
inline constexpr uint32_t PREF_ID_LANGUAGE         = 109;
inline constexpr uint32_t PREF_ID_THEME            = 110;
inline constexpr uint32_t PREF_ID_PICKER_HEX       = 111;
inline constexpr uint32_t PREF_ID_PIN_TEXT         = 112;
inline constexpr uint32_t PREF_ID_IMAGE_FORMAT     = 113;
inline constexpr uint32_t PREF_ID_AUTO_UPDATE      = 114;
inline constexpr uint32_t PREF_ID_PIN_BORDER       = 115;
inline constexpr uint32_t PREF_ID_PIN_SHADOW       = 116;
inline constexpr uint32_t PREF_ID_HOTKEY_PRIORITY  = 117;

inline constexpr uint32_t PAGE_GENERAL     = 0;
inline constexpr uint32_t PAGE_CAPTURE     = 1;
inline constexpr uint32_t PAGE_PIN         = 2;
inline constexpr uint32_t PAGE_RECORD      = 3;
inline constexpr uint32_t PAGE_PICKER      = 4;
inline constexpr uint32_t PAGE_OCR         = 5;
inline constexpr uint32_t PAGE_HOTKEYS     = 6;
inline constexpr uint32_t PAGE_PERMISSIONS = 7;
inline constexpr uint32_t PAGE_UPDATE      = 8;
inline constexpr uint32_t PAGE_ABOUT       = 9;

// Mutable snapshot buffer backing the C ABI PrefSchema pointer.
struct SchemaBuilder {
    const char* page_titles[10]{};
    PrefItem items[22]{};

    // Populate the unified declarative schema from live runtime config.
    PrefSchema build(const config::Config* cfg) noexcept;
};

// Apply a preference toggle or choice mutation back to the live configuration.
void apply_change(config::Config* cfg, uint32_t item_id, bool bool_value, int32_t int_value) noexcept;

} // namespace snip::ui::prefs_schema
