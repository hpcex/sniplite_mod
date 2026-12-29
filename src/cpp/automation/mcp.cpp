//
// src/cpp/automation/mcp.cpp
//
// Pure C++20 port of src/automation/mcp.zig (MCP JSON-RPC 2.0 stdio bridge).
//

#include "features.hpp"
#include "platform_types.hpp"
#include "core/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#if SNIP_HAS_MCP

namespace {

struct Result {
    uint8_t* image = nullptr;
    size_t size = 0;
    char json[65536]{};
};

} // namespace

extern "C" bool snip_mcp_exchange(int argc, const char* const* argv, const char* caller, bool snapshot, Result* result);
extern "C" bool snip_mcp_write(const char* data, size_t n);

namespace snip::mcp {

static constexpr std::string_view kToolsJson = R"JSON({"tools":[{"name":"sniplite_status","description":"Query the resident instance, hotkeys, pins, capture and recording state.","inputSchema":{"type":"object","properties":{},"required":[],"additionalProperties":false}},{"name":"sniplite_capture","description":"Take a screenshot and return its PNG. Optional out saves to a local file instead. Use interactive to open the editor without waiting.","inputSchema":{"type":"object","properties":{"rect":{"type":"string","description":"Desktop pixels: x,y,width,height. A recording must fit on one display."},"out":{"type":"string","description":"New absolute file path. Existing files are never replaced."},"interactive":{"type":"boolean"},"clip":{"type":"boolean"},"pin":{"type":"boolean"}},"required":[],"additionalProperties":false}},{"name":"sniplite_pin","description":"Pin an image file or the current clipboard as a floating window.","inputSchema":{"type":"object","properties":{"image":{"type":"string","description":"Local image path"}},"required":[],"additionalProperties":false}},{"name":"sniplite_pins","description":"Act on the latest pin. restore reopens a closed pin. last pins the previous capture. toggle hides or shows all.","inputSchema":{"type":"object","properties":{"action":{"type":"string","enum":["copy","save","edit","reset","close","restore","last","text","thumbnail","toggle","ocr"]},"allow_network":{"type":"boolean","description":"Authorize the configured network provider for this OCR action only."}},"required":["action"],"additionalProperties":false}},{"name":"sniplite_edit","description":"Select a tool or perform an action on a settled selection in the open editor.","inputSchema":{"type":"object","properties":{"action":{"type":"string","enum":["rect","ellipse","line","arrow","pen","marker","mosaic","text","number","spot","lens","undo","redo","pin","copy","save","cancel","long","ocr","ocr-copy","record"]},"allow_network":{"type":"boolean","description":"Authorize the configured network provider for this OCR action only."}},"required":["action"],"additionalProperties":false}},{"name":"sniplite_record","description":"Start on the primary display or rect. select opens the region picker. Recordings use MP4 or GIF and stop asynchronously. Status 0 idle, -1 busy, 1 running, 2 paused, 3 stop only.","inputSchema":{"type":"object","properties":{"action":{"type":"string","enum":["start","select","stop","pause","resume","status"]},"rect":{"type":"string","description":"Desktop pixels: x,y,width,height. A recording must fit on one display."},"out":{"type":"string","description":"New absolute file path. Existing files are never replaced."},"gif":{"type":"boolean"}},"required":["action"],"additionalProperties":false}},{"name":"sniplite_ocr","description":"Return recognized text from one local image, screen rect, full display, or open selection. Omit the source to open the interactive picker. Use network providers only with explicit permission.","inputSchema":{"type":"object","properties":{"image":{"type":"string","description":"Local image path"},"rect":{"type":"string","description":"x,y,width,height in desktop pixels"},"full":{"type":"boolean"},"selection":{"type":"boolean"},"copy":{"type":"boolean"},"allow_network":{"type":"boolean","description":"Explicitly authorize the configured remote service for this image."}},"required":[],"additionalProperties":false}},{"name":"sniplite_long","description":"Open the scrolling capture region picker.","inputSchema":{"type":"object","properties":{},"required":[],"additionalProperties":false}},{"name":"sniplite_pick","description":"Open the screen color picker.","inputSchema":{"type":"object","properties":{},"required":[],"additionalProperties":false}},{"name":"sniplite_settings","description":"Show a preferences page.","inputSchema":{"type":"object","properties":{"page":{"type":"string","enum":["general","capture","pin","record","picker","ocr","hotkeys","about"]}},"required":[],"additionalProperties":false}},{"name":"sniplite_save_window","description":"Save the foreground window to the default screenshot folder.","inputSchema":{"type":"object","properties":{},"required":[],"additionalProperties":false}},{"name":"sniplite_save_screen","description":"Save the current display to the default screenshot folder.","inputSchema":{"type":"object","properties":{},"required":[],"additionalProperties":false}},{"name":"sniplite_select","description":"Open an editable rectangle on one display. Then call draw, edit, or export.","inputSchema":{"type":"object","properties":{"rect":{"type":"string","description":"Desktop pixels x,y,width,height"}},"required":["rect"],"additionalProperties":false}},{"name":"sniplite_draw","description":"Add an editable annotation to the active selection. Coordinates are pixels relative to its top left.","inputSchema":{"type":"object","properties":{"tool":{"type":"string","enum":["rect","ellipse","line","arrow","pen","marker","mosaic","text","number","spot","lens"]},"points":{"type":"string","description":"x,y for text or number. Otherwise x1,y1,x2,y2 in selection pixels."},"color":{"type":"string","description":"RRGGBB hexadecimal, without #"},"size":{"type":"string","description":"Stroke or font size in logical pixels, 1 to 128"},"text":{"type":"string","description":"Text or number caption"},"bend":{"type":"string","description":"Line or arrow curve offset dx,dy"},"fill":{"type":"boolean","description":"Solid rectangle or ellipse"}},"required":["tool","points"],"additionalProperties":false}},{"name":"sniplite_export","description":"Return the edited selection as PNG or save a copy. Keeps the editor open.","inputSchema":{"type":"object","properties":{"out":{"type":"string","description":"New local file path"}},"required":[],"additionalProperties":false}}]})JSON";

// Minimal RFC 8259 JSON Value & Parser
struct JsonValue;
using JsonObject = std::vector<std::pair<std::string, JsonValue>>;
using JsonArray  = std::vector<JsonValue>;

struct JsonValue {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool bval = false;
    std::string sval; // holds string or raw number string
    JsonArray aval;
    JsonObject oval;

