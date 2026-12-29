#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace snip::graphics::deflate {

struct Adler32 {
    uint32_t s1 = 1;
    uint32_t s2 = 0;

    void update(const uint8_t* data, size_t len) noexcept {
        constexpr uint32_t kMod = 65521u;
        size_t i = 0;
        while (i < len) {
            const size_t chunk = (len - i < 5552u) ? (len - i) : 5552u;
            for (size_t j = 0; j < chunk; ++j) {
                s1 += data[i + j];
                s2 += s1;
            }
            s1 %= kMod;
            s2 %= kMod;
            i += chunk;
        }
    }

    uint32_t value() const noexcept {
        return (s2 << 16) | s1;
    }
};

struct Deflate {
    static constexpr size_t block_size = 32768;

    struct Match {
        uint16_t offset;
        uint16_t back;
        uint8_t len;
    };

    uint8_t window[block_size * 2];
    uint16_t heads[1 << 14];
    Match matches[block_size / 4];
    size_t used = 0;
    uint16_t base = 0;
    size_t history = 0;
    size_t pitch = 0;
    uint8_t carry = 0;
    uint8_t pending = 0;
    Adler32 adler{};
    std::vector<uint8_t>* out = nullptr;

    void init(std::vector<uint8_t>* output);
    void write(std::span<const uint8_t> row);
    void write(const uint8_t* row, size_t len) { write(std::span<const uint8_t>(row, len)); }
    void finish();

private:
    void block(bool final_block);
};

} // namespace snip::graphics::deflate
