#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace snip::record {

inline constexpr std::array<int32_t, 7> RECORD_FPS = { 10, 15, 24, 25, 30, 50, 60 };
inline constexpr size_t kGifRates = 6; // rates <= 50
inline constexpr std::array<uint8_t, 7> FPS_IDS = { 4, 0, 1, 5, 2, 6, 3 };

enum class RecFormat : int32_t {
    mp4 = 0,
    gif = 1,
    wmv = 2,
};

inline constexpr size_t kRecFormatCount = 3; // Windows supports mp4, gif, wmv
inline constexpr std::array<std::string_view, 3> kRecFormatNames = { "mp4", "gif", "wmv" };

inline std::optional<RecFormat> rec_format_from_index(size_t index) noexcept {
    if (index < kRecFormatCount) return static_cast<RecFormat>(index);
    return std::nullopt;
}

inline bool rec_format_available(RecFormat f) noexcept {
    return static_cast<size_t>(f) < kRecFormatCount;
}

inline bool rec_format_click_effects(RecFormat /*f*/, bool /*hdr*/) noexcept {
    return true; // Windows
}

inline RecFormat rec_format_next(RecFormat f) noexcept {
    switch (f) {
        case RecFormat::mp4: return RecFormat::wmv;
        case RecFormat::wmv: return RecFormat::gif;
        case RecFormat::gif: return RecFormat::mp4;
    }
    return RecFormat::mp4;
}

inline std::span<const int32_t> rec_format_rates(RecFormat f) noexcept {
    return std::span<const int32_t>(RECORD_FPS.data(), f == RecFormat::gif ? kGifRates : RECORD_FPS.size());
}

inline size_t rec_format_rate_index(RecFormat f, size_t idx) noexcept {
    auto r = rec_format_rates(f);
    return std::min(idx, r.size() - 1);
}

inline const char* rec_format_ext(RecFormat f) noexcept {
    switch (f) {
        case RecFormat::mp4: return "mp4";
        case RecFormat::gif: return "gif";
        case RecFormat::wmv: return "wmv";
    }
    return "mp4";
}

enum class RecQuality : int32_t {
    auto_q = 0,
    small  = 1,
    high   = 2,
    custom = 3,
};

enum class Encoder {
    media_foundation,
    av_foundation,
};

inline uint32_t calc_bitrate(Encoder encoder, int32_t width, int32_t height, int32_t fps, RecQuality quality, int32_t kbps) noexcept {
    if (quality == RecQuality::custom) return static_cast<uint32_t>(kbps * 1000);
    int64_t pixels = static_cast<int64_t>(width) * height * fps;
    if (encoder == Encoder::av_foundation) {
        double factor = quality == RecQuality::small ? 0.045 : (quality == RecQuality::high ? 0.16 : 0.09);
        double v = std::max(300000.0, std::min(100000000.0, static_cast<double>(pixels) * factor));
        return static_cast<uint32_t>(v);
    }
    uint32_t standard = static_cast<uint32_t>(std::max<int64_t>(1000000, std::min<int64_t>(40000000, pixels / 10)));
    switch (quality) {
        case RecQuality::small: return standard / 2;
        case RecQuality::high:  return standard * 2;
        default:                return standard;
    }
}

} // namespace snip::record
