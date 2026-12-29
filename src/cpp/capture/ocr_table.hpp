#pragma once

//
// ocr_table.hpp
//
// Column-preserving OCR table formatter ported from original sniplite ocr_table.c.
//

#include "platform_types.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace snip::capture::ocr_table {

// Single recognized OCR line with pixel bounding box and UTF-8 text.
struct OcrLine {
    Rect rect{};
    std::string_view text{};
};

// Format OCR lines into tab-separated table rows when column structure is detected.
std::string format_ocr_output(std::span<const OcrLine> lines);

// Convert tab-separated OCR table text into a GitHub-flavored Markdown table.
// Returns std::nullopt if the table exceeds the safety size limit.
std::optional<std::string> format_markdown_from_tsv(std::string_view tsv);

} // namespace snip::capture::ocr_table
