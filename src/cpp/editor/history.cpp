//
// history.cpp
//
// Ordered annotation list with complete operation-based undo/redo
// (add, delete, edit, z-order) and scene rendering.
//

#include "editor/history.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace snip::editor {

namespace {

inline uint32_t sat_add_u32(uint32_t a, uint32_t b) noexcept {
    return (a > std::numeric_limits<uint32_t>::max() - b)
        ? std::numeric_limits<uint32_t>::max()
        : (a + b);
}

struct Spotlights {
    const Annotation* items = nullptr;
    size_t count = 0;
    const Annotation* live = nullptr;

    std::optional<Rect> next() noexcept {
        while (count > 0) {
            const Annotation* a = items++;
            --count;
            if (a->tool == ToolKind::spot) return rect_from_corners(a->start, a->end);
        }
        if (!live) return std::nullopt;
        const Annotation* l = live;
        live = nullptr;
        if (l->tool == ToolKind::spot) return rect_from_corners(l->start, l->end);
        return std::nullopt;
    }
};

// Sample the scene, never the retained preview. It can contain handles,
// stale pixels from another patch or the lens itself after a drag.
void render_lens_impl(
    const AnnotationList& list,
    const Annotation& lens,
    Spotlights holes,
    bool masked,
    const graphics::draw::Surface* dst,
    const graphics::draw::Surface* bg,
    float scale,
    const Platform* platform) {
    const auto layout = lens.lens(dst->extent());
    const Rect r = layout.sample;
    if (rect_is_empty(rect_intersect(layout.display, dst->clip)) ||
        !rect_equals(rect_intersect(r, bg->clip), r) ||
        (list.items.size() == 1 && holes.live == nullptr)) {
        lens.render(dst, bg, scale, platform);
        return;
    }

    const size_t width = static_cast<size_t>(rect_width(r));
    const size_t height = static_cast<size_t>(rect_height(r));
    const size_t count = width * height;
    uint32_t local[4096];
    std::vector<uint32_t> heap;
    uint32_t* buf = local;
    if (count > 4096) {
        try {
            heap.resize(count);
        } catch (...) {
            return;
        }
        buf = heap.data();
    }

    graphics::draw::Surface sample{};
    sample.pixels = buf;
    sample.stride = rect_width(r);
    sample.origin_x = r.left;
    sample.origin_y = r.top;
    sample.clip = r;
    sample.viewport = dst->extent();

    for (int32_t y = r.top; y < r.bottom; ++y) {
        std::memcpy(sample.pixel_ptr(r.left, y), bg->pixel_ptr(r.left, y), width * sizeof(uint32_t));
    }
    if (masked) graphics::draw::draw_spotlight(&sample, holes);
    for (const Annotation& a : list.items) {
        if (a.tool != ToolKind::lens && a.tool != ToolKind::spot) {
            a.render(&sample, bg, scale, platform);
        }
    }
    if (holes.live) {
        if (holes.live->tool != ToolKind::lens && holes.live->tool != ToolKind::spot) {
            holes.live->render(&sample, bg, scale, platform);
        }
    }
    lens.render(dst, &sample, scale, platform);
}

} // namespace

void AnnotationList::rebase_item(Annotation& item, int32_t dx, int32_t dy) noexcept {
    item.translate(dx, dy);
    if (item.lens_at) {
        item.lens_at->x += dx;
        item.lens_at->y += dy;
    }
}

void AnnotationList::rebase(int32_t dx, int32_t dy) noexcept {
    if (dx == 0 && dy == 0) return;
    for (Annotation& item : items) rebase_item(item, dx, dy);
    for (HistoryOp& op : undo_ops) {
        if (op.snapshot) rebase_item(*op.snapshot, dx, dy);
    }
    for (HistoryOp& op : redo_ops) {
        if (op.snapshot) rebase_item(*op.snapshot, dx, dy);
    }
}

