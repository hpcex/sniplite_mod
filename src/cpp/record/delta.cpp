#include "record/delta.hpp"

#include <algorithm>

#if defined(_M_X64) || defined(_M_AMD64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace snip::record {

namespace {

inline bool same_row(const uint32_t* a, const uint32_t* b, size_t count) noexcept {
    size_t i = 0;
#if defined(_M_X64) || defined(_M_AMD64) || defined(__SSE2__)
    const __m128i rgb_mask = _mm_set1_epi32(0x00FFFFFF);
    const __m128i zero = _mm_setzero_si128();
    while (i + 16 <= count) {
        __m128i diff = zero;
        for (size_t lane = 0; lane < 4; ++lane) {
            __m128i x = _mm_loadu_si128(reinterpret_cast<const __m128i*>(a + i + lane * 4));
            __m128i y = _mm_loadu_si128(reinterpret_cast<const __m128i*>(b + i + lane * 4));
            diff = _mm_or_si128(diff, _mm_xor_si128(x, y));
        }
        __m128i masked = _mm_and_si128(diff, rgb_mask);
        if (_mm_movemask_epi8(_mm_cmpeq_epi32(masked, zero)) != 0xFFFF) return false;
        i += 16;
    }
#endif
    while (i < count) {
        if (((a[i] ^ b[i]) & 0x00FFFFFFu) != 0) return false;
        ++i;
    }
    return true;
}

} // namespace

std::optional<Rect> bounds(const uint32_t* a,
                           size_t stride_a,
                           const uint32_t* b,
                           size_t stride_b,
                           size_t width,
                           size_t height) noexcept {
    if (!a || !b || width == 0 || height == 0) return std::nullopt;
    size_t left = width;
    size_t right = 0;
    size_t top = height;
    size_t bottom = 0;
    for (size_t y = 0; y < height; ++y) {
        const uint32_t* pa = a + y * stride_a;
        const uint32_t* pb = b + y * stride_b;
        if (same_row(pa, pb, width)) continue;
        top = std::min(top, y);
        bottom = y + 1;
        for (size_t x = 0; x < left; ++x) {
            if (((pa[x] ^ pb[x]) & 0x00FFFFFFu) != 0) {
                left = x;
                break;
            }
        }
        size_t end = width;
        while (end > right) {
            if (((pa[end - 1] ^ pb[end - 1]) & 0x00FFFFFFu) != 0) {
                right = end;
                break;
            }
            --end;
        }
    }
    if (bottom == 0) return std::nullopt;
    return Rect{
        static_cast<int32_t>(left),
        static_cast<int32_t>(top),
        static_cast<int32_t>(right),
        static_cast<int32_t>(bottom),
    };
}

} // namespace snip::record

extern "C" bool snip_record_diff(const uint32_t* a, const uint32_t* b, uint32_t w, uint32_t h, snip_rect_t* dirty) {
    if (!dirty) return false;
    auto r = snip::record::bounds(a, w, b, w, w, h);
    if (!r) return false;
    *dirty = *r;
    return true;
}
