//
// image.cpp
//
// Render the committed selection. UI handles, toolbars and unfinished strokes
// are never part of the output. A Scene borrows its inputs for one call.
//

#include "capture/image.hpp"
#include "editor/annotation.hpp"
#include "graphics/draw.hpp"
#include "graphics/hdr.hpp"

#include <cmath>
#include <cstring>
#include <new>

namespace snip::capture::image {

namespace {

Point scale_point(Point p, float sx, float sy) noexcept {
    return Point{
        static_cast<int32_t>(std::round(static_cast<float>(p.x) * sx)),
        static_cast<int32_t>(std::round(static_cast<float>(p.y) * sy)),
    };
}

size_t pixel_count(Rect rect) noexcept {
    return static_cast<size_t>(rect_width(rect)) * static_cast<size_t>(rect_height(rect));
}

bool init_buffer(Image& img, size_t count, std::optional<std::span<uint32_t>> target) noexcept {
    if (target.has_value()) {
        if (target->size() != count) return false;
        img.borrowed = *target;
        return true;
    }
    try {
        img.owned.resize(count);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

std::optional<Image> Scene::pin(
    const uint32_t* pixels,
    Size size,
    float display_scale,
    std::optional<std::span<uint32_t>> marks) const {
    const int32_t w = size.width;
    const int32_t h = size.height;
    const Rect sel = selection;
    if (w <= 0 || h <= 0 || rect_is_empty(sel) || !pixels || !annotations) return std::nullopt;

    const float sx = static_cast<float>(w) / static_cast<float>(rect_width(sel));
    const float sy = static_cast<float>(h) / static_cast<float>(rect_height(sel));
    const float scale = display_scale * (w >= h ? sx : sy);

    editor::AnnotationList scaled;
    try {
        scaled.items.reserve(annotations->items.size());
        for (const editor::Annotation& a : annotations->items) {
            editor::Annotation copy = a.clone();
            copy.translate(-sel.left, -sel.top);
            copy.start = scale_point(copy.start, sx, sy);
            copy.end = scale_point(copy.end, sx, sy);
            copy.bend = scale_point(copy.bend, sx, sy);
            if (copy.number_at) copy.number_at = scale_point(*copy.number_at, sx, sy);
            if (a.lens_at) {
                copy.lens_at = scale_point(Point{a.lens_at->x - sel.left, a.lens_at->y - sel.top}, sx, sy);
            }
            for (size_t i = 0; i < copy.stroke_points.size(); ++i) {
                copy.stroke_points[i] *= (i % 2 == 0) ? sx : sy;
            }
            copy.measure_text(platform, scale);
            scaled.items.push_back(std::move(copy));
        }
    } catch (...) {
        return std::nullopt;
    }

    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    Image img{};
    img.width = w;
    img.height = h;
    if (!init_buffer(img, count, marks)) return std::nullopt;

    uint32_t* out = img.data();
    if (marks.has_value()) {
        std::memset(out, 0, count * sizeof(uint32_t));
    } else {
        std::memcpy(out, pixels, count * sizeof(uint32_t));
    }

    graphics::draw::Surface dst{};
    dst.pixels = out;
    dst.stride = w;
    dst.clip = Rect{0, 0, w, h};
    graphics::draw::Surface bg = dst;
    bg.pixels = const_cast<uint32_t*>(pixels);
    if (marks.has_value()) dst.background = &bg;

    scaled.render_all(nullptr, &dst, &bg, scale, platform, dst.clip);
    return img;
}

std::optional<Image> Scene::read_region(
    int32_t index,
    const Display* disp,
    std::optional<std::span<uint32_t>> target) const {
    if (!platform || !platform->capture_read || !disp || !annotations) return std::nullopt;
#if defined(__APPLE__)
    const bool native = (disp->is_hdr || view != nullptr);
#else
    constexpr bool native = false;
#endif
    if (!native && (rotation.radians != 0.0f || disp->pixels_bgra != nullptr || !annotations->items.empty())) {
        return std::nullopt;
    }
    const Rect area = view ? view->global(selection) : selection;
    if (!desktop::valid(area)) return std::nullopt;

    Image img{};
    img.width = rect_width(area);
    img.height = rect_height(area);
    if (!init_buffer(img, pixel_count(area), target)) return std::nullopt;

    if (!platform->capture_read(platform->context, index, area, img.data())) {
        return std::nullopt;
    }
    if (!native && disp->hdr_rgba16f != nullptr && disp->hdr_white > 0.0f) {
        graphics::hdr::map_sdr(disp, area, img.data(), static_cast<size_t>(rect_width(area)), false);
    }
    return img;
}

std::optional<Image> Scene::render(
    const Display* disp,
    bool transparent,
    std::optional<std::span<uint32_t>> target) const {
    if (!disp || !annotations) return std::nullopt;

    const Rect full{0, 0, disp->pixel_width, disp->pixel_height};
    const Rect area = rotation.bounds(selection, full);
    if (rect_is_empty(area) || rect_is_empty(selection)) return std::nullopt;

    const bool rotated = (rotation.radians != 0.0f);
    const Rect output = rotated ? selection : area;
    const size_t count = pixel_count(output);
    if (!transparent && disp->pixels_bgra == nullptr && view == nullptr) return std::nullopt;
    if (!desktop::valid(area) || !desktop::valid(output)) return std::nullopt;

    const size_t w = static_cast<size_t>(rect_width(area));
    const size_t h = static_cast<size_t>(rect_height(area));

    Image img{};
    img.width = rect_width(output);
    img.height = rect_height(output);
    if (!init_buffer(img, count, target)) return std::nullopt;

    const bool marked = !annotations->items.empty();
    if (rotated && !marked && !transparent && view == nullptr && disp->hdr_rgba16f == nullptr) {
        const size_t stride = static_cast<size_t>(disp->stride_pixels);
        const size_t start = static_cast<size_t>(area.top) * stride + static_cast<size_t>(area.left);
        const uint32_t* background = disp->pixels_bgra + start;
        rotation.crop_rows(selection, area, background, stride, img.data(), count);
        return img;
    }

    std::vector<uint32_t> temp_canvas;
    std::span<uint32_t> canvas;
    if (!rotated) {
        canvas = img.pixels();
    } else {
        try {
            temp_canvas.resize(w * h);
        } catch (...) {
            return std::nullopt;
        }
        canvas = temp_canvas;
    }

    const graphics::hdr::Crop crop{selection, rotation};
    if (transparent) {
        std::memset(canvas.data(), 0, canvas.size() * sizeof(uint32_t));
    } else if (view != nullptr) {
        if (!view->read(area, canvas, crop)) return std::nullopt;
    } else {
        desktop::copy_sdr(disp, area, canvas.data(), w, crop.inspect(disp, area, Rect{}, false));
    }

    if (marked) {
        std::optional<graphics::draw::Surface> bg;
        if (disp->pixels_bgra != nullptr) {
            graphics::draw::Surface s{};
            s.pixels = const_cast<uint32_t*>(disp->pixels_bgra);
            s.stride = disp->stride_pixels;
            s.clip = full;
            bg = s;
        }
        const graphics::draw::Surface* source = bg.has_value() ? &(*bg) : nullptr;
        graphics::draw::Surface dst{};
        dst.pixels = canvas.data();
        dst.stride = rect_width(area);
        dst.origin_x = area.left;
        dst.origin_y = area.top;
        dst.clip = area;
        dst.background = transparent ? source : nullptr;
        annotations->render_all(nullptr, &dst, source, disp->scale_factor, platform, dst.clip);
    }

    if (rotated) {
        rotation.crop(selection, area, canvas, img.pixels());
    }
    return img;
}

} // namespace snip::capture::image
