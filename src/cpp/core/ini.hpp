#pragma once

#include "core/config.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

namespace snip::ini {

bool valid(std::string_view text) noexcept;
void parse(config::Config* cfg, std::string_view original) noexcept;

std::optional<std::string_view> merge(const config::Config* cfg,
                                      const config::Config* baseline,
                                      std::string_view original,
                                      char* buf,
                                      size_t cap) noexcept;

inline std::optional<std::string_view> merge(const config::Config* cfg,
                                             const config::Config* baseline,
                                             std::string_view original,
                                             std::span<char> buf) noexcept {
    return merge(cfg, baseline, original, buf.data(), buf.size());
}

std::optional<std::string_view> format(const config::Config* cfg, char* buf, size_t cap) noexcept;

inline std::optional<std::string_view> format(const config::Config* cfg, std::span<char> buf) noexcept {
    return format(cfg, buf.data(), buf.size());
}

} // namespace snip::ini
