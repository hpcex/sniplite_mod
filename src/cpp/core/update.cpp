#include "core/update.hpp"

#include "core/config.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace snip::update {

namespace {

constexpr std::string_view kTagPrefix = "https://github.com/MrTangLuyao/sniplite/releases/tag/";

// Reject prereleases, trailing paths and oversized version components.
constexpr std::optional<uint64_t> parse_version(std::string_view text) noexcept {
    uint64_t value = 0;
    size_t pos = 0;
    bool more = true;
    for (size_t index = 0; index < 3; ++index) {
        if (!more) {
            return (index == 2) ? std::optional<uint64_t>(value << 16) : std::nullopt;
        }
        size_t dot = text.find('.', pos);
        std::string_view field = (dot == std::string_view::npos) ? text.substr(pos) : text.substr(pos, dot - pos);
        if (dot == std::string_view::npos) {
            more = false;
        } else {
            pos = dot + 1;
        }
        if (field.empty() || field.size() > 5 || (field.size() > 1 && field[0] == '0')) return std::nullopt;
        uint32_t n = 0;
        for (char c : field) {
            if (c < '0' || c > '9') return std::nullopt;
            n = n * 10u + static_cast<uint32_t>(c - '0');
        }
        if (n > 65535u) return std::nullopt;
        value = (value << 16) | n;
    }
    return more ? std::nullopt : std::optional<uint64_t>(value);
}

Status check_from(std::string_view current, std::string_view location, char result[24]) noexcept {
    result[0] = '\0';
    if (location.size() <= kTagPrefix.size() + 1) return Status::invalid;
    if (!location.starts_with(kTagPrefix) || location[kTagPrefix.size()] != 'v') return Status::invalid;
    std::string_view tag = location.substr(kTagPrefix.size());
    if (tag.size() >= 24) return Status::invalid;
    auto remote = parse_version(tag.substr(1));
    auto local = parse_version(current);
    if (!remote || !local) return Status::invalid;
    std::memcpy(result, tag.data(), tag.size());
    result[tag.size()] = '\0';
    return (*remote <= *local) ? Status::latest : Status::available;
}

inline int hex_val(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

// Strict RFC 8259 JSON parser tailored for GitHub release metadata.
struct JsonReader {
    std::string_view s;
    size_t pos = 0;
    int depth = 0;
    static constexpr int kMaxDepth = 64;

    void skip_ws() noexcept {
        while (pos < s.size()) {
            char c = s[pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos;
            else break;
        }
    }

    bool consume(char ch) noexcept {
        skip_ws();
        if (pos < s.size() && s[pos] == ch) {
            ++pos;
            return true;
        }
        return false;
    }

    bool peek(char ch) noexcept {
        skip_ws();
        return pos < s.size() && s[pos] == ch;
    }

    bool parse_hex4(uint32_t& out) noexcept {
        if (pos + 4 > s.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            int d = hex_val(s[pos + i]);
            if (d < 0) return false;
            v = (v << 4) | static_cast<uint32_t>(d);
        }
        pos += 4;
        out = v;
        return true;
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool parse_string(std::string* out) {
        skip_ws();
        if (pos >= s.size() || s[pos] != '"') return false;
        ++pos;
        if (out) out->clear();
        while (pos < s.size()) {
            unsigned char c = static_cast<unsigned char>(s[pos++]);
            if (c == '"') return true;
            if (c < 0x20u) return false;
            if (c != '\\') {
                if (out) out->push_back(static_cast<char>(c));
                continue;
            }
            if (pos >= s.size()) return false;
            char esc = s[pos++];
            switch (esc) {
                case '"':  if (out) out->push_back('"'); break;
                case '\\': if (out) out->push_back('\\'); break;
                case '/':  if (out) out->push_back('/'); break;
                case 'b':  if (out) out->push_back('\b'); break;
                case 'f':  if (out) out->push_back('\f'); break;
                case 'n':  if (out) out->push_back('\n'); break;
                case 'r':  if (out) out->push_back('\r'); break;
                case 't':  if (out) out->push_back('\t'); break;
                case 'u': {
                    uint32_t u1 = 0;
                    if (!parse_hex4(u1)) return false;
                    uint32_t cp = u1;
                    if (u1 >= 0xD800u && u1 <= 0xDBFFu) {
                        if (pos + 2 > s.size() || s[pos] != '\\' || s[pos + 1] != 'u') return false;
                        pos += 2;
                        uint32_t u2 = 0;
                        if (!parse_hex4(u2) || u2 < 0xDC00u || u2 > 0xDFFFu) return false;
                        cp = 0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
                    } else if (u1 >= 0xDC00u && u1 <= 0xDFFFu) {
                        return false;
                    }
                    if (out) append_utf8(*out, cp);
                    break;
                }
                default:
                    return false;
            }
        }
        return false;
    }

    bool parse_bool(bool& out) noexcept {
        skip_ws();
        if (s.substr(pos).starts_with("true")) {
            pos += 4;
            out = true;
            return true;
        }
        if (s.substr(pos).starts_with("false")) {
            pos += 5;
            out = false;
            return true;
        }
        return false;
    }

    bool parse_null() noexcept {
        skip_ws();
        if (s.substr(pos).starts_with("null")) {
            pos += 4;
            return true;
        }
        return false;
    }

    // Strict unsigned 32-bit decimal integer (no fraction, no exponent, no sign).
    bool parse_u32(uint32_t& out) noexcept {
        skip_ws();
        if (pos >= s.size()) return false;
        size_t start = pos;
        if (s[pos] == '0') {
            ++pos;
        } else if (s[pos] >= '1' && s[pos] <= '9') {
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        } else {
            return false;
        }
        if (pos < s.size() && (s[pos] == '.' || s[pos] == 'e' || s[pos] == 'E' || (s[pos] >= '0' && s[pos] <= '9'))) {
            return false;
        }
        uint64_t val = 0;
        for (size_t i = start; i < pos; ++i) {
            val = val * 10u + static_cast<uint64_t>(s[i] - '0');
            if (val > 0xFFFFFFFFull) return false;
        }
        out = static_cast<uint32_t>(val);
        return true;
    }

    bool skip_number() noexcept {
        skip_ws();
        if (pos < s.size() && s[pos] == '-') ++pos;
        if (pos >= s.size()) return false;
        if (s[pos] == '0') {
            ++pos;
        } else if (s[pos] >= '1' && s[pos] <= '9') {
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        } else {
            return false;
        }
        if (pos < s.size() && s[pos] == '.') {
            ++pos;
            if (pos >= s.size() || s[pos] < '0' || s[pos] > '9') return false;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        }
        if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
            ++pos;
            if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
            if (pos >= s.size() || s[pos] < '0' || s[pos] > '9') return false;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        }
        return true;
    }

    bool skip_value() {
        skip_ws();
        if (pos >= s.size()) return false;
        char c = s[pos];
        if (c == '"') return parse_string(nullptr);
        if (c == 't' || c == 'f') {
            bool b = false;
            return parse_bool(b);
        }
        if (c == 'n') return parse_null();
        if (c == '-' || (c >= '0' && c <= '9')) return skip_number();
        if (c == '[') {
            if (++depth > kMaxDepth) return false;
            ++pos;
            if (consume(']')) {
                --depth;
                return true;
            }
            while (true) {
                if (!skip_value()) return false;
                if (consume(']')) break;
                if (!consume(',')) return false;
            }
            --depth;
            return true;
        }
        if (c == '{') {
            if (++depth > kMaxDepth) return false;
            ++pos;
            if (consume('}')) {
                --depth;
                return true;
            }
            while (true) {
                if (!parse_string(nullptr)) return false;
                if (!consume(':')) return false;
                if (!skip_value()) return false;
                if (consume('}')) break;
                if (!consume(',')) return false;
            }
            --depth;
            return true;
        }
        return false;
    }
};

struct AssetEntry {
    std::string name;
    uint32_t size = 0;
    std::optional<std::string> digest;
};

struct Release {
    std::string tag_name;
    bool draft = false;
    bool prerelease = false;
    std::vector<AssetEntry> assets;
};

bool parse_asset(JsonReader& r, AssetEntry& out) {
    if (!r.consume('{')) return false;
    bool has_name = false;
    bool has_size = false;
    bool has_digest = false;
    if (!r.peek('}')) {
        std::string key;
        while (true) {
            if (!r.parse_string(&key)) return false;
            if (!r.consume(':')) return false;
            if (key == "name") {
                if (has_name || !r.parse_string(&out.name)) return false;
                has_name = true;
            } else if (key == "size") {
                if (has_size || !r.parse_u32(out.size)) return false;
                has_size = true;
            } else if (key == "digest") {
                if (has_digest) return false;
                has_digest = true;
                if (r.parse_null()) {
                    out.digest = std::nullopt;
                } else {
                    std::string d;
                    if (!r.parse_string(&d)) return false;
                    out.digest = std::move(d);
                }
            } else {
                if (!r.skip_value()) return false;
            }
            if (r.consume('}')) break;
            if (!r.consume(',')) return false;
        }
    } else {
        ++r.pos;
    }
    return has_name && has_size;
}

bool parse_release(std::string_view json, Release& out) {
    JsonReader r{ json, 0, 0 };
    if (!r.consume('{')) return false;
    bool has_tag = false;
    bool has_draft = false;
    bool has_prerelease = false;
    bool has_assets = false;
    if (!r.peek('}')) {
        std::string key;
        while (true) {
            if (!r.parse_string(&key)) return false;
            if (!r.consume(':')) return false;
            if (key == "tag_name") {
                if (has_tag || !r.parse_string(&out.tag_name)) return false;
                has_tag = true;
            } else if (key == "draft") {
                if (has_draft || !r.parse_bool(out.draft)) return false;
                has_draft = true;
            } else if (key == "prerelease") {
                if (has_prerelease || !r.parse_bool(out.prerelease)) return false;
                has_prerelease = true;
            } else if (key == "assets") {
                if (has_assets || !r.consume('[')) return false;
                has_assets = true;
                if (!r.consume(']')) {
                    while (true) {
                        AssetEntry entry{};
                        if (!parse_asset(r, entry)) return false;
                        out.assets.push_back(std::move(entry));
                        if (r.consume(']')) break;
                        if (!r.consume(',')) return false;
                    }
                }
            } else {
                if (!r.skip_value()) return false;
            }
            if (r.consume('}')) break;
            if (!r.consume(',')) return false;
        }
    } else {
        ++r.pos;
    }
    r.skip_ws();
    if (r.pos != r.s.size()) return false;
    return has_tag && has_draft && has_prerelease && has_assets;
}

} // namespace

Status check_release(std::string_view location, char result[24]) noexcept {
    return check_from(config::kVersion, location, result);
}

bool State::running() const noexcept {
    return status == Status::checking || status == Status::downloading;
}

bool State::ready() const noexcept {
    return tag[0] != '\0' && !running();
}

bool State::begin(bool install, char out_tag[24]) noexcept {
    if (running() || (install && !ready())) return false;
    if (!install) tag[0] = '\0';
    std::memcpy(out_tag, tag, 24);
    status = install ? Status::downloading : Status::checking;
    return true;
}

Status State::checked(std::string_view location) noexcept {
    Status st = check_release(location, tag);
    if (st != Status::available) tag[0] = '\0';
    return st;
}

std::string_view State::description(i18n::Locale l) noexcept {
    using Id = i18n::StringId;
    switch (status) {
        case Status::idle:          return l.tr(Id::save_your_pins_before_updating);
        case Status::checking:      return l.tr(Id::checking_for_updates);
        case Status::available: {
            std::string_view msg = l.tr(Id::new_version_available);
            size_t tag_len = strnlen(tag, sizeof(tag));
            int n = std::snprintf(line, sizeof(line), "%.*s  %.*s",
                                  static_cast<int>(msg.size()), msg.data(),
                                  static_cast<int>(tag_len), tag);
            if (n < 0) return {};
            size_t len = static_cast<size_t>(n);
            if (len >= sizeof(line)) len = sizeof(line) - 1;
            return std::string_view(line, len);
        }
        case Status::latest:        return l.tr(Id::you_re_up_to_date);
        case Status::downloading:   return l.tr(Id::downloading_and_verifying);
        case Status::network_error: return l.tr(Id::update_unavailable_check_your_connection);
        case Status::invalid:       return l.tr(Id::missing_or_invalid_update_try);
        case Status::busy:          return l.tr(Id::finish_capture_or_recording_and);
        case Status::install_error: return l.tr(Id::cannot_install_check_folder_permissions);
    }
    return {};
}

uint32_t asset(std::string_view json, std::string_view tag, std::string_view name, uint8_t sha[32]) noexcept {
    try {
        Release release{};
        if (!parse_release(json, release)) return 0;
        if (tag != release.tag_name || release.draft || release.prerelease) return 0;
        uint32_t size = 0;
        for (const auto& a : release.assets) {
            if (name != a.name) continue;
            if (!a.digest) return 0;
            const std::string& digest = *a.digest;
            if (size != 0 || a.size < 32768u || a.size > 16u * 1024u * 1024u) return 0;
            if (digest.size() != 71 || !std::string_view(digest).starts_with("sha256:")) return 0;
            for (size_t i = 0; i < 32; ++i) {
                int hi = hex_val(digest[7 + i * 2]);
                int lo = hex_val(digest[7 + i * 2 + 1]);
                if (hi < 0 || lo < 0) return 0;
                sha[i] = static_cast<uint8_t>((hi << 4) | lo);
            }
            size = a.size;
        }
        return size;
    } catch (...) {
        return 0;
    }
}

} // namespace snip::update