void AnnotationList::clear() noexcept {
    items.clear();
    undo_ops.clear();
    clear_redo();
    next_number = 1;
    draft = false;
}

void AnnotationList::clear_redo() noexcept {
    redo_ops.clear();
}

void AnnotationList::begin_text(Annotation a) {
    assert(!draft && a.tool == ToolKind::text);
    undo_ops.reserve(undo_ops.size() + 1);
    items.push_back(std::move(a));
    draft = true;
    undone_text = false;
}

void AnnotationList::finish_text(bool keep) noexcept {
    if (!draft) return;
    draft = false;
    if (keep) {
        clear_redo();
        HistoryOp op{};
        op.kind = OpKind::add;
        op.index = items.size() - 1;
        undo_ops.push_back(std::move(op));
    } else {
        items.pop_back();
    }
}

bool AnnotationList::discard_empty(std::optional<size_t> selected) noexcept {
    if (draft) {
        finish_text(false);
        return true;
    }
    if (!selected) return false;
    const size_t idx = *selected;
    if (idx >= items.size() || undo_ops.empty()) return false;
    const Annotation& item = items[idx];
    if (item.tool != ToolKind::text || !item.text_utf8.empty()) return false;
    HistoryOp& last = undo_ops.back();
    if (last.kind != OpKind::edit || last.index != idx) return false;
    last.kind = OpKind::del;
    items.erase(items.begin() + static_cast<std::ptrdiff_t>(idx));
    return true;
}

void AnnotationList::push(Annotation anno) {
    undo_ops.reserve(undo_ops.size() + 1);
    items.reserve(items.size() + 1);
    clear_redo();
    const bool numbered = (anno.tool == ToolKind::number);
    HistoryOp op{};
    op.kind = OpKind::add;
    op.index = items.size();
    op.sequence = numbered ? next_number : 0;
    undo_ops.push_back(std::move(op));
    if (numbered) next_number = sat_add_u32(anno.number_value, 1);
    items.push_back(std::move(anno));
}

void AnnotationList::remove_at(size_t idx) {
    if (idx >= items.size()) return;
    undo_ops.reserve(undo_ops.size() + 1);
    clear_redo();
    HistoryOp op{};
    op.kind = OpKind::del;
    op.index = idx;
    op.snapshot = std::move(items[idx]);
    items.erase(items.begin() + static_cast<std::ptrdiff_t>(idx));
    undo_ops.push_back(std::move(op));
}

void AnnotationList::record_edit(size_t idx, Annotation before) {
    if (idx >= items.size() || (before.tool == ToolKind::text && before.text_utf8.empty())) {
        return;
    }
    try {
        undo_ops.reserve(undo_ops.size() + 1);
    } catch (...) {
        items[idx] = std::move(before);
        throw;
    }
    clear_redo();
    const uint32_t value = items[idx].number_value;
    const bool renumber = (before.tool == ToolKind::number && value != before.number_value);
    HistoryOp op{};
    op.kind = OpKind::edit;
    op.index = idx;
    op.sequence = renumber ? next_number : 0;
    op.snapshot = std::move(before);
    undo_ops.push_back(std::move(op));
    if (renumber) next_number = sat_add_u32(value, 1);
}

size_t AnnotationList::reorder(size_t idx, bool to_front) {
    if (items.size() <= 1 || idx >= items.size()) return idx;
    const size_t target = to_front ? (items.size() - 1) : 0;
    if (idx == target) return idx;
    undo_ops.reserve(undo_ops.size() + 1);
    clear_redo();
    move_layer(idx, target);
    HistoryOp op{};
    op.kind = OpKind::reorder;
    op.index = idx;
    op.target_index = target;
    undo_ops.push_back(std::move(op));
    return target;
}

void AnnotationList::move_layer(size_t from, size_t to) noexcept {
    if (from == to) return;
    Annotation moved = std::move(items[from]);
    if (from < to) {
        for (size_t i = from; i < to; ++i) {
            items[i] = std::move(items[i + 1]);
        }
    } else {
        for (size_t i = from; i > to; --i) {
            items[i] = std::move(items[i - 1]);
        }
    }
    items[to] = std::move(moved);
}

