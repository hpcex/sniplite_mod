#pragma once

//
// text.hpp
//
// Selection offsets are UTF-8 byte boundaries in the current text annotation.
//

#include "editor/annotation.hpp"
#include "editor/history.hpp"
#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace snip::editor {

struct Cursor {
    enum class Group : uint8_t {
        none,
        typing,
        deleting,
        cut,
    };

    enum class Action : uint8_t {
        none,
        move,
        del,
    };

    size_t anchor = 0;
    size_t offset = 0;
    bool dragging = false;
    std::optional<int32_t> preferred_x = std::nullopt;
    Group group = Group::none;
    size_t undo_len = 0;

    void move(size_t to, bool extend) noexcept;

    // Find the nearest insertion point without measuring every character.
    static size_t hit(
        const Annotation& a,
        const Platform* platform,
        float scale,
        int32_t x,
        int32_t y) noexcept;

    bool replace(AnnotationList& list, size_t idx, std::string_view bytes) noexcept;

    Action key(
        const Annotation& a,
        const KeyEvent* event,
        const Platform* platform,
        float scale) noexcept;
};

using TextCursor = Cursor;

} // namespace snip::editor
