/* One layout for native action notices. Hosts measure the two lines in
 * their own fonts and convert the top-down work area to screen units. */
#pragma once
#include "snip_types.h"

enum {
    NOTICE_IN = 112, NOTICE_OUT = 192, NOTICE_ALPHA = 235,
    NOTICE_BG = 32, NOTICE_FG = 255, NOTICE_MUTED = 176,
    NOTICE_TITLE = 13, NOTICE_DETAIL = 11, NOTICE_UNITS = 512,
    NOTICE_BADGE_PAD = 6, NOTICE_BADGE_MS = 900, NOTICE_IMAGE_ERROR_MS = 1400,
};

typedef struct {
    bool corner;
    unsigned ms;
} notice_style;

static inline notice_style notice_copy(bool ok) {
    notice_style s = {false, ok ? 1500u : 3000u};
    return s;
}

static inline notice_style notice_save(bool path) {
    notice_style s = {true, path ? 2000u : 4000u};
    return s;
}

static inline notice_style notice_record(bool audio_warning) {
    notice_style s = {true, audio_warning ? 6500u : 3000u};
    return s;
}

static inline notice_style notice_mcp(void) {
    notice_style s = {true, 2200u};
    return s;
}

typedef struct {
    int x, y, w, h, pad, body_top;
} notice_box;

static inline notice_box notice_layout(snip_rect_t work, snip_point_t pt, int dpi,
                                        snip_size_t title, snip_size_t body, bool corner) {
    int pad = (16 * dpi + 48) / 96;
    int limit = (360 * dpi + 48) / 96;
    int gap = body.height ? (3 * dpi + 48) / 96 : 0;
    int w = title.width > body.width ? title.width : body.width;
    w = (w < limit ? w : limit) + 2 * pad;
    if (w > work.right - work.left) w = work.right - work.left;
    int h = title.height + body.height + gap + pad;
    int x = corner ? work.right - w - pad : pt.x - w / 2;
    int y = corner ? work.bottom - h - pad : pt.y - h / 2;
    if (x > work.right - w) x = work.right - w;
    if (y > work.bottom - h) y = work.bottom - h;
    if (x < work.left) x = work.left;
    if (y < work.top) y = work.top;
    notice_box b = {x, y, w, h, pad, pad / 2 + title.height + gap};
    return b;
}
