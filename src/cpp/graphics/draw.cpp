#include "graphics/draw.hpp"

#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <emmintrin.h>
#define SNIP_DRAW_SSE2 1
#else
#define SNIP_DRAW_SSE2 0
#endif

namespace snip::graphics::draw {

namespace {

inline int32_t floor_i32(float value) noexcept {
    const int32_t i = static_cast<int32_t>(value);
    return i - (static_cast<float>(i) > value ? 1 : 0);
}

inline int32_t ceil_i32(float value) noexcept {
    return -floor_i32(-value);
}

inline int32_t div_floor(int32_t a, int32_t b) noexcept {
    const int32_t q = a / b;
    const int32_t r = a % b;
    return (r < 0) ? (q - 1) : q;
}

inline float pattern_count(float length, float width, uint8_t style) noexcept {
    const float spacing = (style == 2) ? std::max(3.0f, width * 2.5f) : std::max(8.0f, width * 6.0f);
    return std::round(length / spacing);
}

#if SNIP_DRAW_SSE2
inline __m128 vec_unit(__m128 v) noexcept {
    return _mm_min_ps(_mm_max_ps(v, _mm_setzero_ps()), _mm_set1_ps(1.0f));
}

inline __m128i vec_coverage_u8x4(__m128 v) noexcept {
    const __m128 scaled = _mm_add_ps(_mm_mul_ps(vec_unit(v), _mm_set1_ps(255.0f)), _mm_set1_ps(0.5f));
    const __m128i i32 = _mm_cvttps_epi32(scaled);
    const __m128i i16 = _mm_packs_epi32(i32, i32);
    return _mm_packus_epi16(i16, i16);
}
#endif

constexpr unsigned log2_ceil_const(size_t x) noexcept {
    unsigned bits = 0;
    size_t v = x > 0 ? x - 1 : 0;
    while (v > 0) {
        v >>= 1;
        ++bits;
    }
    return bits;
}

template <size_t Side>
void mosaic_row(uint32_t* dst, const uint32_t* src, size_t dst_stride, size_t src_stride, size_t width) noexcept {
    static_assert(Side <= 16 && (Side % 2) == 0);
    constexpr size_t n = Side * Side;
    constexpr unsigned shift = 8u + log2_ceil_const(n * n);
    constexpr uint64_t inv = ((uint64_t{1} << shift) + n - 1) / n;

    for (size_t x = 0; x < width; x += Side) {
        uint32_t sum_b = 0;
        uint32_t sum_g = 0;
        uint32_t sum_r = 0;
        for (size_t y = 0; y < Side; ++y) {
            const uint32_t* p = src + y * src_stride + x;
            for (size_t i = 0; i < Side; ++i) {
                const uint32_t px = p[i];
                sum_b += px & 0xFFu;
                sum_g += (px >> 8) & 0xFFu;
                sum_r += (px >> 16) & 0xFFu;
            }
        }
        const uint8_t b = static_cast<uint8_t>((static_cast<uint64_t>(sum_b) * inv) >> shift);
        const uint8_t g = static_cast<uint8_t>((static_cast<uint64_t>(sum_g) * inv) >> shift);
        const uint8_t r = static_cast<uint8_t>((static_cast<uint64_t>(sum_r) * inv) >> shift);
        const uint32_t color = pixel::pack_bgra(r, g, b, 255);
        for (size_t y = 0; y < Side; ++y) {
            uint32_t* out = dst + y * dst_stride + x;
            for (size_t i = 0; i < Side; ++i) out[i] = color;
        }
    }
}

inline uint32_t mosaic_color(uint64_t sb, uint64_t sg, uint64_t sr, uint64_t inv) noexcept {
    return pixel::pack_bgra(
        static_cast<uint8_t>((sr * inv) >> 32),
        static_cast<uint8_t>((sg * inv) >> 32),
        static_cast<uint8_t>((sb * inv) >> 32),
        255);
}

void mosaic_scaled(
    uint32_t* dst,
    const uint32_t* src,
    size_t dst_stride,
    size_t src_stride,
    size_t width,
    size_t side,
    uint64_t inv) noexcept {
    for (size_t x = 0; x < width; x += side) {
        uint64_t sb = 0;
        uint64_t sg = 0;
        uint64_t sr = 0;
        for (size_t y = 0; y < side; ++y) {
            const uint32_t* p = src + x + y * src_stride;
            for (size_t i = 0; i < side; ++i) {
                const uint32_t px = p[i];
                sb += px & 0xFFu;
                sg += (px >> 8) & 0xFFu;
                sr += (px >> 16) & 0xFFu;
            }
        }
        const uint32_t fill = mosaic_color(sb, sg, sr, inv);
        for (size_t y = 0; y < side; ++y) {
            pixel::fill_solid_span(dst + x + y * dst_stride, side, fill);
        }
    }
}

void star_row(const float verts[20], int32_t left, float py, uint8_t* hits, size_t hits_len) noexcept {
    int32_t cuts[10];
    size_t n = 0;
    size_t j = 9;
    const int32_t max_sub = static_cast<int32_t>(hits_len) * 4;
    for (size_t i = 0; i < 10; ++i) {
        const float xi = verts[i * 2];
        const float yi = verts[i * 2 + 1];
        const float xj = verts[j * 2];
        const float yj = verts[j * 2 + 1];
        if ((yi > py) != (yj > py)) {
            const float x = xi + (py - yi) * (xj - xi) / (yj - yi);
            const int32_t cut = std::clamp(ceil_i32(x * 4.0f - 0.5f) - left * 4, 0, max_sub);
            size_t k = n;
            while (k > 0 && cuts[k - 1] > cut) {
                cuts[k] = cuts[k - 1];
                --k;
            }
            cuts[k] = cut;
            ++n;
        }
        j = i;
    }
    for (size_t k = 0; k + 1 < n; k += 2) {
        int32_t x = cuts[k];
        while (x < cuts[k + 1]) {
            const int32_t next = std::min((x | 3) + 1, cuts[k + 1]);
            hits[static_cast<size_t>(x >> 2)] = static_cast<uint8_t>(hits[static_cast<size_t>(x >> 2)] + (next - x));
            x = next;
        }
    }
}

} // namespace

void fill_rect(const Surface* surf, Rect rect, uint32_t color_rgb) noexcept {
    const Rect r = rect_intersect(rect, surf->clip);
    if (rect_is_empty(r)) return;

    const uint32_t bgra = pixel::color_to_bgra(color_rgb, 255);
    const size_t width_u = static_cast<size_t>(r.right - r.left);
    for (int32_t y = r.top; y < r.bottom; ++y) {
        pixel::fill_solid_span(surf->pixel_ptr(r.left, y), width_u, bgra);
    }
}

void fill_rect_alpha(const Surface* surf, Rect rect, uint32_t color_rgb, uint8_t alpha) noexcept {
    const Rect r = rect_intersect(rect, surf->clip);
    if (rect_is_empty(r) || alpha == 0) return;

    const size_t width_u = static_cast<size_t>(r.right - r.left);
    for (int32_t y = r.top; y < r.bottom; ++y) {
        pixel::blend_solid_span(surf->pixel_ptr(r.left, y), width_u, color_rgb, alpha);
    }
}

void fill_rounded_rect(const Surface* surf, Rect rect, float radius, uint32_t color_rgb, uint8_t alpha) noexcept {
    const Rect r = rect_intersect(rect, surf->clip);
    if (rect_is_empty(r) || alpha == 0) return;

    const size_t w = static_cast<size_t>(r.right - r.left);
    if (w > MAX_SCAN_WIDTH) return;

    const float rad = std::min(
        radius,
        std::min(static_cast<float>(rect_width(rect)) * 0.5f, static_cast<float>(rect_height(rect)) * 0.5f));
    const float left_f = static_cast<float>(rect.left);
    const float top_f = static_cast<float>(rect.top);
    const float right_f = static_cast<float>(rect.right);
    const float bottom_f = static_cast<float>(rect.bottom);

    uint8_t mask_row[MAX_SCAN_WIDTH];
    for (int32_t y = r.top; y < r.bottom; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        const float dy_top = top_f + rad - py;
        const float dy_bot = py - (bottom_f - rad);
        const float dy = std::max(dy_top, std::max(dy_bot, 0.0f));

        if (dy == 0.0f) {
            pixel::blend_solid_span(surf->pixel_ptr(r.left, y), w, color_rgb, alpha);
            continue;
        }

        for (int32_t x = r.left; x < r.right; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float dx_left = left_f + rad - px;
            const float dx_right = px - (right_f - rad);
            const float dx = std::max(dx_left, std::max(dx_right, 0.0f));
            const float dist = std::sqrt(dx * dx + dy * dy) - rad;
            const float cov = std::clamp(0.5f - dist, 0.0f, 1.0f);
            mask_row[static_cast<size_t>(x - r.left)] = static_cast<uint8_t>(cov * 255.0f + 0.5f);
        }
        pixel::blend_mask_span(surf->pixel_ptr(r.left, y), mask_row, w, color_rgb, alpha);
    }
}

void draw_frame(const Surface* surf, Rect rect, int32_t thickness, uint32_t color_rgb, uint8_t alpha) noexcept {
    if (rect_is_empty(rect) || thickness <= 0) return;
    const int32_t t = std::min(thickness, std::min(rect_width(rect), rect_height(rect)));
    fill_rect_alpha(surf, Rect{rect.left, rect.top, rect.right, rect.top + t}, color_rgb, alpha);
    fill_rect_alpha(surf, Rect{rect.left, rect.bottom - t, rect.right, rect.bottom}, color_rgb, alpha);
    fill_rect_alpha(surf, Rect{rect.left, rect.top + t, rect.left + t, rect.bottom - t}, color_rgb, alpha);
    fill_rect_alpha(surf, Rect{rect.right - t, rect.top + t, rect.right, rect.bottom - t}, color_rgb, alpha);
}

void draw_line(
    const Surface* surf,
    float x0,
    float y0,
    float x1,
    float y1,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha) noexcept {
    const float pts[4] = {x0, y0, x1, y1};
    draw_polyline(surf, pts, 4, stroke_width, color_rgb, alpha, false);
}

void draw_polyline(
    const Surface* surf,
    const float* xy,
    size_t xy_len,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha,
    bool multiply) noexcept {
    const size_t point_count = xy_len / 2;
    if (point_count == 0 || alpha == 0) return;

    const float half_w = std::max(stroke_width * 0.5f, 0.5f);
    const float pad = half_w + 1.5f;

    float min_x = xy[0];
    float max_x = xy[0];
    float min_y = xy[1];
    float max_y = xy[1];
    for (size_t idx = 1; idx < point_count; ++idx) {
        const float px = xy[idx * 2];
        const float py = xy[idx * 2 + 1];
        min_x = std::min(min_x, px);
        max_x = std::max(max_x, px);
        min_y = std::min(min_y, py);
        max_y = std::max(max_y, py);
    }

    const Rect bounds = rect_intersect(
        Rect{
            static_cast<int32_t>(std::floor(min_x - pad)),
            static_cast<int32_t>(std::floor(min_y - pad)),
            static_cast<int32_t>(std::ceil(max_x + pad)),
            static_cast<int32_t>(std::ceil(max_y + pad)),
        },
        surf->clip);
    if (rect_is_empty(bounds)) return;

    const size_t span_w = static_cast<size_t>(bounds.right - bounds.left);
    if (span_w > MAX_SCAN_WIDTH) return;

    uint8_t mask_row[MAX_SCAN_WIDTH + 3];
    const size_t segment_count = std::max<size_t>(1, point_count - 1);
    const size_t delta = (point_count == 1) ? 0 : 2;
    const int32_t rows = (rect_height(bounds) + 63) / 64;
    const size_t group = (segment_count + 63) / 64;
    uint64_t bands[64];
    if (segment_count > 2) {
        std::memset(bands, 0, sizeof(bands));
        for (size_t i = 0; i < segment_count; ++i) {
            const float ay = xy[i * 2 + 1];
            const float by = xy[i * 2 + delta + 1];
            const int32_t top = std::max(bounds.top, floor_i32((ay < by ? ay : by) - pad));
            const int32_t bottom = std::min(bounds.bottom, ceil_i32((ay > by ? ay : by) + pad));
            if (bottom <= top) continue;
            const size_t from = static_cast<size_t>((top - bounds.top) / rows);
            const size_t to = static_cast<size_t>((bottom - bounds.top - 1) / rows + 1);
            const uint64_t bit = uint64_t{1} << (i / group);
            for (size_t b = from; b < to; ++b) bands[b] |= bit;
        }
    }
    std::memset(mask_row, 0, span_w + 3);

#if SNIP_DRAW_SSE2
    const __m128 v_step4 = _mm_set1_ps(4.0f);
    const __m128 v_offsets = _mm_setr_ps(0.5f, 1.5f, 2.5f, 3.5f);
    const __m128 v_thresh = _mm_set1_ps(half_w + 0.5f);
#endif

    for (int32_t y = bounds.top; y < bounds.bottom; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        int32_t first = bounds.right;
        int32_t end = bounds.left;

        uint64_t touched = 0;
        uint64_t groups = (segment_count <= 2)
                              ? ((uint64_t{1} << segment_count) - 1u)
                              : bands[static_cast<size_t>((y - bounds.top) / rows)];
        while (groups != 0) {
            const size_t start = static_cast<size_t>(std::countr_zero(groups)) * group;
            groups &= groups - 1;
            const size_t seg_end = std::min(start + group, segment_count);
            for (size_t seg = start; seg < seg_end; ++seg) {
                const float ay = xy[seg * 2 + 1];
                const float by = xy[seg * 2 + delta + 1];
                if ((py < ay - pad && py < by - pad) || (py > ay + pad && py > by + pad)) continue;
                const float ax = xy[seg * 2];
                const float bx = xy[seg * 2 + delta];

                float left = (ax < bx) ? ax : bx;
                float right = (ax > bx) ? ax : bx;
                if (std::fabs(by - ay) > 2.0f * pad) {
                    const float slope = (bx - ax) / (by - ay);
                    const float center = ax + (py - ay) * slope;
                    const float extent = std::fabs(slope) * pad;
                    if (center - extent > left) left = center - extent;
                    if (center + extent < right) right = center + extent;
                }
                const int32_t seg_left = std::max(bounds.left, static_cast<int32_t>(left - pad));
                const int32_t seg_right = std::min(bounds.right, static_cast<int32_t>(right + pad));
                if (seg_left >= seg_right) continue;
                first = std::min(first, seg_left);
                end = std::max(end, seg_right);
                const unsigned lo = static_cast<unsigned>(static_cast<size_t>(seg_left - bounds.left) / 128);
                const unsigned hi = static_cast<unsigned>(static_cast<size_t>(seg_right - 1 - bounds.left) / 128);
                touched |= (~uint64_t{0} << lo) & (~uint64_t{0} >> (63u - hi));

                const float dx = bx - ax;
                const float dy = by - ay;
                const float len_sq = dx * dx + dy * dy;

#if SNIP_DRAW_SSE2
                const __m128 v_ax = _mm_set1_ps(ax);
                const __m128 v_ay = _mm_set1_ps(ay);
                const __m128 v_dx = _mm_set1_ps(dx);
                const __m128 v_dy = _mm_set1_ps(dy);
                const __m128 v_py = _mm_set1_ps(py);
                const __m128 v_py_ay_dy = _mm_set1_ps((py - ay) * dy);
                const __m128 v_inv_len_sq = _mm_set1_ps(len_sq <= 1e-6f ? 0.0f : (1.0f / len_sq));
                __m128 v_px = _mm_add_ps(_mm_set1_ps(static_cast<float>(seg_left)), v_offsets);

                for (int32_t x = seg_left; x < seg_right; x += 4) {
                    const __m128 dot = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(v_px, v_ax), v_dx), v_py_ay_dy);
                    const __m128 t = (len_sq <= 1e-6f) ? _mm_setzero_ps() : vec_unit(_mm_mul_ps(dot, v_inv_len_sq));
                    const __m128 vx = _mm_sub_ps(_mm_add_ps(v_ax, _mm_mul_ps(t, v_dx)), v_px);
                    const __m128 vy = _mm_sub_ps(_mm_add_ps(v_ay, _mm_mul_ps(t, v_dy)), v_py);
                    const __m128 dist = _mm_sqrt_ps(_mm_add_ps(_mm_mul_ps(vx, vx), _mm_mul_ps(vy, vy)));
                    const __m128i cov = vec_coverage_u8x4(_mm_sub_ps(v_thresh, dist));
                    const size_t col = static_cast<size_t>(x - bounds.left);
                    uint32_t prev_u32 = 0;
                    std::memcpy(&prev_u32, mask_row + col, 4);
                    const __m128i merged = _mm_max_epu8(_mm_cvtsi32_si128(static_cast<int>(prev_u32)), cov);
                    const uint32_t out_u32 = static_cast<uint32_t>(_mm_cvtsi128_si32(merged));
                    std::memcpy(mask_row + col, &out_u32, 4);
                    v_px = _mm_add_ps(v_px, v_step4);
                }
#else
                for (int32_t x = seg_left; x < seg_right; ++x) {
                    const float px = static_cast<float>(x) + 0.5f;
                    const float dist = std::sqrt(point_to_segment_dist_sq(px, py, ax, ay, bx, by));
                    const uint8_t cov = static_cast<uint8_t>(std::clamp(half_w + 0.5f - dist, 0.0f, 1.0f) * 255.0f + 0.5f);
                    const size_t col = static_cast<size_t>(x - bounds.left);
                    mask_row[col] = std::max(mask_row[col], cov);
                }
#endif
            }
        }

