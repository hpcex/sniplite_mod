#include "graphics/inflate.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <optional>

namespace snip::graphics::inflate {

namespace {

inline uint16_t bit_reverse16(uint16_t x) noexcept {
    x = static_cast<uint16_t>(((x & 0x5555u) << 1) | ((x & 0xAAAAu) >> 1));
    x = static_cast<uint16_t>(((x & 0x3333u) << 2) | ((x & 0xCCCCu) >> 2));
    x = static_cast<uint16_t>(((x & 0x0F0Fu) << 4) | ((x & 0xF0F0u) >> 4));
    return static_cast<uint16_t>((x << 8) | (x >> 8));
}

inline uint16_t read_u16_le(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

struct Bits {
    const uint8_t* bytes = nullptr;
    size_t len = 0;
    size_t at = 0;

    uint16_t peek() const noexcept {
        const size_t byte_pos = at / 8;
        const size_t rem = len - byte_pos;
        uint32_t word = 0;
        if (rem >= 4) {
            std::memcpy(&word, bytes + byte_pos, 4);
        } else if (rem > 0) {
            std::memcpy(&word, bytes + byte_pos, rem);
        }
        return static_cast<uint16_t>(word >> (at & 7u));
    }

    std::optional<uint16_t> read(uint8_t count) noexcept {
        if (count > len * 8 - at) return std::nullopt;
        const uint16_t value = static_cast<uint16_t>(peek() & ((1u << count) - 1u));
        at += count;
        return value;
    }
};

struct Tree {
    static constexpr size_t width = 10;
    static constexpr size_t size = size_t{1} << width;
    uint16_t fast[size];
    uint16_t first[16];
    uint16_t count[16];
    uint16_t base[16];
    uint16_t symbols[288];

    bool init(const uint8_t* lengths, size_t len_count) noexcept {
        std::memset(fast, 0, sizeof(fast));
        std::memset(count, 0, sizeof(count));
        for (size_t i = 0; i < len_count; ++i) {
            if (lengths[i] >= 16) return false;
            count[lengths[i]] += 1;
        }
        base[0] = 0;
        uint32_t code = 0;
        uint16_t total = 0;
        for (size_t n = 1; n < 16; ++n) {
            first[n] = static_cast<uint16_t>(code);
            base[n] = total;
            total = static_cast<uint16_t>(total + count[n]);
            const uint32_t end = code + count[n];
            if (end > (uint32_t{1} << n)) return false;
            code = end << 1;
        }
        if (total > 1 && static_cast<uint32_t>(first[15]) + count[15] != (uint32_t{1} << 15)) {
            return false;
        }
        if (total == 1 && count[1] != 1) return false;

        uint16_t pos[16];
        std::memcpy(pos, base, sizeof(pos));
        for (size_t i = 0; i < len_count; ++i) {
            const uint8_t len = lengths[i];
            if (len == 0) continue;
            const uint16_t symbol = static_cast<uint16_t>(i);
            symbols[pos[len]] = symbol;
            if (len <= width) {
                const uint16_t rank = static_cast<uint16_t>(first[len] + (pos[len] - base[len]));
                const size_t stride = size_t{1} << len;
                size_t key = static_cast<size_t>(bit_reverse16(rank) >> (16 - len));
                while (key < size) {
                    fast[key] = static_cast<uint16_t>((symbol << 4) | len);
                    key += stride;
                }
            }
            pos[len] += 1;
        }
        return true;
    }

    std::optional<uint16_t> next(Bits& bits) const noexcept {
        const uint16_t v = bits.peek();
        const uint16_t entry = fast[v & (size - 1)];
        if (entry != 0) {
            const size_t n = entry & 15u;
            if (n > bits.len * 8 - bits.at) return std::nullopt;
            bits.at += n;
            return static_cast<uint16_t>(entry >> 4);
        }
        const uint16_t reversed = bit_reverse16(v);
        for (size_t n = width + 1; n < 16; ++n) {
            const uint16_t rank = static_cast<uint16_t>((reversed >> (16 - n)) - first[n]);
            if (rank >= count[n]) continue;
            if (n > bits.len * 8 - bits.at) return std::nullopt;
            bits.at += n;
            return symbols[base[n] + rank];
        }
        return std::nullopt;
    }
};

bool tables(Bits& bits, bool fixed, Tree& lit, Tree& dist) noexcept {
    uint8_t lengths[320];
    if (fixed) {
        std::memset(lengths, 8, 144);
        std::memset(lengths + 144, 9, 112);
        std::memset(lengths + 256, 7, 24);
        std::memset(lengths + 280, 8, 8);
        std::memset(lengths + 288, 5, 32);
        return lit.init(lengths, 288) && dist.init(lengths + 288, 32);
    }

    const auto r_lit = bits.read(5);
    const auto r_dist = bits.read(5);
    const auto r_cnt = bits.read(4);
    if (!r_lit || !r_dist || !r_cnt) return false;

    const size_t literals = static_cast<size_t>(*r_lit) + 257;
    const size_t total = literals + static_cast<size_t>(*r_dist) + 1;
    const size_t count = static_cast<size_t>(*r_cnt) + 4;
    if (literals > 286 || total > literals + 30) return false;

    constexpr uint8_t kOrder[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    uint8_t codes[19] = {};
    for (size_t i = 0; i < count; ++i) {
        const auto v = bits.read(3);
        if (!v) return false;
        codes[kOrder[i]] = static_cast<uint8_t>(*v);
    }
    if (!lit.init(codes, 19)) return false;

    size_t at = 0;
    while (at < total) {
        const auto v_opt = lit.next(bits);
        if (!v_opt) return false;
        const uint16_t v = *v_opt;
        if (v < 16) {
            lengths[at++] = static_cast<uint8_t>(v);
        } else {
            if (v == 16 && at == 0) return false;
            const uint8_t extra = (v == 16) ? 2 : (v == 17 ? 3 : 7);
            const auto rep_opt = bits.read(extra);
            if (!rep_opt) return false;
            const size_t repeat = static_cast<size_t>(*rep_opt) + (v == 18 ? 11u : 3u);
            if (repeat > total - at) return false;
            std::memset(lengths + at, (v == 16) ? lengths[at - 1] : 0, repeat);
            at += repeat;
        }
    }
    return lengths[256] != 0 && lit.init(lengths, literals) && dist.init(lengths + literals, total - literals);
}

template <uint8_t Shift>
std::optional<size_t> expand(Bits& bits, uint16_t code) noexcept {
    const uint16_t shifted = static_cast<uint16_t>(code >> Shift);
    const uint8_t extra = shifted > 0 ? static_cast<uint8_t>(shifted - 1) : 0;
    const size_t base = (size_t{1} << Shift) + (code & ((1u << Shift) - 1u));
    if (extra == 0) return static_cast<size_t>(code);
    const auto extra_bits = bits.read(extra);
    if (!extra_bits) return std::nullopt;
    return (base << extra) + static_cast<size_t>(*extra_bits);
}

} // namespace

bool inflate(const uint8_t* input, size_t input_len, uint8_t* out, size_t out_len) noexcept {
    if (input_len > std::numeric_limits<size_t>::max() / 8) return false;
    Bits bits{input, input_len, 0};
    size_t at = 0;
    bool final_block = false;
    while (!final_block) {
        const auto header_opt = bits.read(3);
        if (!header_opt) return false;
        const uint16_t header = *header_opt;
        final_block = (header & 1u) != 0;
        const uint16_t kind = static_cast<uint16_t>(header >> 1);
        if (kind == 3) return false;
        if (kind == 0) {
            const size_t p = (bits.at + 7) / 8;
            if (input_len - p < 4) return false;
            const uint16_t n = read_u16_le(input + p);
            const uint16_t n_inv = read_u16_le(input + p + 2);
            if (n != static_cast<uint16_t>(~n_inv) || n > input_len - p - 4 || n > out_len - at) {
                return false;
            }
            if (n > 0) std::memcpy(out + at, input + p + 4, n);
            at += n;
            bits.at = (p + 4 + n) * 8;
            continue;
        }

        Tree lit{};
        Tree dist{};
        if (!tables(bits, kind == 1, lit, dist)) return false;
        while (true) {
            const auto code_opt = lit.next(bits);
            if (!code_opt) return false;
            const uint16_t code = *code_opt;
            if (code == 256) break;
            if (code < 256) {
                if (at == out_len) return false;
                out[at++] = static_cast<uint8_t>(code);
                continue;
            }
            if (code > 285) return false;
            size_t n = 0;
            if (code == 285) {
                n = 258;
            } else {
                const auto exp_n = expand<2>(bits, static_cast<uint16_t>(code - 257));
                if (!exp_n) return false;
                n = 3 + *exp_n;
            }
            const auto d_opt = dist.next(bits);
            if (!d_opt || *d_opt > 29) return false;
            const auto exp_d = expand<1>(bits, *d_opt);
            if (!exp_d) return false;
            const size_t back = 1 + *exp_d;
            if (back > at || n > out_len - at) return false;
            if (back >= n) {
                std::memcpy(out + at, out + at - back, n);
            } else if (back == 1) {
                std::memset(out + at, out[at - 1], n);
            } else {
                for (size_t i = 0; i < n; ++i) {
                    out[at + i] = out[at - back + i];
                }
            }
            at += n;
        }
    }
    return at == out_len && (bits.at + 7) / 8 == input_len;
}

} // namespace snip::graphics::inflate

extern "C" bool snip_inflate(const uint8_t* src, size_t len, uint8_t* dst, size_t capacity) {
    return snip::graphics::inflate::inflate(src, len, dst, capacity);
}
