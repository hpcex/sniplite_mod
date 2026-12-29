//
// desktop.cpp
//
// One editor in physical desktop pixels. The native displays keep their own
// capture surfaces, color spaces and presentation layers for the whole session.
//

#include "capture/desktop.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace snip::capture::desktop {

Rect move(Rect r, int32_t dx, int32_t dy) noexcept {
    return Rect{r.left + dx, r.top + dy, r.right + dx, r.bottom + dy};
}

Rect bounds(const DisplayList* list) noexcept {
    Rect box{};
    if (!list || list->count <= 0) return box;
    for (int32_t i = 0; i < list->count; ++i) {
        box = rect_unite(box, list->displays[static_cast<size_t>(i)].bounds);
    }
    return box;
}

std::optional<int32_t> containing(const DisplayList* list, Rect box) noexcept {
    if (!list || list->count <= 0) return std::nullopt;
    for (int32_t i = 0; i < list->count; ++i) {
        const Display& d = list->displays[static_cast<size_t>(i)];
        if (rect_equals(rect_intersect(d.bounds, box), box)) {
            return i;
        }
    }
    return std::nullopt;
}

bool valid(Rect box) noexcept {
    const int64_t w = static_cast<int64_t>(box.right) - static_cast<int64_t>(box.left);
    const int64_t h = static_cast<int64_t>(box.bottom) - static_cast<int64_t>(box.top);
    constexpr int64_t kLimit = 128LL * 1024LL * 1024LL;
    return w > 0 && h > 0 && w <= kLimit && h <= kLimit && w * h <= kLimit;
}

void copy_sdr(
    const Display* d,
    Rect r,
    uint32_t* dst,
    size_t stride,
    graphics::hdr::Content kind) noexcept {
    const size_t pitch = static_cast<size_t>(d->stride_pixels);
    const size_t first = static_cast<size_t>(r.top) * pitch + static_cast<size_t>(r.left);
    const uint32_t* src = d->pixels_bgra + first;
    const size_t w = static_cast<size_t>(rect_width(r));
    const size_t h = static_cast<size_t>(rect_height(r));
    if (w == pitch && w == stride) {
        std::memcpy(dst, src, w * h * sizeof(uint32_t));
    } else {
        for (size_t y = 0; y < h; ++y) {
            std::memcpy(dst + y * stride, src + y * pitch, w * sizeof(uint32_t));
        }
    }
    if (kind != graphics::hdr::Content::ordinary) {
        graphics::hdr::map_tile(d, r, dst, stride, false, kind);
    }
}

Rect View::screen(int32_t index) const noexcept {
    return move(list.displays[static_cast<size_t>(index)].bounds, -bounds.left, -bounds.top);
}

Point View::point(int32_t index, Point xy) const noexcept {
    const Rect b = screen(index);
    return Point{xy.x + b.left, xy.y + b.top};
}

std::optional<int32_t> View::at(Point xy) const noexcept {
    for (int32_t i = 0; i < list.count; ++i) {
        if (rect_contains(screen(i), xy.x, xy.y)) return i;
    }
    return std::nullopt;
}

Rect View::global(Rect r) const noexcept {
    return move(r, bounds.left, bounds.top);
}

bool View::includes(Rect area) const noexcept {
    for (int32_t i = 0; i < list.count; ++i) {
        if (!rect_is_empty(rect_intersect(area, screen(i)))) return true;
    }
    return false;
}

Display* View::map(int32_t index, Rect rect, bool is_native) noexcept {
    Display* d = &list.displays[static_cast<size_t>(index)];
    if (rect.right > d->pixel_width || rect.bottom > d->pixel_height) return nullptr;
    const bool need_bgra = !is_native || d->hdr_rgba16f == nullptr;
    if ((need_bgra && d->pixels_bgra == nullptr) ||
        (d->is_hdr && d->hdr_rgba16f == nullptr && platform && platform->capture_map_cpu != nullptr)) {
        if (!platform || !platform->capture_map_cpu) return nullptr;
        if (!platform->capture_map_cpu(platform->context, index, d)) return nullptr;
    }
    if (d->hdr_rgba16f != nullptr && d->hdr_white == 0.0f) {
        d->hdr_white = graphics::hdr::reference_white;
    }
    if ((!is_native || d->hdr_rgba16f == nullptr) &&
        (d->pixels_bgra == nullptr || d->stride_pixels < d->pixel_width)) {
        return nullptr;
    }
    if (d->hdr_rgba16f != nullptr && d->hdr_stride_pixels < d->pixel_width) {
        return nullptr;
    }
    return d;
}

