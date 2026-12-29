//
// tests/core_tests.cpp
//
// Pure C++20 unit test suite verifying sniplite's core subsystems under MSVC.
//

#include "snip_core.h"
#include "platform_types.hpp"
#include "core/config.hpp"
#include "core/ini.hpp"
#include "core/i18n.hpp"
#include "core/cli.hpp"
#include "graphics/cpu.hpp"
#include "graphics/pixel.hpp"
#include "graphics/deflate.hpp"
#include "graphics/inflate.hpp"
#include "graphics/hdr.hpp"
#include "capture/pin.hpp"
#include "capture/session.hpp"
#include "capture/stitcher.hpp"
#include "ui/views/capture_bar.hpp"
#include "ui/views/preferences.hpp"
#include "record/session.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

extern "C" const char* snip_core_win_label(uint32_t lang, uint32_t id);

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond "\n"; \
        ++g_fail; \
    } else { \
        ++g_pass; \
    } \
} while (0)

static snip_size_t test_measure(void*, const snip_font_t*, const char*, size_t len) {
    return snip_size_t{static_cast<int32_t>(len * 12), 32};
}

static void send_ptr(snip::capture::OverlaySession& s, snip_pointer_kind_t kind, int32_t x, int32_t y, uint32_t mods = 0) {
    snip_pointer_event_t ev{};
    ev.kind = kind;
    ev.button = (kind == SNIP_POINTER_MOVE) ? SNIP_BUTTON_NONE : SNIP_BUTTON_LEFT;
    ev.x = x;
    ev.y = y;
    ev.modifiers = mods;
    s.on_pointer(&ev);
}

static void send_drag(snip::capture::OverlaySession& s, int32_t x, int32_t y, int32_t dx, int32_t dy, uint32_t mods = 0) {
    send_ptr(s, SNIP_POINTER_DOWN, x, y, mods);
    send_ptr(s, SNIP_POINTER_MOVE, x + dx, y + dy, mods);
    send_ptr(s, SNIP_POINTER_UP, x + dx, y + dy, mods);
}

static void test_pin_zoom_and_transform() {
    using namespace snip::capture::pin;
    float fit = 936.0f / 24000.0f;
    CHECK(zoom(fit, -1, 24000, fit) == fit);
    float larger = zoom(fit, 1, 24000, fit);
    CHECK(larger > fit && larger < 0.05f);
    CHECK(std::lround(24000.0f * zoom(larger, -1, 24000, fit)) == 936);
    CHECK(zoom(0.05f, -1, 800, 1.0f) == 0.05f);
    CHECK(zoom(0.95f, 1, 800, 1.0f) == 1.0f);

    uint32_t src[6] = {1, 2, 3, 4, 5, 6}; // 3x2
    uint32_t dst[6] = {};
    transform(dst, src, 3, 2, Transform::clockwise);
    // 2x3: col 0 = [4,1], col 1 = [5,2], col 2 = [6,3]
    CHECK(dst[0] == 4 && dst[1] == 1 && dst[2] == 5 && dst[3] == 2 && dst[4] == 6 && dst[5] == 3);
}

static void test_double_click_to_pin() {
    struct PinHost {
        size_t pinned = 0;
        snip_rect_t frame{};
        snip_size_t size{};
        static bool create(void* ctx, int32_t, snip_rect_t frame, const uint32_t*, int32_t w, int32_t h, int32_t) {
            auto* self = static_cast<PinHost*>(ctx);
            ++self->pinned;
            self->frame = frame;
            self->size = snip_size_t{w, h};
            return true;
        }
    };

    std::vector<uint32_t> pixels(1200 * 900, 0xFF336699u);
    for (bool on_shape : {false, true}) {
        PinHost host{};
        snip_platform_t plat{};
        plat.context = &host;
        plat.pin_create = PinHost::create;
        plat.text_measure = test_measure;

        snip::config::Config cfg{};
        snip::capture::OverlaySession s(&plat, &cfg);
        s.displays.count = 1;
        s.displays.displays[0].pixel_width = 1200;
        s.displays.displays[0].pixel_height = 900;
        s.displays.displays[0].scale_factor = 1.0f;
        s.displays.displays[0].pixels_bgra = pixels.data();
        s.displays.displays[0].stride_pixels = 1200;
        s.phase = snip::capture::Phase::editing;
        s.selection = snip_rect_t{20, 20, 1100, 800};
        s.active_tool = on_shape ? snip::editor::ToolKind::rect : snip::editor::ToolKind::none;

        if (on_shape) {
            send_drag(s, 100, 100, 200, 150);
            s.active_tool = snip::editor::ToolKind::none;
        }
        send_ptr(s, SNIP_POINTER_DOUBLE_CLICK, 150, 150);
        CHECK(host.pinned == 1);
        CHECK(!s.is_active());
        CHECK(host.frame.left == 20 && host.frame.top == 20 && host.frame.right == 1100 && host.frame.bottom == 800);
        CHECK(host.size.width == 1080 && host.size.height == 780);
    }
}

