#pragma once

#include "core/i18n.hpp"

#include <cstdint>
#include <string_view>

namespace snip::update {

enum class Status : uint32_t {
    idle          = 0,
    checking      = 1,
    available     = SNIP_UPDATE_AVAILABLE,      // 2
    latest        = SNIP_UPDATE_LATEST,         // 3
    downloading   = 4,
    network_error = SNIP_UPDATE_NETWORK,        // 5
    invalid       = SNIP_UPDATE_INVALID,        // 6
    busy          = SNIP_UPDATE_BUSY,           // 7
    install_error = SNIP_UPDATE_INSTALL_ERROR,  // 8
};

Status check_release(std::string_view location, char result[24]) noexcept;

struct State {
    Status status = Status::idle;
    char tag[24]{};
    char line[128]{};

    bool running() const noexcept;
    bool ready() const noexcept;
    bool begin(bool install, char out_tag[24]) noexcept;
    Status checked(std::string_view location) noexcept;
    std::string_view description(i18n::Locale l) noexcept;
};

uint32_t asset(std::string_view json, std::string_view tag, std::string_view name, uint8_t sha[32]) noexcept;

} // namespace snip::update
