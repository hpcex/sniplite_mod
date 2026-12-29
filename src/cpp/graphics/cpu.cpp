#include "graphics/cpu.hpp"

#include <bit>
#include <cstring>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <immintrin.h>
#include <intrin.h>
#define SNIP_CPU_X86 1
#else
#define SNIP_CPU_X86 0
#endif

namespace {

inline uint32_t div_255(uint32_t value) noexcept {
    const uint32_t shifted = value + 128u;
    return (shifted + (shifted >> 8)) >> 8;
}

inline uint64_t read_u64_le(const uint8_t* p) noexcept {
    uint64_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline uint32_t read_u32_le(const uint8_t* p) noexcept {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

bool detect_x86_avx2() noexcept {
#if SNIP_CPU_X86
    int info[4] = {};
    __cpuidex(info, 0, 0);
    if (info[0] < 7) return false;

    __cpuidex(info, 1, 0);
    // Require OSXSAVE (bit 27) and AVX (bit 28).
    constexpr uint32_t kRequiredEcx = (1u << 27) | (1u << 28);
    if ((static_cast<uint32_t>(info[2]) & kRequiredEcx) != kRequiredEcx) return false;

    // Verify OS saves both XMM (bit 1) and YMM (bit 2) registers via xgetbv(0).
    const unsigned long long xcr0 = _xgetbv(0);
    if ((xcr0 & 0x6ULL) != 0x6ULL) return false;

    // Check AVX2 feature flag in leaf 7 subleaf 0 EBX bit 5.
    __cpuidex(info, 7, 0);
    return (static_cast<uint32_t>(info[1]) & (1u << 5)) != 0;
#else
    return false;
#endif
}

} // namespace

extern "C" {

void snip_scalar_dim_row(uint32_t* dst, const uint32_t* src, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const uint32_t px = src[i];
        const uint32_t b = ((px & 0xFFu) * 144u) >> 8;
        const uint32_t g = (((px >> 8) & 0xFFu) * 144u) >> 8;
        const uint32_t r = (((px >> 16) & 0xFFu) * 144u) >> 8;
        dst[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

void snip_scalar_bgra_to_rgb24(uint8_t* dst, const uint32_t* src, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const uint32_t px = src[i];
        dst[i * 3 + 0] = static_cast<uint8_t>(px);
        dst[i * 3 + 1] = static_cast<uint8_t>(px >> 8);
        dst[i * 3 + 2] = static_cast<uint8_t>(px >> 16);
    }
}

void snip_scalar_blend_mask_span(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_bgrx,
    uint32_t global_alpha) {
    if (count == 0 || global_alpha == 0) return;

    const uint32_t src_b = color_bgrx & 0xFFu;
    const uint32_t src_g = (color_bgrx >> 8) & 0xFFu;
    const uint32_t src_r = (color_bgrx >> 16) & 0xFFu;

    size_t i = 0;
    while (i < count) {
        if (i + 8 <= count && read_u64_le(coverage + i) == 0) {
            i += 8;
            continue;
        }
        const uint32_t cov = coverage[i];
        if (cov != 0) {
            const uint32_t eff_alpha = div_255(cov * global_alpha);
            if (eff_alpha != 0) {
                const uint32_t inv_alpha = 255u - eff_alpha;
                const uint32_t d = dst[i];
                const uint32_t out_b = div_255(src_b * eff_alpha + (d & 0xFFu) * inv_alpha);
                const uint32_t out_g = div_255(src_g * eff_alpha + ((d >> 8) & 0xFFu) * inv_alpha);
                const uint32_t out_r = div_255(src_r * eff_alpha + ((d >> 16) & 0xFFu) * inv_alpha);
                const uint32_t out_a = div_255(255u * eff_alpha + ((d >> 24) & 0xFFu) * inv_alpha);
                dst[i] = (out_a << 24) | (out_r << 16) | (out_g << 8) | out_b;
            }
        }
        ++i;
    }
}

void snip_simd_blend_mask_span(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_bgrx,
    uint32_t global_alpha) {
    if (count == 0 || global_alpha == 0) return;

#if SNIP_CPU_X86
    const __m128i zero = _mm_setzero_si128();
    const __m128i v_ga = _mm_set1_epi16(static_cast<short>(global_alpha));
    const __m128i v_128 = _mm_set1_epi16(128);
    const __m128i v_255 = _mm_set1_epi16(255);
    const __m128i v_257 = _mm_set1_epi16(257);
    const __m128i v_src = _mm_unpacklo_epi8(
        _mm_set1_epi32(static_cast<int>(color_bgrx | 0xFF000000u)), zero);

    size_t i = 0;
    while (i + 8 <= count) {
        if (read_u64_le(coverage + i) == 0) {
            i += 8;
            continue;
        }
        for (size_t half = 0; half < 2; ++half) {
            const size_t base = i + half * 4;
            const uint32_t cov_u32 = read_u32_le(coverage + base);
            if (cov_u32 == 0) continue;

            const __m128i cov_bytes = _mm_cvtsi32_si128(static_cast<int>(cov_u32));
            __m128i ea = _mm_unpacklo_epi8(cov_bytes, zero); // 4 x u16 in low 64 bits
            ea = _mm_mullo_epi16(ea, v_ga);
            ea = _mm_add_epi16(ea, v_128);
            ea = _mm_mulhi_epu16(ea, v_257); // eff_alpha for pixels 0..3

            // Expand pixel alphas to BGRA channel lanes for pixels 0,1 and 2,3.
            const __m128i ea_lo_pair = _mm_unpacklo_epi16(ea, ea); // a0,a0,a1,a1, a2,a2,a3,a3
            const __m128i ea_01 = _mm_unpacklo_epi32(ea_lo_pair, ea_lo_pair); // a0x4, a1x4
            const __m128i ea_23 = _mm_unpackhi_epi32(ea_lo_pair, ea_lo_pair); // a2x4, a3x4
            const __m128i inv_01 = _mm_sub_epi16(v_255, ea_01);
            const __m128i inv_23 = _mm_sub_epi16(v_255, ea_23);

            const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst + base));
            const __m128i d_01 = _mm_unpacklo_epi8(d, zero);
            const __m128i d_23 = _mm_unpackhi_epi8(d, zero);

            __m128i o_01 = _mm_add_epi16(_mm_mullo_epi16(v_src, ea_01), _mm_mullo_epi16(d_01, inv_01));
            __m128i o_23 = _mm_add_epi16(_mm_mullo_epi16(v_src, ea_23), _mm_mullo_epi16(d_23, inv_23));
            o_01 = _mm_mulhi_epu16(_mm_add_epi16(o_01, v_128), v_257);
            o_23 = _mm_mulhi_epu16(_mm_add_epi16(o_23, v_128), v_257);

            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + base), _mm_packus_epi16(o_01, o_23));
        }
        i += 8;
    }

