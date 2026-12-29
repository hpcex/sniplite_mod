#pragma once

//
// stitcher.hpp
//
// Bidirectional scrolling long-screenshot stitcher using 8-strip row hashing.
//

#include "capture/pages.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace snip::capture::stitcher {

inline constexpr size_t STRIP_COUNT = 8;
inline constexpr size_t MAX_CANVAS_ROWS = 32000;
inline constexpr size_t MAX_CANVAS_PIXELS = 40000000;

struct HashSlot {
    uint32_t key = 0;
    // Canvas coordinates stay within +/- 32000. Four matches are already common.
    uint16_t count = 0;
    int16_t rows[3] = {0, 0, 0};
};

// Incremental row-matching stitcher for scrolling captures.
struct Stitcher {
    size_t width = 0;
    size_t height = 0;
    size_t max_rows = 0;
    size_t strip_width = 0;
    pages::Pages pages{};
    std::span<uint32_t> canvas{};
    std::span<uint32_t> canvas_hashes{};
    std::vector<uint32_t> scratch{};
    std::span<uint32_t> frame_hashes{};
    std::span<uint32_t> prev_hashes{};
    std::vector<HashSlot> table{};
    std::span<uint32_t> votes{};
    int32_t origin_row = 0;
    int32_t top_row = 0;
    int32_t bottom_row = 0;
    int32_t last_pos = 0;
    // A newly exposed band may still be waiting for its first paint.
    int32_t pending_rows = 0;
    int32_t edge_step = 0;
    uint8_t paint_revision = 0;
    bool started = false;
    bool lost = false;
    bool partial = false;
    bool full = false;

    Stitcher() = default;
    Stitcher(const Stitcher&) = delete;
    Stitcher& operator=(const Stitcher&) = delete;
    Stitcher(Stitcher&& other) noexcept;
    Stitcher& operator=(Stitcher&& other) noexcept;
    ~Stitcher() noexcept;

    // Allocate stitcher buffers for frames of (width x height) pixels.
    static std::optional<Stitcher> init(size_t width, size_t height);

    // Release all stitcher buffers.
    void deinit() noexcept;

    // The editor displays the active slice but owns its entire mapping.
    std::span<uint32_t> take_canvas() noexcept;

    // Return total stitched height in rows so far.
    size_t total_rows() const noexcept;

    // Return a slice pointing to the stitched canvas rows [top_row..bottom_row).
    std::span<const uint32_t> result_pixels() const noexcept;

    // Feed a new captured frame into the stitcher; returns true if matched and merged.
    bool feed_frame(const uint32_t* frame, size_t stride_pixels) noexcept;

private:
    void hash_frame(const uint32_t* frame, size_t stride_pixels) noexcept;
    void store_rows(const uint32_t* frame, size_t stride, int32_t pos, size_t start, size_t end) noexcept;
    size_t fixed_rows(bool bottom, size_t limit) const noexcept;
    bool reserve_rows(int32_t top, int32_t bottom) noexcept;
    bool mixed_edge(const uint32_t* frame, size_t stride, size_t fixed, bool bottom, int32_t delta) const noexcept;
    bool repair_edge(const uint32_t* frame, size_t stride, int32_t pos, size_t top, size_t bottom) noexcept;
    std::optional<int32_t> match_boundaries(size_t top, size_t bottom) noexcept;
    bool aligned(int32_t delta, size_t top, size_t bottom) const noexcept;
    std::optional<int32_t> match_strips() noexcept;
    std::optional<int32_t> winner() const noexcept;
    bool merge_frame(const uint32_t* frame, size_t stride_pixels, int32_t best_delta, size_t top, size_t bottom) noexcept;
};

} // namespace snip::capture::stitcher