bool View::covered(Rect area) const noexcept {
    int64_t remaining = static_cast<int64_t>(rect_width(area)) * static_cast<int64_t>(rect_height(area));
    for (int32_t i = 0; i < list.count; ++i) {
        const Rect part = rect_intersect(screen(i), area);
        if (rect_is_empty(part)) continue;
        for (int32_t j = 0; j < i; ++j) {
            if (!rect_is_empty(rect_intersect(screen(j), part))) return false;
        }
        remaining -= static_cast<int64_t>(rect_width(part)) * static_cast<int64_t>(rect_height(part));
    }
    return remaining == 0;
}

bool View::read(
    Rect area,
    std::span<uint32_t> dst,
    std::optional<graphics::hdr::Crop> crop) noexcept {
    if (!valid(area)) return false;
    const size_t w = static_cast<size_t>(rect_width(area));
    const size_t h = static_cast<size_t>(rect_height(area));
    if (dst.size() != w * h) return false;

    std::array<graphics::hdr::Content, MAX_DISPLAYS> kinds{};
    kinds.fill(graphics::hdr::Content::ordinary);

    if (crop.has_value()) {
        for (int32_t i = 0; i < list.count; ++i) {
            const Display& panel = list.displays[static_cast<size_t>(i)];
            if (!panel.is_hdr && panel.hdr_rgba16f == nullptr) continue;
            const Rect b = screen(i);
            const Rect part = rect_intersect(b, area);
            if (rect_is_empty(part)) continue;
            const Rect r = move(part, -b.left, -b.top);
            const Display* d = map(i, r, false);
            if (!d) return false;
            kinds[static_cast<size_t>(i)] = crop->inspect(d, r, b, false);
            if (kinds[static_cast<size_t>(i)] == graphics::hdr::Content::highlights) {
                kinds.fill(graphics::hdr::Content::highlights);
                break;
            }
        }
    }

    if (!covered(area)) {
        std::fill(dst.begin(), dst.end(), 0xFF000000u);
    }

    bool any = false;
    for (int32_t i = 0; i < list.count; ++i) {
        const Rect b = screen(i);
        const Rect part = rect_intersect(b, area);
        if (rect_is_empty(part)) continue;
        const Rect r = move(part, -b.left, -b.top);
        const Display* d = map(i, r, false);
        if (!d) return false;
        const size_t x = static_cast<size_t>(part.left - area.left);
        const size_t y = static_cast<size_t>(part.top - area.top);
        copy_sdr(d, r, dst.data() + y * w + x, w, kinds[static_cast<size_t>(i)]);
        any = true;
    }
    return any;
}

bool View::ensure_background(Display* display) noexcept {
    if (!background.empty()) return true;
    if (!valid(bounds) || !display) return false;
    const Rect area{0, 0, rect_width(bounds), rect_height(bounds)};
    const size_t count = static_cast<size_t>(rect_width(area)) * static_cast<size_t>(rect_height(area));
    std::vector<uint32_t> pixels;
    try {
        pixels.resize(count);
    } catch (...) {
        return false;
    }
    if (!read(area, pixels, std::nullopt)) {
        return false;
    }
    background = std::move(pixels);
    display->pixels_bgra = background.data();
    return true;
}

