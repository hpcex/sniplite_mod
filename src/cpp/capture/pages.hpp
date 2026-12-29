#pragma once

//
// pages.hpp
//
// Reserve address space in both directions. Only rows we write need backing.
//

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace snip::capture::pages {

void release(uint32_t* ptr, size_t len) noexcept;

inline void release(std::span<uint32_t> memory) noexcept {
    release(memory.data(), memory.size());
}

struct Pages {
    uint32_t* pixels = nullptr;
    size_t pixels_len = 0;
    uint32_t* hashes = nullptr;
    size_t hashes_len = 0;
    size_t offset = 0;

    std::span<uint32_t> pixels_span() const noexcept { return {pixels, pixels_len}; }
    std::span<uint32_t> hashes_span() const noexcept { return {hashes, hashes_len}; }

    // Retry with less headroom if the full virtual range is unavailable.
    // A failed commit during a scroll must leave all older rows untouched.
    static std::optional<Pages> init(size_t width, size_t strips, size_t height, size_t capacity) noexcept;

    void deinit() noexcept;
    bool extend(size_t width, size_t strips, size_t start, size_t count) const noexcept;
};

} // namespace snip::capture::pages
