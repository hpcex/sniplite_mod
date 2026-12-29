#include "graphics/pixel.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <emmintrin.h>
#define SNIP_PIXEL_SSE2 1
#else
#define SNIP_PIXEL_SSE2 0
#endif

namespace snip::graphics::pixel {

namespace {

inline uint8_t linear_to_srgb_u8(float linear) noexcept {
    if (linear <= 0.0f) return 0;
    const float mapped = (linear <= 1.0f) ? linear : (1.0f - (1.0f / (1.0f + (linear - 1.0f) * 1.5f)) * 0.0f);
    const float clamped = std::min(mapped, 1.0f);
    const float srgb = (clamped <= 0.0031308f)
                           ? (clamped * 12.92f)
                           : (1.055f * std::pow(clamped, 1.0f / 2.4f) - 0.055f);
    const float scaled = std::clamp(srgb * 255.0f + 0.5f, 0.0f, 255.0f);
    return static_cast<uint8_t>(scaled);
}

#if SNIP_PIXEL_SSE2
inline __m128i div_255_words(__m128i v) noexcept {
    const __m128i v128 = _mm_set1_epi16(128);
    const __m128i v257 = _mm_set1_epi16(257);
    return _mm_mulhi_epu16(_mm_add_epi16(v, v128), v257);
}

inline __m128i multiply_channels(__m128i d, __m128i loss, __m128i a) noexcept {
    return _mm_sub_epi16(d, div_255_words(_mm_mullo_epi16(div_255_words(_mm_mullo_epi16(d, loss)), a)));
}

void multiply_quads(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_rgb,
    uint8_t global_alpha,
    const uint32_t* background) noexcept {
    const __m128i zero = _mm_setzero_si128();
    const __m128i max_byte = _mm_set1_epi16(255);
    const __m128i v_ga = _mm_set1_epi16(global_alpha);
    const __m128i loss = _mm_set1_epi32(static_cast<int>(~color_to_bgra(color_rgb, 255)));
    const __m128i loss_br = _mm_and_si128(loss, max_byte);
    const __m128i loss_ga = _mm_srli_epi16(loss, 8);
    const __m128i full_alpha = _mm_set1_epi32(static_cast<int>(0xFF000000u));

    for (size_t i = 0; i < count; i += 4) {
        uint32_t mask_u32 = 0;
        std::memcpy(&mask_u32, coverage + i, sizeof(mask_u32));
        if (mask_u32 == 0) continue;

        const __m128i m_bytes = _mm_cvtsi32_si128(static_cast<int>(mask_u32));
        const __m128i m16 = _mm_unpacklo_epi8(m_bytes, zero);
        const __m128i m_dup = _mm_unpacklo_epi16(m16, m16); // m0,m0,m1,m1,m2,m2,m3,m3
        const __m128i a = div_255_words(_mm_mullo_epi16(m_dup, v_ga));

        const __m128i original = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst + i));
        __m128i br = _mm_and_si128(original, max_byte);
        __m128i ga = _mm_srli_epi16(original, 8);

        if (background != nullptr) {
            const __m128i back = _mm_loadu_si128(reinterpret_cast<const __m128i*>(background + i));
            const __m128i alpha_lanes = _mm_shufflehi_epi16(
                _mm_shufflelo_epi16(ga, _MM_SHUFFLE(3, 3, 1, 1)),
                _MM_SHUFFLE(3, 3, 1, 1));
            const __m128i missing = _mm_sub_epi16(max_byte, alpha_lanes);
            const __m128i back_br = _mm_and_si128(back, max_byte);
            const __m128i back_ga = _mm_srli_epi16(_mm_or_si128(back, full_alpha), 8);
            br = _mm_min_epi16(max_byte, _mm_add_epi16(br, div_255_words(_mm_mullo_epi16(back_br, missing))));
            ga = _mm_min_epi16(max_byte, _mm_add_epi16(ga, div_255_words(_mm_mullo_epi16(back_ga, missing))));
        }

        const __m128i out_br = multiply_channels(br, loss_br, a);
        const __m128i out_ga = multiply_channels(ga, loss_ga, a);
        const __m128i out = _mm_or_si128(out_br, _mm_slli_epi16(out_ga, 8));
        const __m128i zero_a = _mm_cmpeq_epi16(a, zero);
        const __m128i blended = _mm_or_si128(
            _mm_and_si128(zero_a, original),
            _mm_andnot_si128(zero_a, out));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), blended);
    }
}
#else
void multiply_quads(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_rgb,
    uint8_t global_alpha,
    const uint32_t* background) noexcept {
    const uint32_t loss_b = 255u - (color_rgb & 0xFFu);
    const uint32_t loss_g = 255u - ((color_rgb >> 8) & 0xFFu);
    const uint32_t loss_r = 255u - ((color_rgb >> 16) & 0xFFu);
    for (size_t i = 0; i < count; ++i) {
        const uint32_t cov = coverage[i];
        if (cov == 0) continue;
        const uint32_t a = div_255(cov * global_alpha);
        if (a == 0) continue;
        const uint32_t orig = dst[i];
        uint32_t b = orig & 0xFFu;
        uint32_t g = (orig >> 8) & 0xFFu;
        uint32_t r = (orig >> 16) & 0xFFu;
        uint32_t oa = (orig >> 24) & 0xFFu;
        if (background != nullptr) {
            const uint32_t missing = 255u - oa;
            const uint32_t bg = background[i];
            b = std::min(255u, b + div_255((bg & 0xFFu) * missing));
            g = std::min(255u, g + div_255(((bg >> 8) & 0xFFu) * missing));
            r = std::min(255u, r + div_255(((bg >> 16) & 0xFFu) * missing));
            oa = std::min(255u, oa + div_255(255u * missing));
        }
        b -= div_255(div_255(b * loss_b) * a);
        g -= div_255(div_255(g * loss_g) * a);
        r -= div_255(div_255(r * loss_r) * a);
        dst[i] = (oa << 24) | (r << 16) | (g << 8) | b;
    }
}
#endif

} // namespace