        while (touched != 0) {
            const int32_t tile = bounds.left + static_cast<int32_t>(std::countr_zero(touched)) * 128;
            touched &= touched - 1;
            const int32_t l = std::max(tile, bounds.left + ((first - bounds.left) & ~int32_t{7}));
            const int32_t r = std::min({tile + 128, bounds.right, bounds.left + ((end - bounds.left + 7) & ~int32_t{7})});
            if (l >= r) continue;
            const size_t off = static_cast<size_t>(l - bounds.left);
            const size_t len = static_cast<size_t>(r - l);
            uint32_t* dst = surf->pixel_ptr(l, y);
            if (multiply) {
                const uint32_t* bg = surf->background ? surf->background->pixel_ptr(l, y) : nullptr;
                pixel::blend_multiply_mask_span(dst, mask_row + off, len, color_rgb, alpha, bg);
            } else {
                pixel::blend_mask_span(dst, mask_row + off, len, color_rgb, alpha);
            }
            std::memset(mask_row + off, 0, len);
        }
    }
}

void draw_ellipse(
    const Surface* surf,
    float cx,
    float cy,
    float rx,
    float ry,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha) noexcept {
    if (rx <= 0.5f || ry <= 0.5f || alpha == 0) return;

    const float half_w = std::max(stroke_width * 0.5f, 0.5f);
    const float pad = half_w + 1.5f;
    const Rect bounds = rect_intersect(
        Rect{
            static_cast<int32_t>(std::floor(cx - rx - pad)),
            static_cast<int32_t>(std::floor(cy - ry - pad)),
            static_cast<int32_t>(std::ceil(cx + rx + pad)),
            static_cast<int32_t>(std::ceil(cy + ry + pad)),
        },
        surf->clip);
    if (rect_is_empty(bounds)) return;

    const float inv_rx2 = 1.0f / (rx * rx);
    const float inv_ry2 = 1.0f / (ry * ry);
    const float q = 2.0f * pad * pad * inv_rx2;
    uint8_t mask_row[256 + 3];

#if SNIP_DRAW_SSE2
    const __m128 v_cx = _mm_set1_ps(cx);
    const __m128 v_inv_rx2 = _mm_set1_ps(inv_rx2);
    const __m128 v_two = _mm_set1_ps(2.0f);
    const __m128 v_one = _mm_set1_ps(1.0f);
    const __m128 v_eps = _mm_set1_ps(1e-6f);
    const __m128 v_fallback = _mm_set1_ps(half_w + 2.0f);
    const __m128 v_thresh = _mm_set1_ps(half_w + 0.5f);
    const __m128 v_step4 = _mm_set1_ps(4.0f);
    const __m128 v_offsets = _mm_setr_ps(0.5f, 1.5f, 2.5f, 3.5f);
    const __m128 v_abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
#endif

    for (int32_t y = bounds.top; y < bounds.bottom; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f) - cy;
        const float dy2_term = dy * dy * inv_ry2;
        const float gy = 2.0f * dy * inv_ry2;
        const float m = 1.0f - dy2_term;
        const float delta = std::sqrt(std::max(0.0f, q * (q + 2.0f * m) + pad * pad * gy * gy));
        const float extent = rx * std::sqrt(std::max(0.0f, m + q + delta)) + 1.0f;
        const float outer = (extent < rx + pad) ? extent : (rx + pad);
        const float inner = std::max(0.0f, rx * std::sqrt(std::max(0.0f, m + q - delta)) - 1.0f);
        const int32_t left = std::max(bounds.left, floor_i32(cx - outer));
        const int32_t right = std::min(bounds.right, ceil_i32(cx + outer));
        const int32_t gap_left = ceil_i32(cx - inner);
        const int32_t gap_right = floor_i32(cx + inner);

        int32_t begin = left;
        while (begin < right) {
            if (begin >= gap_left && begin < gap_right) {
                begin = gap_right;
                continue;
            }
            const int32_t edge = (begin < gap_left && gap_left < gap_right) ? std::min(gap_left, right) : right;
            const int32_t end = std::min(edge, begin + 256);

#if SNIP_DRAW_SSE2
            const __m128 v_dy2 = _mm_set1_ps(dy2_term);
            const __m128 v_gy2 = _mm_set1_ps(gy * gy);
            __m128 v_px = _mm_add_ps(_mm_set1_ps(static_cast<float>(begin)), v_offsets);
            for (int32_t x = begin; x < end; x += 4) {
                const __m128 dx = _mm_sub_ps(v_px, v_cx);
                v_px = _mm_add_ps(v_px, v_step4);
                const __m128 fv = _mm_sub_ps(_mm_add_ps(_mm_mul_ps(_mm_mul_ps(dx, dx), v_inv_rx2), v_dy2), v_one);
                const __m128 gx = _mm_mul_ps(_mm_mul_ps(v_two, dx), v_inv_rx2);
                const __m128 grad = _mm_sqrt_ps(_mm_add_ps(_mm_mul_ps(gx, gx), v_gy2));
                const __m128 valid = _mm_cmpgt_ps(grad, v_eps);
                const __m128 abs_f = _mm_and_ps(fv, v_abs_mask);
                const __m128 dist = _mm_or_ps(
                    _mm_and_ps(valid, _mm_div_ps(abs_f, grad)),
                    _mm_andnot_ps(valid, v_fallback));
                const __m128i cov = vec_coverage_u8x4(_mm_sub_ps(v_thresh, dist));
                const uint32_t out_u32 = static_cast<uint32_t>(_mm_cvtsi128_si32(cov));
                std::memcpy(mask_row + static_cast<size_t>(x - begin), &out_u32, 4);
            }
#else
            for (int32_t x = begin; x < end; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f) - cx;
                const float fv = dx * dx * inv_rx2 + dy2_term - 1.0f;
                const float gx = 2.0f * dx * inv_rx2;
                const float grad = std::sqrt(gx * gx + gy * gy);
                const float dist = (grad > 1e-6f) ? (std::fabs(fv) / grad) : (half_w + 2.0f);
                const float cov = std::clamp(half_w + 0.5f - dist, 0.0f, 1.0f);
                mask_row[static_cast<size_t>(x - begin)] = static_cast<uint8_t>(cov * 255.0f + 0.5f);
            }
#endif
            pixel::blend_mask_span(surf->pixel_ptr(begin, y), mask_row, static_cast<size_t>(end - begin), color_rgb, alpha);
            begin = end;
        }
    }
}

