//
// ocr_http.cpp
//
// Common wire formats. Hosts provide HTTPS and in-memory PNG encoding.
// Only a selected engine can build a payload. Never send authentication
// material to the shared core or put it in request URLs.
//

#include "capture/ocr_http.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <string>

namespace snip::capture::ocr_http {

namespace {

constexpr std::array<const char*, 9> kLanguages = {
    "", "en", "zh-Hans", "zh-Hant", "ja", "ko", "fr", "de", "es",
};

constexpr std::array<const char*, 9> kSpace = {
    "auto", "eng", "chs", "cht", "jpn", "kor", "fre", "ger", "spa",
};

constexpr const char* kField = "--SnipLiteForm_72D9\r\nContent-Disposition: form-data; name=\"";
constexpr const char* kClose = "\r\n--SnipLiteForm_72D9--\r\n";

constexpr char kBase64Alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t base64_calc_size(size_t src_len) noexcept {
    return ((src_len + 2) / 3) * 4;
}

void base64_encode(uint8_t* dst, const uint8_t* src, size_t src_len) noexcept {
    size_t i = 0;
    size_t o = 0;
    while (i + 3 <= src_len) {
        const uint32_t v = (static_cast<uint32_t>(src[i]) << 16) |
                           (static_cast<uint32_t>(src[i + 1]) << 8) |
                           static_cast<uint32_t>(src[i + 2]);
        dst[o + 0] = static_cast<uint8_t>(kBase64Alphabet[(v >> 18) & 63]);
        dst[o + 1] = static_cast<uint8_t>(kBase64Alphabet[(v >> 12) & 63]);
        dst[o + 2] = static_cast<uint8_t>(kBase64Alphabet[(v >> 6) & 63]);
        dst[o + 3] = static_cast<uint8_t>(kBase64Alphabet[v & 63]);
        i += 3;
        o += 4;
    }
    const size_t rem = src_len - i;
    if (rem == 1) {
        const uint32_t v = static_cast<uint32_t>(src[i]) << 16;
        dst[o + 0] = static_cast<uint8_t>(kBase64Alphabet[(v >> 18) & 63]);
        dst[o + 1] = static_cast<uint8_t>(kBase64Alphabet[(v >> 12) & 63]);
        dst[o + 2] = '=';
        dst[o + 3] = '=';
    } else if (rem == 2) {
        const uint32_t v = (static_cast<uint32_t>(src[i]) << 16) |
                           (static_cast<uint32_t>(src[i + 1]) << 8);
        dst[o + 0] = static_cast<uint8_t>(kBase64Alphabet[(v >> 18) & 63]);
        dst[o + 1] = static_cast<uint8_t>(kBase64Alphabet[(v >> 12) & 63]);
        dst[o + 2] = static_cast<uint8_t>(kBase64Alphabet[(v >> 6) & 63]);
        dst[o + 3] = '=';
    }
}

// Strict RFC 8259 JSON parser matching Zig std.json + strict_json.zig.
struct JsonParser {
    const uint8_t* data = nullptr;
    size_t len = 0;
    size_t pos = 0;

    static constexpr int kMaxDepth = 128;

    void skip_ws() noexcept {
        while (pos < len) {
            const uint8_t c = data[pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos;
            } else {
                break;
            }
        }
    }

    bool eof() const noexcept { return pos >= len; }

    static bool hex_nibble(uint8_t c, uint16_t& out) noexcept {
        if (c >= '0' && c <= '9') { out = static_cast<uint16_t>(c - '0'); return true; }
        if (c >= 'a' && c <= 'f') { out = static_cast<uint16_t>(c - 'a' + 10); return true; }
        if (c >= 'A' && c <= 'F') { out = static_cast<uint16_t>(c - 'A' + 10); return true; }
        return false;
    }

    bool parse_hex4(uint16_t& out) noexcept {
        if (pos + 4 > len) return false;
        uint16_t val = 0;
        for (int i = 0; i < 4; ++i) {
            uint16_t nib = 0;
            if (!hex_nibble(data[pos + i], nib)) return false;
            val = static_cast<uint16_t>((val << 4) | nib);
        }
        pos += 4;
        out = val;
        return true;
    }

