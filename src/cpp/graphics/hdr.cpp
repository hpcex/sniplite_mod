#include "graphics/hdr.hpp"
#include "graphics/deflate.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace snip::graphics::hdr {

namespace {

using Rgb = std::array<float, 3>;

inline float f16_to_f32(uint16_t h) noexcept {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    if (exp == 0) {
        if (mant == 0) return std::bit_cast<float>(sign);
        while ((mant & 0x0400u) == 0) {
            mant <<= 1;
            --exp;
        }
        ++exp;
        mant &= 0x03FFu;
        const uint32_t bits = sign | ((exp + 112u) << 23) | (mant << 13);
        return std::bit_cast<float>(bits);
    }
    if (exp == 31u) {
        const uint32_t bits = sign | 0x7F800000u | (mant << 13);
        return std::bit_cast<float>(bits);
    }
    const uint32_t bits = sign | ((exp + 112u) << 23) | (mant << 13);
    return std::bit_cast<float>(bits);
}

inline uint16_t f32_to_f16(float f) noexcept {
    const uint32_t b = std::bit_cast<uint32_t>(f);
    const uint16_t sign = static_cast<uint16_t>((b >> 16) & 0x8000u);
    const uint32_t exp = (b >> 23) & 0xFFu;
    const uint32_t mant = b & 0x007FFFFFu;
    if (exp == 0xFFu) {
        return static_cast<uint16_t>(sign | 0x7C00u | (mant ? static_cast<uint16_t>((mant >> 13) | 1u) : 0u));
    }
    const int32_t e = static_cast<int32_t>(exp) - 112;
    if (e >= 31) {
        return static_cast<uint16_t>(sign | 0x7C00u);
    }
    if (e <= 0) {
        if (e < -10) return sign;
        const uint32_t m = mant | 0x00800000u;
        const int shift = 14 - e;
        const uint32_t half_bit = uint32_t{1} << (shift - 1);
        const uint32_t mask = (uint32_t{1} << shift) - 1u;
        const uint32_t rem = m & mask;
        uint32_t out = m >> shift;
        if (rem > half_bit || (rem == half_bit && (out & 1u))) ++out;
        return static_cast<uint16_t>(sign | out);
    }
    const uint32_t rem = mant & 0x1FFFu;
    uint32_t out = (static_cast<uint32_t>(e) << 10) | (mant >> 13);
    if (rem > 0x1000u || (rem == 0x1000u && (out & 1u))) ++out;
    return static_cast<uint16_t>(sign | out);
}

struct Pq {
    static constexpr size_t low = 127 - 34;
    static constexpr size_t high = 127 + 7;
    float values[(high - low) * 256 + 1];

    void init() noexcept {
        for (size_t i = 0; i < std::size(values); ++i) {
            const uint32_t bits = static_cast<uint32_t>((low * 256 + i) << 15);
            const float linear = std::bit_cast<float>(bits);
            const double l = std::exp2(std::log2(static_cast<double>(linear) / 125.0) * (2610.0 / 16384.0));
            const double e = (3424.0 / 4096.0 + 2413.0 / 128.0 * l) / (1.0 + 2392.0 / 128.0 * l);
            values[i] = static_cast<float>(65535.0 * std::exp2(std::log2(e) * (2523.0 / 32.0)));
        }
    }

