//
// ocr_table.cpp
//
// Column-preserving OCR table formatter ported from original sniplite ocr_table.c.
//

#include "capture/ocr_table.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace snip::capture::ocr_table {

namespace {

struct Span {
    int32_t x0;
    int32_t x1;
};

inline int64_t abs_i64(int64_t v) noexcept {
    return v < 0 ? -v : v;
}

// Compute median line height across all OCR lines.
int32_t median_height(std::span<const OcrLine> lines) noexcept {
    if (lines.empty()) return 1;
    std::array<size_t, 256> hist{};
    for (const auto& l : lines) {
        const int32_t h = std::max<int32_t>(0, std::min<int32_t>(rect_height(l.rect), 255));
        hist[static_cast<size_t>(h)] += 1;
    }
    const size_t half = (lines.size() + 1) / 2;
    size_t seen = 0;
    for (size_t h = 0; h < 256; ++h) {
        seen += hist[h];
        if (seen >= half) return std::max<int32_t>(static_cast<int32_t>(h), 1);
    }
    return 1;
}

// Sort spans by left edge x0 using shell sort (zero extra heap allocation).
void sort_spans(Span* spans, size_t len) noexcept {
    for (size_t gap = len / 2; gap > 0; gap /= 2) {
        for (size_t i = gap; i < len; ++i) {
            const Span v = spans[i];
            size_t j = i;
            while (j >= gap && spans[j - gap].x0 > v.x0) {
                spans[j] = spans[j - gap];
                j -= gap;
            }
            spans[j] = v;
        }
    }
}

} // namespace

std::string format_ocr_output(std::span<const OcrLine> lines) {
    std::string out;
    if (lines.empty()) return out;

    const int32_t tall = median_height(lines);

    // Group lines into visual rows based on vertical midpoint overlap.
    std::vector<size_t> row_ids(lines.size(), 0);
    std::vector<size_t> order(lines.size(), 0);
    for (size_t i = 0; i < lines.size(); ++i) order[i] = i;

    // Sort indices top-to-bottom, then left-to-right.
    for (size_t i = 1; i < order.size(); ++i) {
        const size_t idx = order[i];
        const int32_t ay = (lines[idx].rect.top + lines[idx].rect.bottom) / 2;
        size_t j = i;
        while (j > 0) {
            const size_t prev = order[j - 1];
            const int32_t by = (lines[prev].rect.top + lines[prev].rect.bottom) / 2;
            const bool same_row = abs_i64(static_cast<int64_t>(ay) - static_cast<int64_t>(by)) * 2 <= tall;
            if ((!same_row && ay < by) || (same_row && lines[idx].rect.left < lines[prev].rect.left)) {
                order[j] = prev;
                --j;
            } else {
                break;
            }
        }
        order[j] = idx;
    }

    size_t row_count = 0;
    int32_t row_mid_y = 0;
    for (size_t k = 0; k < order.size(); ++k) {
        const size_t idx = order[k];
        const int32_t mid_y = (lines[idx].rect.top + lines[idx].rect.bottom) / 2;
        if (k == 0 || abs_i64(static_cast<int64_t>(mid_y) - static_cast<int64_t>(row_mid_y)) * 2 > tall) {
            row_count += 1;
            row_mid_y = mid_y;
        }
        row_ids[idx] = row_count - 1;
    }

    // A title can span several columns. When most rows have the same
    // number of cells, infer the gutters from those rows first.
    std::vector<size_t> counts(row_count, 0);
    for (size_t row : row_ids) counts[row] += 1;

    std::array<size_t, 66> frequencies{};
    size_t common = 0;
    for (size_t n : counts) {
        if (n < 2 || n >= frequencies.size()) continue;
        frequencies[n] += 1;
        if (frequencies[n] > row_count / 2) common = n;
    }

    std::vector<Span> spans(lines.size());
    size_t used = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (common != 0 && counts[row_ids[i]] != common) continue;
        spans[used++] = Span{lines[i].rect.left, lines[i].rect.right};
    }
    sort_spans(spans.data(), used);

    std::array<int32_t, 64> cuts{};
    size_t cut_count = 0;
    if (used > 0) {
        int32_t max_right = spans[0].x1;
        for (size_t s = 1; s < used; ++s) {
            const Span sp = spans[s];
            if (sp.x0 > max_right) {
                const int32_t gap_w = sp.x0 - max_right;
                const int32_t cut_x = (sp.x0 + max_right) / 2;
                // Count how many distinct rows have text on both sides of cut_x.
                size_t multi_rows = 0;
                size_t cursor = 0;
                for (size_t n : counts) {
                    const size_t* row = order.data() + cursor;
                    cursor += n;
                    if (n > 1 && lines[row[0]].rect.right <= cut_x && lines[row[n - 1]].rect.left >= cut_x) {
                        multi_rows += 1;
                    }
                }
                if (multi_rows >= 2 &&
                    static_cast<int64_t>(gap_w) * static_cast<int64_t>(multi_rows) >= tall &&
                    cut_count < cuts.size()) {
                    cuts[cut_count++] = cut_x;
                }
            }
            if (sp.x1 > max_right) max_right = sp.x1;
        }
    }

    // Emit rows separated by '\n'; cells separated by '\t' if table cuts exist, else space.
    size_t cursor = 0;
    for (size_t r = 0; r < counts.size(); ++r) {
        const size_t n = counts[r];
        if (r > 0) out.push_back('\n');
        size_t cur_col = 0;
        bool first_in_row = true;
        for (size_t c = 0; c < n; ++c) {
            const OcrLine& l = lines[order[cursor + c]];
            if (cut_count > 0) {
                size_t target_col = 0;
                const int32_t mid_x = (n < common) ? l.rect.left : (l.rect.left + l.rect.right) / 2;
                while (target_col < cut_count && mid_x > cuts[target_col]) ++target_col;
                bool emitted_tab = false;
                while (cur_col < target_col) {
                    out.push_back('\t');
                    emitted_tab = true;
                    ++cur_col;
                }
                if (!first_in_row && !emitted_tab) {
                    out.push_back(' ');
                }
            } else if (!first_in_row) {
                out.push_back(' ');
            }
            out.append(l.text.data(), l.text.size());
            first_in_row = false;
        }
        cursor += n;
    }

    return out;
}