void draw_disc(
    const Surface* surf,
    float cx,
    float cy,
    float radius,
    uint32_t color_rgb,
    uint8_t alpha) noexcept {
    if (radius <= 0.0f || alpha == 0) return;

    const float pad = radius + 1.5f;
    const Rect bounds = rect_intersect(
        Rect{
            static_cast<int32_t>(std::floor(cx - pad)),
            static_cast<int32_t>(std::floor(cy - pad)),
            static_cast<int32_t>(std::ceil(cx + pad)),
            static_cast<int32_t>(std::ceil(cy + pad)),
        },
        surf->clip);
    if (rect_is_empty(bounds)) return;

    const size_t span_w = static_cast<size_t>(bounds.right - bounds.left);
    if (span_w > MAX_SCAN_WIDTH) return;

    uint8_t mask_row[MAX_SCAN_WIDTH];
    for (int32_t y = bounds.top; y < bounds.bottom; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f) - cy;
        const float dy2 = dy * dy;
        for (int32_t x = bounds.left; x < bounds.right; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) - cx;
            const float dist = std::sqrt(dx * dx + dy2) - radius;
            const float cov = std::clamp(0.5f - dist, 0.0f, 1.0f);
            mask_row[static_cast<size_t>(x - bounds.left)] = static_cast<uint8_t>(cov * 255.0f + 0.5f);
        }
        pixel::blend_mask_span(surf->pixel_ptr(bounds.left, y), mask_row, span_w, color_rgb, alpha);
    }
}

