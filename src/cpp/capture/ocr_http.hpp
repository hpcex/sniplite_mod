#pragma once

//
// ocr_http.hpp
//
// Common wire formats for HTTP OCR services (Umi-OCR, OCR.space, Google Cloud Vision).
// Hosts provide HTTPS and in-memory PNG encoding.
//

#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace snip::capture::ocr_http {

inline constexpr std::string_view boundary = "SnipLiteForm_72D9";

size_t payload(uint8_t engine, uint8_t lang, bool accurate, std::span<const uint8_t> png, std::span<uint8_t> out) noexcept;
size_t reply(uint8_t engine, std::span<const uint8_t> json, std::span<char> out) noexcept;

} // namespace snip::capture::ocr_http
