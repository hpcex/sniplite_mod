#pragma once

//
// damage.hpp
//
// Conservative damage regions for live annotation previews.
//

#include "editor/annotation.hpp"
#include "platform_types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace snip::editor {

struct AnnotationList;

// A moving frame changes only its perimeter. Keep the four strips
// separate through rasterization and upload, even on a 4K selection.
struct Damage {
    struct Shape {
        ToolKind tool = ToolKind::none;
        Point a{};
        Point b{};
        Point bend{};
        int32_t pad = 0;
        bool handles = false;
    };

    using Patches = std::array<Rect, 96>;

    Rect outer{};
    Rect inner{};
    std::optional<Shape> shape = std::nullopt;
    std::optional<Shape> previous = std::nullopt;

    static Damage combine(Damage before, Damage after) noexcept;
    static Damage of(const Annotation& a, float scale, bool live, Rect area) noexcept;

    // A change under a lens also changes its distant display. Append the
    // display separately so the space between the two stays untouched.
    std::span<const Rect> patches(Rect area, Rect selection, const AnnotationList& list, Patches& out) const noexcept;

private:
    std::span<const Rect> direct_patches(Rect area, Patches& out) const noexcept;
};

} // namespace snip::editor
