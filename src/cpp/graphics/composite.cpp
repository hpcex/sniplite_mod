#include "graphics/composite.hpp"
#include "graphics/pixel.hpp"

#include <algorithm>
#include <cstring>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <emmintrin.h>
#define SNIP_COMPOSITE_SSE2 1
#else
#define SNIP_COMPOSITE_SSE2 0
#endif

namespace snip::graphics::composite {

namespace {

inline uint32_t attenuate_scalar(uint32_t p, uint32_t factor) noexcept {
    const uint32_t b = pixel::div_255((p & 0xFFu) * factor);
    const uint32_t g = pixel::div_255(((p >> 8) & 0xFFu) * factor);
    const uint32_t r = pixel::div_255(((p >> 16) & 0xFFu) * factor);
    const uint32_t a = pixel::div_255(((p >> 24) & 0xFFu) * factor);
    return (a << 24) | (r << 16) | (g << 8) | b;
}

inline uint32_t over_scalar(uint32_t dst, uint32_t src, uint32_t opacity) noexcept {
    const uint32_t valid = ((src & 0xFF000000u) == 0) ? 0u : src;
    const uint32_t p = (opacity == 255u) ? valid : attenuate_scalar(valid, opacity);
    const uint32_t inv = 255u - (p >> 24);
    const uint32_t back = attenuate_scalar(dst, inv);
    const uint32_t b = std::min(255u, (p & 0xFFu) + (back & 0xFFu));
    const uint32_t g = std::min(255u, ((p >> 8) & 0xFFu) + ((back >> 8) & 0xFFu));
    const uint32_t r = std::min(255u, ((p >> 16) & 0xFFu) + ((back >> 16) & 0xFFu));
    const uint32_t a = std::min(255u, ((p >> 24) & 0xFFu) + ((back >> 24) & 0xFFu));
    return (a << 24) | (r << 16) | (g << 8) | b;
}

#if SNIP_COMPOSITE_SSE2
inline __m128i scale_pair(__m128i x, __m128i factor) noexcept {
    const __m128i v128 = _mm_set1_epi16(128);
    const __m128i t = _mm_add_epi16(_mm_mullo_epi16(x, factor), v128);
    return _mm_srli_epi16(_mm_add_epi16(t, _mm_srli_epi16(t, 8)), 8);
}

inline __m128i attenuate_vec(__m128i p, __m128i factor) noexcept {
    const __m128i mask = _mm_set1_epi16(255);
    const __m128i br = scale_pair(_mm_and_si128(p, mask), factor);
    const __m128i ga = scale_pair(_mm_srli_epi16(p, 8), factor);
    return _mm_or_si128(br, _mm_slli_epi16(ga, 8));
}

inline __m128i over_vec(__m128i dst, __m128i src, uint32_t opacity) noexcept {
    const __m128i zero = _mm_setzero_si128();
    const __m128i alpha = _mm_set1_epi32(static_cast<int>(0xFF000000u));
    const __m128i is_trans = _mm_cmpeq_epi32(_mm_and_si128(src, alpha), zero);
    const __m128i valid = _mm_andnot_si128(is_trans, src);
    const __m128i p = (opacity == 255u) ? valid : attenuate_vec(valid, _mm_set1_epi16(static_cast<short>(opacity)));
    const __m128i inv = _mm_sub_epi32(_mm_set1_epi32(255), _mm_srli_epi32(p, 24));
    const __m128i inv_pair = _mm_or_si128(inv, _mm_slli_epi32(inv, 16));
    const __m128i back = attenuate_vec(dst, inv_pair);
    return _mm_adds_epu8(p, back);
}

inline bool vec_all_zero(__m128i v) noexcept {
    return _mm_movemask_epi8(_mm_cmpeq_epi32(v, _mm_setzero_si128())) == 0xFFFF;
}

inline bool vec_all_equal(__m128i a, __m128i b) noexcept {
    return _mm_movemask_epi8(_mm_cmpeq_epi32(a, b)) == 0xFFFF;
}
#endif

void blend_row(uint32_t* dst, const uint32_t* src, size_t n, uint32_t opacity) noexcept {
    if (opacity == 0) return;

    const uintptr_t gap = reinterpret_cast<uintptr_t>(dst) - reinterpret_cast<uintptr_t>(src);
    const bool overlaps = (gap != 0 && gap < 16);
    size_t x = 0;

#if SNIP_COMPOSITE_SSE2
    const __m128i alpha = _mm_set1_epi32(static_cast<int>(0xFF000000u));
    const __m128i half_black = _mm_set1_epi32(static_cast<int>(0x80000000u));
    const __m128i half_mask = _mm_set1_epi32(0x7F7F7F7F);

    if (opacity == 255u && (gap == 0 || gap >= 64)) {
        while (x + 16 <= n) {
            const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + x + 0));
            const __m128i b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + x + 4));
            const __m128i c = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + x + 8));
            const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + x + 12));
            const __m128i any = _mm_or_si128(_mm_or_si128(a, b), _mm_or_si128(c, d));
            if (vec_all_zero(any)) {
                x += 16;
                continue;
            }
            const __m128i all = _mm_and_si128(_mm_and_si128(a, b), _mm_and_si128(c, d));
            if (vec_all_equal(_mm_and_si128(all, alpha), alpha)) {
                _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x + 0), a);
                _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x + 4), b);
                _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x + 8), c);
                _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x + 12), d);
                x += 16;
                continue;
            }
            const __m128i hb_check = _mm_or_si128(_mm_xor_si128(any, half_black), _mm_xor_si128(all, half_black));
            if (vec_all_zero(hb_check)) {
                for (size_t j = 0; j < 16; j += 4) {
                    const __m128i cur = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst + x + j));
                    const __m128i dimmed = _mm_or_si128(_mm_and_si128(_mm_srli_epi32(cur, 1), half_mask), half_black);
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x + j), dimmed);
                }
                x += 16;
                continue;
            }
            const __m128i blocks[4] = {a, b, c, d};
            for (size_t j = 0; j < 4; ++j) {
                const __m128i cur = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst + x + j * 4));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x + j * 4), over_vec(cur, blocks[j], 255u));
            }
            x += 16;
        }
    }

    while (x + 4 <= n) {
        const __m128i p = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + x));
        if (vec_all_zero(p)) {
            x += 4;
            continue;
        }
        if (opacity == 255u) {
            if (vec_all_equal(_mm_and_si128(p, alpha), alpha)) {
                _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x), p);
                x += 4;
                continue;
            }
            if (vec_all_equal(p, half_black)) {
                const __m128i cur = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst + x));
                const __m128i dimmed = _mm_or_si128(_mm_and_si128(_mm_srli_epi32(cur, 1), half_mask), half_black);
                _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x), dimmed);
                x += 4;
                continue;
            }
        }
        if (overlaps) {
            for (size_t i = x; i < x + 4; ++i) {
                dst[i] = over_scalar(dst[i], src[i], opacity);
            }
        } else {
            const __m128i cur = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst + x));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x), over_vec(cur, p, opacity));
        }
        x += 4;
    }