bool AnnotationList::undo() noexcept {
    return transfer(undo_ops, redo_ops, true);
}

bool AnnotationList::redo() noexcept {
    if (!transfer(redo_ops, undo_ops, false)) return false;
    (void)discard_empty(undo_ops.back().index);
    return true;
}

std::optional<size_t> AnnotationList::text_history(size_t idx, bool forward, size_t offset) noexcept {
    std::vector<HistoryOp>& stack = forward ? redo_ops : undo_ops;
    if (stack.empty()) return std::nullopt;
    HistoryOp& op = stack.back();
    if (op.index != idx) return std::nullopt;
    std::optional<size_t> caret = op.caret;

    if (draft) {
        if (!forward || !undone_text || op.kind != OpKind::add) return std::nullopt;
        finish_text(false);
        const bool ok = redo();
        assert(ok);
        (void)ok;
    } else if (op.kind == OpKind::edit) {
        if (op.snapshot && op.snapshot->text_utf8 == items[idx].text_utf8) {
            caret = offset;
        }
        std::vector<HistoryOp>& dest = forward ? undo_ops : redo_ops;
        if (!transfer(stack, dest, !forward)) return std::nullopt;
        dest.back().caret = offset;
    } else if (op.kind == OpKind::add && !forward && items[idx].tool == ToolKind::text) {
        if (!undo()) return std::nullopt;
        const Annotation& snap = *redo_ops.back().snapshot;
        Annotation blank = snap;
        blank.text_utf8.clear();
        blank.stroke_points.clear();
        blank.end = blank.start;
        try {
            items.push_back(std::move(blank));
        } catch (...) {
            return std::nullopt;
        }
        draft = true;
        undone_text = true;
        return static_cast<size_t>(0);
    } else {
        return std::nullopt;
    }
    return caret.value_or(items[idx].text_utf8.size());
}

bool AnnotationList::transfer(std::vector<HistoryOp>& src, std::vector<HistoryOp>& dst, bool reverse) noexcept {
    if (src.empty()) return false;
    try {
        dst.reserve(dst.size() + 1);
        if ((src.back().kind == OpKind::add || src.back().kind == OpKind::del) && src.back().snapshot.has_value()) {
            items.reserve(items.size() + 1);
        }
    } catch (...) {
        return false;
    }
    HistoryOp op = std::move(src.back());
    src.pop_back();
    op.caret = std::nullopt;
    if (op.sequence != 0) std::swap(op.sequence, next_number);
    switch (op.kind) {
        case OpKind::add:
        case OpKind::del:
            if (op.snapshot.has_value()) {
                items.insert(items.begin() + static_cast<std::ptrdiff_t>(op.index), std::move(*op.snapshot));
                op.snapshot = std::nullopt;
            } else {
                op.snapshot = std::move(items[op.index]);
                items.erase(items.begin() + static_cast<std::ptrdiff_t>(op.index));
            }
            break;
        case OpKind::edit:
            std::swap(*op.snapshot, items[op.index]);
            break;
        case OpKind::reorder:
            if (reverse) move_layer(op.target_index, op.index);
            else move_layer(op.index, op.target_index);
            break;
    }
    dst.push_back(std::move(op));
    return true;
}

bool AnnotationList::needs_background(const Annotation* live) const noexcept {
    const size_t total = items.size() + (live ? 1u : 0u);
    for (size_t i = 0; i < total; ++i) {
        const Annotation* a = (i < items.size()) ? &items[i] : live;
        switch (a->tool) {
            case ToolKind::marker:
            case ToolKind::mosaic:
            case ToolKind::lens:
                return true;
            default:
                break;
        }
    }
    return false;
}