void draw_convex_polygon(
    const Surface* surf,
    const float* xy,
    size_t xy_len,
    uint32_t color_rgb,
    uint8_t alpha) noexcept {
    const size_t n = xy_len / 2;
    if (n < 3 || alpha == 0) return;

    float min_x = xy[0];
    float max_x = xy[0];
    float min_y = xy[1];
    float max_y = xy[1];
    float area2 = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        const float ax = xy[i * 2];
        const float ay = xy[i * 2 + 1];
        const float bx = xy[j * 2];
        const float by = xy[j * 2 + 1];
        min_x = std::min(min_x, ax);
        max_x = std::max(max_x, ax);
        min_y = std::min(min_y, ay);
        max_y = std::max(max_y, ay);
        area2 += ax * by - bx * ay;
    }
    if (std::fabs(area2) < 1e-4f) return;
    const float winding = (area2 > 0.0f) ? 1.0f : -1.0f;

    const Rect bounds = rect_intersect(
        Rect{
            static_cast<int32_t>(std::floor(min_x - 1.0f)),
            static_cast<int32_t>(std::floor(min_y - 1.0f)),
            static_cast<int32_t>(std::ceil(max_x + 1.0f)),
            static_cast<int32_t>(std::ceil(max_y + 1.0f)),
        },
        surf->clip);
    if (rect_is_empty(bounds)) return;

    const size_t span_w = static_cast<size_t>(bounds.right - bounds.left);
    if (span_w > MAX_SCAN_WIDTH || n > 16) return;

    float nx[16];
    float ny[16];
    float nd[16];
    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        const float ex = xy[j * 2] - xy[i * 2];
        const float ey = xy[j * 2 + 1] - xy[i * 2 + 1];
        const float len = std::sqrt(ex * ex + ey * ey);
        const float inv = (len > 1e-6f) ? (winding / len) : 0.0f;
        nx[i] = -ey * inv;
        ny[i] = ex * inv;
        nd[i] = (inv == 0.0f) ? std::numeric_limits<float>::infinity() : -(nx[i] * xy[i * 2] + ny[i] * xy[i * 2 + 1]);
    }

    uint8_t mask_row[MAX_SCAN_WIDTH];
    for (int32_t y = bounds.top; y < bounds.bottom; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        for (int32_t x = bounds.left; x < bounds.right; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            float min_dist = 1e9f;
            for (size_t i = 0; i < n; ++i) {
                const float dist = nx[i] * px + ny[i] * py + nd[i];
                min_dist = std::min(min_dist, dist);
            }
            const float cov = std::clamp(min_dist + 0.5f, 0.0f, 1.0f);
            mask_row[static_cast<size_t>(x - bounds.left)] = static_cast<uint8_t>(cov * 255.0f + 0.5f);
        }
        pixel::blend_mask_span(surf->pixel_ptr(bounds.left, y), mask_row, span_w, color_rgb, alpha);
    }
}

