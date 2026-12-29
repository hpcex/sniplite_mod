#include "core/cli.hpp"

#include "editor/tools.hpp"

#include <array>
#include <cstring>
#include <optional>
#include <string_view>

namespace snip::cli {

namespace {

constexpr std::array<std::string_view, 6> kControls = {
    "select", "start", "stop", "pause", "resume", "status",
};
constexpr std::array<std::string_view, 11> kPinActions = {
    "copy", "save", "edit", "ocr", "reset", "close", "restore", "last", "text", "thumbnail", "toggle",
};
// Match snip_core.h's public button IDs. Keep unsupported entries inaccessible.
constexpr std::array<std::string_view, 22> kButtons = {
    "rect", "ellipse", "line", "arrow", "pen",      "marker", "mosaic", "text", "number", "spot", "lens", "",
    "undo", "redo",    "long", "ocr",   "ocr-copy", "record", "pin",    "save", "cancel", "copy",
};
constexpr std::array<std::string_view, 8> kVerbs = {
    "start", "status", "quit", "settings", "capture", "pin", "pick", "ocr",
};
constexpr std::array<std::string_view, 11> kPages = {
    "general", "capture", "pin", "record", "picker", "ocr", "hotkeys", "permissions", "update", "about", "ocr-install",
};
constexpr std::array<std::string_view, SNIP_HOTKEY_COUNT> kKeys = {
    "--hotkey",          "--copy-hotkey", "--quick-hotkey",  "--pin-hotkey",
    "--toggle-hotkey",   "--pick-hotkey", "--record-hotkey", "--ocr-hotkey",
    "--ocr-copy-hotkey", "--long-hotkey", "--window-hotkey", "--size-hotkey",
    "--restore-hotkey",
};

inline bool eq(const wchar_t* arg, std::string_view name) noexcept {
    if (!arg) return false;
    for (size_t i = 0; i < name.size(); ++i) {
        wchar_t wc = arg[i];
        if (wc == 0 || wc > 127) return false;
        char c = static_cast<char>(wc);
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        if (c != name[i]) return false;
    }
    return arg[name.size()] == 0;
}

template <size_t N>
std::optional<uint8_t> index_in(const wchar_t* arg, const std::array<std::string_view, N>& table, size_t limit = N) noexcept {
    for (size_t i = 0; i < limit; ++i) {
        if (eq(arg, table[i])) return static_cast<uint8_t>(i);
    }
    return std::nullopt;
}

template <size_t Count>
std::optional<std::array<int32_t, Count>> numbers(const wchar_t* text) noexcept {
    if (!text) return std::nullopt;
    std::array<int32_t, Count> v{};
    size_t i = 0;
    for (size_t k = 0; k < Count; ++k) {
        while (text[i] == L' ' || (text[i] >= 9 && text[i] <= 13)) ++i;
        bool negative = (text[i] == L'-');
        if (negative || text[i] == L'+') ++i;
        size_t start = i;
        int32_t n = 0;
        while (text[i] >= L'0' && text[i] <= L'9') {
            n = n * 10 + static_cast<int32_t>(text[i] - L'0');
            if (n > 1000000) return std::nullopt;
            ++i;
        }
        wchar_t sep = (k + 1 == Count) ? static_cast<wchar_t>(0) : L',';
        if (i == start || text[i] != sep) return std::nullopt;
        v[k] = negative ? -n : n;
        ++i;
    }
    return v;
}

std::optional<Rect> parse_rect(const wchar_t* text) noexcept {
    auto v = numbers<4>(text);
    if (!v) return std::nullopt;
    const auto& a = *v;
    if (a[2] < 1 || a[3] < 1 || a[0] + a[2] > 1000000 || a[1] + a[3] > 1000000) return std::nullopt;
    return Rect{ a[0], a[1], a[0] + a[2], a[1] + a[3] };
}

inline int hex_digit(wchar_t wc) noexcept {
    if (wc >= L'0' && wc <= L'9') return static_cast<int>(wc - L'0');
    if (wc >= L'a' && wc <= L'f') return 10 + static_cast<int>(wc - L'a');
    if (wc >= L'A' && wc <= L'F') return 10 + static_cast<int>(wc - L'A');
    return -1;
}

} // namespace

bool parse(int argc, const wchar_t* const* argv, snip_command_t* out) noexcept {
    if (!out) return false;
    std::memset(out, 0, sizeof(*out));
    out->verb = SNIP_CMD_START;
    out->draw.color = 0xE53935u;
    if (argc < 2 || !argv) return false;

    const wchar_t* cmd = argv[1];
    if (!cmd) return false;
    int i = 2;

    if (auto v = index_in(cmd, kVerbs)) {
        out->verb = static_cast<uint8_t>(*v + 1);
    } else if (eq(cmd, "record") && features::record) {
        out->verb = SNIP_CMD_RECORD;
    } else if (eq(cmd, "pins")) {
        out->verb = SNIP_CMD_PINS;
    } else if (eq(cmd, "edit")) {
        out->verb = SNIP_CMD_EDIT;
    } else if (eq(cmd, "select")) {
        out->verb = SNIP_CMD_SELECT;
    } else if (eq(cmd, "export")) {
        out->verb = SNIP_CMD_EXPORT;
    } else if (eq(cmd, "draw")) {
        if (argc < 4) return false;
        out->verb = SNIP_CMD_DRAW;
        auto tool_idx = index_in(argv[2], kButtons, 11);
        if (!tool_idx) return false;
        out->draw.tool = static_cast<uint32_t>(*tool_idx) + 1u;
        if (out->draw.tool == 8 || out->draw.tool == 9) {
            auto p = numbers<2>(argv[3]);
            if (!p) return false;
            out->draw.start = Point{ (*p)[0], (*p)[1] };
            out->draw.end = out->draw.start;
        } else {
            auto p = numbers<4>(argv[3]);
            if (!p) return false;
            out->draw.start = Point{ (*p)[0], (*p)[1] };
            out->draw.end = Point{ (*p)[2], (*p)[3] };
        }
        i = 4;
    } else if (eq(cmd, "long")) {
        out->verb = SNIP_CMD_LONG;
    } else if (eq(cmd, "save-window")) {
        out->verb = SNIP_CMD_SAVE_WINDOW;
    } else if (eq(cmd, "save-screen")) {
        out->verb = SNIP_CMD_SAVE_SCREEN;
    } else if (eq(cmd, "exit")) {
        out->verb = SNIP_CMD_QUIT;
    } else if (eq(cmd, "--settings")) {
        out->verb = SNIP_CMD_SETTINGS;
    } else if (features::update && eq(cmd, "update")) {
        out->verb = SNIP_CMD_UPDATE;
    } else if (eq(cmd, "--once")) {
        out->verb = SNIP_CMD_CAPTURE;
        out->flags = SNIP_ARG_ONCE;
    } else if (cmd[0] == L'-') {
        i = 1;
    } else {
        return false;
    }

    if (!features::ocr && out->verb == SNIP_CMD_OCR) return false;

    bool has_page = false;
    for (; i < argc; ++i) {
        const wchar_t* a = argv[i];
        if (!a) return false;
        if (eq(a, "--json")) continue;
        if (eq(a, "--notify")) {
            out->flags |= SNIP_ARG_NOTIFY;
            continue;
        }
        switch (out->verb) {
            case SNIP_CMD_START:
                if (eq(a, "--gdi")) {
                    out->flags |= SNIP_ARG_GDI;
                } else if (eq(a, "--dxgi")) {
                    out->flags |= SNIP_ARG_DXGI;
                } else {
                    auto key = index_in(a, kKeys);
                    if (!key) return false;
                    if ((!features::record && *key == 6) || (!features::ocr && (*key == 7 || *key == 8))) return false;
                    ++i;
                    if (i == argc || !argv[i] || argv[i][0] == 0) return false;
                    out->keys[*key] = i;
                }
                break;

            case SNIP_CMD_SETTINGS:
                if (has_page) return false;
                if (eq(a, "advanced")) {
                    out->page = 0;
                } else {
                    auto pg = index_in(a, kPages);
                    if (!pg) return false;
                    out->page = *pg;
                }
                if (out->page == 7) return false; // permissions page is macOS-only
                if ((!features::record && out->page == 3) ||
                    (!features::ocr && (out->page == 5 || out->page == 10)) ||
                    (!features::update && out->page == 8)) {
                    return false;
                }
                has_page = true;
                break;

            case SNIP_CMD_OCR:
            case SNIP_CMD_COPY_OCR:
                if (eq(a, "--copy")) {
                    out->verb = SNIP_CMD_COPY_OCR;
                } else if (eq(a, "--allow-network")) {
                    out->flags |= SNIP_ARG_NETWORK;
                } else if (out->path == 0 && (out->flags & (SNIP_ARG_REGION | SNIP_ARG_FULL | SNIP_ARG_SELECTION)) == 0) {
                    if (eq(a, "--rect")) {
                        ++i;
                        if (i == argc) return false;
                        auto r = parse_rect(argv[i]);
                        if (!r) return false;
                        out->rect = *r;
                        out->flags |= SNIP_ARG_REGION;
                    } else if (eq(a, "--full")) {
                        out->flags |= SNIP_ARG_FULL;
                    } else if (eq(a, "--selection")) {
                        out->flags |= SNIP_ARG_SELECTION;
                    } else if (a[0] != L'-' && a[0] != 0) {
                        out->path = i;
                    } else {
                        return false;
                    }
                } else {
                    return false;
                }
                break;

            case SNIP_CMD_UPDATE:
                if (eq(a, "--install")) out->install = true;
                else return false;
                break;

            case SNIP_CMD_SELECT: {
                if ((out->flags & SNIP_ARG_REGION) != 0) return false;
                auto r = parse_rect(a);
                if (!r) return false;
                out->rect = *r;
                out->flags |= SNIP_ARG_REGION;
                break;
            }

            case SNIP_CMD_EXPORT:
                if (out->path != 0 || a[0] == 0 || a[0] == L'-') return false;
                out->path = i;
                break;

            case SNIP_CMD_DRAW: {
                snip_draw_t* d = &out->draw;
                if (eq(a, "--fill") && (d->tool == 1 || d->tool == 2)) {
                    d->fill = 1;
                    continue;
                }
                ++i;
                if (i >= argc || !argv[i]) return false;
                const wchar_t* value = argv[i];
                if (eq(a, "--color")) {
                    uint32_t rgb = 0;
                    for (size_t j = 0; j < 6; ++j) {
                        int digit = hex_digit(value[j]);
                        if (digit < 0) return false;
                        rgb = (rgb << 4) | static_cast<uint32_t>(digit);
                    }
                    if (value[6] != 0) return false;
                    d->color = rgb;
                } else if (eq(a, "--size")) {
                    auto sz = numbers<1>(value);
                    if (!sz || (*sz)[0] < 1 || (*sz)[0] > 128) return false;
                    d->size = static_cast<uint32_t>((*sz)[0]);
                } else if (eq(a, "--text") && (d->tool == 8 || d->tool == 9)) {
                    if (out->path != 0 || value[0] == 0) return false;
                    out->path = i;
                } else if (eq(a, "--bend") && editor::is_segment(static_cast<editor::ToolKind>(d->tool))) {
                    auto b = numbers<2>(value);
                    if (!b) return false;
                    d->bend = Point{ (*b)[0], (*b)[1] };
                } else {
                    return false;
                }
                break;
            }

            case SNIP_CMD_PINS:
            case SNIP_CMD_EDIT: {
                if (features::ocr && out->page != 0 && eq(a, "--allow-network")) {
                    std::string_view name = (out->verb == SNIP_CMD_PINS)
                        ? kPinActions[out->page - 1]
                        : kButtons[out->page - 1];
                    if ((out->flags & SNIP_ARG_NETWORK) != 0 || (name != "ocr" && name != "ocr-copy")) return false;
                    out->flags |= SNIP_ARG_NETWORK;
                    continue;
                }
                if (out->page != 0 || a[0] == 0) return false;
                auto idx = (out->verb == SNIP_CMD_PINS) ? index_in(a, kPinActions) : index_in(a, kButtons);
                if (!idx) return false;
                out->page = static_cast<uint8_t>(*idx + 1);
                if ((!features::ocr && (eq(a, "ocr") || eq(a, "ocr-copy"))) ||
                    (!features::record && eq(a, "record"))) {
                    return false;
                }
                break;
            }

            case SNIP_CMD_RECORD:
                if (out->page == 0) {
                    auto idx = index_in(a, kControls);
                    if (!idx) return false;
                    out->page = static_cast<uint8_t>(*idx + 1);
                } else if (out->page <= 2 && eq(a, "--gif")) {
                    out->flags |= SNIP_ARG_GIF;
                } else if (out->page == 2 && eq(a, "--rect")) {
                    ++i;
                    if (i == argc || (out->flags & SNIP_ARG_REGION) != 0) return false;
                    auto r = parse_rect(argv[i]);
                    if (!r) return false;
                    out->rect = *r;
                    out->flags |= SNIP_ARG_REGION;
                } else if (out->page == 2 && eq(a, "--out")) {
                    ++i;
                    if (i == argc || out->path != 0 || !argv[i] || argv[i][0] == 0 || argv[i][0] == L'-') return false;
                    out->path = i;
                } else {
                    return false;
                }
                break;

            case SNIP_CMD_CAPTURE:
            case SNIP_CMD_PIN:
                if (out->verb == SNIP_CMD_PIN || eq(a, "--out")) {
                    if (out->verb == SNIP_CMD_CAPTURE) ++i;
                    if (i == argc || out->path != 0 || !argv[i] || argv[i][0] == 0 ||
                        (argv[i][0] == L'-' && argv[i][1] == L'-')) {
                        return false;
                    }
                    out->path = i;
                } else if (eq(a, "--clip")) {
                    out->flags |= SNIP_ARG_CLIP;
                } else if (eq(a, "--pin")) {
                    out->flags |= SNIP_ARG_PIN;
                } else if (eq(a, "--wait")) {
                    out->flags |= SNIP_ARG_WAIT;
                } else if (eq(a, "--once")) {
                    out->flags |= SNIP_ARG_ONCE;
                } else if (eq(a, "--full")) {
                    out->flags |= SNIP_ARG_FULL;
                } else if (eq(a, "--rect")) {
                    ++i;
                    if (i == argc || (out->flags & SNIP_ARG_REGION) != 0) return false;
                    auto r = parse_rect(argv[i]);
                    if (!r) return false;
                    out->rect = *r;
                    out->flags |= SNIP_ARG_REGION;
                } else {
                    return false;
                }
                break;

            default:
                return false;
        }
    }

    if (out->verb == SNIP_CMD_SELECT && (out->flags & SNIP_ARG_REGION) == 0) return false;
    if (out->verb == SNIP_CMD_EXPORT && out->path == 0) return false;
    if (out->verb == SNIP_CMD_DRAW && out->draw.tool == 8 && out->path == 0) return false;
    if (out->verb == SNIP_CMD_RECORD && out->page == 0) out->page = 1;
    if ((out->verb == SNIP_CMD_EDIT || out->verb == SNIP_CMD_PINS) && out->page == 0) return false;
    if ((out->flags & (SNIP_ARG_FULL | SNIP_ARG_REGION)) == (SNIP_ARG_FULL | SNIP_ARG_REGION) ||
        (out->flags & (SNIP_ARG_GDI | SNIP_ARG_DXGI)) == (SNIP_ARG_GDI | SNIP_ARG_DXGI)) {
        return false;
    }
    if (out->verb == SNIP_CMD_CAPTURE && out->path == 0 && (out->flags & SNIP_ARG_PIN) == 0) {
        out->flags |= SNIP_ARG_CLIP;
    }
    return true;
}

} // namespace snip::cli