    if (i < count) {
        snip_scalar_blend_mask_span(dst + i, coverage + i, count - i, color_bgrx, global_alpha);
    }
#else
    snip_scalar_blend_mask_span(dst, coverage, count, color_bgrx, global_alpha);
#endif
}

uint32_t snip_scalar_row_hash_strip(const uint32_t* pixels, size_t count) {
    uint64_t a = 0x9E3779B97F4A7C15ULL;
    uint64_t b = 0xC2B2AE3D27D4EB4FULL;
    const uint8_t* raw = reinterpret_cast<const uint8_t*>(pixels);
    size_t i = 0;

    while (i + 4 <= count) {
        const uint64_t w0 = read_u64_le(raw + i * 4);
        const uint64_t w1 = read_u64_le(raw + i * 4 + 8);
        a = (a ^ w0) * 0xFF51AFD7ED558CCDULL;
        b = (b ^ w1) * 0xC4CEB9FE1A85EC53ULL;
        i += 4;
    }
    while (i < count) {
        a = (a ^ static_cast<uint64_t>(pixels[i])) * 0xFF51AFD7ED558CCDULL;
        ++i;
    }
    a = (a ^ std::rotr(b, 32)) * 0x9E3779B97F4A7C15ULL;
    const uint32_t h = static_cast<uint32_t>(a >> 32);
    return h == 0 ? 1u : h;
}