float arrow_head_length(float len, float width) noexcept {
    return std::min(len * 0.45f, std::max(width * 4.5f, 16.0f));
}

StrokeShape StrokeShape::init(float len, float width, StrokeKind kind, uint8_t pattern) noexcept {
    const bool uniform = (kind != StrokeKind::tapered_arrow);
    const float head = (kind == StrokeKind::line) ? 0.0f : arrow_head_length(len, width);
    const float notch = head * 0.76f;
    const float shaft = len - notch;
    const float half = std::max(width * 0.5f, 0.5f);
    const float tail = uniform ? half : std::max(width * 0.28f, 0.9f);
    const float neck = (uniform || pattern != 0) ? half : std::max(width * 0.78f, 2.4f);
    const float count = pattern_count(shaft, width, pattern);
    const float step = shaft / std::max(1.0f, count);
    return StrokeShape{
        len,
        notch,
        shaft,
        half,
        tail,
        (neck - tail) / shaft,
        uniform,
        pattern,
        count,
        step,
        (pattern == 2) ? 0.0f : (step * 0.25f),
        std::max(head * slope, neck) + 1.0f,
    };
}

float StrokeShape::coverage_px(float along, float side) const noexcept {
    float body = 0.0f;
    if (pattern != 0 && count > 0.0f) {
        const float center = std::clamp(std::round(along / step), 0.0f, count) * step;
        const float edge = std::max({0.0f, center - dash - along, along - std::min(shaft, center + dash), -along});
        const float r = uniform ? half : std::max(0.5f, half * (0.55f + 0.45f * center / shaft));
        body = r - std::sqrt(edge * edge + side * side);
    } else if (uniform || pattern != 0) {
        const float edge = std::max({0.0f, -along, along - shaft});
        body = half - std::sqrt(edge * edge + side * side);
    } else {
        body = std::min({along, shaft + 1.5f - along, tail + taper * std::min(shaft, along) - side});
    }
    if (notch == 0.0f) return body;
    const float tip = len - along;
    const float outer = (tip * slope - side) / std::sqrt(1.0f + slope * slope);
    const float inner = (notch - tip + side * back) / std::sqrt(1.0f + back * back);
    return std::max(body, std::min(outer, inner));
}

float StrokePath::Segment::coverage(const StrokeShape& shape, float px, float py) const noexcept {
    const float dx = px - x;
    const float dy = py - y;
    const float at = dx * ux + dy * uy;
    const float normal = dy * ux - dx * uy;
    if (offset != 0.0f && at + start_cut * normal < -0.01f) return -10000.0f;
    if (offset + len < shape.len && at + end_cut * normal > len + 0.01f) return -10000.0f;
    return shape.coverage_px(offset + at, std::fabs(normal));
}

StrokePath StrokePath::init(Point a, Point b, Point bend) noexcept {
    StrokePath path{};
    const float x0 = static_cast<float>(a.x);
    const float y0 = static_cast<float>(a.y);
    const float dx = static_cast<float>(b.x - a.x);
    const float dy = static_cast<float>(b.y - a.y);
    const float bx = 4.5f * static_cast<float>(bend.x);
    const float by = 4.5f * static_cast<float>(bend.y);
    const size_t n = static_cast<size_t>(std::min(128.0f, std::max(1.0f, std::ceil(std::sqrt(std::fabs(bx) + std::fabs(by))))));
    float x = x0;
    float y = y0;
    for (size_t i = 1; i <= n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        const float nx = x0 + t * (dx + bx * (1.0f - t));
        const float ny = y0 + t * (dy + by * (1.0f - t));
        const float len = std::sqrt((nx - x) * (nx - x) + (ny - y) * (ny - y));
        if (len < 0.001f) continue;
        path.segments[path.count] = Segment{x, y, nx, ny, (nx - x) / len, (ny - y) / len, len, path.length, 0.0f, 0.0f};
        if (path.count > 0) {
            Segment& prev = path.segments[path.count - 1];
            Segment& cur = path.segments[path.count];
            const float dot = prev.ux * cur.ux + prev.uy * cur.uy;
            const float tangent = (prev.ux * cur.uy - prev.uy * cur.ux) / std::max(0.01f, 1.0f + dot);
            prev.end_cut = tangent;
            cur.start_cut = -tangent;
        }
        path.count += 1;
        path.length += len;
        x = nx;
        y = ny;
    }
    return path;
}

bool StrokePath::hit(float x, float y, float width, StrokeKind kind, uint8_t pattern, float tol) const noexcept {
    if (length < 1.0f) return false;
    const StrokeShape shape = StrokeShape::init(length, width, kind, pattern);
    for (size_t i = 0; i < count; ++i) {
        if (segments[i].coverage(shape, x, y) >= -tol) return true;
    }
    return false;
}

