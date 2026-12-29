#include "record/gif.hpp"

#include "record/delta.hpp"
#include "record/timeline.hpp"

#include <algorithm>
#include <array>

namespace snip::record {

namespace {

constexpr uint16_t kClearCode     = 256;
constexpr uint16_t kEoiCode       = 257;
constexpr uint16_t kFirstFreeCode = 258;
constexpr uint16_t kMaxCode       = 4095;
constexpr size_t   kHashSize      = 8192;

inline void emit_code(std::vector<uint8_t>& out,
                      uint32_t& bit_buf,
                      uint8_t& bit_cnt,
                      uint8_t sub_block[255],
                      size_t& sub_len,
                      uint16_t code,
                      uint8_t bits) {
    bit_buf |= static_cast<uint32_t>(code) << bit_cnt;
    bit_cnt = static_cast<uint8_t>(bit_cnt + bits);
    while (bit_cnt >= 8) {
        sub_block[sub_len++] = static_cast<uint8_t>(bit_buf & 0xFFu);
        bit_buf >>= 8;
        bit_cnt = static_cast<uint8_t>(bit_cnt - 8);
        if (sub_len == 255) {
            out.push_back(255);
            out.insert(out.end(), sub_block, sub_block + 255);
            sub_len = 0;
        }
    }
}

} // namespace

void GifEncoder::write_u16(uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void GifEncoder::append_bytes(const uint8_t* data, size_t len) {
    out.insert(out.end(), data, data + len);
}

uint8_t GifEncoder::quantize_bgra(uint32_t px) noexcept {
    const uint32_t b = px & 0xFFu;
    const uint32_t g = (px >> 8) & 0xFFu;
    const uint32_t r = (px >> 16) & 0xFFu;
    const uint32_t max_c = std::max(r, std::max(g, b));
    const uint32_t min_c = std::min(r, std::min(g, b));
    if (max_c - min_c <= 10u) {
        const uint32_t lum = (r * 77u + g * 150u + b * 29u) >> 8;
        return static_cast<uint8_t>(216u + ((lum * 31u + 128u) >> 8));
    }
    const uint32_t rq = (r * 5u + 128u) >> 8;
    const uint32_t gq = (g * 5u + 128u) >> 8;
    const uint32_t bq = (b * 5u + 128u) >> 8;
    return static_cast<uint8_t>(rq * 36u + gq * 6u + bq);
}

std::optional<GifEncoder> GifEncoder::init(uint16_t width, uint16_t height, uint16_t fps) noexcept {
    if (width == 0 || height == 0) return std::nullopt;
    try {
        GifEncoder enc{};
        enc.width = width;
        enc.height = height;
        enc.delay_cs = std::max<uint16_t>(2u, static_cast<uint16_t>(100u / std::max<uint16_t>(fps, 1u)));
        enc.out.reserve(1024);

        // Header + Logical Screen Descriptor (Global Color Table = 256 entries -> 0xF7).
        static constexpr uint8_t kHeader[6] = { 'G', 'I', 'F', '8', '9', 'a' };
        enc.append_bytes(kHeader, sizeof(kHeader));
        enc.write_u16(width);
        enc.write_u16(height);
        static constexpr uint8_t kLsd[3] = { 0xF7, 0x00, 0x00 };
        enc.append_bytes(kLsd, sizeof(kLsd));

        // 256-entry Global Color Table: 0..215 = 6x6x6 RGB cube, 216..247 = 32 grays, 248..255 = black.
        for (uint32_t r = 0; r < 6; ++r) {
            for (uint32_t g = 0; g < 6; ++g) {
                for (uint32_t b = 0; b < 6; ++b) {
                    const uint8_t rgb[3] = {
                        static_cast<uint8_t>(r * 51u),
                        static_cast<uint8_t>(g * 51u),
                        static_cast<uint8_t>(b * 51u),
                    };
                    enc.append_bytes(rgb, 3);
                }
            }
        }
        for (uint32_t i = 0; i < 32; ++i) {
            const uint8_t v = static_cast<uint8_t>((i * 255u + 15u) / 31u);
            const uint8_t gray[3] = { v, v, v };
            enc.append_bytes(gray, 3);
        }
        for (uint32_t i = 0; i < 8; ++i) {
            static constexpr uint8_t kBlack[3] = { 0, 0, 0 };
            enc.append_bytes(kBlack, 3);
        }

        // NETSCAPE2.0 infinite loop application extension.
        static constexpr uint8_t kNetscape[19] = {
            0x21, 0xFF, 0x0B,
            'N',  'E',  'T',  'S', 'C', 'A', 'P', 'E', '2', '.', '0',
            0x03, 0x01, 0x00, 0x00,
            0x00,
        };
        enc.append_bytes(kNetscape, sizeof(kNetscape));
        return enc;
    } catch (...) {
        return std::nullopt;
    }
}

void GifEncoder::deinit() noexcept {
    out.clear();
    out.shrink_to_fit();
}

bool GifEncoder::hold_until(double end_ms) noexcept {
    if (delay_offset == 0 || finished) return false;
    try {
        while (true) {
            const uint16_t chunk = snip_gif_delay(&written_cs, end_ms, false);
            const uint16_t ticks = (chunk != 0) ? chunk : snip_gif_delay(&written_cs, end_ms, true);
            if (ticks == 0) return false;
            out[delay_offset]     = static_cast<uint8_t>(ticks & 0xFFu);
            out[delay_offset + 1] = static_cast<uint8_t>((ticks >> 8) & 0xFFu);
            if (chunk == 0) return true;
            static constexpr uint8_t kGceHead[4] = { 0x21, 0xF9, 4, 5 };
            append_bytes(kGceHead, sizeof(kGceHead));
            delay_offset = out.size();
            static constexpr uint8_t kTile[21] = {
                0,    0, 0, 0,
                0x2C, 0, 0, 0,
                0,    1, 0, 1,
                0,    0, 8, 4,
                0,    1, 4, 4,
                0,
            };
            append_bytes(kTile, sizeof(kTile));
        }
    } catch (...) {
        return false;
    }
}

bool GifEncoder::add_frame(const uint32_t* bgra, size_t stride_pixels) noexcept {
    return add_delta(bgra, stride_pixels, nullptr, 0);
}

bool GifEncoder::add_delta(const uint32_t* bgra,
                           size_t stride_pixels,
                           const uint32_t* previous,
                           size_t previous_stride) noexcept {
    if (finished) return true;
    if (!bgra) return false;
    try {
        Rect area{ 0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height) };
        if (previous && frame_count > 0) {
            auto diff = bounds(previous, previous_stride, bgra, stride_pixels, width, height);
            area = diff.value_or(Rect{ 0, 0, 1, 1 });
        }

        // Graphic Control Extension (delay in centiseconds).
        static constexpr uint8_t kGce[4] = { 0x21, 0xF9, 0x04, 0x04 };
        append_bytes(kGce, sizeof(kGce));
        delay_offset = out.size();
        write_u16(delay_cs);
        static constexpr uint8_t kGceTail[2] = { 0x00, 0x00 };
        append_bytes(kGceTail, sizeof(kGceTail));

        out.push_back(0x2C);
        write_u16(static_cast<uint16_t>(area.left));
        write_u16(static_cast<uint16_t>(area.top));
        write_u16(static_cast<uint16_t>(rect_width(area)));
        write_u16(static_cast<uint16_t>(rect_height(area)));
        out.push_back(0x00);

        // LZW Minimum Code Size = 8.
        out.push_back(0x08);

        std::array<uint32_t, kHashSize> hash_keys;
        hash_keys.fill(0xFFFFFFFFu);
        std::array<uint16_t, kHashSize> hash_vals{};
        uint16_t next_code = kFirstFreeCode;
        uint8_t code_bits = 9;

        uint32_t bit_buf = 0;
        uint8_t bit_cnt = 0;
        uint8_t sub_block[255];
        size_t sub_len = 0;

        emit_code(out, bit_buf, bit_cnt, sub_block, sub_len, kClearCode, code_bits);

        const size_t w_u = static_cast<size_t>(rect_width(area));
        const size_t h_u = static_cast<size_t>(rect_height(area));
        const uint32_t* first = bgra + static_cast<size_t>(area.top) * stride_pixels + static_cast<size_t>(area.left);
        uint16_t prefix = quantize_bgra(first[0]);

        for (size_t y = 0; y < h_u; ++y) {
            const uint32_t* row = first + y * stride_pixels;
            for (size_t x = (y == 0 ? 1 : 0); x < w_u; ++x) {
                const uint8_t k = quantize_bgra(row[x]);
                const uint32_t key = (static_cast<uint32_t>(prefix) << 8) | static_cast<uint32_t>(k);
                size_t slot = (static_cast<uint32_t>(key * 2654435761u) >> 19) & (kHashSize - 1);
                std::optional<uint16_t> found;

                while (hash_keys[slot] != 0xFFFFFFFFu) {
                    if (hash_keys[slot] == key) {
                        found = hash_vals[slot];
                        break;
                    }
                    slot = (slot + 1) & (kHashSize - 1);
                }

                if (found) {
                    prefix = *found;
                } else {
                    emit_code(out, bit_buf, bit_cnt, sub_block, sub_len, prefix, code_bits);
                    if (next_code <= kMaxCode) {
                        hash_keys[slot] = key;
                        hash_vals[slot] = next_code;
                        ++next_code;
                        if (next_code > static_cast<uint16_t>(1u << code_bits) && code_bits < 12) {
                            ++code_bits;
                        }
                    } else {
                        emit_code(out, bit_buf, bit_cnt, sub_block, sub_len, kClearCode, code_bits);
                        hash_keys.fill(0xFFFFFFFFu);
                        next_code = kFirstFreeCode;
                        code_bits = 9;
                    }
                    prefix = k;
                }
            }
        }

        emit_code(out, bit_buf, bit_cnt, sub_block, sub_len, prefix, code_bits);
        emit_code(out, bit_buf, bit_cnt, sub_block, sub_len, kEoiCode, code_bits);

        if (bit_cnt > 0) {
            sub_block[sub_len++] = static_cast<uint8_t>(bit_buf & 0xFFu);
        }
        if (sub_len > 0) {
            out.push_back(static_cast<uint8_t>(sub_len));
            append_bytes(sub_block, sub_len);
        }
        out.push_back(0x00); // Block Terminator
        ++frame_count;
        return true;
    } catch (...) {
        return false;
    }
}

std::optional<std::span<const uint8_t>> GifEncoder::finish() noexcept {
    try {
        if (!finished) {
            out.push_back(0x3B);
            finished = true;
        }
        return std::span<const uint8_t>(out.data(), out.size());
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace snip::record