uint32_t snip_x64_row_hash_strip(const uint32_t* pixels, size_t count) {
    return snip_scalar_row_hash_strip(pixels, count);
}

#if SNIP_CPU_X86
__declspec(noinline) void snip_sse2_dim_row(uint32_t* dst, const uint32_t* src, size_t count) {
    if (count == 0) return;

    const __m128i k_dim = _mm_set1_epi16(static_cast<short>(0x9000));
    const __m128i k_alpha = _mm_set1_epi32(static_cast<int>(0xFF000000u));
    const __m128i zero = _mm_setzero_si128();

    size_t i = 0;
    while (i + 4 <= count) {
        const __m128i px = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i));
        __m128i lo = _mm_unpacklo_epi8(px, zero);
        __m128i hi = _mm_unpackhi_epi8(px, zero);
        lo = _mm_mulhi_epu16(lo, k_dim);
        hi = _mm_mulhi_epu16(hi, k_dim);
        const __m128i out = _mm_or_si128(_mm_packus_epi16(lo, hi), k_alpha);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), out);
        i += 4;
    }
    if (i < count) {
        snip_scalar_dim_row(dst + i, src + i, count - i);
    }
}

__declspec(noinline) void snip_avx2_dim_row(uint32_t* dst, const uint32_t* src, size_t count) {
    if (count == 0) return;

    size_t i = 0;
    if (count >= 8) {
        const __m256i k_dim = _mm256_set1_epi16(static_cast<short>(0x9000));
        const __m256i k_alpha = _mm256_set1_epi32(static_cast<int>(0xFF000000u));
        const __m256i zero = _mm256_setzero_si256();

        while (i + 8 <= count) {
            const __m256i px = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i));
            __m256i lo = _mm256_unpacklo_epi8(px, zero);
            __m256i hi = _mm256_unpackhi_epi8(px, zero);
            lo = _mm256_mulhi_epu16(lo, k_dim);
            hi = _mm256_mulhi_epu16(hi, k_dim);
            const __m256i out = _mm256_or_si256(_mm256_packus_epi16(lo, hi), k_alpha);
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), out);
            i += 8;
        }
        _mm256_zeroupper();
    }
    if (i < count) {
        snip_scalar_dim_row(dst + i, src + i, count - i);
    }
}

__declspec(noinline) void snip_avx2_bgra_to_rgb24(uint8_t* dst, const uint32_t* src, size_t count) {
    size_t i = 0;
    if (count >= 8) {
        const __m256i shuf = _mm256_setr_epi8(
            0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, -128, -128, -128, -128,
            0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, -128, -128, -128, -128);

        while (i + 8 <= count) {
            const __m256i px = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i));
            const __m256i packed = _mm256_shuffle_epi8(px, shuf);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i * 3), _mm256_castsi256_si128(packed));
            const __m128i hi = _mm256_extracti128_si256(packed, 1);
            _mm_storel_epi64(reinterpret_cast<__m128i*>(dst + i * 3 + 12), hi);
            const uint32_t tail4 = static_cast<uint32_t>(_mm_extract_epi32(hi, 2));
            std::memcpy(dst + i * 3 + 20, &tail4, sizeof(tail4));
            i += 8;
        }
        _mm256_zeroupper();
    }
    if (i < count) {
        snip_scalar_bgra_to_rgb24(dst + i * 3, src + i, count - i);
    }
}