AnnotationList::Preview AnnotationList::preview_bounds(
    const Annotation* live,
    Rect selection,
    Rect limit,
    float scale) const noexcept {
    Rect area{};
    bool tracks_selection = false;
    const int32_t extra = static_cast<int32_t>(std::ceil(8.0f * scale));
    const size_t total = items.size() + (live ? 1u : 0u);

    for (size_t i = 0; i < total; ++i) {
        const Annotation* a = (i < items.size()) ? &items[i] : live;
        if (a->tool == ToolKind::spot || a->tool == ToolKind::lens) {
            area = rect_unite(area, selection);
            tracks_selection = true;
        }
        Rect b = a->bounds(scale);
        if (a->tool == ToolKind::text && !a->text_utf8.empty() && a->line_height == 0) {
            b.right = limit.right;
            b.bottom = std::max(b.bottom, a->start.y + static_cast<int32_t>(std::ceil(a->effective_stroke_px(scale) * 2.0f)));
        }
        area = rect_unite(area, rect_inflate(b, extra));
    }

    if (rect_is_empty(area)) return Preview{};
    area.left &= ~static_cast<int32_t>(31);
    area.top &= ~static_cast<int32_t>(31);
    area.right = (area.right + 31) & ~static_cast<int32_t>(31);
    area.bottom = (area.bottom + 31) & ~static_cast<int32_t>(31);
    return Preview{rect_intersect(area, limit), tracks_selection};
}

std::optional<size_t> AnnotationList::pick(
    int32_t px,
    int32_t py,
    float scale,
    Rect area,
    bool text_only) const noexcept {
    std::optional<size_t> spot = std::nullopt;
    size_t idx = items.size();
    while (idx > 0) {
        --idx;
        const Annotation& a = items[idx];
        if (text_only && a.tool != ToolKind::text) continue;
        if (a.tool == ToolKind::lens && rect_contains(a.lens(area).display, px, py)) return idx;
        if (!a.hit_test(px, py, scale)) continue;
        if (a.tool == ToolKind::spot && rect_contains(rect_inflate(rect_from_corners(a.start, a.end), -4), px, py)) {
            if (!spot.has_value()) spot = idx;
        } else {
            return idx;
        }
    }
    return spot;
}

void AnnotationList::render_all(
    const Annotation* live_anno,
    const graphics::draw::Surface* dst,
    const graphics::draw::Surface* src_bg,
    float scale,
    const Platform* platform,
    Rect selection) const {
    const Spotlights holes{items.data(), items.size(), live_anno};
    Spotlights scan = holes;
    const bool masked = scan.next().has_value();

    if (dst->viewport.has_value()) {
        const uint32_t mask = static_cast<uint32_t>(graphics::draw::spotlight_alpha) << 24;
        const bool inside = masked && rect_equals(rect_intersect(dst->clip, selection), dst->clip);
        dst->clear(dst->clip, inside ? mask : 0u);
        if (masked && !inside) dst->clear(selection, mask);
        Spotlights it = holes;
        while (const auto hole = it.next()) {
            dst->clear(*hole, 0u);
        }
    } else if (masked) {
        graphics::draw::draw_spotlight(dst, holes);
    }

    for (const Annotation& anno : items) {
        if (anno.tool == ToolKind::lens) {
            if (!src_bg) continue;
            graphics::draw::Surface lens_dst = *dst;
            lens_dst.viewport = selection;
            render_lens_impl(*this, anno, holes, masked, &lens_dst, src_bg, scale, platform);
        } else if (anno.tool != ToolKind::spot) {
            anno.render(dst, src_bg, scale, platform);
        }
    }

    if (live_anno) {
        if (live_anno->tool == ToolKind::lens) {
            graphics::draw::draw_frame(
                dst,
                rect_from_corners(live_anno->start, live_anno->end),
                static_cast<int32_t>(std::max(2.0f, std::round(2.0f * scale))),
                live_anno->color_rgb,
                255);
        } else if (live_anno->tool != ToolKind::spot) {
            live_anno->render(dst, src_bg, scale, platform);
        }
    }
}

} // namespace snip::editor