#endif

    while (x < n) {
        dst[x] = over_scalar(dst[x], src[x], opacity);
        ++x;
    }
}

} // namespace

void layer(
    uint32_t* dst,
    size_t pitch,
    const uint32_t* src,
    size_t stride,
    size_t w,
    size_t h,
    uint32_t color,
    uint8_t opacity) noexcept {
    if (opacity == 0 || w == 0) return;
    if (src != nullptr) {
        for (size_t y = 0; y < h; ++y) {
            blend_row(dst + y * pitch, src + y * stride, w, opacity);
        }
        return;
    }
    for (size_t y = 0; y < h; ++y) {
        uint32_t* row = dst + y * pitch;
        if (color == 0x70000000u && opacity == 255) {
            pixel::dim_row(row, row, w);
        } else if ((color >> 24) == 255 && opacity == 255) {
            pixel::fill_solid_span(row, w, color);
        } else {
            size_t i = 0;
#if SNIP_COMPOSITE_SSE2
            const __m128i vc = _mm_set1_epi32(static_cast<int>(color));
            while (i + 4 <= w) {
                const __m128i cur = _mm_loadu_si128(reinterpret_cast<const __m128i*>(row + i));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(row + i), over_vec(cur, vc, opacity));
                i += 4;
            }
#endif
            while (i < w) {
                row[i] = over_scalar(row[i], color, opacity);
                ++i;
            }
        }
    }
}

} // namespace snip::graphics::composite