__declspec(noinline) void snip_avx2_blend_solid8(uint32_t* dst, size_t count, uint32_t color_rgb, uint32_t alpha) {
    const uint32_t centered_src = (color_rgb | 0xFF000000u) ^ 0x80808080u;
    const __m256i v_src = _mm256_set1_epi32(static_cast<int>(centered_src));
    const uint16_t weights = static_cast<uint16_t>(0xFF00u - alpha * 255u);
    const __m256i v_w = _mm256_set1_epi16(static_cast<short>(weights));
    const __m256i v_80 = _mm256_set1_epi8(static_cast<char>(0x80));
    const __m256i v_8000 = _mm256_set1_epi16(static_cast<short>(0x8000));
    const __m256i v_257 = _mm256_set1_epi16(257);

    while (count >= 8) {
        const __m256i d = _mm256_xor_si256(v_80, _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst)));
        __m256i lo = _mm256_unpacklo_epi8(v_src, d);
        __m256i hi = _mm256_unpackhi_epi8(v_src, d);
        lo = _mm256_maddubs_epi16(v_w, lo);
        hi = _mm256_maddubs_epi16(v_w, hi);
        lo = _mm256_xor_si256(lo, v_8000);
        hi = _mm256_xor_si256(hi, v_8000);
        lo = _mm256_mulhi_epu16(lo, v_257);
        hi = _mm256_mulhi_epu16(hi, v_257);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst), _mm256_packus_epi16(lo, hi));
        dst += 8;
        count -= 8;
    }
    _mm256_zeroupper();
}

__declspec(noinline) void snip_avx2_blend_mask_span(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_bgrx,
    uint32_t global_alpha) {
    if (count == 0 || global_alpha == 0) return;

    if (count < 8) {
        snip_scalar_blend_mask_span(dst, coverage, count, color_bgrx, global_alpha);
        return;
    }

    const __m128i v_ga = _mm_set1_epi16(static_cast<short>(global_alpha));
    const __m128i v_inv_mask = _mm_set1_epi16(static_cast<short>(0xFF00));
    const __m256i v_257 = _mm256_set1_epi16(257);
    const __m128i v_257_128 = _mm256_castsi256_si128(v_257);
    const __m128i v_128_128 = _mm_set1_epi16(128);
    const __m256i v_8000 = _mm256_set1_epi16(static_cast<short>(0x8000));
    const __m256i v_8080 = _mm256_set1_epi8(static_cast<char>(0x80));
    const __m256i v_src = _mm256_xor_si256(
        _mm256_set1_epi32(static_cast<int>(color_bgrx | 0xFF000000u)), v_8080);

    const __m256i k_lo = _mm256_setr_epi8(
        0, 1, 0, 1, 0, 1, 0, 1, 2, 3, 2, 3, 2, 3, 2, 3,
        0, 1, 0, 1, 0, 1, 0, 1, 2, 3, 2, 3, 2, 3, 2, 3);
    const __m256i k_hi = _mm256_setr_epi8(
        4, 5, 4, 5, 4, 5, 4, 5, 6, 7, 6, 7, 6, 7, 6, 7,
        4, 5, 4, 5, 4, 5, 4, 5, 6, 7, 6, 7, 6, 7, 6, 7);

    auto blend8 = [&](uint32_t* out, uint64_t cov8) {
        __m128i w = _mm_cvtsi64_si128(static_cast<long long>(cov8));
        w = _mm_cvtepu8_epi16(w);
        w = _mm_mullo_epi16(w, v_ga);
        w = _mm_add_epi16(w, v_128_128);
        w = _mm_mulhi_epu16(w, v_257_128);
        w = _mm_mullo_epi16(w, v_257_128);
        w = _mm_xor_si128(w, v_inv_mask);

        const __m256i w256 = _mm256_permute4x64_epi64(_mm256_castsi128_si256(w), 0x50);
        const __m256i w_lo = _mm256_shuffle_epi8(w256, k_lo);
        const __m256i w_hi = _mm256_shuffle_epi8(w256, k_hi);

        const __m256i d = _mm256_xor_si256(v_8080, _mm256_loadu_si256(reinterpret_cast<const __m256i*>(out)));
        __m256i lo = _mm256_unpacklo_epi8(v_src, d);
        __m256i hi = _mm256_unpackhi_epi8(v_src, d);
        lo = _mm256_maddubs_epi16(w_lo, lo);
        hi = _mm256_maddubs_epi16(w_hi, hi);
        lo = _mm256_xor_si256(lo, v_8000);
        hi = _mm256_xor_si256(hi, v_8000);
        lo = _mm256_mulhi_epu16(lo, v_257);
        hi = _mm256_mulhi_epu16(hi, v_257);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), _mm256_packus_epi16(lo, hi));
    };

    size_t i = 0;
    while (i + 8 <= count) {
        if (i + 32 <= count) {
            const __m256i c32 = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(coverage + i));
            if (_mm256_testz_si256(c32, c32)) {
                i += 32;
                continue;
            }
        }
        const uint64_t cov8 = read_u64_le(coverage + i);
        if (cov8 != 0) {
            blend8(dst + i, cov8);
        }
        i += 8;
    }

    if (i < count) {
        const size_t rem = count - i;
        uint64_t cov8 = read_u64_le(coverage + count - 8);
        const unsigned shift = static_cast<unsigned>((8 - rem) * 8);
        cov8 = (cov8 >> shift) << shift;
        if (cov8 != 0) {
            blend8(dst + count - 8, cov8);
        }
    }

    _mm256_zeroupper();
}
#else
void snip_sse2_dim_row(uint32_t* dst, const uint32_t* src, size_t count) {
    snip_scalar_dim_row(dst, src, count);
}
void snip_avx2_dim_row(uint32_t* dst, const uint32_t* src, size_t count) {
    snip_scalar_dim_row(dst, src, count);
}
void snip_avx2_bgra_to_rgb24(uint8_t* dst, const uint32_t* src, size_t count) {
    snip_scalar_bgra_to_rgb24(dst, src, count);
}
void snip_avx2_blend_solid8(uint32_t* dst, size_t count, uint32_t color_rgb, uint32_t alpha) {
    const uint32_t sb = (color_rgb & 0xFFu) * alpha;
    const uint32_t sg = ((color_rgb >> 8) & 0xFFu) * alpha;
    const uint32_t sr = ((color_rgb >> 16) & 0xFFu) * alpha;
    const uint32_t ia = 255u - alpha;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t d = dst[i];
        const uint32_t ob = div_255(sb + (d & 0xFFu) * ia);
        const uint32_t og = div_255(sg + ((d >> 8) & 0xFFu) * ia);
        const uint32_t or_ = div_255(sr + ((d >> 16) & 0xFFu) * ia);
        const uint32_t oa = div_255(255u * alpha + ((d >> 24) & 0xFFu) * ia);
        dst[i] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
    }
}
void snip_avx2_blend_mask_span(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_bgrx,
    uint32_t global_alpha) {
    snip_scalar_blend_mask_span(dst, coverage, count, color_bgrx, global_alpha);
}
#endif

} // extern "C"