    uint16_t encode(float linear) const noexcept {
        if (!(linear >= 0x1p-34f)) return 0;
        if (linear >= 125.0f) return 65535;
        const uint32_t bits = std::bit_cast<uint32_t>(linear);
        const size_t idx = (bits >> 15) - low * 256;
        const float t = static_cast<float>(bits & 32767u) / 32768.0f;
        const float a = values[idx];
        return static_cast<uint16_t>(a + t * (values[idx + 1] - a) + 0.5f);
    }
};

inline float linearize(float v) noexcept {
    if (v <= 0.04045f) return v / 12.92f;
    return std::exp2(std::log2((v + 0.055f) / 1.055f) * 2.4f);
}

inline Content classify(uint16_t code, uint16_t high, uint16_t negative) noexcept {
    if (code > high && code < 0x7C00u) return Content::highlights;
    if (code > negative && code < 0xFC00u) return Content::wide;
    return Content::ordinary;
}

bool valid_region(const Display* disp, Rect box) noexcept {
    return disp != nullptr && disp->hdr_rgba16f != nullptr &&
           disp->hdr_white > 0.0f && std::isfinite(disp->hdr_white) &&
           !rect_is_empty(box) && disp->hdr_stride_pixels >= disp->pixel_width &&
           box.left >= 0 && box.top >= 0 &&
           box.right <= disp->pixel_width && box.bottom <= disp->pixel_height;
}

Content content(const Display* disp, Rect box, bool stop_on_wide) noexcept {
    const uint16_t* pixels = disp->hdr_rgba16f;
    const uint16_t high = f32_to_f16(disp->hdr_white * 1.005f);
    const uint16_t negative = f32_to_f16(-0.002f * disp->hdr_white);
    const size_t pitch = static_cast<size_t>(disp->hdr_stride_pixels);
    const size_t width = static_cast<size_t>(rect_width(box));
    Content found = Content::ordinary;

    for (int32_t y = box.top; y < box.bottom; ++y) {
        const uint16_t* row = pixels + (static_cast<size_t>(y) * pitch + static_cast<size_t>(box.left)) * 4;
        for (size_t x = 0; x < width; ++x) {
            const uint16_t* p = row + x * 4;
            if (p[0] <= high && p[1] <= high && p[2] <= high) continue;
            for (int c = 0; c < 3; ++c) {
                const Content kind = classify(p[c], high, negative);
                if (kind == Content::highlights) return Content::highlights;
                if (kind == Content::wide) found = Content::wide;
            }
            if (stop_on_wide && found == Content::wide) return Content::wide;
        }
    }
    return found;
}

Rgb compress_gamut(const uint16_t* px) noexcept {
    Rgb rgb{};
    for (int c = 0; c < 3; ++c) {
        rgb[c] = ((px[c] & 0x7FFFu) < 0x7C00u) ? f16_to_f32(px[c]) : 0.0f;
    }
    const float low = std::min({rgb[0], rgb[1], rgb[2]});
    if (low >= 0.0f) return rgb;
    const float luma = rgb[0] * 0.2126f + rgb[1] * 0.7152f + rgb[2] * 0.0722f;
    if (luma <= 0.0f) return {0.0f, 0.0f, 0.0f};
    const float s = luma / (luma - low);
    return {(rgb[0] - low) * s, (rgb[1] - low) * s, (rgb[2] - low) * s};
}

struct Mapping {
    const uint16_t* src = nullptr;
    size_t pitch = 0;
    uint32_t* dst = nullptr;
    size_t stride = 0;
    size_t width = 0;
    size_t height = 0;
    float white = 1.0f;
    bool shoulder = false;
    bool fill = false;
    uint8_t codes[4097]{};
    std::atomic<size_t> next{0};

    void rows(size_t start, size_t end) const noexcept {
        constexpr float knee = 0.75f;
        const float w = white;
        const uint16_t threshold = shoulder ? f32_to_f16(knee * w) : 0x7FFFu;
        static const std::array<uint16_t, 256> kSdrLut1 = sdr_codes(1.0f);

        for (size_t y = start; y < end; ++y) {
            const uint16_t* row = src ? (src + y * pitch * 4) : nullptr;
            uint32_t* out = dst + y * stride;
            for (size_t x = 0; x < width; ++x) {
                uint16_t sample[4];
                const uint16_t* px = nullptr;
                if (row) {
                    px = row + x * 4;
                } else {
                    const uint32_t code = out[x];
                    if ((code & 0xFFu) <= 224u && ((code >> 8) & 0xFFu) <= 224u && ((code >> 16) & 0xFFu) <= 224u) {
                        continue;
                    }
                    sample[0] = kSdrLut1[(code >> 16) & 255u];
                    sample[1] = kSdrLut1[(code >> 8) & 255u];
                    sample[2] = kSdrLut1[code & 255u];
                    sample[3] = 0x3C00u;
                    px = sample;
                }

                const uint16_t max_code = std::max({px[0], px[1], px[2]});
                if (!fill && max_code <= threshold) continue;

                Rgb rgb{};
                float peak = 0.0f;
                if (max_code >= 0x7C00u) {
                    rgb = compress_gamut(px);
                    peak = std::max({rgb[0], rgb[1], rgb[2]});
                } else {
                    const uint32_t b0 = (static_cast<uint32_t>(px[0]) << 13) + 0x38000000u;
                    const uint32_t b1 = (static_cast<uint32_t>(px[1]) << 13) + 0x38000000u;
                    const uint32_t b2 = (static_cast<uint32_t>(px[2]) << 13) + 0x38000000u;
                    rgb = {std::bit_cast<float>(b0), std::bit_cast<float>(b1), std::bit_cast<float>(b2)};
                    peak = std::bit_cast<float>(std::max({b0, b1, b2}));
                }

                float gain = 0.0f;
                if (shoulder && peak > knee * w) {
                    const float d = peak + (1.0f - 2.0f * knee) * w;
                    gain = (d - (1.0f - knee) * (1.0f - knee) * w) / (d * peak);
                } else {
                    gain = 1.0f / std::max(peak, w);
                }

                const float scale = gain * 4096.0f;
                uint32_t bgra = 0xFF000000u;
                for (int c = 0; c < 3; ++c) {
                    const int32_t idx = std::clamp(static_cast<int32_t>(rgb[c] * scale + 0.5f), 0, 4096);
                    bgra |= static_cast<uint32_t>(codes[idx]) << (16 - c * 8);
                }
                out[x] = bgra;
            }
        }
    }

