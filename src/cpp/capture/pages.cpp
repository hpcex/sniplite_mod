//
// pages.cpp
//
// Reserve address space in both directions. Only rows we write need backing.
//

#include "capture/pages.hpp"

#include <cstdlib>
#include <limits>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace snip::capture::pages {

namespace {

uint32_t* reserve(size_t words) noexcept {
    if (words == 0 || words > (std::numeric_limits<size_t>::max() / sizeof(uint32_t))) {
        return nullptr;
    }
    const size_t bytes = words * sizeof(uint32_t);
#ifdef _WIN32
    void* ptr = VirtualAlloc(nullptr, bytes, MEM_RESERVE, PAGE_READWRITE);
    return static_cast<uint32_t*>(ptr);
#else
    return static_cast<uint32_t*>(std::malloc(bytes));
#endif
}

bool commit(uint32_t* ptr, size_t words) noexcept {
    if (words == 0) return true;
    if (!ptr || words > (std::numeric_limits<size_t>::max() / sizeof(uint32_t))) {
        return false;
    }
#ifdef _WIN32
    return VirtualAlloc(ptr, words * sizeof(uint32_t), MEM_COMMIT, PAGE_READWRITE) != nullptr;
#else
    return true;
#endif
}

std::optional<Pages> try_range(size_t width, size_t strips, size_t height, size_t head) noexcept {
    const size_t rows = 2 * head + height;
    if (width != 0 && rows > std::numeric_limits<size_t>::max() / width) return std::nullopt;
    if (strips != 0 && rows > std::numeric_limits<size_t>::max() / strips) return std::nullopt;

    const size_t pixel_words = rows * width;
    const size_t hash_words = rows * strips;
    uint32_t* pixels = reserve(pixel_words);
    if (!pixels) return std::nullopt;

    uint32_t* hashes = reserve(hash_words);
    if (!hashes) {
        release(pixels, pixel_words);
        return std::nullopt;
    }

    Pages pages{pixels, pixel_words, hashes, hash_words, head};
    if (pages.extend(width, strips, head, height)) {
        return pages;
    }
    pages.deinit();
    return std::nullopt;
}

} // namespace

void release(uint32_t* ptr, size_t len) noexcept {
    if (!ptr || len == 0) return;
#ifdef _WIN32
    (void)VirtualFree(ptr, 0, MEM_RELEASE);
#else
    std::free(ptr);
#endif
}

std::optional<Pages> Pages::init(size_t width, size_t strips, size_t height, size_t capacity) noexcept {
    if (capacity < height) return std::nullopt;
    size_t head = capacity - height;
    for (;;) {
        if (auto pages = try_range(width, strips, height, head)) {
            return pages;
        }
        if (head == 0) return std::nullopt;
        head /= 2;
    }
}

void Pages::deinit() noexcept {
    release(pixels, pixels_len);
    release(hashes, hashes_len);
    pixels = nullptr;
    pixels_len = 0;
    hashes = nullptr;
    hashes_len = 0;
    offset = 0;
}

bool Pages::extend(size_t width, size_t strips, size_t start, size_t count) const noexcept {
    return commit(hashes + start * strips, count * strips) &&
           commit(pixels + start * width, count * width);
}

} // namespace snip::capture::pages
