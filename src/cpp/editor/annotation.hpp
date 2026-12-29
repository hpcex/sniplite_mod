#pragma once

//
// annotation.hpp
//
// Full 12-tool annotation model, styles, hit-testing, endpoint grabbing,
// and rendering matching src/editor/annotation.zig 1:1.
//

#include "editor/tools.hpp"
#include "graphics/draw.hpp"
#include "graphics/transform.hpp"
#include "platform_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace snip::editor {

// Shared positions for the selection and picked shape handles.
std::array<Point, 8> box_handles(Rect r) noexcept;

// Single editable annotation stored in the capture canvas.
struct Annotation {
    struct Lens {
        Rect sample{};
        Rect display{};
        int32_t limit = 1000;

        static int32_t fit(Rect space, Rect sample) noexcept;
        static Rect place(Rect space, int32_t x, int32_t y, int32_t w, int32_t h) noexcept;
    };

    ToolKind tool = ToolKind::none;
    uint32_t color_rgb = 0;
    uint32_t stroke_color_rgb = 0x000000;
    uint8_t size_index = 1;
    int32_t custom_size = 0;
    uint8_t alpha = 255;
    FillStyle fill_style = FillStyle::outline;
    LineStyle line_style = LineStyle::solid;
    bool uniform_arrow = false;
    Point bend{};
    uint8_t text_style = 0;
    int32_t lens_zoom_milli = 3000;
    std::optional<Point> lens_at = std::nullopt;
    Point start{};
    Point end{};
    uint32_t number_value = 0;
    std::optional<Point> number_at = std::nullopt;
    bool caption_moved = false;
    bool caption_frame = false;
    bool caption_tail = true;
    const char* family = nullptr;
    uint32_t mosaic_seed = 0;
    std::vector<float> stroke_points;
    std::string text_utf8;
    int32_t line_height = 0;

    // Release owned dynamic buffers for this annotation.
    void deinit() noexcept {
        stroke_points.clear();
        stroke_points.shrink_to_fit();
        text_utf8.clear();
        text_utf8.shrink_to_fit();
    }

    // Create a deep copy suitable for undo/redo snapshots.
    Annotation clone() const {
        return *this;
    }

    // Compute effective stroke/pixel size accounting for custom wheel sizes and DPI.
    float effective_stroke_px(float scale) const noexcept;

    Font text_font(float scale) const noexcept;

    // Text uses end as its exclusive bottom-right corner. Measure on edits,
    // so hover, dragging, shadow and undo all share the same native extent.
    void measure_text(const Platform* platform, float scale) noexcept;

    bool has_text() const noexcept {
        return tool == ToolKind::text || tool == ToolKind::number;
    }

    // The note stays horizontal on screen even when the selection rotates.
    // Slide it along each side of the number in order of preference.
    void place_caption(Rect selection, graphics::transform::Rotation rot, const Display* display) noexcept;

    // A circle suffices for two digits. Grow only the horizontal span for
    // longer step numbers instead of shrinking the type into illegibility.
    Rect number_box(float scale) const noexcept;

    Rect caption_box(float scale) const noexcept;
    int32_t row_height(float scale) const noexcept;
    size_t line_start(size_t at) const noexcept;
    size_t line_end(size_t at) const noexcept;
    int32_t line_y(float scale, size_t at) const noexcept;
    Rect text_box() const noexcept;

    // Keep the middle of even a very short label available for caret placement.
    bool text_interior(Point p, float scale) const noexcept;

    // Measure the prefix in the same face, weight and scale as the annotation.
    int32_t text_x(const Platform* platform, float scale, size_t offset) const noexcept;

    // Keep freehand bounds as points arrive. Hovering outside a long stroke
    // can then skip all its segments, even with no drawing tool selected.
    void append_point(Point p) noexcept;

    // Compute the tight pixel bounding box used for hit-testing and selection outline.
    Rect bounds(float scale) const noexcept;

    // Share one layout between zoom limits, hit tests, preview and export.
    // Only an explicit drag may cover the sampled rectangle.
    Lens lens(Rect area) const noexcept;

    void drag_lens(const Annotation& origin, Rect area, Point anchor, Point cursor) noexcept;

    // Offset caption coordinates or all coordinates of this annotation by (dx, dy) pixels.
    void move_caption(int32_t dx, int32_t dy) noexcept;
    void translate(int32_t dx, int32_t dy) noexcept;

    // Leave room to grab the body of a small shape or a short line.
    uint32_t grab_radius(uint32_t limit) const noexcept;

    Point bend_handle() const noexcept;
    graphics::draw::StrokeKind stroke_kind() const noexcept;
    bool is_bent() const noexcept;
    bool show_bend_handle() const noexcept;

    GrabPart hit_endpoint(int32_t px, int32_t py, uint32_t limit) const noexcept;

    // Return true if (px, py) hits this annotation within hit tolerance pixels.
    bool hit_test(int32_t px, int32_t py, float scale) const noexcept;

    // Rasterize this annotation onto dst (with optional src_bg for mosaic & lens).
    void render(
        const graphics::draw::Surface* dst,
        const graphics::draw::Surface* src_bg,
        float scale,
        const Platform* platform) const;

    // The text frame sits just outside the caret. Its opposite corners
    // scale a single font size, so it has no independent edge handles.
    std::optional<Rect> handle_box(float scale) const noexcept;

    // Draw picked annotation selection handles (endpoint circles or corner box).
    void render_pick_handles(const graphics::draw::Surface* dst, float scale) const noexcept;

private:
    static bool dark_ink(uint32_t rgb) noexcept;
    void render_background(const graphics::draw::Surface* dst, float scale) const noexcept;
    void render_clipped(
        const graphics::draw::Surface* dst,
        const graphics::draw::Surface* src_bg,
        float scale,
        const Platform* platform) const;
};

} // namespace snip::editor