void fill_solid_span(uint32_t* dst, size_t count, uint32_t bgra) noexcept {
    size_t i = 0;
#if SNIP_PIXEL_SSE2
    const __m128i splat = _mm_set1_epi32(static_cast<int>(bgra));
    while (i + 4 <= count) {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), splat);
        i += 4;
    }
#endif
    while (i < count) {
        dst[i] = bgra;
        ++i;
    }
}

void blend_solid_span(uint32_t* dst, size_t count, uint32_t color_rgb, uint8_t alpha) noexcept {
    if (count == 0 || alpha == 0) return;
    if (alpha == 255) {
        fill_solid_span(dst, count, color_to_bgra(color_rgb, 255));
        return;
    }

    size_t i = 0;
#if SNIP_PIXEL_SSE2
    if (count >= 8 && cpu::kernels()->backend == cpu::SimdBackend::avx2) {
        i = count & ~static_cast<size_t>(7);
        snip_avx2_blend_solid8(dst, i, color_rgb, alpha);
        if (i == count) return;
    }

    const __m128i src = _mm_set1_epi32(static_cast<int>(color_to_bgra(color_rgb, 255)));
    const __m128i v_a = _mm_set1_epi16(alpha);
    const __m128i v_inv = _mm_set1_epi16(static_cast<short>(255 - alpha));
    const __m128i v_round = _mm_set1_epi16(128);
    const __m128i v_mask = _mm_set1_epi16(255);
    const __m128i low = _mm_add_epi16(_mm_mullo_epi16(_mm_and_si128(src, v_mask), v_a), v_round);
    const __m128i high = _mm_add_epi16(_mm_mullo_epi16(_mm_srli_epi16(src, 8), v_a), v_round);

    while (i + 4 <= count) {
        const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst + i));
        const __m128i l = _mm_add_epi16(low, _mm_mullo_epi16(_mm_and_si128(d, v_mask), v_inv));
        const __m128i h = _mm_add_epi16(high, _mm_mullo_epi16(_mm_srli_epi16(d, 8), v_inv));
        const __m128i br = _mm_srli_epi16(_mm_add_epi16(l, _mm_srli_epi16(l, 8)), 8);
        const __m128i ga = _mm_andnot_si128(v_mask, _mm_add_epi16(h, _mm_srli_epi16(h, 8)));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), _mm_or_si128(br, ga));
        i += 4;
    }
#endif

    const uint32_t sb = (color_rgb & 0xFFu) * alpha;
    const uint32_t sg = ((color_rgb >> 8) & 0xFFu) * alpha;
    const uint32_t sr = ((color_rgb >> 16) & 0xFFu) * alpha;
    const uint32_t ia = 255u - alpha;
    while (i < count) {
        const uint32_t d = dst[i];
        const uint32_t ob = div_255(sb + (d & 0xFFu) * ia);
        const uint32_t og = div_255(sg + ((d >> 8) & 0xFFu) * ia);
        const uint32_t or_ = div_255(sr + ((d >> 16) & 0xFFu) * ia);
        const uint32_t oa = div_255(255u * alpha + ((d >> 24) & 0xFFu) * ia);
        dst[i] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
        ++i;
    }
}

void blend_multiply_mask_span(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_rgb,
    uint8_t global_alpha,
    const uint32_t* background) noexcept {
    if (count == 0 || global_alpha == 0) return;

    const size_t full = count & ~static_cast<size_t>(3);
    if (full != 0) {
        multiply_quads(dst, coverage, full, color_rgb, global_alpha, background);
    }
    if (full < count) {
        const size_t n = count - full;
        uint32_t pixels[4] = {};
        uint32_t back[4] = {};
        uint8_t mask[4] = {};
        std::memcpy(pixels, dst + full, n * sizeof(uint32_t));
        std::memcpy(mask, coverage + full, n);
        if (background != nullptr) {
            std::memcpy(back, background + full, n * sizeof(uint32_t));
        }
        multiply_quads(pixels, mask, 4, color_rgb, global_alpha, background ? back : nullptr);
        std::memcpy(dst + full, pixels, n * sizeof(uint32_t));
    }
}

void hdr_scrgb_to_bgra(
    uint32_t* dst,
    const float* src_rgba_f32,
    size_t count,
    float sdr_white_scale) noexcept {
    for (size_t i = 0; i < count; ++i) {
        const size_t base = i * 4;
        const uint8_t r = linear_to_srgb_u8(src_rgba_f32[base + 0] * sdr_white_scale);
        const uint8_t g = linear_to_srgb_u8(src_rgba_f32[base + 1] * sdr_white_scale);
        const uint8_t b = linear_to_srgb_u8(src_rgba_f32[base + 2] * sdr_white_scale);
        dst[i] = pack_bgra(r, g, b, 255);
    }
}

} // namespace snip::graphics::pixel
