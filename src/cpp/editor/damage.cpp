//
// damage.cpp
//
// Conservative damage regions for live annotation previews.
//

#include "editor/damage.hpp"
#include "editor/history.hpp"
#include "graphics/draw.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace snip::editor {

namespace {

inline float f(int32_t v) noexcept {
    return static_cast<float>(v);
}

// A diagonal or hollow shape can fill a monitor's bounding box with
// almost no ink. Track coverage in 64 bytes and coalesce adjacent cells.
struct Grid {
    Rect box{};
    int32_t w = 1;
    int32_t h = 1;
    uint32_t rows[16]{};

    void span(size_t row, float x0, float x1, int32_t pad) noexcept {
        const int32_t left = std::max<int32_t>(0, static_cast<int32_t>(std::floor(x0)) - pad - box.left);
        const int32_t right = std::min<int32_t>(rect_width(box), static_cast<int32_t>(std::ceil(x1)) + pad + 1 - box.left);
        if (left >= right) return;
        const uint32_t first = static_cast<uint32_t>(left / w);
        const uint32_t last = static_cast<uint32_t>((right - 1) / w);
        rows[row] |= (0xFFFFFFFFu << first) & (0xFFFFFFFFu >> (31u - last));
    }

    void edge(float ax, float ay, float bx, float by, int32_t pad) noexcept {
        const float dy = by - ay;
        for (size_t i = 0; i < 16; ++i) {
            const int32_t top = box.top + static_cast<int32_t>(i) * h;
            if (top >= box.bottom) break;
            const float y0 = std::max(std::min(ay, by), f(top - pad));
            const float y1 = std::min(std::max(ay, by), f(top + h + pad));
            if (y0 > y1) continue;
            const float x0 = (dy == 0.0f) ? ax : (ax + (bx - ax) * ((y0 - ay) / dy));
            const float x1 = (dy == 0.0f) ? bx : (ax + (bx - ax) * ((y1 - ay) / dy));
            span(i, std::min(x0, x1), std::max(x0, x1), pad);
        }
    }

    void mark(const Damage::Shape& shape) noexcept {
        const Rect r = rect_from_corners(shape.a, shape.b);
        const int32_t pad = shape.pad;
        if (shape.handles) {
            for (const Point p : box_handles(r)) {
                edge(f(p.x), f(p.y), f(p.x), f(p.y), pad);
            }
        }
        if (shape.bend.x != 0 || shape.bend.y != 0) {
            const auto path = graphics::draw::StrokePath::init(shape.a, shape.b, shape.bend);
            for (size_t i = 0; i < path.count; ++i) {
                const auto& s = path.segments[i];
                edge(s.x, s.y, s.end_x, s.end_y, pad + 1);
            }
            return;
        }
        switch (shape.tool) {
            case ToolKind::star: {
                float xy[20];
                graphics::draw::star_vertices(r, xy);
                size_t j = 18;
                for (size_t k = 0; k < 10; ++k) {
                    const size_t i = k * 2;
                    edge(xy[j], xy[j + 1], xy[i], xy[i + 1], pad);
                    j = i;
                }
                break;
            }
            case ToolKind::ellipse: {
                const float cx = f(r.left + r.right) * 0.5f;
                const float cy = f(r.top + r.bottom) * 0.5f;
                const float rx = f(rect_width(r)) * 0.5f;
                const float ry = f(rect_height(r)) * 0.5f;
                for (size_t i = 0; i < 16; ++i) {
                    const int32_t top = box.top + static_cast<int32_t>(i) * h;
                    if (top >= box.bottom) break;
                    const float y0 = (f(top - pad) - cy) / ry;
                    const float y1 = (f(top + h + pad) - cy) / ry;
                    if (y0 > 1.0f || y1 < -1.0f) continue;
                    const float near_v = std::max({y0, -y1, 0.0f});
                    const float far_v = std::max(-y0, y1);
                    const float inner_x = rx * std::sqrt(std::max(0.0f, 1.0f - far_v * far_v));
                    const float outer_x = rx * std::sqrt(std::max(0.0f, 1.0f - near_v * near_v));
                    span(i, cx - outer_x, cx - inner_x, pad);
                    span(i, cx + inner_x, cx + outer_x, pad);
                }
                break;
            }
            default:
                edge(f(shape.a.x), f(shape.a.y), f(shape.b.x), f(shape.b.y), pad);
                break;
        }
    }

    std::optional<std::span<const Rect>> spans(Damage::Patches& out) const noexcept {
        size_t n = 0;
        for (size_t i = 0; i < 16; ++i) {
            uint32_t bits = rows[i];
            const int32_t top = box.top + static_cast<int32_t>(i) * h;
            while (bits != 0) {
                if (n == out.size()) return std::nullopt;
                const uint32_t start = static_cast<uint32_t>(std::countr_zero(bits));
                const int32_t end = static_cast<int32_t>(start) + static_cast<int32_t>(std::countr_zero(~(bits >> start)));
                out[n] = Rect{
                    box.left + static_cast<int32_t>(start) * w,
                    top,
                    std::min(box.right, box.left + end * w),
                    std::min(box.bottom, top + h),
                };
                ++n;
                bits &= bits + (1u << start);
            }
        }
        return std::span<const Rect>(out.data(), n);
    }
};

} // namespace

Damage Damage::combine(Damage before, Damage after) noexcept {
    Damage d{};
    d.outer = rect_unite(before.outer, after.outer);
    d.inner = rect_intersect(before.inner, after.inner);
    d.shape = after.shape;
    d.previous = before.shape;
    return d;
}