bool View::overlaps(Rect crop, Rect b, graphics::transform::Rotation rotation) noexcept {
    const float x = static_cast<float>(b.left + b.right - crop.left - crop.right);
    const float y = static_cast<float>(b.top + b.bottom - crop.top - crop.bottom);
    const float w = static_cast<float>(rect_width(b));
    const float h = static_cast<float>(rect_height(b));
    const float cw = static_cast<float>(rect_width(crop));
    const float ch = static_cast<float>(rect_height(crop));
    return std::abs(x * rotation.c + y * rotation.s) < cw + w * std::abs(rotation.c) + h * std::abs(rotation.s) &&
           std::abs(y * rotation.c - x * rotation.s) < ch + w * std::abs(rotation.s) + h * std::abs(rotation.c);
}

SourceRange View::source_range(Rect crop, graphics::transform::Rotation rotation) const noexcept {
    const Rect area = rotation.bounds(crop, Rect{0, 0, rect_width(bounds), rect_height(bounds)});
    std::optional<SourceRange> result = std::nullopt;
    for (int32_t i = 0; i < list.count; ++i) {
        const Display& d = list.displays[static_cast<size_t>(i)];
        const Rect b = screen(i);
        if (rect_is_empty(rect_intersect(area, b))) continue;
        if (rotation.radians != 0.0f && !overlaps(crop, b, rotation)) continue;
        const SourceRange part = (d.is_hdr || d.hdr_rgba16f != nullptr) ? SourceRange::hdr : SourceRange::sdr;
        if (result.has_value() && *result != part) return SourceRange::mixed;
        result = part;
    }
    return result.value_or(SourceRange::sdr);
}

std::optional<Display> View::linear(
    Rect area,
    std::optional<graphics::hdr::Crop> pin,
    LinearError* out_error) noexcept {
    auto fail = [&](LinearError e) -> std::optional<Display> {
        if (out_error) *out_error = e;
        return std::nullopt;
    };

    if (!valid(area)) return fail(LinearError::invalid_crop);
    const size_t w = static_cast<size_t>(rect_width(area));
    const size_t h = static_cast<size_t>(rect_height(area));
    float ref_white = 0.0f;

    if (!rect_equals(native_area, area) || pin.has_value()) {
        bool extended = false;
        for (int32_t i = 0; i < list.count; ++i) {
            const Rect b = screen(i);
            const Rect part = rect_intersect(b, area);
            if (rect_is_empty(part)) continue;
            const Rect r = move(part, -b.left, -b.top);
            const Display* d = map(i, r, true);
            if (!d) return fail(LinearError::no_pixels);
            if (d->hdr_rgba16f == nullptr) continue;
            if (ref_white == 0.0f) ref_white = d->hdr_white;
            else if (ref_white != d->hdr_white) ref_white = graphics::hdr::reference_white;
            if (pin.has_value() && !extended) {
                extended = (pin->inspect(d, r, b, true) != graphics::hdr::Content::ordinary);
            }
        }
        if (ref_white <= 0.0f || (pin.has_value() && !extended)) {
            return fail(LinearError::no_hdr);
        }
    }

    if (!rect_equals(native_area, area)) {
        native.clear();
        native_area = Rect{};
        std::vector<uint16_t> raw;
        try {
            raw.resize(w * h * 4);
        } catch (...) {
            return fail(LinearError::out_of_memory);
        }
        if (!covered(area)) {
            for (size_t px = 0; px < w * h; ++px) {
                raw[px * 4 + 0] = 0;
                raw[px * 4 + 1] = 0;
                raw[px * 4 + 2] = 0;
                raw[px * 4 + 3] = 0x3C00u;
            }
        }
        const auto lut = graphics::hdr::sdr_codes(ref_white);
        for (int32_t i = 0; i < list.count; ++i) {
            const Display& d = list.displays[static_cast<size_t>(i)];
            const Rect b = screen(i);
            const Rect part = rect_intersect(b, area);
            if (rect_is_empty(part)) continue;
            const size_t left = static_cast<size_t>(part.left - b.left);
            const size_t width = static_cast<size_t>(rect_width(part));
            const size_t height = static_cast<size_t>(rect_height(part));
            for (size_t y = 0; y < height; ++y) {
                const size_t iy = static_cast<size_t>(part.top - b.top) + y;
                const size_t oy = static_cast<size_t>(part.top - area.top) + y;
                const size_t dx = static_cast<size_t>(part.left - area.left);
                uint16_t* row = raw.data() + (oy * w + dx) * 4;
                if (d.hdr_rgba16f != nullptr) {
                    const size_t start = (iy * static_cast<size_t>(d.hdr_stride_pixels) + left) * 4;
                    std::memcpy(row, d.hdr_rgba16f + start, width * 4 * sizeof(uint16_t));
                } else {
                    const size_t start = iy * static_cast<size_t>(d.stride_pixels) + left;
                    const uint32_t* src = d.pixels_bgra + start;
                    for (size_t x = 0; x < width; ++x) {
                        const uint32_t px = src[x];
                        row[4 * x + 0] = lut[(px >> 16) & 255u];
                        row[4 * x + 1] = lut[(px >> 8) & 255u];
                        row[4 * x + 2] = lut[px & 255u];
                        row[4 * x + 3] = 0x3C00u;
                    }
                }
            }
        }
        native = std::move(raw);
        native_area = area;
        white = ref_white;
    }

    if (out_error) *out_error = LinearError::ok;
    Display out{};
    out.pixel_width = rect_width(area);
    out.pixel_height = rect_height(area);
    out.is_hdr = true;
    out.hdr_rgba16f = native.data();
    out.hdr_white = white;
    out.hdr_stride_pixels = rect_width(area);
    return out;
}

