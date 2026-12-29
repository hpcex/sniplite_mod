#include "graphics/deflate.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace snip::graphics::deflate {

namespace {

inline uint16_t bit_reverse16(uint16_t x) noexcept {
    x = static_cast<uint16_t>(((x & 0x5555u) << 1) | ((x & 0xAAAAu) >> 1));
    x = static_cast<uint16_t>(((x & 0x3333u) << 2) | ((x & 0xCCCCu) >> 2));
    x = static_cast<uint16_t>(((x & 0x0F0Fu) << 4) | ((x & 0xF0F0u) >> 4));
    return static_cast<uint16_t>((x << 8) | (x >> 8));
}

inline uint32_t bit_reverse4(uint8_t x) noexcept {
    return static_cast<uint32_t>(bit_reverse16(static_cast<uint16_t>(x & 0xFu)) >> 12);
}

inline uint32_t read_u32_le(const uint8_t* p) noexcept {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline uint64_t read_u64_le(const uint8_t* p) noexcept {
    uint64_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline void write_u16_le(uint8_t* p, uint16_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>(v >> 8);
}

inline void write_u64_le(uint8_t* p, uint64_t v) noexcept {
    std::memcpy(p, &v, sizeof(v));
}

struct Bits {
    uint8_t* data = nullptr;
    size_t pos = 0;
    uint8_t carry = 0;
    uint8_t pending = 0;

    void emit(uint32_t bits, uint8_t width) noexcept {
        const uint64_t value = (static_cast<uint64_t>(bits) << pending) | carry;
        const uint32_t n = static_cast<uint32_t>(width) + pending;
        write_u64_le(data + pos, value);
        pos += n / 8;
        carry = static_cast<uint8_t>(value >> (n & 56u));
        pending = static_cast<uint8_t>(n & 7u);
    }

    void symbol(uint16_t code) noexcept {
        emit(static_cast<uint32_t>(code >> 4), static_cast<uint8_t>(code & 15u));
    }
};

template <uint8_t Shift>
std::pair<uint16_t, uint8_t> pair_code(uint16_t x) noexcept {
    if constexpr (Shift == 2) {
        if (x == 255) return {285u, 0};
    }
    const unsigned clz = static_cast<unsigned>(std::countl_zero(x));
    const unsigned msb = (clz >= 15u) ? 0u : (15u - clz);
    const uint8_t n = (msb > Shift) ? static_cast<uint8_t>(msb - Shift) : 0;
    const uint16_t base_sym = (Shift == 2) ? 257u : 286u;
    return {static_cast<uint16_t>(base_sym + (static_cast<uint16_t>(n) << Shift) + (x >> n)), n};
}

void build_tree(uint16_t* freq, uint16_t* codes, size_t len) noexcept {
    uint16_t symbols[286];
    uint16_t queue[572];
    size_t count = 0;
    std::memset(codes, 0, len * sizeof(uint16_t));
    for (size_t i = 0; i < len; ++i) {
        const uint16_t n = freq[i];
        if (n == 0) continue;
        size_t pos = count;
        while (pos > 0 && freq[symbols[pos - 1]] > n) {
            symbols[pos] = symbols[pos - 1];
            --pos;
        }
        symbols[pos] = static_cast<uint16_t>(i);
        ++count;
    }
    if (count <= 1) {
        codes[count == 0 ? 0 : symbols[0]] = 1;
        return;
    }

    uint16_t bins[13];
    while (true) {
        std::memset(bins, 0, sizeof(bins));
        for (size_t i = 0; i < count; ++i) {
            queue[i] = freq[symbols[i]];
        }
        size_t leaf = 0;
        size_t branch = count;
        const size_t root = count * 2 - 2;
        for (size_t i = count; i <= root; ++i) {
            uint16_t sum = 0;
            for (int k = 0; k < 2; ++k) {
                const bool take_leaf = (leaf < count) && (branch == i || queue[leaf] <= queue[branch]);
                const size_t next = take_leaf ? leaf++ : branch++;
                sum = static_cast<uint16_t>(sum + queue[next]);
                queue[next] = static_cast<uint16_t>(i);
            }
            queue[i] = sum;
        }
        queue[root] = 0;
        bool too_deep = false;
        size_t i = root;
        while (i > 0) {
            --i;
            queue[i] = static_cast<uint16_t>(1 + queue[queue[i]]);
            if (i < count) {
                if (queue[i] > 12) {
                    too_deep = true;
                    break;
                }
                bins[queue[i]] += 1;
                codes[symbols[i]] = queue[i];
            }
        }
        if (!too_deep) break;
        for (size_t j = 0; j < len; ++j) {
            freq[j] = static_cast<uint16_t>((freq[j] + 1u) >> 1);
        }
    }

    uint16_t base = 0;
    for (size_t i = 1; i < 13; ++i) {
        const uint16_t end = static_cast<uint16_t>(base + bins[i]);
        bins[i] = base;
        base = static_cast<uint16_t>(end * 2);
    }
    for (size_t i = 0; i < len; ++i) {
        const uint16_t n = codes[i];
        if (n == 0) continue;
        codes[i] = static_cast<uint16_t>(((bit_reverse16(bins[n]) >> (16 - n)) << 4) | n);
        bins[n] += 1;
    }
}

void write_header(Bits& b, const uint16_t* codes, size_t codes_len, bool final_block) noexcept {
    // Dynamic block with 286 length symbols, 30 distances and all 19 codes.
    b.emit(4u | (final_block ? 1u : 0u) | (29u << 3) | (29u << 8) | (15u << 13), 17);
    constexpr uint8_t kOrder[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    for (uint8_t sym : kOrder) {
        b.emit((sym >= 13 && sym <= 15) ? 0u : 4u, 3);
    }
    size_t i = 0;
    while (i < codes_len) {
        const uint8_t len = static_cast<uint8_t>(codes[i] & 15u);
        size_t n = 1;
        while (n < 138 && i + n < codes_len && (codes[i + n] & 15u) == len) {
            ++n;
        }
        if (len == 0 && n >= 3) {
            b.emit(n >= 11 ? 15u : 7u, 4);
            b.emit(static_cast<uint32_t>(n - (n >= 11 ? 11u : 3u)), n >= 11 ? 7 : 3);
        } else {
            b.emit(bit_reverse4(len), 4);
            if (n >= 4) {
                n = std::min<size_t>(n, 7);
                b.emit(11u, 4);
                b.emit(static_cast<uint32_t>(n - 4), 2);
            } else {
                n = 1;
            }
        }
        i += n;
    }
}

} // namespace

void Deflate::init(std::vector<uint8_t>* output) {
    std::memset(heads, 0, sizeof(heads));
    used = 0;
    base = 0;
    history = 0;
    pitch = 0;
    carry = 0;
    pending = 0;
    adler = Adler32{};
    out = output;
    out->push_back(0x78);
    out->push_back(0x01);
}

void Deflate::write(std::span<const uint8_t> row) {
    pitch = row.size();
    const uint8_t* data = row.data();
    size_t rem = row.size();
    while (rem != 0) {
        if (used == block_size) block(false);
        const size_t n = std::min(rem, block_size - used);
        std::memcpy(window + block_size + used, data, n);
        used += n;
        data += n;
        rem -= n;
    }
}

void Deflate::finish() {
    block(true);
    if (pending != 0) out->push_back(carry);
    const uint32_t a = adler.value();
    out->push_back(static_cast<uint8_t>((a >> 24) & 0xFFu));
    out->push_back(static_cast<uint8_t>((a >> 16) & 0xFFu));
    out->push_back(static_cast<uint8_t>((a >> 8) & 0xFFu));
    out->push_back(static_cast<uint8_t>(a & 0xFFu));
}

void Deflate::block(bool final_block) {
    const uint8_t* row = window + block_size;
    const size_t row_len = used;
    adler.update(row, row_len);

    uint16_t freq[316] = {};
    size_t count = 0;
    size_t i = 0;
    while (i < row_len) {
        if (i + 4 <= row_len) {
            const uint32_t key = read_u32_le(row + i);
            const uint32_t hash = (key * 2654435761u) >> 18;
            const uint16_t pos = static_cast<uint16_t>(base + static_cast<uint16_t>(i));
            const size_t available = std::min(block_size, history + i);
            uint16_t back = static_cast<uint16_t>(pos - heads[hash]);
            heads[hash] = pos;

            if (i > 0 && row[i - 1] == row[i] && key == static_cast<uint32_t>(row[i]) * 0x01010101u) {
                back = 1;
            } else if (pitch > 0 && pitch <= available && i + 8 <= row_len &&
                       read_u64_le(row + i) == read_u64_le(window + block_size + i - pitch)) {
                back = static_cast<uint16_t>(pitch);
            }

            if (back != 0 && back <= available) {
                const uint8_t* prev = window + block_size + i - back;
                if (read_u32_le(prev) == key) {
                    const size_t limit = std::min<size_t>(258, row_len - i);
                    size_t n = 4;
                    while (n + 8 <= limit && read_u64_le(prev + n) == read_u64_le(row + i + n)) {
                        n += 8;
                    }
                    while (n < limit && prev[n] == row[i + n]) {
                        ++n;
                    }
                    const uint8_t len = static_cast<uint8_t>(n - 3);
                    matches[count++] = Match{
                        static_cast<uint16_t>(i),
                        static_cast<uint16_t>(back - 1),
                        len,
                    };
                    freq[pair_code<2>(len).first] += 1;
                    freq[pair_code<1>(static_cast<uint16_t>(back - 1)).first] += 1;
                    i += n;
                    continue;
                }
            }
        }
        freq[row[i]] += 1;
        ++i;
    }
    freq[256] = 1;

    uint16_t codes[316];
    build_tree(freq, codes, 286);
    build_tree(freq + 286, codes + 286, 30);

    const size_t old_size = out->size();
    const size_t scratch_cap = used * 3 / 2 + 256;
    out->resize(old_size + scratch_cap);
    uint8_t* data = out->data() + old_size;

    Bits b{data, 0, carry, pending};
    write_header(b, codes, 316, final_block);
    i = 0;
    for (size_t mi = 0; mi < count; ++mi) {
        const Match& m = matches[mi];
        while (i < m.offset) {
            b.symbol(codes[row[i++]]);
        }
        const auto length = pair_code<2>(m.len);
        b.symbol(codes[length.first]);
        b.emit(static_cast<uint32_t>(m.len) & ((1u << length.second) - 1u), length.second);
        const auto distance = pair_code<1>(m.back);
        b.symbol(codes[distance.first]);
        b.emit(static_cast<uint32_t>(m.back) & ((1u << distance.second) - 1u), distance.second);
        i += static_cast<size_t>(m.len) + 3;
    }
    while (i < row_len) {
        b.symbol(codes[row[i++]]);
    }
    b.symbol(codes[256]);

    // Incompressible pixels are smaller in a byte-aligned stored block.
    if (b.pos >= row_len + 4) {
        b = Bits{data, 0, carry, pending};
        b.emit(final_block ? 1u : 0u, 3);
        const size_t offset = b.pos + (b.pending != 0 ? 1u : 0u);
        const uint16_t n = static_cast<uint16_t>(row_len);
        write_u16_le(data + offset, n);
        write_u16_le(data + offset + 2, static_cast<uint16_t>(~n));
        if (row_len > 0) std::memcpy(data + offset + 4, row, row_len);
        b.pos = offset + 4 + row_len;
        b.carry = 0;
        b.pending = 0;
    }

    out->resize(old_size + b.pos);
    carry = b.carry;
    pending = b.pending;
    if (!final_block) {
        std::memcpy(window, row, block_size);
        history = block_size;
        base = static_cast<uint16_t>(base + block_size);
        used = 0;
    }
}

} // namespace snip::graphics::deflate
