//
// annotation.cpp
//
// Full 12-tool annotation model, styles, hit-testing, endpoint grabbing,
// and rendering matching src/editor/annotation.zig 1:1.
//

#include "editor/annotation.hpp"
#include "graphics/text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>
#include <string_view>

namespace snip::editor {

namespace {

inline uint32_t abs_diff(int32_t a, int32_t b) noexcept {
    const int64_t d = static_cast<int64_t>(a) - static_cast<int64_t>(b);
    return static_cast<uint32_t>(d < 0 ? -d : d);
}

inline int32_t iabs32(int32_t v) noexcept {
    return v < 0 ? -v : v;
}

} // namespace

std::array<Point, 8> box_handles(Rect r) noexcept {
    const int32_t x = (r.left + r.right) / 2;
    const int32_t y = (r.top + r.bottom) / 2;
    return {{
        {r.left, r.top},
        {x, r.top},
        {r.right, r.top},
        {r.left, y},
        {r.right, y},
        {r.left, r.bottom},
        {x, r.bottom},
        {r.right, r.bottom},
    }};
}

int32_t Annotation::Lens::fit(Rect space, Rect sample) noexcept {
    const int32_t sw = rect_width(sample);
    const int32_t sh = rect_height(sample);
    if (sw <= 0 || sh <= 0) return 0;
    const int32_t w = rect_width(space);
    const int32_t h = rect_height(space);
    const int64_t fw = (static_cast<int64_t>(w) * 1000) / sw;
    const int64_t fh = (static_cast<int64_t>(h) * 1000) / sh;
    return static_cast<int32_t>(std::min(fw, fh));
}

Rect Annotation::Lens::place(Rect space, int32_t x, int32_t y, int32_t w, int32_t h) noexcept {
    const int32_t l = std::clamp(x, space.left, space.right - w);
    const int32_t t = std::clamp(y, space.top, space.bottom - h);
    return Rect{l, t, l + w, t + h};
}

float Annotation::effective_stroke_px(float scale) const noexcept {
    if (custom_size > 0) {
        return static_cast<float>(custom_size) * scale;
    }
    const size_t idx = std::min<size_t>(size_index, 2);
    switch (tool) {
        case ToolKind::marker: return MARKER_SIZES[idx] * scale;
        case ToolKind::text:   return FONT_SIZES[idx] * scale;
        case ToolKind::number: return NUMBER_RADII[idx] * scale;
        case ToolKind::mosaic: return static_cast<float>(MOSAIC_BLOCKS[idx]) * scale;
        default:               return STROKE_SIZES[idx] * scale;
    }
}

Font Annotation::text_font(float scale) const noexcept {
    Font f{};
    f.pixel_size = effective_stroke_px(scale) * (tool == ToolKind::number ? 1.5f : 1.0f);
    f.bold = (text_style & TEXT_BOLD) != 0;
    f.monospace = false;
    f.italic = (text_style & TEXT_ITALIC) != 0;
    f.family = family;
    return f;
}

void Annotation::measure_text(const Platform* platform, float scale) noexcept {
    if (!has_text()) return;
    end = start;
    if (!platform || !platform->text_measure) return;
    const auto measure = platform->text_measure;
    const Font font = text_font(scale);
    int32_t count = 0;
    line_height = 0;
    size_t pos = 0;
    for (;;) {
        const size_t nl = text_utf8.find('\n', pos);
        const std::string_view line = (nl == std::string::npos)
            ? std::string_view(text_utf8).substr(pos)
            : std::string_view(text_utf8).substr(pos, nl - pos);
        ++count;
        if (!line.empty()) {
            const Size sz = measure(platform->context, &font, line.data(), line.size());
            end.x = std::max(end.x, start.x + sz.width);
            line_height = std::max(line_height, sz.height);
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    if (line_height == 0) {
        line_height = measure(platform->context, &font, "M", 1).height;
    }
    end.y += line_height * count;
}

void Annotation::place_caption(Rect selection, graphics::transform::Rotation rot, const Display* display) noexcept {
    if (!number_at || !display) return;
    if (caption_moved || line_height == 0) return;
    const Point p = *number_at;
    const float scale = display->scale_factor;
    const Rect area = rot.bounds(selection, Rect{0, 0, display->pixel_width, display->pixel_height});
    const Rect frame = caption_box(scale);
    const Rect badge = number_box(scale);
    const int32_t gap = static_cast<int32_t>(std::round(9.0f * scale));
    const int32_t w = rect_width(frame);
    const int32_t h = rect_height(frame);
    const int32_t x = p.x - w / 2;
    const int32_t y = p.y - h / 2;
    const Point positions[4] = {
        {badge.right + gap, y},
        {badge.left - gap - w, y},
        {x, badge.bottom + gap},
        {x, badge.top - gap - h},
    };
    for (int i = 0; i < 4; ++i) {
        const Point pos = positions[i];
        const bool side = (i < 2);
        if (side) {
            if (pos.x < area.left || pos.x + w > area.right) continue;
        } else {
            if (pos.y < area.top || pos.y + h > area.bottom) continue;
        }
        float lo = static_cast<float>(side ? (area.top - pos.y) : (area.left - pos.x));
        float hi = static_cast<float>(side ? (area.bottom - pos.y - h) : (area.right - pos.x - w));
        if (rot.s != 0.0f && rot.c != 0.0f) {
            const float dx = static_cast<float>(2 * pos.x + w - selection.left - selection.right) * 0.5f;
            const float dy = static_cast<float>(2 * pos.y + h - selection.top - selection.bottom) * 0.5f;
            const float us[2] = {rot.c, -rot.s};
            const float vs[2] = {rot.s, rot.c};
            const int32_t lengths[2] = {rect_width(selection), rect_height(selection)};
            for (int k = 0; k < 2; ++k) {
                const float u = us[k];
                const float v = vs[k];
                const float step = side ? v : u;
                const float center = -(u * dx + v * dy) / step;
                const float room = static_cast<float>(lengths[k]) -
                                   std::abs(u) * static_cast<float>(w) -
                                   std::abs(v) * static_cast<float>(h);
                const float span = room * 0.5f / std::abs(step);
                lo = std::max(lo, std::ceil(center - span));
                hi = std::min(hi, std::floor(center + span));
            }
        }
        if (lo > hi) continue;
        const int32_t shift = static_cast<int32_t>(std::clamp(0.0f, lo, hi));
        move_caption(
            pos.x - frame.left + (side ? 0 : shift),
            pos.y - frame.top + (side ? shift : 0));
        return;
    }
    const Point fallback = (p.y - area.top < area.bottom - p.y) ? positions[2] : positions[3];
    move_caption(
        std::max(area.left, std::min(area.right - w, x)) - frame.left,
        std::max(area.top, std::min(area.bottom - h, fallback.y)) - frame.top);
}

Rect Annotation::number_box(float scale) const noexcept {
    const Point p = number_at.value_or(start);
    const int32_t r = static_cast<int32_t>(std::ceil(effective_stroke_px(scale)));
    int32_t half = r;
    for (uint32_t n = number_value; n >= 100; n /= 10) {
        half += (r + 1) / 2;
    }
    return Rect{p.x - half, p.y - r, p.x + half, p.y + r};
}

bool Annotation::dark_ink(uint32_t rgb) noexcept {
    return ((rgb >> 16) * 3u + ((rgb >> 8) & 255u) * 6u + (rgb & 255u)) < 1400u;
}

void Annotation::render_background(const graphics::draw::Surface* dst, float scale) const noexcept {
    const Rect r = caption_box(scale);
    const uint32_t gray = (tool == ToolKind::text && dark_ink(color_rgb)) ? 0xD6D6D6u : 0x505050u;
    constexpr uint8_t bg_alpha = 216;
    graphics::draw::fill_rounded_rect(dst, r, 7.0f * scale, gray, bg_alpha);
    if (!number_at || !caption_tail) return;
    const Point p = *number_at;
    const int32_t dx = p.x - std::clamp(p.x, r.left, r.right);
    const int32_t dy = p.y - std::clamp(p.y, r.top, r.bottom);
    const bool horizontal = iabs32(dx) > iabs32(dy);
    const int32_t distance = horizontal ? dx : dy;
    const int32_t gap = horizontal ? rect_width(number_box(scale)) : rect_height(number_box(scale));
    const int32_t room = iabs32(distance) - gap / 2;
    if (room < 2) return;
    const float edge = static_cast<float>(horizontal ? (dx < 0 ? r.left : r.right) : (dy < 0 ? r.top : r.bottom));
    const float lo = static_cast<float>(horizontal ? r.top : r.left);
    const float hi = static_cast<float>(horizontal ? r.bottom : r.right);
    const float len = std::min(6.0f * scale, static_cast<float>(room - 1));
    const float half = std::min(len, (hi - lo) * 0.25f);
    const float axis_p = static_cast<float>(horizontal ? p.y : p.x);
    const float mid = std::min(hi - 2.0f * half, std::max(lo + 2.0f * half, axis_p));
    const float tip = edge + (distance < 0 ? -len : len);
    const float shift = (axis_p - mid) * len / static_cast<float>(iabs32(distance));
    const float aim = mid + std::clamp(shift, -half, half);
    const float points[6] = {
        horizontal ? edge : (mid - half),
        horizontal ? (mid - half) : edge,
        horizontal ? tip : aim,
        horizontal ? aim : tip,
        horizontal ? edge : (mid + half),
        horizontal ? (mid + half) : edge,
    };
    graphics::draw::draw_convex_polygon(dst, points, 6, gray, bg_alpha);
}

Rect Annotation::caption_box(float scale) const noexcept {
    return rect_inflate(text_box(), static_cast<int32_t>(std::ceil(6.0f * scale)));
}

int32_t Annotation::row_height(float scale) const noexcept {
    if (line_height > 0) return line_height;
    return std::max<int32_t>(1, static_cast<int32_t>(std::ceil(effective_stroke_px(scale) * 1.25f)));
}

size_t Annotation::line_start(size_t at) const noexcept {
    size_t s = at;
    while (s != 0 && text_utf8[s - 1] != '\n') --s;
    return s;
}

size_t Annotation::line_end(size_t at) const noexcept {
    const size_t nl = text_utf8.find('\n', at);
    return (nl == std::string::npos) ? text_utf8.size() : nl;
}

int32_t Annotation::line_y(float scale, size_t at) const noexcept {
    int32_t y = start.y;
    const int32_t height = row_height(scale);
    for (size_t i = 0; i < at && i < text_utf8.size(); ++i) {
        if (text_utf8[i] == '\n') y += height;
    }
    return y;
}

Rect Annotation::text_box() const noexcept {
    return Rect{start.x, start.y, end.x, end.y};
}

bool Annotation::text_interior(Point p, float scale) const noexcept {
    const Rect box = text_box();
    const int32_t inset = std::min<int32_t>(
        static_cast<int32_t>(std::round(2.0f * scale)),
        std::min(rect_width(box), rect_height(box)) / 4);
    return rect_contains(rect_inflate(box, -inset), p.x, p.y);
}

int32_t Annotation::text_x(const Platform* platform, float scale, size_t offset) const noexcept {
    const size_t s = line_start(offset);
    if (s == offset) return start.x;
    if (s == 0 && offset == text_utf8.size()) return end.x;
    if (!platform || !platform->text_measure) return start.x;
    const Font font = text_font(scale);
    return start.x + platform->text_measure(platform->context, &font, text_utf8.data() + s, offset - s).width;
}

void Annotation::append_point(Point p) noexcept {
    try {
        stroke_points.push_back(static_cast<float>(p.x));
        stroke_points.push_back(static_cast<float>(p.y));
    } catch (...) {
        return;
    }
    start.x = std::min(start.x, p.x);
    start.y = std::min(start.y, p.y);
    end.x = std::max(end.x, p.x);
    end.y = std::max(end.y, p.y);
}

Rect Annotation::bounds(float scale) const noexcept {
    const float sw = effective_stroke_px(scale);
    const int32_t pad = static_cast<int32_t>(std::ceil(sw * 1.5f) + 4.0f);

    switch (tool) {
        case ToolKind::line:
        case ToolKind::arrow: {
            Rect r = rect_from_corners(start, end);
            const int32_t dx = (9 * bend.x) / 8;
            const int32_t dy = (9 * bend.y) / 8;
            r.left += std::min<int32_t>(0, dx);
            r.top += std::min<int32_t>(0, dy);
            r.right += std::max<int32_t>(0, dx);
            r.bottom += std::max<int32_t>(0, dy);
            const int32_t margin = (tool == ToolKind::line)
                ? pad
                : std::max<int32_t>(11, pad + static_cast<int32_t>(std::ceil(sw)));
            return rect_inflate(r, margin);
        }
        case ToolKind::pen:
        case ToolKind::marker: {
            if (stroke_points.size() < 2) return Rect{};
            return rect_inflate(rect_from_corners(start, end), pad);
        }
        case ToolKind::number: {
            const Rect circle = rect_inflate(number_box(scale), 2);
            return number_at.has_value() ? rect_unite(circle, caption_box(scale)) : circle;
        }
        case ToolKind::text: {
            Rect box = text_box();
            if (rect_is_empty(box)) {
                box.right = box.left + 1;
                box.bottom = std::max(box.bottom, box.top + static_cast<int32_t>(std::ceil(sw * 1.25f)));
            }
            return rect_inflate(box, static_cast<int32_t>(std::round((caption_frame ? 6.0f : 3.0f) * scale)));
        }
        default:
            return rect_inflate(rect_from_corners(start, end), pad);
    }
}

Annotation::Lens Annotation::lens(Rect area) const noexcept {
    const Rect src = rect_intersect(rect_from_corners(start, end), area);
    Lens result{};
    result.sample = src;
    if (rect_is_empty(src)) return result;

    Rect spaces[4]{};
    Rect best = area;
    if (!lens_at.has_value()) {
        const int32_t gaps[2] = {6, 0};
        for (int32_t gap : gaps) {
            for (int i = 0; i < 4; ++i) spaces[i] = area;
            spaces[0].left = src.right + gap;
            spaces[1].right = src.left - gap;
            spaces[2].top = src.bottom + gap;
            spaces[3].bottom = src.top - gap;
            best = Rect{};
            for (const Rect& r : spaces) {
                if (Lens::fit(r, src) > Lens::fit(best, src)) best = r;
            }
            if (Lens::fit(best, src) >= 1000) break;
        }
    }
    const int32_t limit = Lens::fit(best, src);
    if (limit < 1000) return result;
    result.limit = limit;
    const int32_t zoom = std::clamp(lens_zoom_milli, 1000, limit);
    const int32_t src_w = rect_width(src);
    const int32_t src_h = rect_height(src);
    int32_t w = static_cast<int32_t>((static_cast<int64_t>(src_w) * zoom + 500) / 1000);
    int32_t h = static_cast<int32_t>((static_cast<int64_t>(src_h) * zoom + 500) / 1000);
    if (zoom == limit && zoom > 1000) {
        const int64_t bw = rect_width(best);
        const int64_t bh = rect_height(best);
        if (bw * src_h <= bh * src_w) {
            w = rect_width(best);
            h = static_cast<int32_t>((static_cast<int64_t>(src_h) * w + src_w / 2) / src_w);
        } else {
            h = rect_height(best);
            w = static_cast<int32_t>((static_cast<int64_t>(src_w) * h + src_h / 2) / src_h);
        }
    }
    if (lens_at.has_value()) {
        result.display = Lens::place(area, lens_at->x, lens_at->y, w, h);
    } else {
        for (int i = 0; i < 4; ++i) {
            const Rect& space = spaces[i];
            if (w > rect_width(space) || h > rect_height(space)) continue;
            result.display = Lens::place(
                space,
                (i == 1) ? (space.right - w) : src.left,
                (i == 3) ? (space.bottom - h) : src.top,
                w,
                h);
            break;
        }
    }
    return result;
}

void Annotation::drag_lens(const Annotation& origin, Rect area, Point anchor, Point cursor) noexcept {
    const Lens layout = origin.lens(area);
    const Rect dst = layout.display;
    const bool move_copy = rect_contains(dst, anchor.x, anchor.y) && !rect_contains(layout.sample, anchor.x, anchor.y);
    const Rect part = move_copy ? dst : layout.sample;
    if (rect_is_empty(part)) return;
    const int32_t dx = std::clamp(cursor.x - anchor.x, area.left - part.left, area.right - part.right);
    const int32_t dy = std::clamp(cursor.y - anchor.y, area.top - part.top, area.bottom - part.bottom);
    start = origin.start;
    end = origin.end;
    lens_at = origin.lens_at;
    lens_zoom_milli = origin.lens_zoom_milli;
    if (dx == 0 && dy == 0) return;
    if (!move_copy) translate(dx, dy);
    if (!rect_is_empty(dst)) {
        lens_at = Point{dst.left + (move_copy ? dx : 0), dst.top + (move_copy ? dy : 0)};
        lens_zoom_milli = std::min(lens_zoom_milli, layout.limit);
    }
}

void Annotation::move_caption(int32_t dx, int32_t dy) noexcept {
    start.x += dx;
    start.y += dy;
    end.x += dx;
    end.y += dy;
}

void Annotation::translate(int32_t dx, int32_t dy) noexcept {
    move_caption(dx, dy);
    if (number_at) {
        number_at->x += dx;
        number_at->y += dy;
    }
    const float dxf = static_cast<float>(dx);
    const float dyf = static_cast<float>(dy);
    for (size_t i = 0; i + 1 < stroke_points.size(); i += 2) {
        stroke_points[i] += dxf;
        stroke_points[i + 1] += dyf;
    }
}

uint32_t Annotation::grab_radius(uint32_t limit) const noexcept {
    const uint32_t w = abs_diff(end.x, start.x);
    const uint32_t h = abs_diff(end.y, start.y);
    const uint32_t span = is_segment(tool) ? std::max(w, h) : std::min(w, h);
    return std::min(limit, std::max<uint32_t>(1, span / 6));
}

Point Annotation::bend_handle() const noexcept {
    return Point{
        start.x + (end.x - start.x) / 3 + bend.x,
        start.y + (end.y - start.y) / 3 + bend.y,
    };
}

graphics::draw::StrokeKind Annotation::stroke_kind() const noexcept {
    if (tool == ToolKind::line) return graphics::draw::StrokeKind::line;
    return uniform_arrow ? graphics::draw::StrokeKind::uniform_arrow : graphics::draw::StrokeKind::tapered_arrow;
}

bool Annotation::is_bent() const noexcept {
    return bend.x != 0 || bend.y != 0;
}

bool Annotation::show_bend_handle() const noexcept {
    return is_bent() || std::max(abs_diff(end.x, start.x), abs_diff(end.y, start.y)) >= 36;
}

GrabPart Annotation::hit_endpoint(int32_t px, int32_t py, uint32_t limit) const noexcept {
    if (!is_segment(tool)) return GrabPart::body;
    const uint32_t tol = grab_radius(limit);
    if (abs_diff(px, start.x) <= tol && abs_diff(py, start.y) <= tol) return GrabPart::start_point;
    if (abs_diff(px, end.x) <= tol && abs_diff(py, end.y) <= tol) return GrabPart::end_point;
    if (show_bend_handle()) {
        const Point handle = bend_handle();
        if (abs_diff(px, handle.x) <= tol && abs_diff(py, handle.y) <= tol) return GrabPart::bend;
    }
    return GrabPart::body;
}

bool Annotation::hit_test(int32_t px, int32_t py, float scale) const noexcept {
    const float tol = std::max(6.0f * scale, 6.0f);
    const int32_t tol_i = static_cast<int32_t>(std::ceil(tol));
    const Rect box = rect_inflate(bounds(scale), tol_i);
    if (!rect_contains(box, px, py)) return false;

    const float pxf = static_cast<float>(px);
    const float pyf = static_cast<float>(py);

    switch (tool) {
        case ToolKind::rect: {
            const Rect r = rect_from_corners(start, end);
            const int32_t width = static_cast<int32_t>(std::round(effective_stroke_px(scale)));
            const int32_t inset = std::max(tol_i + 1, width);
            return rect_contains(rect_inflate(r, tol_i), px, py) &&
                   (fill_style != FillStyle::outline || !rect_contains(rect_inflate(r, -inset), px, py));
        }
        case ToolKind::mosaic:
        case ToolKind::spot:
        case ToolKind::lens:
        case ToolKind::star:
            return rect_contains(rect_inflate(rect_from_corners(start, end), tol_i), px, py);

        case ToolKind::ellipse: {
            const Rect r = rect_from_corners(start, end);
            const float rx = static_cast<float>(rect_width(r)) * 0.5f;
            const float ry = static_cast<float>(rect_height(r)) * 0.5f;
            if (rx < 1.0f || ry < 1.0f) return false;
            const float cx = static_cast<float>(r.left) + rx;
            const float cy = static_cast<float>(r.top) + ry;
            const float dx = pxf + 0.5f - cx;
            const float dy = pyf + 0.5f - cy;
            const float ix = 1.0f / (rx * rx);
            const float iy = 1.0f / (ry * ry);
            const float f = dx * dx * ix + dy * dy * iy - 1.0f;
            if (fill_style == FillStyle::solid) return f <= 1.05f * 1.05f - 1.0f;
            if (f <= 0.0f && (fill_style == FillStyle::bordered || std::min(rx, ry) <= tol)) return true;
            const float half = std::max(0.5f, effective_stroke_px(scale) * 0.5f);
            const int32_t pad = static_cast<int32_t>(std::ceil(std::max(tol, half + 1.5f)));
            if (!rect_contains(rect_inflate(r, pad), px, py)) return false;
            const float gx = 2.0f * dx * ix;
            const float gy = 2.0f * dy * iy;
            return std::abs(f) <= std::max(tol, half + 0.5f) * std::sqrt(gx * gx + gy * gy);
        }

        case ToolKind::line:
        case ToolKind::arrow: {
            if (is_bent()) {
                const auto path = graphics::draw::StrokePath::init(start, end, bend);
                return path.hit(
                    pxf + 0.5f,
                    pyf + 0.5f,
                    effective_stroke_px(scale),
                    stroke_kind(),
                    static_cast<uint8_t>(line_style),
                    tol);
            }
            if (tool == ToolKind::line) {
                const float d2 = graphics::draw::point_to_segment_dist_sq(
                    pxf,
                    pyf,
                    static_cast<float>(start.x),
                    static_cast<float>(start.y),
                    static_cast<float>(end.x),
                    static_cast<float>(end.y));
                const float reach = tol + effective_stroke_px(scale) * 0.5f;
                return d2 <= reach * reach;
            }
            const float dx = static_cast<float>(end.x - start.x);
            const float dy = static_cast<float>(end.y - start.y);
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1.0f) return false;
            const auto shape = graphics::draw::StrokeShape::init(
                len,
                effective_stroke_px(scale),
                stroke_kind(),
                static_cast<uint8_t>(line_style));
            const float rx = pxf + 0.5f - static_cast<float>(start.x);
            const float ry = pyf + 0.5f - static_cast<float>(start.y);
            const float along = (dx * rx + dy * ry) / len;
            const float side = std::abs(dx * ry - dy * rx) / len;
            return side <= shape.pad + tol && shape.coverage_px(along, side) >= -tol;
        }

        case ToolKind::pen:
        case ToolKind::marker: {
            const size_t n = stroke_points.size();
            if (n < 2) return false;
            const float thresh = tol + effective_stroke_px(scale) * 0.6f;
            const float thresh2 = thresh * thresh;
            if (n == 2) {
                const float dx = pxf - stroke_points[0];
                const float dy = pyf - stroke_points[1];
                return dx * dx + dy * dy <= thresh2;
            }
            for (size_t i = 0; i + 3 < n; i += 2) {
                const float ax = stroke_points[i];
                const float ay = stroke_points[i + 1];
                const float bx = stroke_points[i + 2];
                const float by = stroke_points[i + 3];
                if (pxf < std::min(ax, bx) - thresh || pxf > std::max(ax, bx) + thresh) continue;
                if (pyf < std::min(ay, by) - thresh || pyf > std::max(ay, by) + thresh) continue;
                if (graphics::draw::point_to_segment_dist_sq(pxf, pyf, ax, ay, bx, by) <= thresh2) {
                    return true;
                }
            }
            return false;
        }

        case ToolKind::number: {
            if (!text_utf8.empty() && rect_contains(caption_box(scale), px, py)) return true;
            if (number_value >= 100) return rect_contains(rect_inflate(number_box(scale), 2), px, py);
            const Point p = number_at.value_or(start);
            const float dx = pxf - static_cast<float>(p.x);
            const float dy = pyf - static_cast<float>(p.y);
            const float r = effective_stroke_px(scale) + tol * 0.5f;
            return dx * dx + dy * dy <= r * r;
        }

        case ToolKind::text: {
            const auto frame = handle_box(scale);
            if (!frame) return false;
            return rect_contains(rect_inflate(*frame, static_cast<int32_t>(std::round(3.0f * scale))), px, py);
        }

        case ToolKind::none:
            return false;
    }
    return false;
}

void Annotation::render(
    const graphics::draw::Surface* dst,
    const graphics::draw::Surface* src_bg,
    float scale,
    const Platform* platform) const {
    if (rect_width(dst->clip) > static_cast<int32_t>(graphics::draw::MAX_SCAN_WIDTH)) {
        switch (tool) {
            case ToolKind::pen:
            case ToolKind::marker:
            case ToolKind::line:
            case ToolKind::arrow:
            case ToolKind::ellipse:
            case ToolKind::star: {
                graphics::draw::Surface tile = *dst;
                while (tile.clip.left < dst->clip.right) {
                    tile.clip.right = std::min(
                        dst->clip.right,
                        tile.clip.left + static_cast<int32_t>(graphics::draw::MAX_SCAN_WIDTH));
                    render_clipped(&tile, src_bg, scale, platform);
                    tile.clip.left = tile.clip.right;
                }
                return;
            }
            default:
                break;
        }
    }
    render_clipped(dst, src_bg, scale, platform);
}

void Annotation::render_clipped(
    const graphics::draw::Surface* dst,
    const graphics::draw::Surface* src_bg,
    float scale,
    const Platform* platform) const {
    const float sw = effective_stroke_px(scale);
    const uint32_t stroke_col = (fill_style == FillStyle::bordered) ? stroke_color_rgb : color_rgb;

    switch (tool) {
        case ToolKind::rect: {
            const Rect r = rect_from_corners(start, end);
            const int32_t t = std::max<int32_t>(static_cast<int32_t>(std::round(sw)), 1);
            switch (fill_style) {
                case FillStyle::outline:
                    graphics::draw::draw_frame(dst, r, t, color_rgb, alpha);
                    break;
                case FillStyle::solid:
                    graphics::draw::fill_rect_alpha(dst, r, color_rgb, alpha);
                    break;
                case FillStyle::bordered:
                    graphics::draw::fill_rect_alpha(dst, r, color_rgb, alpha);
                    graphics::draw::draw_frame(dst, r, t, stroke_col, alpha);
                    break;
            }
            break;
        }

        case ToolKind::ellipse: {
            const Rect r = rect_from_corners(start, end);
            const float rx = static_cast<float>(rect_width(r)) * 0.5f;
            const float ry = static_cast<float>(rect_height(r)) * 0.5f;
            const float cx = static_cast<float>(r.left) + rx;
            const float cy = static_cast<float>(r.top) + ry;
            switch (fill_style) {
                case FillStyle::outline:
                    graphics::draw::draw_ellipse(dst, cx, cy, rx, ry, sw, color_rgb, alpha);
                    break;
                case FillStyle::solid:
                    graphics::draw::fill_ellipse(dst, cx, cy, rx, ry, color_rgb, alpha);
                    break;
                case FillStyle::bordered:
                    graphics::draw::fill_ellipse(dst, cx, cy, rx, ry, color_rgb, alpha);
                    graphics::draw::draw_ellipse(dst, cx, cy, rx, ry, sw, stroke_col, alpha);
                    break;
            }
            break;
        }

        case ToolKind::star: {
            const Rect r = rect_from_corners(start, end);
            graphics::draw::draw_star(dst, r, sw, color_rgb, stroke_col, alpha, static_cast<uint8_t>(fill_style));
            break;
        }

        case ToolKind::line:
        case ToolKind::arrow: {
            const uint8_t pattern = static_cast<uint8_t>(line_style);
            if (is_bent()) {
                const auto path = graphics::draw::StrokePath::init(start, end, bend);
                path.paint(dst, bounds(scale), sw, color_rgb, alpha, stroke_kind(), pattern);
                return;
            }
            const float x0 = static_cast<float>(start.x);
            const float y0 = static_cast<float>(start.y);
            const float x1 = static_cast<float>(end.x);
            const float y1 = static_cast<float>(end.y);
            if (tool == ToolKind::line) {
                graphics::draw::draw_styled_line(dst, x0, y0, x1, y1, sw, color_rgb, alpha, pattern);
            } else {
                graphics::draw::draw_arrow(dst, x0, y0, x1, y1, sw, color_rgb, alpha, uniform_arrow, pattern);
            }
            break;
        }

        case ToolKind::pen:
            graphics::draw::draw_polyline(dst, stroke_points, sw, color_rgb, alpha, false);
            break;

        case ToolKind::marker:
            graphics::draw::draw_polyline(dst, stroke_points, sw, color_rgb, alpha, true);
            break;

        case ToolKind::mosaic: {
            const Rect r = rect_from_corners(start, end);
            const int32_t block = std::max<int32_t>(static_cast<int32_t>(std::round(sw)), 2);
            if (mosaic_seed != 0) {
                graphics::draw::draw_random_mosaic(dst, r, block, mosaic_seed);
            } else if (src_bg) {
                graphics::draw::draw_mosaic(dst, src_bg, r, block);
            } else {
                graphics::draw::draw_mosaic(dst, dst, r, block);
            }
            break;
        }

        case ToolKind::lens: {
            if (!src_bg) return;
            const Lens layout = lens(dst->extent());
            graphics::draw::draw_lens(
                dst,
                src_bg,
                layout.sample,
                layout.display,
                std::max<int32_t>(static_cast<int32_t>(std::round(2.0f * scale)), 2),
                color_rgb);
            break;
        }

        case ToolKind::number:
        case ToolKind::text: {
            if (tool == ToolKind::number) {
                const Point p = number_at.value_or(start);
                if (number_value < 100) {
                    graphics::draw::draw_disc(dst, static_cast<float>(p.x), static_cast<float>(p.y), sw, color_rgb, alpha);
                } else {
                    graphics::draw::fill_rounded_rect(dst, number_box(scale), sw, color_rgb, alpha);
                }
                char num_buf[16];
                const int n = std::snprintf(num_buf, sizeof(num_buf), "%u", number_value);
                if (n <= 0 || static_cast<size_t>(n) >= sizeof(num_buf)) return;
                graphics::text::render_native_text(
                    dst,
                    platform,
                    p.x,
                    p.y,
                    sw * 1.15f,
                    true,
                    std::string_view(num_buf, static_cast<size_t>(n)),
                    dark_ink(color_rgb) ? 0xFFFFFFu : 0x171717u,
                    alpha,
                    true);
            }
            if (text_utf8.empty()) return;
            const bool framed = (tool == ToolKind::number && caption_frame);
            if (caption_frame) render_background(dst, scale);
            const Font font = text_font(scale);
            const Rect box = text_box();
            const Size sz{rect_width(box), line_height > 0 ? line_height : rect_height(box)};
            graphics::text::TextEffects effects{};
            effects.shadow = (!framed && (text_style & TEXT_SHADOW) != 0)
                ? std::max<int32_t>(static_cast<int32_t>(std::round(1.5f * scale)), 1)
                : 0;
            effects.radius = ((text_style & TEXT_OUTLINE) != 0)
                ? std::clamp<int32_t>(static_cast<int32_t>(std::round(font.pixel_size / 18.0f)), 1, 6)
                : 0;
            effects.color = stroke_color_rgb;

            const int32_t pad = effects.radius + effects.shadow;
            int32_t y = start.y;
            size_t pos = 0;
            for (;;) {
                const size_t nl = text_utf8.find('\n', pos);
                const std::string_view line = (nl == std::string::npos)
                    ? std::string_view(text_utf8).substr(pos)
                    : std::string_view(text_utf8).substr(pos, nl - pos);
                if (y - pad >= dst->clip.bottom) break;
                if (!(sz.height > 0 && y + sz.height + pad <= dst->clip.top)) {
                    graphics::text::render_styled_text(
                        dst,
                        platform,
                        start.x,
                        y,
                        &font,
                        sz,
                        line,
                        framed ? 0xFFFFFFu : color_rgb,
                        alpha,
                        false,
                        effects);
                }
                if (nl == std::string::npos) break;
                pos = nl + 1;
                y += sz.height;
            }
            break;
        }

        case ToolKind::spot:
        case ToolKind::none:
            break;
    }
}

std::optional<Rect> Annotation::handle_box(float scale) const noexcept {
    switch (tool) {
        case ToolKind::rect:
        case ToolKind::ellipse:
        case ToolKind::star:
        case ToolKind::spot:
        case ToolKind::lens:
        case ToolKind::mosaic:
            return rect_from_corners(start, end);
        case ToolKind::text:
            return rect_is_empty(text_box()) ? std::nullopt : std::optional<Rect>(bounds(scale));
        default:
            return std::nullopt;
    }
}

void Annotation::render_pick_handles(const graphics::draw::Surface* dst, float scale) const noexcept {
    const float rad = std::max(4.0f * scale, 4.0f);
    if (is_segment(tool)) {
        graphics::draw::draw_disc(dst, static_cast<float>(start.x), static_cast<float>(start.y), rad + 1.0f, 0xFFFFFFu, 255);
        graphics::draw::draw_disc(dst, static_cast<float>(start.x), static_cast<float>(start.y), rad - 1.0f, 0x1A8CFFu, 255);
        graphics::draw::draw_disc(dst, static_cast<float>(end.x), static_cast<float>(end.y), rad + 1.0f, 0xFFFFFFu, 255);
        graphics::draw::draw_disc(dst, static_cast<float>(end.x), static_cast<float>(end.y), rad - 1.0f, 0x1A8CFFu, 255);
        if (show_bend_handle()) {
            const Point p = bend_handle();
            graphics::draw::draw_disc(dst, static_cast<float>(p.x), static_cast<float>(p.y), rad + 1.0f, 0x1A8CFFu, 255);
            graphics::draw::draw_disc(dst, static_cast<float>(p.x), static_cast<float>(p.y), rad - 1.0f, 0xFFFFFFu, 255);
        }
    } else if (const auto box = handle_box(scale)) {
        if (tool == ToolKind::text) {
            graphics::draw::draw_frame(dst, *box, 1, 0x1A8CFFu, 200);
        }
        const auto handles = box_handles(*box);
        for (size_t i = 0; i < handles.size(); ++i) {
            if (tool == ToolKind::text && (i == 1 || i == 3 || i == 4 || i == 6)) continue;
            const Point p = handles[i];
            graphics::draw::draw_disc(dst, static_cast<float>(p.x), static_cast<float>(p.y), rad, 0xFFFFFFu, 255);
            graphics::draw::draw_disc(dst, static_cast<float>(p.x), static_cast<float>(p.y), rad - 1.0f, 0x1A8CFFu, 255);
        }
    } else if (tool != ToolKind::number) {
        graphics::draw::draw_frame(dst, bounds(scale), 1, 0x1A8CFFu, 200);
    }
}

} // namespace snip::editor
