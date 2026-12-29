//
// stitcher.cpp
//
// Bidirectional scrolling long-screenshot stitcher using 8-strip row hashing.
//

#include "capture/stitcher.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace snip::capture::stitcher {

namespace {

inline size_t abs_usize(int32_t v) noexcept {
    const int64_t x = static_cast<int64_t>(v);
    return static_cast<size_t>(x < 0 ? -x : x);
}

// Dual-chain 64-bit strip row hash matching snip_scalar_row_hash_strip / ASM bit-for-bit.
inline uint32_t row_hash_strip(const uint32_t* pixels, size_t count) noexcept {
    uint64_t a = 0x9E3779B97F4A7C15ULL;
    uint64_t b = 0xC2B2AE3D27D4EB4FULL;
    const uint8_t* raw = reinterpret_cast<const uint8_t*>(pixels);
    size_t i = 0;

    while (i + 4 <= count) {
        uint64_t w0 = 0;
        uint64_t w1 = 0;
        std::memcpy(&w0, raw + i * 4, sizeof(w0));
        std::memcpy(&w1, raw + i * 4 + 8, sizeof(w1));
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

inline bool span_equal(std::span<const uint32_t> a, std::span<const uint32_t> b) noexcept {
    if (a.size() != b.size()) return false;
    return a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(uint32_t)) == 0;
}

inline bool all_equal(std::span<const uint32_t> s, uint32_t value) noexcept {
    for (uint32_t v : s) {
        if (v != value) return false;
    }
    return true;
}

bool dominant_color(std::span<const uint32_t> row, uint32_t color) noexcept {
    size_t count = 0;
    for (uint32_t v : row) count += (v == color) ? 1u : 0u;
    return count >= row.size() / 2;
}

// A browser may fill one tile before its neighbours. Check the actual
// changed span so a partial paint can fill a flat patch but not erase ink.
bool flat_patch(std::span<const uint32_t> before, std::span<const uint32_t> after, uint32_t background, bool solid, bool edge_fill) noexcept {
    size_t left = 0;
    size_t right = before.size();
    while (left < right && before[left] == after[left]) ++left;
    if (left == right) return false;
    while (before[right - 1] == after[right - 1]) --right;
    const uint32_t color = before[left];
    // Treat the surrounding pixels as the local background. A page
    // may have a border or side panel of an entirely different color.
    const bool outer = (left == 0) || (right == before.size());
    if (all_equal(after.subspan(left, right - left), after[left])) {
        if (!outer && before[left - 1] != color && before[right] != color) return false;
        // Only a flat band can change its whole background. Keep small
        // independent lines and blocks from being cleared by a blank tile.
        if (left == 0 && right == before.size()) return solid && after[0] == background;
        if (all_equal(after, after[left])) {
            if (outer && !edge_fill) return false;
            if (!all_equal(before.subspan(left, right - left), color)) return false;
        }
        if (!outer && !solid && color != before[0] && color != before[before.size() - 1] &&
            !dominant_color(before, color)) {
            return false;
        }
    }
    // Two late tiles can have already painted text between them.
    for (size_t i = left; i < right; ++i) {
        if (before[i] != after[i] && before[i] != color) return false;
    }
    return true;
}

// A desktop read may straddle two paints. A single transition
// between their exact pixels is not a stationary header or footer.
bool split_row(std::span<const uint32_t> raw, std::span<const uint32_t> old, std::span<const uint32_t> moved) noexcept {
    uint32_t last = 0;
    uint32_t runs = 0;
    for (size_t i = 0; i < raw.size(); ++i) {
        const uint32_t v = raw[i];
        const uint32_t a = old[i];
        const uint32_t b = moved[i];
        if (v == a && a == b) continue;
        uint32_t side = 0;
        if (v == a) side = 1;
        else if (v == b) side = 2;
        else return false;
        if (side != last) {
            ++runs;
            last = side;
            if (runs > 2) return false;
        }
    }
    return runs == 2;
}

HashSlot* hash_slot(std::span<HashSlot> table, size_t strip, uint32_t key) noexcept {
    const size_t mask = table.size() - 1;
    size_t i = (static_cast<size_t>(key) ^ (strip * static_cast<size_t>(0x9E3779B9u))) & mask;
    while (table[i].count != 0 && table[i].key != key) i = (i + 1) & mask;
    return &table[i];
}

// Solid cells may repeat every strip for dozens of rows. Index their
// boundaries once, reusing the existing row hashes and vote buffers.
std::optional<uint32_t> boundary(std::span<const uint32_t> hashes, size_t y) noexcept {
    const size_t start = (y - 1) * STRIP_COUNT;
    const auto pair = hashes.subspan(start, STRIP_COUNT * 2);
    if (span_equal(pair.subspan(0, STRIP_COUNT), pair.subspan(STRIP_COUNT, STRIP_COUNT))) return std::nullopt;
    uint32_t key = 0;
    for (uint32_t value : pair) key = (key ^ value) * 16777619u;
    return key;
}

} // namespace

Stitcher::Stitcher(Stitcher&& other) noexcept
    : width(other.width),
      height(other.height),
      max_rows(other.max_rows),
      strip_width(other.strip_width),
      pages(other.pages),
      canvas(other.canvas),
      canvas_hashes(other.canvas_hashes),
      scratch(std::move(other.scratch)),
      frame_hashes(other.frame_hashes),
      prev_hashes(other.prev_hashes),
      table(std::move(other.table)),
      votes(other.votes),
      origin_row(other.origin_row),
      top_row(other.top_row),
      bottom_row(other.bottom_row),
      last_pos(other.last_pos),
      pending_rows(other.pending_rows),
      edge_step(other.edge_step),
      paint_revision(other.paint_revision),
      started(other.started),
      lost(other.lost),
      partial(other.partial),
      full(other.full) {
    other.pages = {};
    other.canvas = {};
    other.canvas_hashes = {};
    other.frame_hashes = {};
    other.prev_hashes = {};
    other.votes = {};
    other.started = false;
}

Stitcher& Stitcher::operator=(Stitcher&& other) noexcept {
    if (this != &other) {
        deinit();
        width = other.width;
        height = other.height;
        max_rows = other.max_rows;
        strip_width = other.strip_width;
        pages = other.pages;
        canvas = other.canvas;
        canvas_hashes = other.canvas_hashes;
        scratch = std::move(other.scratch);
        frame_hashes = other.frame_hashes;
        prev_hashes = other.prev_hashes;
        table = std::move(other.table);
        votes = other.votes;
        origin_row = other.origin_row;
        top_row = other.top_row;
        bottom_row = other.bottom_row;
        last_pos = other.last_pos;
        pending_rows = other.pending_rows;
        edge_step = other.edge_step;
        paint_revision = other.paint_revision;
        started = other.started;
        lost = other.lost;
        partial = other.partial;
        full = other.full;

        other.pages = {};
        other.canvas = {};
        other.canvas_hashes = {};
        other.frame_hashes = {};
        other.prev_hashes = {};
        other.votes = {};
        other.started = false;
    }
    return *this;
}

Stitcher::~Stitcher() noexcept {
    deinit();
}

std::optional<Stitcher> Stitcher::init(size_t width, size_t height) {
    if (width < 16 || height < 16) return std::nullopt;

    const size_t cap_rows = std::min<size_t>(MAX_CANVAS_ROWS, MAX_CANVAS_PIXELS / width);
    if (height > cap_rows) return std::nullopt;

    size_t table_size = 1024;
    while (table_size < height * STRIP_COUNT * 6) table_size *= 2;

    auto pages_opt = pages::Pages::init(width, STRIP_COUNT, height, cap_rows);
    if (!pages_opt) return std::nullopt;

    try {
        Stitcher st{};
        st.width = width;
        st.height = height;
        st.pages = *pages_opt;
        st.max_rows = st.pages.offset + height;
        st.strip_width = (width + STRIP_COUNT - 1) / STRIP_COUNT;
        const size_t count = height * STRIP_COUNT;

        st.table.resize(table_size);
        st.scratch.resize(count * 2 + height * 2 + 1, 0);

        st.canvas = {st.pages.pixels + st.pages.offset * width, height * width};
        st.canvas_hashes = {st.pages.hashes + st.pages.offset * STRIP_COUNT, count};
        st.frame_hashes = {st.scratch.data(), count};
        st.prev_hashes = {st.scratch.data() + count, count};
        st.votes = {st.scratch.data() + count * 2, height * 2 + 1};
        st.origin_row = 0;
        return st;
    } catch (...) {
        pages_opt->deinit();
        return std::nullopt;
    }
}

void Stitcher::deinit() noexcept {
    pages.deinit();
    scratch.clear();
    scratch.shrink_to_fit();
    table.clear();
    table.shrink_to_fit();
    canvas = {};
    canvas_hashes = {};
    frame_hashes = {};
    prev_hashes = {};
    votes = {};
    started = false;
}

std::span<uint32_t> Stitcher::take_canvas() noexcept {
    const std::span<uint32_t> owned{pages.pixels, pages.pixels_len};
    pages.pixels = nullptr;
    pages.pixels_len = 0;
    return owned;
}

size_t Stitcher::total_rows() const noexcept {
    if (!started) return 0;
    return static_cast<size_t>(bottom_row - top_row);
}

std::span<const uint32_t> Stitcher::result_pixels() const noexcept {
    if (!started) return {};
    const size_t start_row = static_cast<size_t>(origin_row + top_row);
    const size_t rows = total_rows();
    return canvas.subspan(start_row * width, rows * width);
}

void Stitcher::hash_frame(const uint32_t* frame, size_t stride_pixels) noexcept {
    for (size_t y = 0; y < height; ++y) {
        const uint32_t* row = frame + y * stride_pixels;
        uint32_t* out = frame_hashes.data() + y * STRIP_COUNT;
        for (size_t s = 0; s < STRIP_COUNT; ++s) {
            const size_t x = s * (width - strip_width) / (STRIP_COUNT - 1);
            out[s] = row_hash_strip(row + x, strip_width);
        }
    }
}

void Stitcher::store_rows(const uint32_t* frame, size_t stride, int32_t pos, size_t start, size_t end) noexcept {
    const size_t first = static_cast<size_t>(origin_row + pos + static_cast<int32_t>(start));
    uint32_t* dest = canvas.data() + first * width;
    for (size_t src = start, dst = 0; src < end; ++src, ++dst) {
        std::memcpy(dest + dst * width, frame + src * stride, width * sizeof(uint32_t));
    }
    const size_t hash_count = (end - start) * STRIP_COUNT;
    std::memcpy(
        canvas_hashes.data() + first * STRIP_COUNT,
        frame_hashes.data() + start * STRIP_COUNT,
        hash_count * sizeof(uint32_t));
}

size_t Stitcher::fixed_rows(bool bottom, size_t limit) const noexcept {
    for (size_t i = 0; i < limit; ++i) {
        const size_t row = bottom ? (height - 1 - i) : i;
        const size_t off = row * STRIP_COUNT;
        if (!span_equal(frame_hashes.subspan(off, STRIP_COUNT), prev_hashes.subspan(off, STRIP_COUNT))) {
            return i;
        }
    }
    return limit;
}

bool Stitcher::reserve_rows(int32_t top, int32_t bottom) noexcept {
    const size_t rows = static_cast<size_t>(bottom - top);
    if (rows > max_rows) return false;

    const size_t start = pages.offset - abs_usize(top);
    const size_t first = (top < top_row) ? start : (pages.offset + static_cast<size_t>(bottom_row));
    if (!pages.extend(width, STRIP_COUNT, first, rows - total_rows())) return false;

    canvas = {pages.pixels + start * width, rows * width};
    canvas_hashes = {pages.hashes + start * STRIP_COUNT, rows * STRIP_COUNT};
    origin_row = -top;
    return true;
}

bool Stitcher::mixed_edge(const uint32_t* frame, size_t stride, size_t fixed, bool bottom, int32_t delta) const noexcept {
    if (fixed < 4) return false;
    constexpr int32_t n = 3;
    const int32_t h = static_cast<int32_t>(height);
    const int32_t y = static_cast<int32_t>(bottom ? (height - fixed - 1) : fixed);
    const int32_t first = bottom ? (y - n) : (y + 1);
    const int32_t prior = first + delta;
    if (y + delta < 0 || y + delta >= h || std::min(first, prior) < 0 || std::max(first, prior) + n > h) {
        return false;
    }
    const auto a = frame_hashes.subspan(static_cast<size_t>(first) * STRIP_COUNT, static_cast<size_t>(n) * STRIP_COUNT);
    const auto b = prev_hashes.subspan(static_cast<size_t>(prior) * STRIP_COUNT, static_cast<size_t>(n) * STRIP_COUNT);
    if (!span_equal(a, b) || all_equal(b, b[0])) return false;

    const int32_t row = origin_row + last_pos + y;
    const size_t old = static_cast<size_t>(row) * width;
    const size_t moved = static_cast<size_t>(row + delta) * width;
    const std::span<const uint32_t> raw{frame + static_cast<size_t>(y) * stride, width};
    return split_row(raw, canvas.subspan(old, width), canvas.subspan(moved, width));
}

bool Stitcher::repair_edge(const uint32_t* frame, size_t stride, int32_t pos, size_t top, size_t bottom) noexcept {
    const int32_t h = static_cast<int32_t>(height);
    const int32_t count = pending_rows;
    if (count == 0) return false;
    const int32_t first = std::max(pos, top_row) + static_cast<int32_t>(top);
    const int32_t last = std::min(pos + h, bottom_row) - static_cast<int32_t>(bottom);
    const int32_t start = (count > 0) ? std::max(first, bottom_row - count) : first;
    const int32_t end = (count < 0) ? std::min(last, top_row - count) : last;
    if (end <= start) return false;

    if (pos == last_pos) {
        const int32_t anchor = (count > 0) ? pos : end;
        const int32_t stable = (count > 0) ? (start - pos) : (pos + h - end);
        if (stable < 4) return false;
        const size_t len = static_cast<size_t>(stable) * STRIP_COUNT;
        const size_t offset = static_cast<size_t>(anchor - pos) * STRIP_COUNT;
        const size_t saved = static_cast<size_t>(anchor + origin_row) * STRIP_COUNT;
        for (size_t k = 0; k < len; ++k) {
            const uint32_t now = frame_hashes[offset + k];
            if (now != prev_hashes[offset + k] && now != canvas_hashes[saved + k]) return false;
        }

        // A desktop read can straddle a repaint. If the apparently
        // stationary end now completes the same motion, replace the
        // split row and the stale tail without counting a second scroll.
        const int32_t step = edge_step;
        const int32_t from = (step > 0) ? (start + step - pos) : 0;
        const int32_t to = (step > 0) ? h : (end + step - pos);
        if (step != 0 && from < to) {
            size_t matches = 0;
            for (int32_t line = from; line < to; ++line) {
                const size_t a = static_cast<size_t>(line) * STRIP_COUNT;
                const size_t shifted = static_cast<size_t>(line - step) * STRIP_COUNT;
                const auto old = prev_hashes.subspan(a, STRIP_COUNT);
                if (!span_equal(old, frame_hashes.subspan(shifted, STRIP_COUNT)) ||
                    span_equal(old, frame_hashes.subspan(a, STRIP_COUNT)) ||
                    all_equal(old.subspan(1, STRIP_COUNT - 2), old[1])) {
                    continue;
                }
                ++matches;
                if (matches < 4) continue;
                const size_t lo = (step > 0) ? static_cast<size_t>(from - 1) : 0;
                const size_t hi = (step > 0) ? height : static_cast<size_t>(to + 1);
                store_rows(frame, stride, pos, lo, hi);
                paint_revision = static_cast<uint8_t>(paint_revision + 1u);
                return true;
            }
        }
    }

    const uint32_t background = frame[(height / 2) * stride + width / 2];
    bool changed = false;
    int32_t solid_end = start;
    int32_t edge_end = start;
    for (int32_t row = start; row < end; ++row) {
        const size_t y = static_cast<size_t>(row - pos);
        const size_t prev = static_cast<size_t>(row + origin_row) * STRIP_COUNT;
        const auto before = canvas_hashes.subspan(prev, STRIP_COUNT);
        const auto after = frame_hashes.subspan(y * STRIP_COUNT, STRIP_COUNT);
        if (span_equal(before, after)) continue;
        const size_t offset = static_cast<size_t>(row + origin_row) * width;
        // Only a band, not a thin rule, may change to a solid background.
        if (row >= solid_end && all_equal(before, before[0])) {
            int32_t to = row + 1;
            while (to < end) {
                const size_t at = prev + static_cast<size_t>(to - row) * STRIP_COUNT;
                if (!span_equal(before, canvas_hashes.subspan(at, STRIP_COUNT))) break;
                ++to;
            }
            if (to - row >= 4) solid_end = to;
        }
        const auto pixels = canvas.subspan(offset, width);
        const std::span<const uint32_t> incoming{frame + y * stride, width};
        if (row >= edge_end && (pixels[0] != incoming[0] || pixels[width - 1] != incoming[width - 1])) {
            const size_t edge = (pixels[0] != incoming[0]) ? 0u : (width - 1);
            int32_t to = row + 1;
            while (to < end && canvas[offset + static_cast<size_t>(to - row) * width + edge] == pixels[edge]) {
                ++to;
            }
            if (to - row >= 4) edge_end = to;
        }
        if (flat_patch(pixels, incoming, background, row < solid_end, row < edge_end)) {
            store_rows(frame, stride, pos, y, y + 1);
            changed = true;
        }
    }
    if (changed) paint_revision = static_cast<uint8_t>(paint_revision + 1u);
    return changed;
}

std::optional<int32_t> Stitcher::match_boundaries(size_t top, size_t bottom) noexcept {
    size_t len = 32;
    while (len < height * 2) len *= 2;
    std::span<HashSlot> sub_table{table.data(), len};
    std::fill(sub_table.begin(), sub_table.end(), HashSlot{});
    std::fill(votes.begin(), votes.end(), 0u);

    for (size_t y = top + 1; y < height - bottom; ++y) {
        const auto key_opt = boundary(prev_hashes, y);
        if (!key_opt) continue;
        HashSlot* slot = hash_slot(sub_table, 0, *key_opt);
        slot->key = *key_opt;
        if (slot->count < 3) slot->rows[slot->count] = static_cast<int16_t>(y);
        slot->count = static_cast<uint16_t>(slot->count + 1u);
    }

    uint32_t peak = 0;
    for (size_t y = top + 1; y < height - bottom; ++y) {
        const auto key_opt = boundary(frame_hashes, y);
        if (!key_opt) continue;
        const auto prev_key = boundary(prev_hashes, y);
        if (prev_key && *key_opt == *prev_key) continue;
        const HashSlot* slot = hash_slot(sub_table, 0, *key_opt);
        if (slot->count > 3) continue;
        for (uint16_t r = 0; r < slot->count; ++r) {
            const int16_t prev = slot->rows[r];
            uint32_t& count = votes[height - y + static_cast<size_t>(prev)];
            ++count;
            peak = std::max(peak, count);
        }
    }

    // Repeated labels often produce two plausible shifts. Keep only
    // a unique verified overlap and bound the work on periodic patterns.
    std::optional<int32_t> candidate;
    size_t checked = 0;
    for (size_t i = 0; i < votes.size(); ++i) {
        const uint32_t count = votes[i];
        if (count < 4 || count * 2 < peak) continue;
        if (checked == 6) return std::nullopt;
        ++checked;
        const int32_t delta = static_cast<int32_t>(i) - static_cast<int32_t>(height);
        if (!aligned(delta, top, bottom)) continue;
        if (candidate.has_value()) return std::nullopt;
        candidate = delta;
    }
    return candidate;
}

bool Stitcher::feed_frame(const uint32_t* frame, size_t stride_pixels) noexcept {
    if (full || !frame || stride_pixels < width) return false;
    partial = false;
    hash_frame(frame, stride_pixels);

    if (!started) {
        store_rows(frame, stride_pixels, 0, 0, height);
        top_row = 0;
        bottom_row = static_cast<int32_t>(height);
        last_pos = 0;
        started = true;
        std::swap(prev_hashes, frame_hashes);
        return true;
    }

    // Skip duplicate frames where almost every strip hash is unchanged.
    size_t unchanged = 0;
    const size_t total_strips = height * STRIP_COUNT;
    for (size_t i = 0; i < total_strips; ++i) {
        if (frame_hashes[i] == prev_hashes[i]) ++unchanged;
    }
    if (unchanged < total_strips && repair_edge(frame, stride_pixels, last_pos, 0, 0)) {
        lost = false;
        std::swap(prev_hashes, frame_hashes);
        return true;
    }
    if (total_strips - unchanged < 4) {
        lost = false;
        return false;
    }

    const size_t top = fixed_rows(false, height);
    const size_t bottom = fixed_rows(true, height - top);
    const size_t moving = height - top - bottom;
    const bool sparse = unchanged * 100 >= total_strips * 98;
    const bool small = moving <= 256;
    if (!small && !sparse) {
        if (auto delta = match_strips()) {
            return merge_frame(frame, stride_pixels, *delta, top, bottom);
        }
    }
    if (auto delta = match_boundaries(top, bottom)) {
        return merge_frame(frame, stride_pixels, *delta, top, bottom);
    }
    if (small && !sparse) {
        if (auto delta = match_strips()) {
            if (aligned(*delta, top, bottom)) {
                return merge_frame(frame, stride_pixels, *delta, top, bottom);
            }
        }
    }
    lost = !sparse;
    return false;
}

bool Stitcher::aligned(int32_t delta, size_t top, size_t bottom) const noexcept {
    const size_t n = height - top - bottom;
    const size_t shift = abs_usize(delta);
    if (shift >= n) return false;
    const size_t a = top + (delta < 0 ? shift : 0u);
    const size_t b = top + (delta < 0 ? 0u : shift);
    // A scroll thumb at the edge moves independently of the document.
    // Only one outer strip can disagree, and it cannot provide evidence.
    size_t left = 0;
    size_t right = STRIP_COUNT;
    for (size_t i = 0; i < n - shift; ++i) {
        const auto after = frame_hashes.subspan((a + i) * STRIP_COUNT, STRIP_COUNT);
        const auto before = prev_hashes.subspan((b + i) * STRIP_COUNT, STRIP_COUNT);
        if (span_equal(after.subspan(left, right - left), before.subspan(left, right - left))) continue;
        if (left != 0 || right != STRIP_COUNT) return false;
        if (after[0] != before[0]) left = 1;
        else right -= 1;
        if (!span_equal(after.subspan(left, right - left), before.subspan(left, right - left))) return false;
    }
    size_t matches = 0;
    for (size_t i = a + 1; i < a + n - shift; ++i) {
        const auto prev = frame_hashes.subspan((i - 1) * STRIP_COUNT + left, right - left);
        const auto row = frame_hashes.subspan(i * STRIP_COUNT + left, right - left);
        if (span_equal(prev, row)) continue;
        ++matches;
        if (matches == 4) return true;
    }
    return false;
}

std::optional<int32_t> Stitcher::match_strips() noexcept {
    // Index canvas rows near last_pos in the open-addressed hash table.
    std::fill(table.begin(), table.end(), HashSlot{});
    const int32_t h_i32 = static_cast<int32_t>(height);
    const int32_t search_lo = std::max(top_row, last_pos - h_i32);
    const int32_t search_hi = std::min(bottom_row, last_pos + 2 * h_i32);

    std::span<HashSlot> table_span{table.data(), table.size()};
    for (int32_t cr = search_lo; cr < search_hi; ++cr) {
        const size_t phys = static_cast<size_t>(origin_row + cr);
        const uint32_t* row_h = canvas_hashes.data() + phys * STRIP_COUNT;
        for (size_t s = 0; s < STRIP_COUNT; ++s) {
            const uint32_t key = row_h[s];
            HashSlot* slot = hash_slot(table_span, s, key);
            slot->key = key;
            if (slot->count < 3) slot->rows[slot->count] = static_cast<int16_t>(cr);
            if (slot->count < UINT16_MAX) ++slot->count;
        }
    }

    // Cast offset votes for rare hashes that moved relative to previous frame.
    std::fill(votes.begin(), votes.end(), 0u);
    for (size_t y = 0; y < height; ++y) {
        const uint32_t* fy_hashes = frame_hashes.data() + y * STRIP_COUNT;
        const uint32_t* py_hashes = prev_hashes.data() + y * STRIP_COUNT;
        for (size_t s = 0; s < STRIP_COUNT; ++s) {
            const uint32_t key = fy_hashes[s];
            if (key == py_hashes[s]) continue; // Ignore static headers/sidebars.
            const HashSlot* slot = hash_slot(table_span, s, key);
            if (slot->count > 3) continue;
            for (uint16_t r = 0; r < slot->count; ++r) {
                const int32_t delta = static_cast<int32_t>(slot->rows[r]) - static_cast<int32_t>(y) - last_pos;
                if (delta >= -h_i32 && delta <= h_i32) {
                    votes[static_cast<size_t>(delta + h_i32)] += 1;
                }
            }
        }
    }

    return winner();
}

std::optional<int32_t> Stitcher::winner() const noexcept {
    uint32_t best_votes = 0;
    uint32_t second_votes = 0;
    int32_t best_delta = 0;
    for (size_t idx = 0; idx < votes.size(); ++idx) {
        const uint32_t v = votes[idx];
        if (v > best_votes) {
            second_votes = best_votes;
            best_votes = v;
            best_delta = static_cast<int32_t>(idx) - static_cast<int32_t>(height);
        } else if (v > second_votes) {
            second_votes = v;
        }
    }

    if (best_votes < 4 || best_votes < second_votes * 2) return std::nullopt;
    return best_delta;
}

bool Stitcher::merge_frame(const uint32_t* frame, size_t stride_pixels, int32_t best_delta, size_t top, size_t bottom) noexcept {
    const int32_t h_i32 = static_cast<int32_t>(height);
    lost = false;
    const int32_t new_pos = last_pos + best_delta;
    if (best_delta == 0) {
        std::swap(prev_hashes, frame_hashes);
        return false;
    }
    const int32_t new_top = std::min(top_row, new_pos);
    const int32_t new_bottom = std::max(bottom_row, new_pos + h_i32);
    const int32_t added = (new_top - top_row) + (new_bottom - bottom_row);
    const size_t rows = abs_usize(added);
    const size_t overlap = height - rows;

    // A late strip from the previous frame can briefly seem to undo
    // the last step. It cannot establish motion without any overlap.
    if (best_delta == -edge_step && top + bottom + abs_usize(best_delta) >= height) return false;
    if (added != 0) {
        if (top + bottom >= overlap) {
            lost = true;
            return false;
        }
        const size_t fixed = (added < 0) ? top : bottom;
        partial = mixed_edge(frame, stride_pixels, fixed, added > 0, best_delta);
        if (partial) return false;
        const size_t opposite = (added < 0) ? bottom : top;
        const bool split = mixed_edge(frame, stride_pixels, opposite, added < 0, best_delta);
        if (!reserve_rows(new_top, new_bottom)) {
            full = true;
            return false;
        }
        const int32_t extent = static_cast<int32_t>(rows + fixed);
        const int32_t band = (added < 0) ? -extent : extent;
        // The first view can itself be incomplete before the first scroll.
        const int32_t pending = pending_rows;
        if (pending == 0) pending_rows = (added > 0) ? h_i32 : -h_i32;
        // Keep the one ambiguous row at the opposite edge. The rest of
        // the overlap may still contain content missing on the first pass.
        const size_t skip_top = top + ((split && added > 0) ? 1u : 0u);
        const size_t skip_bottom = bottom + ((split && added < 0) ? 1u : 0u);
        (void)repair_edge(frame, stride_pixels, new_pos, skip_top, skip_bottom);
        // Replace only the proven stationary edge. A wider seam can
        // erase existing text while the page is still repainting.
        if (added < 0) {
            store_rows(frame, stride_pixels, new_pos, 0, rows + top);
        } else {
            store_rows(frame, stride_pixels, new_pos, overlap - bottom, height);
        }

        pending_rows = band;
        edge_step = added;
        // Fast consecutive scrolls can expose adjacent blank bands.
        if (pending != 0 && (pending > 0) == (added > 0) && abs_usize(pending + added) + 4 <= height) {
            const size_t start = (added < 0) ? fixed : (overlap - fixed);
            const auto hashes = frame_hashes.subspan(start * STRIP_COUNT, rows * STRIP_COUNT);
            if (!hashes.empty() && all_equal(hashes, hashes[0])) {
                pending_rows = pending + added;
                edge_step = 0;
            }
        }
    } else {
        (void)repair_edge(frame, stride_pixels, new_pos, top, bottom);
        edge_step = 0;
    }
    top_row = new_top;
    bottom_row = new_bottom;
    last_pos = new_pos;
    std::swap(prev_hashes, frame_hashes);
    return true;
}

} // namespace snip::capture::stitcher