std::optional<std::string> format_markdown_from_tsv(std::string_view tsv) {
    size_t max_cols = 1;
    size_t rows = 0;
    {
        size_t pos = 0;
        for (;;) {
            const size_t nl = tsv.find('\n', pos);
            const std::string_view line = (nl == std::string_view::npos) ? tsv.substr(pos) : tsv.substr(pos, nl - pos);
            if (!line.empty()) {
                rows += 1;
                size_t cols = 1;
                for (char ch : line) {
                    if (ch == '\t') cols += 1;
                }
                if (cols > max_cols) max_cols = cols;
            }
            if (nl == std::string_view::npos) break;
            pos = nl + 1;
        }
    }

    if (max_cols <= 1) {
        return std::string(tsv);
    }

    // A single very wide line must not expand every sparse line without limit.
    if (rows > 1000000 / max_cols) {
        return std::nullopt;
    }

    std::string out;
    size_t row_idx = 0;
    size_t pos = 0;
    for (;;) {
        const size_t nl = tsv.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos) ? tsv.substr(pos) : tsv.substr(pos, nl - pos);
        while (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (!line.empty()) {
            if (row_idx > 0) out.push_back('\n');

            size_t col_i = 0;
            size_t cpos = 0;
            out.append("| ");
            for (;;) {
                const size_t tab = line.find('\t', cpos);
                const std::string_view cell = (tab == std::string_view::npos) ? line.substr(cpos) : line.substr(cpos, tab - cpos);
                if (col_i > 0) out.append(" | ");
                for (char ch : cell) {
                    if (ch == '|' || ch == '\\') out.push_back('\\');
                    out.push_back(ch);
                }
                col_i += 1;
                if (tab == std::string_view::npos) break;
                cpos = tab + 1;
            }
            while (col_i < max_cols) {
                out.append(" | ");
                col_i += 1;
            }
            out.append(" |");

            if (row_idx == 0) {
                out.append("\n|");
                for (size_t c = 0; c < max_cols; ++c) {
                    out.append(" --- |");
                }
            }
            row_idx += 1;
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
    return out;
}

} // namespace snip::capture::ocr_table