    void drain() noexcept {
        while (true) {
            const size_t y = next.fetch_add(16, std::memory_order_relaxed);
            if (y >= height) return;
            rows(y, std::min(y + 16, height));
        }
    }

#ifdef _WIN32
    static void CALLBACK tp_worker(PTP_CALLBACK_INSTANCE, PVOID ctx, PTP_WORK) noexcept {
        static_cast<Mapping*>(ctx)->drain();
    }
#endif

    void run() noexcept {
        const size_t helpers = std::min({width * height / (512 * 1024), height / 16, size_t{7}});
#ifdef _WIN32
        if (helpers != 0) {
            const DWORD cpus = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
            const size_t n = std::min<size_t>(helpers, cpus > 1 ? static_cast<size_t>(cpus - 1) : 0);
            if (n != 0) {
                PTP_WORK work = CreateThreadpoolWork(tp_worker, this, nullptr);
                if (work != nullptr) {
                    for (size_t i = 0; i < n; ++i) SubmitThreadpoolWork(work);
                    drain();
                    WaitForThreadpoolWorkCallbacks(work, TRUE);
                    CloseThreadpoolWork(work);
                    return;
                }
            }
        }
#endif
        rows(0, height);
    }
};

Rgb composite_rgb(Rgb bg, uint32_t px, float white) noexcept {
    const uint32_t alpha = px >> 24;
    if (alpha == 0) return bg;
    const float a = static_cast<float>(alpha);
    Rgb rgb{};
    for (int c = 0; c < 3; ++c) {
        const float channel = static_cast<float>((px >> (16 - c * 8)) & 255u);
        rgb[c] = linearize(std::min(1.0f, channel / a));
    }
    const float w_scale = white * (a / 255.0f);
    const Rgb fg = {rgb[0] * w_scale, rgb[1] * w_scale, rgb[2] * w_scale};
    if (alpha == 255u) return fg;
    const float inv = 1.0f - a / 255.0f;
    return {bg[0] * inv + fg[0], bg[1] * inv + fg[1], bg[2] * inv + fg[2]};
}

inline Rgb convert_bt2020(Rgb rgb) noexcept {
    return {
        rgb[0] * 0.6274039f + rgb[1] * 0.3292830f + rgb[2] * 0.0433131f,
        rgb[0] * 0.0690973f + rgb[1] * 0.9195404f + rgb[2] * 0.0113623f,
        rgb[0] * 0.0163914f + rgb[1] * 0.0880133f + rgb[2] * 0.8955953f,
    };
}

uint32_t crc32_ieee(const uint8_t* data, size_t len) noexcept {
    static const auto table = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return ~crc;
}

inline void append_bytes(std::vector<uint8_t>& out, const void* p, size_t n) {
    const uint8_t* bytes = static_cast<const uint8_t*>(p);
    out.insert(out.end(), bytes, bytes + n);
}

inline void append_u32_be(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

inline void write_u32_be(uint8_t* p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[3] = static_cast<uint8_t>(v & 0xFFu);
}

bool finish_chunk(std::vector<uint8_t>& out, size_t offset) {
    const size_t total = out.size() - offset;
    if (total < 8 || total - 8 > 0x7FFFFFFFu) return false;
    write_u32_be(out.data() + offset, static_cast<uint32_t>(total - 8));
    const uint32_t crc = crc32_ieee(out.data() + offset + 4, total - 4);
    append_u32_be(out, crc);
    return true;
}

inline Rgb sample_rgb(
    const uint16_t* pixels,
    const uint16_t* src,
    size_t pitch,
    Rect rect,
    Rect full,
    Rotation rotation,
    std::span<const uint32_t> overlay,
    float white,
    size_t x,
    size_t y) noexcept {
    Rgb rgb{};
    if (rotation.radians == 0.0f) {
        for (int c = 0; c < 3; ++c) {
            rgb[c] = f16_to_f32(src[x * 4 + c]);
        }
    } else {
        const auto p = rotation.sample(rect, full, static_cast<int32_t>(x), static_cast<int32_t>(y));
        const auto idx = p.indices(pitch);
        for (int c = 0; c < 3; ++c) {
            std::array<float, 4> v{};
            for (int k = 0; k < 4; ++k) {
                v[k] = f16_to_f32(pixels[idx[k] * 4 + c]);
            }
            rgb[c] = p.interpolate(v);
        }
    }
    if (!overlay.empty()) {
        rgb = composite_rgb(rgb, overlay[y * static_cast<size_t>(rect_width(rect)) + x], white);
    }
    return rgb;
}

bool valid_source(const Display* disp, Rect rect, Rotation rotation) noexcept {
    if (!disp) return false;
    const Rect full{0, 0, disp->pixel_width, disp->pixel_height};
    if (rect_is_empty(rect) || disp->hdr_stride_pixels < disp->pixel_width) return false;
    if (rotation.radians == 0.0f) return rect_equals(rect_intersect(rect, full), rect);
    return !rect_is_empty(rotation.bounds(rect, full));
}

} // namespace

std::array<uint16_t, 256> sdr_codes(float white) noexcept {
    std::array<uint16_t, 256> table{};
    for (size_t i = 0; i < 256; ++i) {
        const float value = linearize(static_cast<float>(i) / 255.0f);
        table[i] = f32_to_f16(value * white);
    }
    return table;
}

Content Crop::inspect(const Display* disp, Rect box, Rect tile, bool for_pin) const noexcept {
    if (!valid_region(disp, box)) return Content::ordinary;
    const double c = static_cast<double>(rotation.c);
    const double s = static_cast<double>(rotation.s);
    if (c == 0.0 || s == 0.0) return content(disp, box, for_pin);

    const double half_w = static_cast<double>(rect_width(rect)) * 0.5;
    const double half_h = static_cast<double>(rect_height(rect)) * 0.5;
    const double cx = static_cast<double>(rect.left - tile.left) + half_w - 0.5;
    const double cy = static_cast<double>(rect.top - tile.top) + half_h - 0.5;
    const double dx = half_w / std::fabs(c);
    const double dy = half_h / std::fabs(s);
    Content found = Content::ordinary;

    Rect row = box;
    while (row.top < box.bottom) {
        const double y = static_cast<double>(row.top) - cy;
        const double a = cx - y * (s / c);
        const double b = cx + y * (c / s);
        const double left = std::max(static_cast<double>(box.left), std::ceil(std::max(a - dx, b - dy)));
        const double right = std::min(static_cast<double>(box.right), std::floor(std::min(a + dx, b + dy)) + 1.0);
        if (left < right) {
            row.left = static_cast<int32_t>(left);
            row.right = static_cast<int32_t>(right);
            row.bottom = row.top + 1;
            const Content kind = content(disp, row, for_pin);
            if (kind == Content::highlights || (for_pin && kind == Content::wide)) return kind;
            if (kind == Content::wide) found = kind;
        }
        ++row.top;
    }
    return found;
}

Content range(const Display* disp, Rect box) noexcept {
    return valid_region(disp, box) ? content(disp, box, false) : Content::ordinary;
}

bool extended(const Display* disp, Rect box, bool include_wide) noexcept {
    if (!valid_region(disp, box)) return false;
    const Content kind = content(disp, box, include_wide);
    return kind == Content::highlights || (include_wide && kind == Content::wide);
}

void map_sdr(const Display* disp, Rect box, uint32_t* dst, size_t stride, bool fill) noexcept {
    map_tile(disp, box, dst, stride, fill, range(disp, box));
}

void map_tile(const Display* disp, Rect box, uint32_t* dst, size_t stride, bool fill, Content kind) noexcept {
    if (!disp || (!fill && kind == Content::ordinary) || rect_is_empty(box) || stride < static_cast<size_t>(rect_width(box))) {
        return;
    }
    const bool linear = disp->hdr_rgba16f != nullptr;
    if (linear && !valid_region(disp, box)) return;
    if (!linear && (fill || kind != Content::highlights)) return;

    const size_t pitch = linear ? static_cast<size_t>(disp->hdr_stride_pixels) : 0;
    Mapping job{};
    job.src = linear ? (disp->hdr_rgba16f + (static_cast<size_t>(box.top) * pitch + static_cast<size_t>(box.left)) * 4) : nullptr;
    job.pitch = pitch;
    job.dst = dst;
    job.stride = stride;
    job.width = static_cast<size_t>(rect_width(box));
    job.height = static_cast<size_t>(rect_height(box));
    job.white = linear ? disp->hdr_white : 1.0f;
    job.shoulder = (kind == Content::highlights);
    job.fill = fill;

    size_t start = 0;
    for (size_t i = 0; i < 255; ++i) {
        const float edge = linearize((static_cast<float>(i) + 0.5f) / 255.0f);
        const size_t end = static_cast<size_t>(std::ceil(edge * 4096.0f));
        if (end > start) {
            std::memset(job.codes + start, static_cast<int>(i), end - start);
            start = end;
        }
    }
    if (start < std::size(job.codes)) {
        std::memset(job.codes + start, 255, std::size(job.codes) - start);
    }
    job.run();
}

bool render_pin(
    uint16_t* dst,
    const Display* disp,
    Rect rect,
    Rotation rotation,
    std::span<const uint32_t> overlay) noexcept {
    if (!disp || !disp->hdr_rgba16f) return false;
    const uint16_t* pixels = disp->hdr_rgba16f;
    const Rect full{0, 0, disp->pixel_width, disp->pixel_height};
    if (!valid_source(disp, rect, rotation)) return false;

    const size_t width = static_cast<size_t>(rect_width(rect));
    const size_t height = static_cast<size_t>(rect_height(rect));
    if (!overlay.empty() && overlay.size() != width * height) return false;

    const size_t pitch = static_cast<size_t>(disp->hdr_stride_pixels);
    const size_t first = (rotation.radians == 0.0f)
                             ? (static_cast<size_t>(rect.top) * pitch + static_cast<size_t>(rect.left))
                             : 0;
    const bool native = disp->hdr_white > 0.0f;
    const float white = native ? disp->hdr_white : reference_white;
    const float scale = native ? 1.0f : (1.0f / reference_white);
    const uint16_t one_f16 = f32_to_f16(1.0f);

    for (size_t y = 0; y < height; ++y) {
        const uint16_t* src = (rotation.radians == 0.0f) ? (pixels + (first + y * pitch) * 4) : pixels;
        if (native && rotation.radians == 0.0f) {
            std::memcpy(dst + y * width * 4, src, width * 4 * sizeof(uint16_t));
            if (overlay.empty()) continue;
            const uint32_t* marks = overlay.data() + y * width;
            for (size_t x = 0; x < width; ++x) {
                const uint32_t px = marks[x];
                if ((px >> 24) == 0) continue;
                uint16_t* p = dst + (y * width + x) * 4;
                const Rgb bg = {f16_to_f32(p[0]), f16_to_f32(p[1]), f16_to_f32(p[2])};
                const Rgb rgb = composite_rgb(bg, px, white);
                for (int c = 0; c < 3; ++c) p[c] = f32_to_f16(rgb[c]);
                p[3] = one_f16;
            }
            continue;
        }
        for (size_t x = 0; x < width; ++x) {
            const Rgb rgb = sample_rgb(pixels, src, pitch, rect, full, rotation, overlay, white, x, y);
            uint16_t* p = dst + (y * width + x) * 4;
            for (int c = 0; c < 3; ++c) p[c] = f32_to_f16(rgb[c] * scale);
            p[3] = one_f16;
        }
    }
    return true;
}

std::vector<uint8_t> encode(
    const Display* disp,
    Rect rect,
    Rotation rotation,
    std::span<const uint32_t> overlay) {
    if (!disp || !disp->hdr_rgba16f) return {};
    if (!valid_source(disp, rect, rotation)) return {};
    const size_t width = static_cast<size_t>(rect_width(rect));
    const size_t height = static_cast<size_t>(rect_height(rect));
    if (!overlay.empty() && overlay.size() != width * height) return {};

    const uint16_t* pixels = disp->hdr_rgba16f;
    std::vector<uint8_t> out;
    out.reserve(width * height * 2 + 128);

    constexpr uint8_t kSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    constexpr uint8_t kIhdrHead[8] = {0, 0, 0, 0, 'I', 'H', 'D', 'R'};
    constexpr uint8_t kIhdrTail[5] = {16, 2, 0, 0, 0};
    constexpr uint8_t kCicp[12] = {0, 0, 0, 0, 'c', 'I', 'C', 'P', 0x09, 0x10, 0x00, 0x01};
    constexpr uint8_t kIdatHead[8] = {0, 0, 0, 0, 'I', 'D', 'A', 'T'};
    constexpr uint8_t kIend[12] = {0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82};

    append_bytes(out, kSig, sizeof(kSig));
    append_bytes(out, kIhdrHead, sizeof(kIhdrHead));
    append_u32_be(out, static_cast<uint32_t>(width));
    append_u32_be(out, static_cast<uint32_t>(height));
    append_bytes(out, kIhdrTail, sizeof(kIhdrTail));
    if (!finish_chunk(out, 8)) return {};

    const size_t cicp = out.size();
    append_bytes(out, kCicp, sizeof(kCicp));
    if (!finish_chunk(out, cicp)) return {};

    const size_t idat = out.size();
    append_bytes(out, kIdatHead, sizeof(kIdatHead));

    auto table = std::make_unique<Pq>();
    table->init();
    std::vector<uint8_t> row(width * 6 + 1);
    auto compressor = std::make_unique<deflate::Deflate>();
    compressor->init(&out);

    const size_t pitch = static_cast<size_t>(disp->hdr_stride_pixels);
    const size_t first = (rotation.radians == 0.0f)
                             ? (static_cast<size_t>(rect.top) * pitch + static_cast<size_t>(rect.left))
                             : 0;
    const Rect full{0, 0, disp->pixel_width, disp->pixel_height};
    const float white = (disp->hdr_white > 0.0f) ? disp->hdr_white : reference_white;

    row[0] = 1; // PNG Sub filter
    for (size_t y = 0; y < height; ++y) {
        const uint16_t* src = (rotation.radians == 0.0f) ? (pixels + (first + y * pitch) * 4) : pixels;
        uint8_t previous[6] = {};
        for (size_t x = 0; x < width; ++x) {
            const Rgb rgb = sample_rgb(pixels, src, pitch, rect, full, rotation, overlay, white, x, y);
            const Rgb wide = convert_bt2020(rgb);
            uint8_t sample[6];
            for (int c = 0; c < 3; ++c) {
                const uint16_t code = table->encode(wide[c]);
                sample[2 * c + 0] = static_cast<uint8_t>(code >> 8);
                sample[2 * c + 1] = static_cast<uint8_t>(code & 0xFFu);
            }
            for (int c = 0; c < 6; ++c) {
                row[1 + x * 6 + c] = static_cast<uint8_t>(sample[c] - previous[c]);
            }
            std::memcpy(previous, sample, sizeof(previous));
        }
        compressor->write(row);
    }
    compressor->finish();
    if (!finish_chunk(out, idat)) return {};
    append_bytes(out, kIend, sizeof(kIend));
    return out;
}

void decode_pq(uint16_t* pixels, size_t count) noexcept {
    float table[4097];
    table[0] = 0.0f;
    for (size_t i = 1; i < std::size(table); ++i) {
        const double code = static_cast<double>(i) * 16.0 / 65535.0;
        const double p = std::exp2(std::log2(code) * (32.0 / 2523.0));
        const double l = (p - 3424.0 / 4096.0) / (2413.0 / 128.0 - 2392.0 / 128.0 * p);
        table[i] = static_cast<float>(125.0 * std::exp2(std::log2(l) * (16384.0 / 2610.0)));
    }
    const uint16_t one_f16 = f32_to_f16(1.0f);
    size_t n = count;
    while (n != 0) {
        --n;
        Rgb wide{};
        for (int c = 0; c < 3; ++c) {
            const uint16_t code = pixels[3 * n + c];
            const size_t k = code >> 4;
            const float frac = static_cast<float>(code & 15u) / 16.0f;
            wide[c] = table[k] + frac * (table[k + 1] - table[k]);
        }
        const Rgb rgb = {
            wide[0] * 1.6604910f + wide[1] * -0.5876411f + wide[2] * -0.0728499f,
            wide[0] * -0.1245505f + wide[1] * 1.1328999f + wide[2] * -0.0083494f,
            wide[0] * -0.0181508f + wide[1] * -0.1005789f + wide[2] * 1.1187297f,
        };
        for (int c = 0; c < 3; ++c) {
            pixels[n * 4 + c] = f32_to_f16(rgb[c]);
        }
        pixels[n * 4 + 3] = one_f16;
    }
}

} // namespace snip::graphics::hdr
