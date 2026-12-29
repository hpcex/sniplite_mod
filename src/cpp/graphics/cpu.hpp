#pragma once

#include <cstddef>
#include <cstdint>

extern "C" {

void snip_scalar_dim_row(uint32_t* dst, const uint32_t* src, size_t count);
void snip_scalar_bgra_to_rgb24(uint8_t* dst, const uint32_t* src, size_t count);
void snip_scalar_blend_mask_span(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_bgrx,
    uint32_t global_alpha);
void snip_simd_blend_mask_span(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_bgrx,
    uint32_t global_alpha);
uint32_t snip_scalar_row_hash_strip(const uint32_t* pixels, size_t count);

void snip_sse2_dim_row(uint32_t* dst, const uint32_t* src, size_t count);
void snip_avx2_dim_row(uint32_t* dst, const uint32_t* src, size_t count);
void snip_avx2_bgra_to_rgb24(uint8_t* dst, const uint32_t* src, size_t count);
void snip_avx2_blend_mask_span(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_bgrx,
    uint32_t global_alpha);
void snip_avx2_blend_solid8(uint32_t* dst, size_t count, uint32_t color_rgb, uint32_t alpha);
uint32_t snip_x64_row_hash_strip(const uint32_t* pixels, size_t count);

} // extern "C"

namespace snip::graphics::cpu {

using DimRowFn = void (*)(uint32_t* dst, const uint32_t* src, size_t count);
using BgraToRgb24Fn = void (*)(uint8_t* dst, const uint32_t* src, size_t count);
using BlendMaskSpanFn = void (*)(
    uint32_t* dst,
    const uint8_t* coverage,
    size_t count,
    uint32_t color_bgrx,
    uint32_t global_alpha);
using RowHashStripFn = uint32_t (*)(const uint32_t* pixels, size_t count);

enum class SimdBackend {
    scalar,
    sse2,
    avx2,
    neon,
};

struct KernelTable {
    SimdBackend backend;
    const char* name;
    DimRowFn dim_row;
    BgraToRgb24Fn bgra_to_rgb24;
    BlendMaskSpanFn blend_mask_span;
    RowHashStripFn row_hash_strip;
};

const KernelTable* init_dispatch() noexcept;
const KernelTable* kernels() noexcept;

} // namespace snip::graphics::cpu