static void test_toolbar_layout_and_order() {
    using namespace snip::ui::capture_bar;
    PropBarState state{};
    state.show_ocr = true;
    state.pin_edit = false;
    auto b = ToolbarLayout::compute(snip_rect_t{100, 100, 900, 600}, snip_rect_t{0, 0, 1920, 1080}, 1.0f, false, state, std::nullopt);
    CHECK(b.button == 32);
    CHECK(b.pad == 3);
    CHECK(b.sep == 7);

    int rec_idx = -1, save_idx = -1, pin_idx = -1;
    for (int i = 0; i < 18; ++i) {
        if (b.buttons[i] == ToolbarButtonId::action_rec) rec_idx = i;
        if (b.buttons[i] == ToolbarButtonId::action_save) save_idx = i;
        if (b.buttons[i] == ToolbarButtonId::action_pin) pin_idx = i;
    }
    CHECK(pin_idx >= 0 && rec_idx >= 0 && save_idx >= 0);
    CHECK(rec_idx == save_idx - 1); // Record placed right before Save
}

static void test_about_mod_and_i18n() {
    std::string prod = snip::config::kDisplayProduct;
    CHECK(prod.find("mod") != std::string::npos);

    snip::config::Config cfg{};
    cfg.language = snip::config::Language::zh_cn;
    snip::ui::prefs_view::PrefsUi ui{};
    ui.set_page(9); // About
    snip_platform_t plat{};
    ui.layout(&cfg, &plat, 714, 575, 1.0f);
    bool found_mod = false;
    for (size_t i = 0; i < ui.widget_count; ++i) {
        if (ui.widgets[i].label.find("mod") != std::string::npos) found_mod = true;
    }
    CHECK(found_mod);

    // Check Windows native label lookup
    const char* zh_cap = snip_core_win_label(2, 2); // zh-CN
    CHECK(zh_cap != nullptr && std::strlen(zh_cap) > 0);
}

static void test_ini_roundtrip() {
    snip::config::Config cfg{};
    cfg.pin_always_on_top = false;
    cfg.hdr_output = true;
    cfg.rec_kbps = 12345;
    char buf[16384]{};
    auto formatted = snip::ini::format(&cfg, buf, sizeof(buf));
    CHECK(formatted.has_value());
    CHECK(snip::ini::valid(*formatted));

    snip::config::Config parsed{};
    snip::ini::parse(&parsed, *formatted);
    CHECK(parsed.pin_always_on_top == false);
    CHECK(parsed.hdr_output == true);
    CHECK(parsed.rec_kbps == 12345);
}

static void test_deflate_inflate_and_hdr() {
    std::vector<uint8_t> raw(8192);
    for (size_t i = 0; i < raw.size(); ++i) raw[i] = static_cast<uint8_t>((i * 13 + (i / 64)) & 0xFF);

    std::vector<uint8_t> zlib_bytes;
    snip::graphics::deflate::Deflate enc;
    enc.init(&zlib_bytes);
    enc.write(raw.data(), raw.size());
    enc.finish();
    CHECK(zlib_bytes.size() > 6 && zlib_bytes.size() < raw.size());

    std::vector<uint8_t> out(raw.size(), 0);
    bool ok = snip_inflate(zlib_bytes.data() + 2, zlib_bytes.size() - 6, out.data(), out.size());
    CHECK(ok);
    CHECK(out == raw);

    // PQ RGB16 decode + PNG encode
    uint16_t codes[16] = { 0,0,0, 31841,31841,31841, 49271,49271,49271, 31841,0,0, 0,0,0,0 };
    snip::graphics::hdr::decode_pq(codes, 4);
    snip_display_t disp{};
    disp.pixel_width = 4;
    disp.pixel_height = 1;
    disp.hdr_stride_pixels = 4;
    disp.hdr_rgba16f = codes;
    auto png = snip::graphics::hdr::encode(&disp, snip_rect_t{0, 0, 4, 1}, {}, {});
    CHECK(png.size() > 45);
    CHECK(png[24] == 16 && png[25] == 2);
    CHECK(std::memcmp(png.data() + 37, "cICP\x09\x10\x00\x01", 8) == 0);
}

static void test_simd_and_c_abi() {
    auto* k = snip::graphics::cpu::init_dispatch();
    CHECK(k != nullptr && k->name != nullptr);
    std::cout << "Active SIMD backend: " << k->name << "\n";

    std::vector<uint32_t> src(128), dst(128, 0);
    for (size_t i = 0; i < src.size(); ++i) src[i] = 0xFF000000u | static_cast<uint32_t>(i * 0x010203u);
    snip_core_dim_row(dst.data(), src.data(), src.size());
    CHECK((dst[0] >> 24) == 0xFF);
}

int main() {
    test_pin_zoom_and_transform();
    test_double_click_to_pin();
    test_toolbar_layout_and_order();
    test_about_mod_and_i18n();
    test_ini_roundtrip();
    test_deflate_inflate_and_hdr();
    test_simd_and_c_abi();

    std::cout << "C++ core tests: " << g_pass << " passed, " << g_fail << " failed.\n";
    return g_fail == 0 ? 0 : 1;
}