    const JsonValue* get(std::string_view key) const {
        if (kind != Kind::Object) return nullptr;
        for (const auto& kv : oval) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    std::string_view str_field(std::string_view key) const {
        const JsonValue* v = get(key);
        if (v && v->kind == Kind::String) return v->sval;
        return {};
    }
};

struct JsonParser {
    std::string_view s;
    size_t i = 0;

    void ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool hex4(uint32_t& out) {
        if (i + 4 > s.size()) return false;
        out = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            uint32_t d = 0;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = 10 + (c - 'a');
            else if (c >= 'A' && c <= 'F') d = 10 + (c - 'A');
            else return false;
            out = (out << 4) | d;
        }
        return true;
    }

    bool parse_string(std::string& out) {
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        out.clear();
        while (i < s.size()) {
            unsigned char c = static_cast<unsigned char>(s[i++]);
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (i >= s.size()) return false;
            char esc = s[i++];
            switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (i + 2 > s.size() || s[i] != '\\' || s[i + 1] != 'u') return false;
                        i += 2;
                        uint32_t lo = 0;
                        if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
                        cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return false;
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }

    bool parse_value(JsonValue& out, int depth = 0) {
        if (depth > 32) return false;
        ws();
        if (i >= s.size()) return false;
        char c = s[i];
        if (c == '"') {
            out.kind = JsonValue::Kind::String;
            return parse_string(out.sval);
        }
        if (c == '{') {
            ++i;
            out.kind = JsonValue::Kind::Object;
            ws();
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            while (true) {
                ws();
                std::string key;
                if (!parse_string(key)) return false;
                ws();
                if (i >= s.size() || s[i] != ':') return false;
                ++i;
                JsonValue val;
                if (!parse_value(val, depth + 1)) return false;
                bool replaced = false;
                for (auto& kv : out.oval) {
                    if (kv.first == key) { kv.second = std::move(val); replaced = true; break; }
                }
                if (!replaced) out.oval.emplace_back(std::move(key), std::move(val));
                ws();
                if (i >= s.size()) return false;
                if (s[i] == '}') { ++i; return true; }
                if (s[i] != ',') return false;
                ++i;
            }
        }
        if (c == '[') {
            ++i;
            out.kind = JsonValue::Kind::Array;
            ws();
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            while (true) {
                JsonValue val;
                if (!parse_value(val, depth + 1)) return false;
                out.aval.push_back(std::move(val));
                ws();
                if (i >= s.size()) return false;
                if (s[i] == ']') { ++i; return true; }
                if (s[i] != ',') return false;
                ++i;
            }
        }
        if (s.substr(i, 4) == "true")  { i += 4; out.kind = JsonValue::Kind::Bool; out.bval = true;  return true; }
        if (s.substr(i, 5) == "false") { i += 5; out.kind = JsonValue::Kind::Bool; out.bval = false; return true; }
        if (s.substr(i, 4) == "null")  { i += 4; out.kind = JsonValue::Kind::Null; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = i;
            if (s[i] == '-') ++i;
            if (i >= s.size()) return false;
            if (s[i] == '0') {
                ++i;
            } else if (s[i] >= '1' && s[i] <= '9') {
                while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
            } else {
                return false;
            }
            if (i < s.size() && s[i] == '.') {
                ++i;
                if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
                while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
            }
            if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
                ++i;
                if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
                if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
                while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
            }
            out.kind = JsonValue::Kind::Number;
            out.sval.assign(s.substr(start, i - start));
            return true;
        }
        return false;
    }

