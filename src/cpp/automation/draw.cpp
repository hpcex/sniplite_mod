//
// draw.cpp
//
// Use the same editable annotations and undo stack as pointer input.
//

#include "automation/draw.hpp"

#include "editor/annotation.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string_view>

namespace snip::automation {

namespace {

std::optional<Point> position(Rect box, Point p) noexcept {
    if (p.x < 0 || p.y < 0 || p.x > rect_width(box) || p.y > rect_height(box)) return std::nullopt;
    return Point{box.left + p.x, box.top + p.y};
}

} // namespace

bool append(capture::OverlaySession* s, const snip_draw_t* d) {
    if (!s || !d) return false;
    if (!s->settled(s->stream.session) || d->tool == 0 || d->tool > 11 ||
        d->size > 128 || d->color > 0xffffffu || d->fill > 1) {
        return false;
    }
    if (std::abs(static_cast<int64_t>(d->bend.x)) > rect_width(s->selection) ||
        std::abs(static_cast<int64_t>(d->bend.y)) > rect_height(s->selection)) {
        return false;
    }
    const auto tool = static_cast<editor::ToolKind>(d->tool);
    const auto start = position(s->selection, d->start);
    if (!start) return false;
    const auto end = position(s->selection, d->end);
    if (!end) return false;
    const int64_t dx = std::abs(static_cast<int64_t>(end->x) - static_cast<int64_t>(start->x));
    const int64_t dy = std::abs(static_cast<int64_t>(end->y) - static_cast<int64_t>(start->y));

    const size_t text_len = strnlen(d->text, sizeof(d->text));
    if (text_len == sizeof(d->text)) return false;
    const std::string_view text(d->text, text_len);
    if (!utf8_valid(text)) return false;
    if (!text.empty() && tool != editor::ToolKind::text && tool != editor::ToolKind::number) return false;
    if (d->fill != 0 && tool != editor::ToolKind::ellipse && tool != editor::ToolKind::rect) return false;
    if ((d->bend.x != 0 || d->bend.y != 0) && !editor::is_segment(tool)) return false;

    editor::Annotation a{};
    a.tool = tool;
    a.start = *start;
    a.end = *end;
    a.bend = d->bend;
    a.color_rgb = d->color;
    a.custom_size = static_cast<int32_t>(d->size);
    a.alpha = (tool == editor::ToolKind::marker) ? s->marker_alpha : 255u;
    a.fill_style = (d->fill != 0) ? editor::FillStyle::solid : editor::FillStyle::outline;
    a.text_style = editor::TEXT_SHADOW;
    a.caption_frame = (tool == editor::ToolKind::number);

    try {
        switch (tool) {
            case editor::ToolKind::number:
            case editor::ToolKind::text: {
                if (tool == editor::ToolKind::text && text.empty()) return false;
                size_t newlines = 0;
                for (char ch : text) {
                    if (ch == '\n') ++newlines;
                }
                if (newlines > 40) return false;
                a.text_utf8.assign(text.data(), text.size());
                const Display* disp = &s->displays.displays[static_cast<size_t>(s->active_display)];
                a.measure_text(s->platform, disp->scale_factor);
                if (tool == editor::ToolKind::number) {
                    a.number_at = *start;
                    a.number_value = s->annotations.next_number;
                    a.place_caption(s->selection, s->rotation, disp);
                }
                break;
            }
            case editor::ToolKind::pen:
            case editor::ToolKind::marker:
                a.stroke_points.reserve(4);
                a.append_point(*start);
                a.append_point(*end);
                break;
            case editor::ToolKind::line:
            case editor::ToolKind::arrow:
                if (dx + dy < 3) return false;
                break;
            default:
                if (std::min(dx, dy) < 2) return false;
                break;
        }
        s->annotations.push(std::move(a));
    } catch (...) {
        return false;
    }

    s->picked_anno = std::nullopt;
    s->damage = std::nullopt;
    s->dirty_canvas = true;
    s->dirty_toolbar = true;
    s->flush_layers();
    return true;
}

} // namespace snip::automation