void View::patch(LayerKind kind, Rect frame, Rect dirty, const uint32_t* pixels) const noexcept {
    const Platform* p = platform;
    if (!p || !p->layer_get || !p->layer_upload_dirty) return;
    for (int32_t i = 0; i < list.count; ++i) {
        const Rect part = rect_intersect(dirty, screen(i));
        if (rect_is_empty(part)) continue;
        const LayerHandle target = p->layer_get(p->context, i, kind);
        p->layer_upload_dirty(
            p->context,
            target,
            move(part, -frame.left, -frame.top),
            pixels,
            rect_width(frame),
            rect_height(frame),
            rect_width(frame));
    }
}

LayerHandle View::layer(void* /*ctx*/, int32_t /*display_index*/, LayerKind kind) noexcept {
    return static_cast<LayerHandle>(kind);
}

void View::box(void* ctx, LayerHandle handle, Rect frame, uint8_t opacity, bool visible) noexcept {
    auto* self = static_cast<View*>(ctx);
    if (!self || !self->platform || !self->platform->layer_get || !self->platform->layer_set_box) return;
    const Platform* p = self->platform;
    const auto kind = static_cast<LayerKind>(handle);
    const bool solid = (handle >= static_cast<LayerHandle>(SNIP_LAYER_DIM_TOP) &&
                        handle < static_cast<LayerHandle>(SNIP_LAYER_HANDLES));
    for (int32_t i = 0; i < self->list.count; ++i) {
        const Rect b = self->screen(i);
        const Rect intersection = rect_intersect(frame, b);
        const Rect r = solid ? intersection : frame;
        const bool show = visible && !rect_is_empty(intersection);
        p->layer_set_box(
            p->context,
            p->layer_get(p->context, i, kind),
            show ? move(r, -b.left, -b.top) : Rect{},
            opacity,
            show);
    }
}

void View::upload(
    void* ctx,
    LayerHandle handle,
    Rect dirty,
    const uint32_t* pixels,
    int32_t w,
    int32_t h,
    int32_t stride) noexcept {
    auto* self = static_cast<View*>(ctx);
    if (!self || !self->platform || !self->platform->layer_get || !self->platform->layer_upload_dirty) return;
    const Platform* p = self->platform;
    const auto kind = static_cast<LayerKind>(handle);
    for (int32_t i = 0; i < self->list.count; ++i) {
        const LayerHandle target = p->layer_get(p->context, i, kind);
        p->layer_upload_dirty(p->context, target, dirty, pixels, w, h, stride);
    }
}

} // namespace snip::capture::desktop