    static void append_utf8(std::string& dst, uint32_t cp) {
        if (cp <= 0x7Fu) {
            dst.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            dst.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            dst.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            dst.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool parse_string(std::string* out) {
        skip_ws();
        if (pos >= len || data[pos] != '"') return false;
        ++pos;
        if (out) out->clear();

        while (pos < len) {
            const uint8_t c = data[pos++];
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c != '\\') {
                if (out) out->push_back(static_cast<char>(c));
                continue;
            }
            if (pos >= len) return false;
            const uint8_t esc = data[pos++];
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
                    uint16_t u1 = 0;
                    if (!parse_hex4(u1)) return false;
                    uint32_t cp = u1;
                    if (u1 >= 0xD800 && u1 <= 0xDBFF) {
                        if (pos + 2 > len || data[pos] != '\\' || data[pos + 1] != 'u') return false;
                        pos += 2;
                        uint16_t u2 = 0;
                        if (!parse_hex4(u2)) return false;
                        if (u2 < 0xDC00 || u2 > 0xDFFF) return false;
                        cp = 0x10000u + ((static_cast<uint32_t>(u1 - 0xD800u) << 10) | static_cast<uint32_t>(u2 - 0xDC00u));
                    } else if (u1 >= 0xDC00 && u1 <= 0xDFFF) {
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

    bool parse_u32(uint32_t& out) noexcept {
        skip_ws();
        if (pos >= len) return false;
        const uint8_t first = data[pos];
        if (first < '0' || first > '9') return false;
        uint64_t val = 0;
        if (first == '0') {
            ++pos;
            if (pos < len && data[pos] >= '0' && data[pos] <= '9') return false;
        } else {
            while (pos < len && data[pos] >= '0' && data[pos] <= '9') {
                val = val * 10 + static_cast<uint64_t>(data[pos] - '0');
                if (val > 0xFFFFFFFFULL) return false;
                ++pos;
            }
        }
        // strict.Size rejects fractions or exponents (parseInt base 10 only).
        if (pos < len && (data[pos] == '.' || data[pos] == 'e' || data[pos] == 'E')) return false;
        out = static_cast<uint32_t>(val);
        return true;
    }

    bool parse_bool(bool& out) noexcept {
        skip_ws();
        if (pos + 4 <= len && std::memcmp(data + pos, "true", 4) == 0) {
            pos += 4;
            out = true;
            return true;
        }
        if (pos + 5 <= len && std::memcmp(data + pos, "false", 5) == 0) {
            pos += 5;
            out = false;
            return true;
        }
        return false;
    }

    bool skip_number() noexcept {
        if (pos < len && data[pos] == '-') ++pos;
        if (pos >= len) return false;
        if (data[pos] == '0') {
            ++pos;
        } else if (data[pos] >= '1' && data[pos] <= '9') {
            while (pos < len && data[pos] >= '0' && data[pos] <= '9') ++pos;
        } else {
            return false;
        }
        if (pos < len && data[pos] == '.') {
            ++pos;
            if (pos >= len || data[pos] < '0' || data[pos] > '9') return false;
            while (pos < len && data[pos] >= '0' && data[pos] <= '9') ++pos;
        }
        if (pos < len && (data[pos] == 'e' || data[pos] == 'E')) {
            ++pos;
            if (pos < len && (data[pos] == '+' || data[pos] == '-')) ++pos;
            if (pos >= len || data[pos] < '0' || data[pos] > '9') return false;
            while (pos < len && data[pos] >= '0' && data[pos] <= '9') ++pos;
        }
        return true;
    }

    bool skip_value(int depth) {
        if (depth > kMaxDepth) return false;
        skip_ws();
        if (pos >= len) return false;
        const uint8_t c = data[pos];
        if (c == '"') {
            return parse_string(nullptr);
        }
        if (c == '{') {
            ++pos;
            skip_ws();
            if (pos < len && data[pos] == '}') {
                ++pos;
                return true;
            }
            for (;;) {
                if (!parse_string(nullptr)) return false;
                skip_ws();
                if (pos >= len || data[pos] != ':') return false;
                ++pos;
                if (!skip_value(depth + 1)) return false;
                skip_ws();
                if (pos >= len) return false;
                if (data[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (data[pos] == '}') {
                    ++pos;
                    return true;
                }
                return false;
            }
        }
        if (c == '[') {
            ++pos;
            skip_ws();
            if (pos < len && data[pos] == ']') {
                ++pos;
                return true;
            }
            for (;;) {
                if (!skip_value(depth + 1)) return false;
                skip_ws();
                if (pos >= len) return false;
                if (data[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (data[pos] == ']') {
                    ++pos;
                    return true;
                }
                return false;
            }
        }
        if (c == 't') {
            if (pos + 4 <= len && std::memcmp(data + pos, "true", 4) == 0) { pos += 4; return true; }
            return false;
        }
        if (c == 'f') {
            if (pos + 5 <= len && std::memcmp(data + pos, "false", 5) == 0) { pos += 5; return true; }
            return false;
        }
        if (c == 'n') {
            if (pos + 4 <= len && std::memcmp(data + pos, "null", 4) == 0) { pos += 4; return true; }
            return false;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return skip_number();
        }
        return false;
    }

    template <typename Fn>
    bool parse_object(Fn&& on_field) {
        skip_ws();
        if (pos >= len || data[pos] != '{') return false;
        ++pos;
        skip_ws();
        if (pos < len && data[pos] == '}') {
            ++pos;
            return true;
        }
        std::string key;
        for (;;) {
            if (!parse_string(&key)) return false;
            skip_ws();
            if (pos >= len || data[pos] != ':') return false;
            ++pos;
            if (!on_field(key)) return false;
            skip_ws();
            if (pos >= len) return false;
            if (data[pos] == ',') {
                ++pos;
                continue;
            }
            if (data[pos] == '}') {
                ++pos;
                return true;
            }
            return false;
        }
    }

    template <typename Fn>
    bool parse_array(Fn&& on_elem) {
        skip_ws();
        if (pos >= len || data[pos] != '[') return false;
        ++pos;
        skip_ws();
        if (pos < len && data[pos] == ']') {
            ++pos;
            return true;
        }
        size_t index = 0;
        for (;;) {
            if (!on_elem(index)) return false;
            ++index;
            skip_ws();
            if (pos >= len) return false;
            if (data[pos] == ',') {
                ++pos;
                continue;
            }
            if (data[pos] == ']') {
                ++pos;
                return true;
            }
            return false;
        }
    }
};

bool parse_umi(JsonParser& p, std::string& result) {
    bool has_code = false;
    bool has_data = false;
    uint32_t code = 0;
    std::string text;
    const bool ok = p.parse_object([&](const std::string& key) -> bool {
        if (key == "code") {
            if (has_code) return false;
            has_code = true;
            return p.parse_u32(code);
        }
        if (key == "data") {
            if (has_data) return false;
            has_data = true;
            return p.parse_string(&text);
        }
        return p.skip_value(1);
    });
    if (!ok || !has_code || !has_data || code != 100) return false;
    result = std::move(text);
    return true;
}

bool parse_space(JsonParser& p, std::string& result) {
    bool has_results = false;
    bool has_errored = false;
    bool errored = true;
    size_t count = 0;
    std::string text;
    const bool ok = p.parse_object([&](const std::string& key) -> bool {
        if (key == "IsErroredOnProcessing") {
            if (has_errored) return false;
            has_errored = true;
            return p.parse_bool(errored);
        }
        if (key == "ParsedResults") {
            if (has_results) return false;
            has_results = true;
            return p.parse_array([&](size_t idx) -> bool {
                count = idx + 1;
                bool has_parsed_text = false;
                std::string elem_text;
                const bool elem_ok = p.parse_object([&](const std::string& ek) -> bool {
                    if (ek == "ParsedText") {
                        if (has_parsed_text) return false;
                        has_parsed_text = true;
                        return p.parse_string(&elem_text);
                    }
                    return p.skip_value(2);
                });
                if (!elem_ok || !has_parsed_text) return false;
                if (idx == 0) text = std::move(elem_text);
                return true;
            });
        }
        return p.skip_value(1);
    });
    if (!ok || !has_results || !has_errored || errored || count != 1) return false;
    result = std::move(text);
    return true;
}

bool parse_vision(JsonParser& p, std::string& result) {
    bool has_responses = false;
    size_t count = 0;
    std::string text;
    const bool ok = p.parse_object([&](const std::string& key) -> bool {
        if (key == "responses") {
            if (has_responses) return false;
            has_responses = true;
            return p.parse_array([&](size_t idx) -> bool {
                count = idx + 1;
                bool has_fta = false;
                std::string elem_text;
                const bool elem_ok = p.parse_object([&](const std::string& ek) -> bool {
                    if (ek == "fullTextAnnotation") {
                        if (has_fta) return false;
                        has_fta = true;
                        bool has_text = false;
                        const bool fta_ok = p.parse_object([&](const std::string& fk) -> bool {
                            if (fk == "text") {
                                if (has_text) return false;
                                has_text = true;
                                return p.parse_string(&elem_text);
                            }
                            return p.skip_value(3);
                        });
                        return fta_ok && has_text;
                    }
                    return p.skip_value(2);
                });
                if (!elem_ok || !has_fta) return false;
                if (idx == 0) text = std::move(elem_text);
                return true;
            });
        }
        return p.skip_value(1);
    });
    if (!ok || !has_responses || count != 1) return false;
    result = std::move(text);
    return true;
}

} // namespace

size_t payload(uint8_t engine, uint8_t lang, bool accurate, std::span<const uint8_t> png, std::span<uint8_t> out) noexcept {
    if (png.empty() || png.size() > 16u * 1024u * 1024u || lang >= kLanguages.size()) return 0;

    char buf[512];
    std::string_view prefix;
    std::string_view suffix;

    switch (engine) {
        case 4:
            prefix = "{\"options\":{\"data.format\":\"text\"},\"base64\":\"";
            suffix = "\"}";
            break;
        case 5: {
            const int n = std::snprintf(
                buf, sizeof(buf),
                "%slanguage\"\r\n\r\n%s\r\n%sOCREngine\"\r\n\r\n%s\r\n%sbase64Image\"\r\n\r\ndata:image/png;base64,",
                kField, kSpace[lang], kField, accurate ? "3" : "2", kField);
            if (n < 0 || static_cast<size_t>(n) >= sizeof(buf)) return 0;
            prefix = std::string_view(buf, static_cast<size_t>(n));
            suffix = kClose;
            break;
        }
        case 6: {
            const char* quote = (lang == 0) ? "" : "\"";
            const int n = std::snprintf(
                buf, sizeof(buf),
                "{\"requests\":[{\"features\":[{\"type\":\"%sTEXT_DETECTION\"}],\"imageContext\":{\"languageHints\":[%s%s%s]},\"image\":{\"content\":\"",
                accurate ? "DOCUMENT_" : "", quote, kLanguages[lang], quote);
            if (n < 0 || static_cast<size_t>(n) >= sizeof(buf)) return 0;
            prefix = std::string_view(buf, static_cast<size_t>(n));
            suffix = "\"}}]}";
            break;
        }
        default:
            return 0;
    }

    const size_t b64_len = base64_calc_size(png.size());
    const size_t n = prefix.size() + b64_len;
    if (n + suffix.size() > out.size()) return 0;

    std::memcpy(out.data(), prefix.data(), prefix.size());
    base64_encode(out.data() + prefix.size(), png.data(), png.size());
    std::memcpy(out.data() + n, suffix.data(), suffix.size());
    return n + suffix.size();
}

size_t reply(uint8_t engine, std::span<const uint8_t> json, std::span<char> out) noexcept {
    if (json.empty() || json.size() > 4u * 1024u * 1024u) return 0;
    if (!utf8_valid(std::string_view(reinterpret_cast<const char*>(json.data()), json.size()))) return 0;

    try {
        JsonParser p{json.data(), json.size(), 0};
        std::string result;
        bool ok = false;
        switch (engine) {
            case 4: ok = parse_umi(p, result); break;
            case 5: ok = parse_space(p, result); break;
            case 6: ok = parse_vision(p, result); break;
            default: return 0;
        }
        if (!ok) return 0;
        p.skip_ws();
        if (!p.eof()) return 0;

        if (result.size() > out.size()) return 0;
        if (result.find('\0') != std::string::npos) return 0;
        if (!result.empty()) {
            std::memcpy(out.data(), result.data(), result.size());
        }
        return result.size();
    } catch (...) {
        return 0;
    }
}

} // namespace snip::capture::ocr_http

extern "C" size_t snip_ocr_payload(
    uint8_t engine,
    uint8_t lang,
    bool accurate,
    const uint8_t* png,
    size_t size,
    uint8_t* out,
    size_t capacity) {
    if (!png || !out) return 0;
    return snip::capture::ocr_http::payload(engine, lang, accurate, {png, size}, {out, capacity});
}

extern "C" size_t snip_ocr_reply(
    uint8_t engine,
    const uint8_t* json,
    size_t size,
    char* out,
    size_t capacity) {
    if (!json || !out || size == 0 || size > 4u * 1024u * 1024u) return 0;
    return snip::capture::ocr_http::reply(engine, {json, size}, {out, capacity});
}