void StrokePath::paint(
    const Surface* surf,
    Rect bounds,
    float width,
    uint32_t color,
    uint8_t alpha,
    StrokeKind kind,
    uint8_t pattern) const noexcept {
    const Rect area = rect_intersect(bounds, surf->clip);
    if (rect_is_empty(area) || length < 1.0f) return;
    if (static_cast<size_t>(rect_width(area)) > MAX_SCAN_WIDTH) return;
    const StrokeShape shape = StrokeShape::init(length, width, kind, pattern);
    const float pad = shape.pad + 1.0f;
    uint8_t mask[MAX_SCAN_WIDTH];
    for (int32_t y = area.top; y < area.bottom; ++y) {
        const float fy = static_cast<float>(y) + 0.5f;
        int32_t left = area.right;
        int32_t right = area.left;
        for (size_t i = 0; i < count; ++i) {
            const Segment& s = segments[i];
            if (fy < std::min(s.y, s.end_y) - pad || fy > std::max(s.y, s.end_y) + pad) continue;
            int32_t x = std::max(area.left, floor_i32(std::min(s.x, s.end_x) - pad));
            int32_t end = std::min(area.right, ceil_i32(std::max(s.x, s.end_x) + pad));
            if (std::fabs(s.uy) > 0.01f) {
                const float center = s.x + (fy - s.y) * s.ux / s.uy;
                const float radius = pad / std::fabs(s.uy);
                x = std::max(x, floor_i32(center - radius));
                end = std::min(end, ceil_i32(center + radius));
            }
            if (x >= end) continue;
            if (left >= right) {
                left = x;
                right = x;
            }
            if (x < left) {
                std::memset(mask + static_cast<size_t>(x - area.left), 0, static_cast<size_t>(left - x));
            }
            if (end > right) {
                std::memset(mask + static_cast<size_t>(right - area.left), 0, static_cast<size_t>(end - right));
            }
            left = std::min(left, x);
            right = std::max(right, end);
            for (; x < end; ++x) {
                const float c = s.coverage(shape, static_cast<float>(x) + 0.5f, fy);
                uint8_t& m = mask[static_cast<size_t>(x - area.left)];
                const uint8_t v = static_cast<uint8_t>(std::clamp(c + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
                m = std::max(m, v);
            }
        }
        if (right > left) {
            pixel::blend_mask_span(
                surf->pixel_ptr(left, y),
                mask + static_cast<size_t>(left - area.left),
                static_cast<size_t>(right - left),
                color,
                alpha);
        }
    }
}

void draw_arrow(
    const Surface* surf,
    float x0,
    float y0,
    float x1,
    float y1,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha,
    bool uniform_shaft,
    uint8_t pattern) noexcept {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.0f) return;

    const float ux = dx / len;
    const float uy = dy / len;
    const StrokeShape shape = StrokeShape::init(
        len, stroke_width, uniform_shaft ? StrokeKind::uniform_arrow : StrokeKind::tapered_arrow, pattern);

    const float pad = shape.pad;
    const Rect bounds = rect_intersect(
        Rect{
            floor_i32(std::min(x0, x1) - pad),
            floor_i32(std::min(y0, y1) - pad),
            ceil_i32(std::max(x0, x1) + pad),
            ceil_i32(std::max(y0, y1) + pad),
        },
        surf->clip);
    if (rect_is_empty(bounds)) return;

    uint8_t mask[512];
    for (int32_t y = bounds.top; y < bounds.bottom; ++y) {
        const float ry = static_cast<float>(y) + 0.5f - y0;
        int32_t x = bounds.left;
        int32_t end = bounds.right;
        if (std::fabs(uy) > 0.01f) {
            const float mid = x0 + ry * ux / uy;
            const float radius = pad / std::fabs(uy);
            x = std::max(x, floor_i32(mid - radius));
            end = std::min(end, ceil_i32(mid + radius));
        }
        while (x < end) {
            const size_t n = static_cast<size_t>(std::min<int32_t>(end - x, 512));
            for (size_t i = 0; i < n; ++i) {
                const float rx = static_cast<float>(x + static_cast<int32_t>(i)) + 0.5f - x0;
                const float along = rx * ux + ry * uy;
                const float side = std::fabs(rx * uy - ry * ux);
                const float cov_px = shape.coverage_px(along, side);
                mask[i] = static_cast<uint8_t>(std::clamp(cov_px + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
            pixel::blend_mask_span(surf->pixel_ptr(x, y), mask, n, color_rgb, alpha);
            x += static_cast<int32_t>(n);
        }
    }
}

void draw_mosaic(const Surface* dst, const Surface* src, Rect area, int32_t block_size) noexcept {
    const Rect cells = rect_intersect(rect_intersect(area, dst->extent()), src->clip);
    const Rect r = rect_intersect(cells, dst->clip);
    if (rect_is_empty(r)) return;

    const int32_t block = std::max(block_size, 2);
    const size_t square = static_cast<size_t>(block) * static_cast<size_t>(block);
    const uint64_t inv = (square <= 4096) ? (0xFFFFFFFFULL / square + 1ULL) : 0ULL;
    const int32_t start = div_floor(r.left, block) * block;
    const int32_t end = div_floor(r.right, block) * block;

    for (int32_t by = div_floor(r.top, block) * block; by < r.bottom; by += block) {
        const int32_t y0 = std::max(by, cells.top);
        const int32_t y1 = std::min(by + block, cells.bottom);
        for (int32_t bx = start; bx < r.right; bx += block) {
            if ((block == 2 || block == 6 || (block >= 8 && block <= 32)) &&
                bx >= r.left && bx < end && by >= r.top && by + block <= r.bottom) {
                uint32_t* out = dst->pixel_ptr(bx, by);
                const uint32_t* input = src->pixel_ptr(bx, by);
                const size_t pitch = static_cast<size_t>(dst->stride);
                const size_t stride = static_cast<size_t>(src->stride);
                const size_t run = static_cast<size_t>(end - bx);
                switch (block) {
                    case 2:  mosaic_row<2>(out, input, pitch, stride, run); break;
                    case 6:  mosaic_row<6>(out, input, pitch, stride, run); break;
                    case 10: mosaic_row<10>(out, input, pitch, stride, run); break;
                    case 16: mosaic_row<16>(out, input, pitch, stride, run); break;
                    default: mosaic_scaled(out, input, pitch, stride, run, static_cast<size_t>(block), inv); break;
                }
                bx = end - block;
                continue;
            }
            const int32_t x0 = std::max(bx, cells.left);
            const int32_t x1 = std::min(bx + block, cells.right);
            const size_t width = static_cast<size_t>(x1 - x0);
            const size_t count = width * static_cast<size_t>(y1 - y0);
            uint64_t sb = 0;
            uint64_t sg = 0;
            uint64_t sr = 0;
            for (int32_t sy = y0; sy < y1; ++sy) {
                const uint32_t* p = src->pixel_ptr(x0, sy);
                for (size_t i = 0; i < width; ++i) {
                    const uint32_t px = p[i];
                    sb += px & 0xFFu;
                    sg += (px >> 8) & 0xFFu;
                    sr += (px >> 16) & 0xFFu;
                }
            }
            const uint32_t avg = (count == square && inv != 0)
                                     ? mosaic_color(sb, sg, sr, inv)
                                     : pixel::pack_bgra(
                                           static_cast<uint8_t>(sr / count),
                                           static_cast<uint8_t>(sg / count),
                                           static_cast<uint8_t>(sb / count),
                                           255);
            const int32_t left = std::max(x0, r.left);
            const size_t span_u = static_cast<size_t>(std::min(x1, r.right) - left);
            for (int32_t dy = std::max(y0, r.top); dy < std::min(y1, r.bottom); ++dy) {
                pixel::fill_solid_span(dst->pixel_ptr(left, dy), span_u, avg);
            }
        }
    }
}

void draw_random_mosaic(const Surface* dst, Rect area, int32_t block_size, uint32_t seed) noexcept {
    const Rect r = rect_intersect(area, dst->clip);
    if (rect_is_empty(r)) return;

    const uint32_t block = static_cast<uint32_t>(std::max(block_size, 2));
    int32_t y = r.top;
    while (y < r.bottom) {
        const uint32_t dy = static_cast<uint32_t>(y - area.top);
        const uint32_t row_idx = dy / block;
        const int32_t rem_h = static_cast<int32_t>(block - (dy % block));
        const int32_t step_h = std::min(rem_h, r.bottom - y);

        int32_t x = r.left;
        uint32_t* first_line = dst->pixel_ptr(r.left, y);
        while (x < r.right) {
            const uint32_t dx = static_cast<uint32_t>(x - area.left);
            const uint32_t col_idx = dx / block;
            const int32_t rem_w = static_cast<int32_t>(block - (dx % block));
            const int32_t step_w = std::min(rem_w, r.right - x);

            uint32_t h = (row_idx * 0x9E3779B9u + col_idx * 0x85EBCA6Bu) * (2u * seed + 1u);
            h ^= h >> 16;
            h *= 0x7FEB352Du;
            h ^= h >> 15;
            h *= 0x846CA68Bu;
            const uint32_t tone = ((h >> 25) + seed * 73u) & 127u;
            const uint32_t px_val = 0xFF000000u | ((64u + tone) * 0x010101u);

            const size_t col_off = static_cast<size_t>(x - r.left);
            pixel::fill_solid_span(first_line + col_off, static_cast<size_t>(step_w), px_val);
            x += step_w;
        }

        const size_t row_pixels = static_cast<size_t>(r.right - r.left);
        for (int32_t dup = 1; dup < step_h; ++dup) {
            uint32_t* dst_line = dst->pixel_ptr(r.left, y + dup);
            std::memcpy(dst_line, first_line, row_pixels * sizeof(uint32_t));
        }
        y += step_h;
    }
}

void draw_alpha_mask(
    const Surface* surf,
    int32_t x,
    int32_t y,
    const uint8_t* alpha_buf,
    int32_t width,
    int32_t height,
    int32_t stride_bytes,
    uint32_t color_rgb,
    uint8_t alpha) noexcept {
    const Rect area = rect_intersect(Rect{x, y, x + width, y + height}, surf->clip);
    if (rect_is_empty(area) || alpha == 0) return;

    const size_t span_w = static_cast<size_t>(area.right - area.left);
    const size_t src_x_off = static_cast<size_t>(area.left - x);
    const size_t stride_u = static_cast<size_t>(stride_bytes);

    for (int32_t row = area.top; row < area.bottom; ++row) {
        const size_t src_y = static_cast<size_t>(row - y);
        const uint8_t* mask_ptr = alpha_buf + src_y * stride_u + src_x_off;
        pixel::blend_mask_span(surf->pixel_ptr(area.left, row), mask_ptr, span_w, color_rgb, alpha);
    }
}

void draw_text_outline(
    const Surface* dst,
    int32_t x,
    int32_t y,
    const uint8_t* mask,
    int32_t width,
    int32_t height,
    int32_t radius,
    uint32_t rgb,
    uint8_t alpha) noexcept {
    const Rect region = rect_intersect(rect_inflate(Rect{x, y, x + width, y + height}, radius), dst->clip);
    if (rect_is_empty(region)) return;
    uint8_t row[1024];
    for (int32_t top = region.top; top < region.bottom; ++top) {
        int32_t left = region.left;
        while (left < region.right) {
            const int32_t right = std::min(region.right, left + 1024);
            const size_t n = static_cast<size_t>(right - left);
            std::memset(row, 0, n);
            const int32_t dy_min = std::max(-radius, top - y - height + 1);
            const int32_t dy_max = std::min(radius, top - y);
            for (int32_t dy = dy_min; dy <= dy_max; ++dy) {
                const uint8_t* src = mask + static_cast<size_t>(top - y - dy) * static_cast<size_t>(width);
                const int32_t half = static_cast<int32_t>(std::sqrt(static_cast<float>(radius * radius - dy * dy + radius / 2)));
                for (int32_t dx = -half; dx <= half; ++dx) {
                    const int32_t from = std::max(left, x + dx);
                    const int32_t to = std::min(right, x + dx + width);
                    if (from >= to) continue;
                    const uint8_t* a = src + static_cast<size_t>(from - x - dx);
                    uint8_t* b = row + static_cast<size_t>(from - left);
                    const size_t len = static_cast<size_t>(to - from);
                    size_t i = 0;
#if SNIP_DRAW_SSE2
                    while (i + 16 <= len) {
                        const __m128i va = _mm_loadu_si128(reinterpret_cast<const __m128i*>(a + i));
                        const __m128i vb = _mm_loadu_si128(reinterpret_cast<const __m128i*>(b + i));
                        _mm_storeu_si128(reinterpret_cast<__m128i*>(b + i), _mm_max_epu8(va, vb));
                        i += 16;
                    }
#endif
                    while (i < len) {
                        b[i] = std::max(b[i], a[i]);
                        ++i;
                    }
                }
            }
            pixel::blend_mask_span(dst->pixel_ptr(left, top), row, n, rgb, alpha);
            left = right;
        }
    }
}

void draw_styled_line(
    const Surface* surf,
    float x0,
    float y0,
    float x1,
    float y1,
    float stroke_width,
    uint32_t color_rgb,
    uint8_t alpha,
    uint8_t style) noexcept {
    if (style == 0) {
        draw_line(surf, x0, y0, x1, y1, stroke_width, color_rgb, alpha);
        return;
    }
    patterned_line(surf, x0, y0, x1, y1, stroke_width, stroke_width, color_rgb, alpha, style);
}

void patterned_line(
    const Surface* surf,
    float x0,
    float y0,
    float x1,
    float y1,
    float w0,
    float w1,
    uint32_t color,
    uint8_t alpha,
    uint8_t style) noexcept {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float length = std::sqrt(dx * dx + dy * dy);
    const float width = std::max(w0, w1);
    const bool dotted = (style == 2);
    const size_t count = static_cast<size_t>(pattern_count(length, width, style));
    if (count == 0) {
        if (dotted) {
            draw_disc(surf, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, width * 0.5f, color, alpha);
        } else {
            draw_line(surf, x0, y0, x1, y1, width, color, alpha);
        }
        return;
    }
    const float step = 1.0f / static_cast<float>(count);
    for (size_t i = 0; i <= count; ++i) {
        const float t = static_cast<float>(i) * step;
        const float pen = w0 + (w1 - w0) * t;
        if (dotted) {
            draw_disc(surf, x0 + dx * t, y0 + dy * t, pen * 0.5f, color, alpha);
        } else {
            const float a = std::max(0.0f, t - step * 0.25f);
            const float b = std::min(1.0f, t + step * 0.25f);
            draw_line(surf, x0 + dx * a, y0 + dy * a, x0 + dx * b, y0 + dy * b, pen, color, alpha);
        }
    }
}

void fill_ellipse(
    const Surface* surf,
    float cx,
    float cy,
    float rx,
    float ry,
    uint32_t color_rgb,
    uint8_t alpha) noexcept {
    if (rx <= 0.5f || ry <= 0.5f || alpha == 0) return;

    const Rect bounds = rect_intersect(
        Rect{
            static_cast<int32_t>(std::floor(cx - rx - 1.5f)),
            static_cast<int32_t>(std::floor(cy - ry - 1.5f)),
            static_cast<int32_t>(std::ceil(cx + rx + 1.5f)),
            static_cast<int32_t>(std::ceil(cy + ry + 1.5f)),
        },
        surf->clip);
    if (rect_is_empty(bounds)) return;

    const size_t span_w = static_cast<size_t>(bounds.right - bounds.left);
    if (span_w > MAX_SCAN_WIDTH) return;

    const float inv_rx2 = 1.0f / (rx * rx);
    const float inv_ry2 = 1.0f / (ry * ry);
    uint8_t mask_row[MAX_SCAN_WIDTH];

    for (int32_t y = bounds.top; y < bounds.bottom; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f) - cy;
        const float dy2_term = dy * dy * inv_ry2;
        const float gy = 2.0f * dy * inv_ry2;

        for (int32_t x = bounds.left; x < bounds.right; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) - cx;
            const float fv = dx * dx * inv_rx2 + dy2_term - 1.0f;
            const float gx = 2.0f * dx * inv_rx2;
            const float grad = std::sqrt(gx * gx + gy * gy);
            const float signed_dist = (grad > 1e-6f) ? (fv / grad) : ((fv < 0.0f) ? -1.0f : 1.0f);
            const float cov = std::clamp(0.5f - signed_dist, 0.0f, 1.0f);
            mask_row[static_cast<size_t>(x - bounds.left)] = static_cast<uint8_t>(cov * 255.0f + 0.5f);
        }
        pixel::blend_mask_span(surf->pixel_ptr(bounds.left, y), mask_row, span_w, color_rgb, alpha);
    }
}

void star_vertices(Rect area, float out_xy[20]) noexcept {
    constexpr float kPi = std::numbers::pi_v<float>;
    const float cx = static_cast<float>(area.left + area.right) * 0.5f;
    const float cy = static_cast<float>(area.top + area.bottom) * 0.5f;
    const float rx = static_cast<float>(rect_width(area)) * 0.5f;
    const float ry = static_cast<float>(rect_height(area)) * 0.5f;
    constexpr float inner_ratio = 0.38196602f;

    for (size_t i = 0; i < 10; ++i) {
        const float angle = -kPi * 0.5f + static_cast<float>(i) * (kPi / 5.0f);
        const float scale = ((i & 1u) == 0) ? 1.0f : inner_ratio;
        out_xy[i * 2] = cx + std::cos(angle) * rx * scale;
        out_xy[i * 2 + 1] = cy + std::sin(angle) * ry * scale;
    }
}

void draw_star(
    const Surface* surf,
    Rect area,
    float stroke_width,
    uint32_t fill_color,
    uint32_t stroke_color,
    uint8_t alpha,
    uint8_t fill_mode) noexcept {
    if (rect_width(area) < 4 || rect_height(area) < 4 || alpha == 0) return;
    float verts[20];
    star_vertices(area, verts);

    if (fill_mode == 1 || fill_mode == 2) {
        const Rect bounds = rect_intersect(
            Rect{area.left - 1, area.top - 1, area.right + 1, area.bottom + 1},
            surf->clip);
        if (!rect_is_empty(bounds)) {
            uint8_t cov_buf[MAX_SCAN_WIDTH];
            const size_t span_w = std::min(static_cast<size_t>(bounds.right - bounds.left), MAX_SCAN_WIDTH);
            constexpr float sub[4] = {0.125f, 0.375f, 0.625f, 0.875f};

            for (int32_t y = bounds.top; y < bounds.bottom; ++y) {
                const float yf = static_cast<float>(y);
                std::memset(cov_buf, 0, span_w);
                for (float sy : sub) star_row(verts, bounds.left, yf + sy, cov_buf, span_w);
                for (size_t i = 0; i < span_w; ++i) {
                    cov_buf[i] = static_cast<uint8_t>((static_cast<uint16_t>(cov_buf[i]) * 255u + 8u) >> 4);
                }
                pixel::blend_mask_span(surf->pixel_ptr(bounds.left, y), cov_buf, span_w, fill_color, alpha);
            }
        }
    }

    if (fill_mode == 0 || fill_mode == 2) {
        float closed[22];
        std::memcpy(closed, verts, sizeof(verts));
        closed[20] = verts[0];
        closed[21] = verts[1];
        draw_polyline(surf, closed, 22, stroke_width, stroke_color, alpha, false);
    }
}

void draw_lens(
    const Surface* dst,
    const Surface* src,
    Rect sample,
    Rect display,
    int32_t border,
    uint32_t color) noexcept {
    if (rect_is_empty(sample) || !rect_equals(rect_intersect(sample, src->clip), sample)) return;
    draw_frame(dst, sample, border, color, 255);
    const Rect clip = rect_intersect(display, dst->clip);
    if (rect_is_empty(clip)) return;
    const int32_t sample_w = rect_width(sample);
    const int32_t sample_h = rect_height(sample);
    const int32_t display_w = rect_width(display);
    const int32_t display_h = rect_height(display);
    const int32_t clip_w = rect_width(clip);
    const int32_t first = (clip.left - display.left) * sample_w;
    for (int32_t y = clip.top; y < clip.bottom; ++y) {
        const int32_t sy = sample.top + ((y - display.top) * sample_h) / display_h;
        const uint32_t* in = src->pixel_ptr(sample.left, sy);
        uint32_t* out = dst->pixel_ptr(clip.left, y);
        size_t x = static_cast<size_t>(first / display_w);
        int32_t phase = first % display_w;
        for (int32_t i = 0; i < clip_w; ++i) {
            out[i] = in[x] | 0xFF000000u;
            phase += sample_w;
            if (phase >= display_w) {
                ++x;
                phase -= display_w;
            }
        }
    }
    draw_frame(dst, display, border, color, 255);
}

} // namespace snip::graphics::draw
