#pragma once

//
// image.hpp
//
// Render the committed selection. UI handles, toolbars and unfinished strokes
// are never part of the output. A Scene borrows its inputs for one call.
//

#include "capture/desktop.hpp"
#include "capture/rotation.hpp"
#include "editor/history.hpp"
#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace snip::capture::image {

using Rotation = snip::capture::rotation::Rotation;

struct Image {
    std::vector<uint32_t> owned;
    std::span<uint32_t> borrowed{};
    int32_t width = 0;
    int32_t height = 0;

    uint32_t* data() noexcept {
        return owned.empty() ? borrowed.data() : owned.data();
    }

    const uint32_t* data() const noexcept {
        return owned.empty() ? borrowed.data() : owned.data();
    }

    size_t size() const noexcept {
        return owned.empty() ? borrowed.size() : owned.size();
    }

    std::span<uint32_t> pixels() noexcept {
        return {data(), size()};
    }

    std::span<const uint32_t> pixels() const noexcept {
        return {data(), size()};
    }

    bool empty() const noexcept {
        return size() == 0;
    }
};

struct Scene {
    const Platform* platform = nullptr;
    const editor::AnnotationList* annotations = nullptr;
    Rect selection{};
    Rotation rotation{};
    desktop::View* view = nullptr;

    // Render scaled pins once at source resolution. Never resample the
    // preview into the saved image or change the editor's undo snapshots.
    std::optional<Image> pin(
        const uint32_t* pixels,
        Size size,
        float display_scale,
        std::optional<std::span<uint32_t>> marks = std::nullopt) const;

    // A plain screenshot only needs the selected rows. Leave the frozen
    // desktop untouched for a later snapshot, edit or color sample.
    std::optional<Image> read_region(
        int32_t index,
        const Display* disp,
        std::optional<std::span<uint32_t>> target = std::nullopt) const;

    // A caller-supplied target must match the output dimensions exactly.
    // With no target the returned Image owns its pixel buffer.
    std::optional<Image> render(
        const Display* disp,
        bool transparent,
        std::optional<std::span<uint32_t>> target = std::nullopt) const;
};

} // namespace snip::capture::image
