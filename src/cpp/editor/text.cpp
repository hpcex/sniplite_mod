//
// text.cpp
//
// Selection offsets are UTF-8 byte boundaries in the current text annotation.
//

#include "editor/text.hpp"

#include <algorithm>
#include <cstdint>

namespace snip::editor {

namespace {

size_t previous(std::string_view text, size_t at) noexcept {
    size_t i = (at > 0) ? (at - 1) : 0;
    while (i > 0 && (static_cast<uint8_t>(text[i]) & 0xC0u) == 0x80u) {
        --i;
    }
    return i;
}

size_t next(std::string_view text, size_t at) noexcept {
    if (at >= text.size()) return text.size();
    size_t i = at + 1;
    while (i < text.size() && (static_cast<uint8_t>(text[i]) & 0xC0u) == 0x80u) {
        ++i;
    }
    return i;
}

int32_t div_floor(int32_t a, int32_t b) noexcept {
    int32_t q = a / b;
    const int32_t r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) --q;
    return q;
}

} // namespace

void Cursor::move(size_t to, bool extend) noexcept {
    offset = to;
    if (!extend) anchor = to;
    preferred_x = std::nullopt;
    group = Group::none;
}

size_t Cursor::hit(
    const Annotation& a,
    const Platform* platform,
    float scale,
    int32_t x,
    int32_t y) noexcept {
    const std::string_view text = a.text_utf8;
    const int32_t line = div_floor(y - a.start.y, a.row_height(scale));
    size_t lo = 0;
    size_t hi = a.line_end(0);
    for (int32_t i = 0; i < line && hi < text.size(); ++i) {
        lo = hi + 1;
        hi = a.line_end(lo);
    }
    if (x <= a.start.x) return lo;
    if (x >= a.end.x) return hi;
    while (lo < hi) {
        size_t mid = previous(text, lo + (hi - lo) / 2 + 1);
        if (mid == lo) mid = next(text, lo);
        if (mid == hi) break;
        if (x < a.text_x(platform, scale, mid)) hi = mid;
        else lo = mid;
    }
    return (x - a.text_x(platform, scale, lo) < a.text_x(platform, scale, hi) - x) ? lo : hi;
}

bool Cursor::replace(AnnotationList& list, size_t idx, std::string_view bytes) noexcept {
    const size_t first = std::min(anchor, offset);
    const size_t last = std::max(anchor, offset);
    if (first == last && bytes.empty()) return false;
    Annotation& a = list.items[idx];
    std::string& text = a.text_utf8;
    const size_t removed = last - first;
    const size_t extra = (bytes.size() > removed) ? (bytes.size() - removed) : 0;
    try {
        text.reserve(text.size() + extra);
    } catch (...) {
        return false;
    }

    const bool is_cut = (group == Group::cut);
    if (list.draft) {
        list.finish_text(true);
    } else if (group == Group::none || is_cut || undo_len != list.undo_ops.size() ||
               (group == Group::typing && bytes.empty())) {
        try {
            Annotation before = a.clone();
            const size_t count = list.undo_ops.size();
            list.record_edit(idx, std::move(before));
            if (list.undo_ops.size() > count) {
                list.undo_ops[count].caret = offset;
            }
        } catch (...) {
            return false;
        }
    }

    text.replace(first, removed, bytes.data(), bytes.size());

    // Unify CRLF, CR and Unicode line/paragraph separators as LF.
    size_t end = first;
    for (size_t i = 0; i < bytes.size(); ++i) {
        uint8_t c = static_cast<uint8_t>(bytes[i]);
        if (c == '\r') {
            if (i + 1 < bytes.size() && bytes[i + 1] == '\n') ++i;
            c = '\n';
        } else if (c == 0xE2u && i + 2 < bytes.size() &&
                   static_cast<uint8_t>(bytes[i + 1]) == 0x80u &&
                   (static_cast<uint8_t>(bytes[i + 2]) == 0xA8u ||
                    static_cast<uint8_t>(bytes[i + 2]) == 0xA9u)) {
            i += 2;
            c = '\n';
        } else if (c < static_cast<uint8_t>(' ') && c != '\n') {
            c = ' ';
        }
        text[end] = static_cast<char>(c);
        ++end;
    }
    if (end < first + bytes.size()) {
        text.erase(end, first + bytes.size() - end);
    }

    move(end, false);
    undo_len = list.undo_ops.size();
    group = !bytes.empty()
        ? Group::typing
        : ((is_cut && !text.empty()) ? Group::none : Group::deleting);
    return true;
}

Cursor::Action Cursor::key(
    const Annotation& a,
    const KeyEvent* event,
    const Platform* platform,
    float scale) noexcept {
    if (!event) return Action::none;
    const std::string_view text = a.text_utf8;
    const bool shift = (event->modifiers & MOD_SHIFT) != 0;
    const bool cmd = (event->modifiers & MOD_SUPER) != 0;
    const bool shortcut = (cmd || (event->modifiers & MOD_CTRL) != 0) && (event->modifiers & MOD_ALT) == 0;
    const size_t first = std::min(anchor, offset);
    const size_t last = std::max(anchor, offset);

    if (shortcut && (event->key == SNIP_KEY_A || event->virtual_key == 'A')) {
        move(text.size(), true);
        anchor = 0;
    } else if (shortcut && (event->key == SNIP_KEY_C || event->virtual_key == 'C' || event->virtual_key == 'X')) {
        if (first == last) return Action::none;
        if (!platform || !platform->clipboard_write_text) return Action::none;
        if (platform->clipboard_write_text(platform->context, text.data() + first, last - first) &&
            event->virtual_key == 'X') {
            group = Group::cut;
            return Action::del;
        }
        return Action::none;
    } else {
        switch (event->key) {
            case SNIP_KEY_BACKSPACE:
            case SNIP_KEY_DELETE:
                if (first == last) {
                    anchor = (event->key == SNIP_KEY_BACKSPACE) ? previous(text, first) : next(text, first);
                }
                return Action::del;

            case SNIP_KEY_LEFT:
                move(cmd ? a.line_start(offset) : ((!shift && first != last) ? first : previous(text, offset)), shift);
                break;

            case SNIP_KEY_RIGHT:
                move(cmd ? a.line_end(offset) : ((!shift && first != last) ? last : next(text, offset)), shift);
                break;

            case SNIP_KEY_UP:
            case SNIP_KEY_DOWN: {
                const bool up = (event->key == SNIP_KEY_UP);
                const int32_t y = a.line_y(scale, offset);
                const int32_t dy = a.row_height(scale);
                const int32_t x = preferred_x.value_or(a.text_x(platform, scale, offset));
                const size_t target = (up && y == a.start.y)
                    ? static_cast<size_t>(0)
                    : ((!up && y + dy >= a.end.y)
                        ? text.size()
                        : hit(a, platform, scale, x, up ? (y - dy) : (y + dy)));
                move(target, shift);
                preferred_x = x;
                break;
            }

            default:
                switch (event->virtual_key) {
                    case 36: // Home
                        move(shortcut ? 0 : a.line_start(offset), shift);
                        break;
                    case 35: // End
                        move(shortcut ? text.size() : a.line_end(offset), shift);
                        break;
                    default:
                        return Action::none;
                }
                break;
        }
    }
    return Action::move;
}

} // namespace snip::editor
