#pragma once

//
// desktop.hpp
//
// One editor in physical desktop pixels. The native displays keep their own
// capture surfaces, color spaces and presentation layers for the whole session.
//

#include "graphics/hdr.hpp"
#include "graphics/transform.hpp"
#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace snip::capture::desktop {

enum class SourceRange : uint8_t {
    sdr,
    hdr,
    mixed,
};

inline std::string_view label(SourceRange range) noexcept {
    switch (range) {
        case SourceRange::sdr:   return "SDR";
        case SourceRange::hdr:   return "HDR";
        case SourceRange::mixed: return "HDR+SDR";
    }
    return "SDR";
}

Rect move(Rect r, int32_t dx, int32_t dy) noexcept;
Rect bounds(const DisplayList* list) noexcept;

// The common case uses the original display without allocating a desktop.
std::optional<int32_t> containing(const DisplayList* list, Rect box) noexcept;

bool valid(Rect box) noexcept;

void copy_sdr(
    const Display* d,
    Rect r,
    uint32_t* dst,
    size_t stride,
    graphics::hdr::Content kind) noexcept;

struct View {
    enum class LinearError : uint8_t {
        ok,
        invalid_crop,
        no_pixels,
        no_hdr,
        out_of_memory,
    };

    DisplayList list{};
    Rect bounds{};
    const Platform* platform = nullptr;
    int32_t controls = 0;
    std::vector<uint32_t> background;
    std::vector<uint16_t> native;
    Rect native_area{};
    float white = 0.0f;

    Rect screen(int32_t index) const noexcept;
    Point point(int32_t index, Point xy) const noexcept;
    std::optional<int32_t> at(Point xy) const noexcept;
    Rect global(Rect r) const noexcept;
    bool includes(Rect area) const noexcept;

    // Only the selected portions participate in the exposure calculation.
    // Empty parts of an L-shaped desktop are opaque black in both outputs.
    bool read(
        Rect area,
        std::span<uint32_t> dst,
        std::optional<graphics::hdr::Crop> crop = std::nullopt) noexcept;

    // Only pixel-dependent tools (lens, mosaic etc.) need a random-access background.
    bool ensure_background(Display* display) noexcept;

    // The axis-aligned bounds of a rotated selection can reach a display
    // even if every selected pixel misses it. Test the two crop axes too.
    SourceRange source_range(Rect crop, graphics::transform::Rotation rotation) const noexcept;

    // HDR samples are already absolute scRGB. For SDR tiles use a common
    // reference white, matching the HDR monitor when all sources agree.
    std::optional<Display> linear(
        Rect area,
        std::optional<graphics::hdr::Crop> pin = std::nullopt,
        LinearError* out_error = nullptr) noexcept;

    // Frequent updates (strokes and the magnifier) need only reach windows
    // touched by this patch. Hosts borrow the same contiguous backing store.
    void patch(LayerKind kind, Rect frame, Rect dirty, const uint32_t* pixels) const noexcept;

    // Project a single layer tree into the native windows. The desktop itself
    // never moves. Bitmap layers retain their origin when a window clips them.
    static LayerHandle layer(void* ctx, int32_t display_index, LayerKind kind) noexcept;
    static void box(void* ctx, LayerHandle handle, Rect frame, uint8_t opacity, bool visible) noexcept;
    static void upload(
        void* ctx,
        LayerHandle handle,
        Rect dirty,
        const uint32_t* pixels,
        int32_t w,
        int32_t h,
        int32_t stride) noexcept;

private:
    Display* map(int32_t index, Rect rect, bool is_native) noexcept;
    bool covered(Rect area) const noexcept;
    static bool overlaps(Rect crop, Rect b, graphics::transform::Rotation rotation) noexcept;
};

} // namespace snip::capture::desktop