namespace snip::graphics::cpu {

namespace {

KernelTable g_active_kernels = {
    SimdBackend::scalar,
    "SCALAR",
    snip_scalar_dim_row,
    snip_scalar_bgra_to_rgb24,
    snip_scalar_blend_mask_span,
    snip_scalar_row_hash_strip,
};

bool g_initialized = false;

} // namespace

const KernelTable* init_dispatch() noexcept {
    if (g_initialized) return &g_active_kernels;

#if SNIP_CPU_X86
    if (detect_x86_avx2()) {
        g_active_kernels = {
            SimdBackend::avx2,
            "x86_64-AVX2",
            snip_avx2_dim_row,
            snip_avx2_bgra_to_rgb24,
            snip_avx2_blend_mask_span,
            snip_x64_row_hash_strip,
        };
    } else {
        g_active_kernels = {
            SimdBackend::sse2,
            "x86_64-SSE2",
            snip_sse2_dim_row,
            snip_scalar_bgra_to_rgb24,
            snip_simd_blend_mask_span,
            snip_x64_row_hash_strip,
        };
    }
#endif

    g_initialized = true;
    return &g_active_kernels;
}

const KernelTable* kernels() noexcept {
    if (!g_initialized) return init_dispatch();
    return &g_active_kernels;
}

} // namespace snip::graphics::cpu