Damage Damage::of(const Annotation& a, float scale, bool live, Rect area) noexcept {
    const Rect box = rect_from_corners(a.start, a.end);
    const int32_t pad = live ? 0 : static_cast<int32_t>(std::ceil(6.0f * scale + 1.0f));

    if (a.tool == ToolKind::spot || a.tool == ToolKind::rect || (live && a.tool == ToolKind::lens)) {
        const int32_t stroke =
            (a.tool == ToolKind::spot || (a.tool == ToolKind::rect && a.fill_style == FillStyle::solid))
                ? 0
                : (a.tool == ToolKind::lens
                    ? static_cast<int32_t>(std::max(2.0f, std::round(2.0f * scale)))
                    : static_cast<int32_t>(std::ceil(a.effective_stroke_px(scale))));
        Damage d{};
        d.outer = rect_inflate(box, pad);
        d.inner = rect_inflate(box, -std::max(pad, stroke));
        return d;
    }

    if (a.tool == ToolKind::lens) {
        Damage d{};
        d.outer = rect_inflate(rect_unite(box, a.lens(area).display), pad);
        return d;
    }

    if (live && a.tool == ToolKind::mosaic) {
        if (a.mosaic_seed != 0) {
            Damage d{};
            d.outer = box;
            d.inner = (box.left == a.start.x && box.top == a.start.y) ? box : Rect{};
            return d;
        }
        const int32_t block = std::max<int32_t>(2, static_cast<int32_t>(std::round(a.effective_stroke_px(scale))));
        Damage d{};
        d.outer = box;
        d.inner = rect_inflate(box, -block);
        return d;
    }

    if (a.tool == ToolKind::text) {
        Damage d{};
        d.outer = (a.line_height == 0) ? area : rect_inflate(a.bounds(scale), std::max<int32_t>(8, pad));
        return d;
    }

    if (is_segment(a.tool) ||
        ((a.tool == ToolKind::star || a.tool == ToolKind::ellipse) && a.fill_style == FillStyle::outline)) {
        const float sw = a.effective_stroke_px(scale);
        const float radius = (a.tool == ToolKind::arrow) ? std::max(10.0f, sw * 2.1f + 2.0f) : (sw + 3.0f);
        Damage d{};
        d.outer = rect_inflate(a.bounds(scale), pad);
        Shape s{};
        s.tool = a.tool;
        s.a = a.start;
        s.b = a.end;
        s.bend = a.bend;
        s.pad = std::max(pad, static_cast<int32_t>(std::ceil(radius)));
        s.handles = !live && (a.tool == ToolKind::star || a.tool == ToolKind::ellipse);
        d.shape = s;
        return d;
    }

    const auto& xy = a.stroke_points;
    if (live && xy.size() >= 2) {
        const int32_t x = static_cast<int32_t>(xy[xy.size() - 2]);
        const int32_t y = static_cast<int32_t>(xy[xy.size() - 1]);
        const int32_t radius = static_cast<int32_t>(std::ceil(a.effective_stroke_px(scale) * 0.5f + 2.0f));
        Damage d{};
        d.outer = rect_inflate(Rect{x, y, x + 1, y + 1}, radius);
        return d;
    }

    Damage d{};
    d.outer = rect_inflate(a.bounds(scale), pad);
    return d;
}

std::span<const Rect> Damage::patches(Rect area, Rect selection, const AnnotationList& list, Patches& out) const noexcept {
    const std::span<const Rect> base = direct_patches(area, out);
    if (base.empty() || (base.size() == 1 && rect_equals(base[0], area))) return base;

    size_t n = base.size();
    for (const Annotation& a : list.items) {
        if (a.tool != ToolKind::lens) continue;
        const auto lens = a.lens(selection);
        if (rect_is_empty(lens.display)) continue;

        bool hits_sample = false;
        for (const Rect& r : base) {
            if (!rect_is_empty(rect_intersect(r, lens.sample))) {
                hits_sample = true;
                break;
            }
        }
        if (!hits_sample) continue;

        bool already_covered = false;
        for (size_t i = 0; i < n; ++i) {
            if (rect_equals(rect_intersect(out[i], lens.display), lens.display)) {
                already_covered = true;
                break;
            }
        }
        if (!already_covered) {
            if (n == out.size()) {
                out[0] = area;
                return std::span<const Rect>(out.data(), 1);
            }
            out[n++] = lens.display;
        }
    }
    return std::span<const Rect>(out.data(), n);
}

std::span<const Rect> Damage::direct_patches(Rect area, Patches& out) const noexcept {
    const Rect r = rect_intersect(outer, area);
    if (rect_is_empty(r)) return std::span<const Rect>(out.data(), 0);

    const int64_t area_px = static_cast<int64_t>(rect_width(r)) * static_cast<int64_t>(rect_height(r));
    if (shape.has_value() && previous.has_value() && area_px >= 256LL * 1024LL) {
        Grid grid{};
        grid.box = r;
        grid.w = (rect_width(r) + 31) / 32;
        grid.h = (rect_height(r) + 15) / 16;
        grid.mark(*previous);
        grid.mark(*shape);
        if (const auto patches_out = grid.spans(out)) return *patches_out;
    }

    const Rect i = rect_intersect(inner, r);
    if (rect_is_empty(i)) {
        out[0] = r;
        return std::span<const Rect>(out.data(), 1);
    }
    out[0] = Rect{r.left, r.top, r.right, i.top};
    out[1] = Rect{r.left, i.bottom, r.right, r.bottom};
    out[2] = Rect{r.left, i.top, i.left, i.bottom};
    out[3] = Rect{i.right, i.top, r.right, i.bottom};
    return std::span<const Rect>(out.data(), 4);
}

} // namespace snip::editor
