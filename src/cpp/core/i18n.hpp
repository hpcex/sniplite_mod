#pragma once

#include "core/config.hpp"
#include "labels_data.hpp"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace snip::i18n {

using StringId = labels::Id;

inline config::Language language(uint32_t value) noexcept {
    if (value > 0 && value <= static_cast<uint32_t>(config::Language::es)) {
        return static_cast<config::Language>(value);
    }
    return config::Language::system;
}

inline std::string_view lookup_sv(size_t row, config::Language lang) noexcept {
    int col_i = std::max(0, static_cast<int>(lang) - 1);
    size_t col = static_cast<size_t>(col_i);
    size_t start = labels::kBases[col] + labels::kOffsets[col][row];
    size_t end   = labels::kBases[col] + labels::kOffsets[col][row + 1] - 1;
    return std::string_view(reinterpret_cast<const char*>(labels::kStrings + start), end - start);
}

inline const char* lookup_cstr(size_t row, config::Language lang) noexcept {
    int col_i = std::max(0, static_cast<int>(lang) - 1);
    size_t col = static_cast<size_t>(col_i);
    size_t start = labels::kBases[col] + labels::kOffsets[col][row];
    return reinterpret_cast<const char*>(labels::kStrings + start);
}

struct Locale {
    config::Language lang = config::Language::en;

    static Locale from_id(uint32_t id) noexcept { return Locale{language(id)}; }

    std::string_view tr(StringId id) const noexcept {
        return lookup_sv(static_cast<size_t>(id), lang);
    }

    const char* tr_cstr(StringId id) const noexcept {
        return lookup_cstr(static_cast<size_t>(id), lang);
    }

    std::string_view editor_name(actions::EditorAction action) const noexcept {
        using EA = actions::EditorAction;
        switch (action) {
            case EA::none:      return {};
            case EA::copy:      return tr(StringId::copy);
            case EA::save:      return tr(StringId::save);
            case EA::pin:       return tr(StringId::page_pin);
            case EA::ocr:       return tr(StringId::recognize_text);
            case EA::ocr_copy:  return tr(StringId::recognize_and_copy);
            case EA::long_shot: return tr(StringId::long_screenshot_other);
            case EA::record:    return tr(StringId::record_screen_other);
            case EA::gif:       return tr(StringId::record_gif);
            case EA::size:      return tr(StringId::selection_position_and_size);
            case EA::undo:      return tr(StringId::undo);
            case EA::redo:      return tr(StringId::redo);
            case EA::all:       return tr(StringId::select_whole_screen);
            case EA::rect:      return tr(StringId::rectangle);
            case EA::ellipse:   return tr(StringId::ellipse);
            case EA::line:      return tr(StringId::line);
            case EA::arrow:     return tr(StringId::arrow);
            case EA::pen:       return tr(StringId::pen);
            case EA::marker:    return tr(StringId::highlighter);
            case EA::mosaic:    return tr(StringId::mosaic);
            case EA::text:      return tr(StringId::text);
            case EA::number:    return tr(StringId::number);
            case EA::spot:      return tr(StringId::spotlight);
            case EA::lens:      return tr(StringId::magnifier);
            case EA::color:     return tr(StringId::copy_color);
        }
        return {};
    }
};

inline const char* text(config::Language lang, StringId id) noexcept {
    return lookup_cstr(static_cast<size_t>(id), lang);
}

inline const char* native(config::Language lang, const char* key) noexcept {
    if (lang == config::Language::en || lang == config::Language::system) return key;
    size_t left = labels::kShared;
    size_t right = labels::kTotal;
    std::string_view english(key);
    while (left < right) {
        size_t mid = (left + right) / 2;
        std::string_view cand = lookup_sv(mid, config::Language::en);
        int cmp = cand.compare(english);
        if (cmp == 0) return lookup_cstr(mid, lang);
        if (cmp < 0) left = mid + 1;
        else right = mid;
    }
    return key;
}

} // namespace snip::i18n
