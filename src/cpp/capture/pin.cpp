//
// pin.cpp
//
// Pixel-exact image transforms and wheel zoom shared by floating pin windows.
//

#include "capture/pin.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(_M_X64) || defined(_M_IX86) || defined(__SSE2__)
#include <emmintrin.h>
#define SNIP_PIN_SSE2 1
#else
#define SNIP_PIN_SSE2 0
#endif

namespace snip::capture::pin {

namespace {

// Transpose 4x4 blocks in registers. Tile the larger surface to keep both
// read and write streams local, then handle any final rows and columns.
void rotate(uint32_t* dst, const uint32_t* src, size_t w, size_t h, bool clockwise) noexcept {
    for (size_t top = 0; top < h; top += 32) {
        for (size_t left = 0; left < w; left += 32) {
            const size_t bottom = std::min(top + 32, h);
            const size_t right = std::min(left + 32, w);
            size_t y = top;
            while (y + 4 <= bottom) {
                size_t x = left;
                while (x + 4 <= right) {
#if SNIP_PIN_SSE2
                    const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + y * w + x));
                    const __m128i b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + (y + 1) * w + x));
                    const __m128i c = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + (y + 2) * w + x));
                    const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + (y + 3) * w + x));

                    const __m128i ab = _mm_unpacklo_epi32(a, b);
                    const __m128i cd = _mm_unpacklo_epi32(c, d);
                    const __m128i ef = _mm_unpackhi_epi32(a, b);
                    const __m128i gh = _mm_unpackhi_epi32(c, d);

                    const __m128i t0 = _mm_unpacklo_epi64(ab, cd);
                    const __m128i t1 = _mm_unpackhi_epi64(ab, cd);
                    const __m128i t2 = _mm_unpacklo_epi64(ef, gh);
                    const __m128i t3 = _mm_unpackhi_epi64(ef, gh);

                    if (clockwise) {
                        uint32_t* out = dst + x * h + (h - 4 - y);
                        _mm_storeu_si128(reinterpret_cast<__m128i*>(out), _mm_shuffle_epi32(t0, _MM_SHUFFLE(0, 1, 2, 3)));
                        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + h), _mm_shuffle_epi32(t1, _MM_SHUFFLE(0, 1, 2, 3)));
                        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + h * 2), _mm_shuffle_epi32(t2, _MM_SHUFFLE(0, 1, 2, 3)));
                        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + h * 3), _mm_shuffle_epi32(t3, _MM_SHUFFLE(0, 1, 2, 3)));
                    } else {
                        uint32_t* out = dst + (w - 4 - x) * h + y;
                        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + h * 3), t0);
                        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + h * 2), t1);
                        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + h), t2);
                        _mm_storeu_si128(reinterpret_cast<__m128i*>(out), t3);
                    }
#else
                    for (size_t yy = y; yy < y + 4; ++yy) {
                        for (size_t xx = x; xx < x + 4; ++xx) {
                            const size_t i = clockwise ? (xx * h + (h - 1 - yy)) : ((w - 1 - xx) * h + yy);
                            dst[i] = src[yy * w + xx];
                        }
                    }
#endif
                    x += 4;
                }
                for (size_t xx = x; xx < right; ++xx) {
                    for (size_t yy = y; yy < y + 4; ++yy) {
                        const size_t i = clockwise ? (xx * h + (h - 1 - yy)) : ((w - 1 - xx) * h + yy);
                        dst[i] = src[yy * w + xx];
                    }
                }
                y += 4;
            }
            for (size_t yy = y; yy < bottom; ++yy) {
                for (size_t xx = left; xx < right; ++xx) {
                    const size_t i = clockwise ? (xx * h + (h - 1 - yy)) : ((w - 1 - xx) * h + yy);
                    dst[i] = src[yy * w + xx];
                }
            }
        }
    }
}

} // namespace

void transform(uint32_t* dst, const uint32_t* src, size_t width, size_t height, Transform op) noexcept {
    switch (op) {
        case Transform::vertical: {
            for (size_t y = 0; y < height; ++y) {
                const uint32_t* from = src + (height - 1 - y) * width;
                std::memcpy(dst + y * width, from, width * sizeof(uint32_t));
            }
            break;
        }
        case Transform::horizontal: {
            for (size_t y = 0; y < height; ++y) {
                const uint32_t* row = src + y * width;
                uint32_t* output = dst + y * width;
                size_t x = 0;
#if SNIP_PIN_SSE2
                while (x + 4 <= width) {
                    const __m128i key = _mm_loadu_si128(reinterpret_cast<const __m128i*>(row + (width - 4 - x)));
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(output + x), _mm_shuffle_epi32(key, _MM_SHUFFLE(0, 1, 2, 3)));
                    x += 4;
                }
#endif
                for (size_t i = x; i < width; ++i) {
                    output[i] = row[width - 1 - i];
                }
            }
            break;
        }
        case Transform::clockwise:
        case Transform::counterclockwise:
            rotate(dst, src, width, height, op == Transform::clockwise);
            break;
    }
}

float zoom(float current, int32_t steps, int32_t longest, float initial_fit) noexcept {
    float z = current;
    if (steps != 0) {
        const float factor = steps > 0 ? 1.1f : (1.0f / 1.1f);
        const int32_t clamped = std::clamp(steps, -40, 40);
        const int32_t count = clamped < 0 ? -clamped : clamped;
        for (int32_t i = 0; i < count; ++i) {
            z *= factor;
        }
        if ((current < 1.0f && z > 1.0f) || (current > 1.0f && z < 1.0f) || std::fabs(z - 1.0f) < 0.02f) {
            z = 1.0f;
        }
    }
    const float minimum = std::min(0.05f, initial_fit);
    const float limit = std::min(16.0f, 16000.0f / static_cast<float>(std::max<int32_t>(1, longest)));
    return std::min(limit, std::max(minimum, z));
}

} // namespace snip::capture::pin