    bool parse_root(JsonValue& out) {
        if (!parse_value(out, 0)) return false;
        ws();
        return i == s.size();
    }
};

static std::string json_quote(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    static const char hex[] = "0123456789abcdef";
    for (unsigned char c : text) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out.push_back(hex[c >> 4]);
                    out.push_back(hex[c & 0xF]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

static bool emit(std::string_view text) {
    return snip_mcp_write(text.data(), text.size());
}

static bool emit_fail(std::string_view code, std::string_view desc) {
    return emit(",\"error\":{\"code\":") && emit(code) && emit(",\"message\":\"") && emit(desc) && emit("\"}}\n");
}

static bool emit_result(std::string_view body) {
    return emit(",\"result\":") && emit(body) && emit("}\n");
}

static char g_caller[161]{};
static bool g_initialized = false;
static bool g_ready = false;

static bool handle_initialize(const JsonValue* params) {
    std::string_view requested = params ? params->str_field("protocolVersion") : std::string_view{};
    std::string_view protocol = "2025-11-25";
    for (std::string_view v : {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"}) {
        if (requested == v) { protocol = v; break; }
    }
    std::string_view name;
    if (params) {
        if (const JsonValue* ci = params->get("clientInfo")) name = ci->str_field("name");
    }
    size_t len = std::min<size_t>(name.size(), 76);
    while (len > 0 && len < name.size() && (static_cast<uint8_t>(name[len]) & 0xC0) == 0x80) --len;
    for (size_t k = 0; k < len; ++k) {
        unsigned char c = static_cast<unsigned char>(name[k]);
        g_caller[k] = (c < ' ' || c == 127) ? ' ' : static_cast<char>(c);
    }
    g_caller[len] = '\0';
    g_initialized = true;
    g_ready = false;

    std::string body = "{\"protocolVersion\":";
    body += json_quote(protocol);
    body += ",\"capabilities\":{\"tools\":{\"listChanged\":false}},\"serverInfo\":{\"name\":\"sniplite\",\"version\":";
    body += json_quote(version::number);
    body += "}}";
    return emit_result(body);
}

enum class Tool {
    status, capture, pin, pins, edit, record, ocr, long_shot, pick, settings,
    save_window, save_screen, select, draw, export_image
};

static bool parse_tool(std::string_view name, Tool& out) {
    if (name.rfind("sniplite_", 0) != 0) return false;
    if (name == "sniplite_export") { out = Tool::export_image; return true; }
    std::string_view tail = name.substr(9);
    struct Pair { std::string_view n; Tool t; };
    static constexpr Pair kMap[] = {
        {"status", Tool::status}, {"capture", Tool::capture}, {"pin", Tool::pin},
        {"pins", Tool::pins}, {"edit", Tool::edit}, {"record", Tool::record},
        {"ocr", Tool::ocr}, {"long", Tool::long_shot}, {"pick", Tool::pick},
        {"settings", Tool::settings}, {"save_window", Tool::save_window},
        {"save_screen", Tool::save_screen}, {"select", Tool::select}, {"draw", Tool::draw},
    };
    for (const auto& p : kMap) {
        if (tail == p.n) { out = p.t; return true; }
    }
    return false;
}

struct Command {
    std::vector<std::string> storage;
    std::vector<const char*> argv;
    bool snapshot = false;

    void append(std::string s) {
        storage.push_back(std::move(s));
    }

    void finalize() {
        argv.clear();
        argv.reserve(storage.size());
        for (const auto& s : storage) argv.push_back(s.c_str());
    }

    bool parse(const JsonValue* params) {
        if (!params) return false;
        Tool t{};
        if (!parse_tool(params->str_field("name"), t)) return false;
        const JsonValue* args = params->get("arguments");
        if (args && args->kind != JsonValue::Kind::Object && args->kind != JsonValue::Kind::Null) return false;

        std::vector<std::string_view> keys;
        switch (t) {
            case Tool::capture:      keys = {"rect", "out", "interactive", "clip", "pin"}; break;
            case Tool::record:       keys = {"action", "rect", "gif", "out"}; break;
            case Tool::select:       keys = {"rect"}; break;
            case Tool::draw:         keys = {"tool", "points", "color", "size", "text", "bend", "fill"}; break;
            case Tool::export_image: keys = {"out"}; break;
            case Tool::pin:          keys = {"image"}; break;
            case Tool::pins:
            case Tool::edit:         keys = {"action", "allow_network"}; break;
            case Tool::settings:     keys = {"page"}; break;
            case Tool::ocr:          keys = {"image", "rect", "full", "selection", "copy", "allow_network"}; break;
            default: break;
        }

        if (args && args->kind == JsonValue::Kind::Object) {
            for (const auto& kv : args->oval) {
                if (std::find(keys.begin(), keys.end(), kv.first) == keys.end()) return false;
            }
        }

        auto arg_str = [&](std::string_view k) -> std::string_view {
            return (args && args->kind == JsonValue::Kind::Object) ? args->str_field(k) : std::string_view{};
        };

        if ((t == Tool::record || t == Tool::pins || t == Tool::edit) && arg_str("action").empty()) return false;
        if (t == Tool::draw && (arg_str("tool").empty() || arg_str("points").empty())) return false;
        if (t == Tool::select && arg_str("rect").empty()) return false;

        append("sniplite");
        switch (t) {
            case Tool::export_image: append("export"); break;
            case Tool::save_window:  append("save-window"); break;
            case Tool::save_screen:  append("save-screen"); break;
            case Tool::status:       append("status"); break;
            case Tool::capture:      append("capture"); break;
            case Tool::pin:          append("pin"); break;
            case Tool::pins:         append("pins"); break;
            case Tool::edit:         append("edit"); break;
            case Tool::record:       append("record"); break;
            case Tool::ocr:          append("ocr"); break;
            case Tool::long_shot:    append("long"); break;
            case Tool::pick:         append("pick"); break;
            case Tool::settings:     append("settings"); break;
            case Tool::select:       append("select"); break;
            case Tool::draw:         append("draw"); break;
        }

        bool interactive = false;
        if (args && args->kind == JsonValue::Kind::Object) {
            for (std::string_view key : keys) {
                const JsonValue* value = args->get(key);
                if (!value) continue;
                if (key == "allow_network" || key == "selection" || key == "full") {
                    if (value->kind != JsonValue::Kind::Bool) return false;
                    if (value->bval) {
                        append(key == "allow_network" ? "--allow-network" : (key == "selection" ? "--selection" : "--full"));
                    }
                    continue;
                }
                if (key == "fill" || key == "gif" || key == "interactive" || key == "clip" || key == "pin" || key == "copy") {
                    if (value->kind != JsonValue::Kind::Bool) return false;
                    if (!value->bval) continue;
                    if (key == "interactive") interactive = true;
                    else append(std::string("--") + std::string(key));
                    continue;
                }
                if (value->kind != JsonValue::Kind::String) return false;
                std::string_view text = value->sval;
                if (key != "text" && (text.rfind("--", 0) == 0 || ascii_iequals(text, "-h") || text == "/?")) return false;
                if (text.empty() || text.size() > 1023 ||
                    (text[0] == '-' && key != "rect" && key != "bend" && key != "text") ||
                    text.find('\0') != std::string_view::npos) {
                    return false;
                }
                if ((t == Tool::draw && key != "tool" && key != "points") ||
                    (key == "out" && t != Tool::export_image) ||
                    (key == "rect" && t != Tool::select)) {
                    append(std::string("--") + std::string(key));
                }
                append(std::string(text));
            }
        }

        if (t == Tool::export_image && arg_str("out").empty()) {
            snapshot = true;
            append("preview.png");
        }
        if (t == Tool::capture) {
            bool has_rect = !arg_str("rect").empty();
            if (interactive && has_rect) return false;
            if (!interactive && !has_rect) append("--full");
            snapshot = !interactive && arg_str("out").empty();
        }
        finalize();
        return true;
    }
};

static void b64_encode_block(const uint8_t* src, size_t n, std::string& out) {
    static const char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    out.clear();
    out.reserve(((n + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= n) {
        uint32_t v = (uint32_t(src[i]) << 16) | (uint32_t(src[i + 1]) << 8) | uint32_t(src[i + 2]);
        out.push_back(kTbl[(v >> 18) & 63]);
        out.push_back(kTbl[(v >> 12) & 63]);
        out.push_back(kTbl[(v >> 6) & 63]);
        out.push_back(kTbl[v & 63]);
        i += 3;
    }
    if (i < n) {
        uint32_t v = uint32_t(src[i]) << 16;
        if (i + 1 < n) v |= uint32_t(src[i + 1]) << 8;
        out.push_back(kTbl[(v >> 18) & 63]);
        out.push_back(kTbl[(v >> 12) & 63]);
        out.push_back(i + 1 < n ? kTbl[(v >> 6) & 63] : '=');
        out.push_back('=');
    }
}

static bool handle_call(const JsonValue* params) {
    Command cmd{};
    if (!cmd.parse(params)) return emit_fail("-32602", "Unknown tool or invalid arguments");
    Result out{};
    bool ok = snip_mcp_exchange(static_cast<int>(cmd.argv.size()), cmd.argv.data(), g_caller, cmd.snapshot, &out);
    struct Guard { uint8_t* p; ~Guard() { if (p) std::free(p); } } guard{out.image};

    std::string_view raw_json(out.json, strnlen(out.json, sizeof(out.json)));
    while (!raw_json.empty() && (raw_json.front() == ' ' || raw_json.front() == '\n' || raw_json.front() == '\t' || raw_json.front() == '\r')) raw_json.remove_prefix(1);
    while (!raw_json.empty() && (raw_json.back() == ' ' || raw_json.back() == '\n' || raw_json.back() == '\t' || raw_json.back() == '\r')) raw_json.remove_suffix(1);

    std::string_view text = !raw_json.empty() ? raw_json : (ok ? "{\"ok\":true}" : "Command failed or unavailable");
    if (!emit(",\"result\":{\"content\":[{\"type\":\"text\",\"text\":") || !emit(json_quote(text)) || !emit("}")) return false;

    if (ok && out.size != 0 && out.image) {
        if (!emit(",{\"type\":\"image\",\"mimeType\":\"image/png\",\"data\":\"")) return false;
        std::string block;
        size_t offset = 0;
        while (offset < out.size) {
            size_t chunk = std::min<size_t>(out.size - offset, 12288);
            b64_encode_block(out.image + offset, chunk, block);
            if (!emit(block)) return false;
            offset += chunk;
        }
        if (!emit("\"}")) return false;
    }
    return emit(ok ? "],\"isError\":false}}\n" : "],\"isError\":true}}\n");
}

static std::string make_config(std::string_view exe) {
    std::string out = "{\"mcpServers\":{\"sniplite\":{\"command\":";
    out += json_quote(exe);
    out += ",\"args\":[\"mcp\"]}}}";
    return out;
}

static bool process_line(std::string_view line, int mode) {
    if (mode == 1) {
        return emit(make_config(line)) && emit("\n");
    }
    if (mode == 2) {
        return emit(kToolsJson) && emit("\n");
    }
    static constexpr std::string_view kPrefix = "{\"jsonrpc\":\"2.0\",\"id\":";
    JsonValue req;
    JsonParser parser{line, 0};
    if (!parser.parse_root(req)) {
        return emit(kPrefix) && emit("null") && emit_fail("-32700", "Parse error");
    }
    std::string_view method = req.str_field("method");
    const JsonValue* id = req.get("id");
    bool id_ok = !id || id->kind == JsonValue::Kind::Null || id->kind == JsonValue::Kind::String ||
                 (id->kind == JsonValue::Kind::Number && id->sval.find_first_of(".Ee") == std::string::npos);
    if (req.str_field("jsonrpc") != "2.0" || method.empty() || !id_ok) {
        return emit(kPrefix) && emit("null") && emit_fail("-32600", "Invalid request");
    }
    if (!id || id->kind == JsonValue::Kind::Null) {
        if (g_initialized && method == "notifications/initialized") g_ready = true;
        return true;
    }
    if (!emit(kPrefix)) return false;
    if (id->kind == JsonValue::Kind::Number) {
        if (!emit(id->sval)) return false;
    } else {
        if (!emit(json_quote(id->sval))) return false;
    }
    const JsonValue* params = req.get("params");
    if (method == "initialize") return handle_initialize(params);
    if (method == "ping") return emit_result("{}");
    if (!g_ready) return emit_fail("-32002", "Not initialized");
    if (method == "tools/list") {
        return emit(",\"result\":") && emit(kToolsJson) && emit("}\n");
    }
    if (method == "tools/call") return handle_call(params);
    return emit_fail("-32601", "Method not found");
}

} // namespace snip::mcp

extern "C" size_t snip_mcp_config(const char* exe, char* buf, size_t cap) {
    if (!exe || !buf) return 0;
    std::string data = snip::mcp::make_config(exe);
    if (data.size() > cap) return 0;
    std::memcpy(buf, data.data(), data.size());
    return data.size();
}

extern "C" bool snip_mcp_line(const char* line, size_t n, int mode) {
    if (!line && n > 0) return false;
    return snip::mcp::process_line(std::string_view(line ? line : "", n), mode);
}

#endif // SNIP_HAS_MCP
