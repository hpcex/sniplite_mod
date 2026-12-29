//
// icons.cpp
//
// Pixel-exact 20x20 vector toolbar and recording icons ported directly from
// original sniplite's draw_icons.inc float programs.
//

#include "ui/icons.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <span>

namespace snip::ui::icons {
namespace {

namespace draw = snip::graphics::draw;

enum class OpKind : uint8_t {
    bezier,
    rounded,
    polyline,
    polygon,
    ellipse,
};

enum class WidthMode : uint8_t {
    normal,
    wide15,
    wide10,
    marker5u,
};

struct IconOp {
    OpKind kind = OpKind::polyline;
    WidthMode width = WidthMode::normal;
    uint8_t alpha = 255;
    const float* pts = nullptr;
    size_t pts_len = 0;

    template <size_t N>
    constexpr IconOp(OpKind k, WidthMode w, uint8_t a, const float (&arr)[N]) noexcept
        : kind(k), width(w), alpha(a), pts(arr), pts_len(N) {}
};

// All 41 exact 20x20 vector icon programs from icons.zig / draw_icons.inc.

inline constexpr float PTS_RECT_0[] = { 3.0f, 4.5f, 17.0f, 4.5f, 17.0f, 15.5f, 3.0f, 15.5f, 3.0f, 4.5f };
inline constexpr IconOp PROG_RECT[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_RECT_0 },
};

inline constexpr float PTS_ELLIPSE_0[] = { 10.0f, 10.0f, 7.0f, 5.5f };
inline constexpr IconOp PROG_ELLIPSE[] = {
    { OpKind::ellipse, WidthMode::normal, 255, PTS_ELLIPSE_0 },
};

inline constexpr float PTS_LINE_0[] = { 4.5f, 15.5f, 15.5f, 4.5f };
inline constexpr IconOp PROG_LINE[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_LINE_0 },
};

inline constexpr float PTS_ARROW_0[] = { 3.0f, 17.0f, 11.25f, 5.75f, 14.25f, 8.75f };
inline constexpr float PTS_ARROW_1[] = { 17.0f, 3.0f, 9.0f, 5.0f, 15.0f, 11.0f };
inline constexpr IconOp PROG_ARROW[] = {
    { OpKind::polygon, WidthMode::normal, 255, PTS_ARROW_0 },
    { OpKind::polygon, WidthMode::normal, 255, PTS_ARROW_1 },
};

inline constexpr float PTS_ARROW_UNIFORM_0[] = { 4.5f, 15.5f, 12.5f, 7.5f };
inline constexpr float PTS_ARROW_UNIFORM_1[] = { 16.5f, 3.5f, 9.8f, 5.8f, 14.2f, 10.2f };
inline constexpr IconOp PROG_ARROW_UNIFORM[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_ARROW_UNIFORM_0 },
    { OpKind::polygon, WidthMode::normal, 255, PTS_ARROW_UNIFORM_1 },
};

inline constexpr float PTS_PEN_0[] = { 3.0f, 13.0f, 5.0f, 10.5f, 7.0f, 9.6f, 9.0f, 11.0f, 11.0f, 13.0f, 13.0f, 12.6f, 15.0f, 9.6f, 17.0f, 7.0f };
inline constexpr IconOp PROG_PEN[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_PEN_0 },
};

inline constexpr float PTS_MARKER_0[] = { 5.5f, 13.5f, 14.5f, 4.5f };
inline constexpr float PTS_MARKER_1[] = { 3.0f, 17.2f, 17.0f, 17.2f };
inline constexpr IconOp PROG_MARKER[] = {
    { OpKind::polyline, WidthMode::marker5u, 110, PTS_MARKER_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_MARKER_1 },
};

inline constexpr float PTS_TEXT_0[] = { 4.5f, 4.2f, 15.5f, 4.2f };
inline constexpr float PTS_TEXT_1[] = { 10.0f, 4.2f, 10.0f, 16.5f };
inline constexpr IconOp PROG_TEXT[] = {
    { OpKind::polyline, WidthMode::wide15, 255, PTS_TEXT_0 },
    { OpKind::polyline, WidthMode::wide15, 255, PTS_TEXT_1 },
};

inline constexpr float PTS_NUMBER_0[] = { 10.0f, 10.0f, 7.4f, 7.4f };
inline constexpr float PTS_NUMBER_1[] = { 8.2f, 7.6f, 10.6f, 5.9f, 10.6f, 14.3f };
inline constexpr IconOp PROG_NUMBER[] = {
    { OpKind::ellipse, WidthMode::normal, 255, PTS_NUMBER_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_NUMBER_1 },
};

inline constexpr float PTS_SPOT_0[] = { 3.5f, 3.5f, 16.5f, 3.5f, 16.5f, 16.5f, 3.5f, 16.5f, 3.5f, 3.5f };
inline constexpr float PTS_SPOT_1[] = { 6.5f, 6.5f, 13.5f, 6.5f, 13.5f, 13.5f, 6.5f, 13.5f, 6.5f, 6.5f };
inline constexpr IconOp PROG_SPOT[] = {
    { OpKind::polyline, WidthMode::marker5u, 110, PTS_SPOT_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_SPOT_1 },
};

inline constexpr float PTS_LENS_0[] = { 8.5f, 8.5f, 5.5f, 5.5f };
inline constexpr float PTS_LENS_1[] = { 12.6f, 12.6f, 17.0f, 17.0f };
inline constexpr IconOp PROG_LENS[] = {
    { OpKind::ellipse, WidthMode::normal, 255, PTS_LENS_0 },
    { OpKind::polyline, WidthMode::wide15, 255, PTS_LENS_1 },
};

inline constexpr float PTS_STAR_0[] = {
    10.0f, 2.1f,  12.3f, 7.5f,  18.1f, 8.0f,  13.7f, 11.9f, 15.0f, 17.6f,
    10.0f, 14.6f, 5.0f,  17.6f, 6.3f,  11.9f, 1.9f,  8.0f,  7.7f,  7.5f,
    10.0f, 2.1f,
};
inline constexpr IconOp PROG_STAR[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_STAR_0 },
};

inline constexpr float PTS_UNDO_0[] = {
    6.5f,   7.0f,   12.0f,  7.0f,   13.63f, 7.324f, 15.01f, 8.245f,
    15.93f, 9.624f, 16.25f, 11.25f, 15.93f, 12.88f, 15.01f, 14.26f,
    13.63f, 15.18f, 12.0f,  15.5f,  7.0f,   15.5f,
};
inline constexpr float PTS_UNDO_1[] = { 3.0f, 7.0f, 7.0f, 3.6f, 7.0f, 10.4f };
inline constexpr IconOp PROG_UNDO[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_UNDO_0 },
    { OpKind::polygon, WidthMode::normal, 255, PTS_UNDO_1 },
};

inline constexpr float PTS_REDO_0[] = {
    13.5f,  7.0f,   8.0f,  7.0f,   6.374f, 7.324f, 4.995f, 8.245f,
    4.074f, 9.624f, 3.75f, 11.25f, 4.074f, 12.88f, 4.995f, 14.26f,
    6.374f, 15.18f, 8.0f,  15.5f,  13.0f,  15.5f,
};
inline constexpr float PTS_REDO_1[] = { 17.0f, 7.0f, 13.0f, 3.6f, 13.0f, 10.4f };
inline constexpr IconOp PROG_REDO[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_REDO_0 },
    { OpKind::polygon, WidthMode::normal, 255, PTS_REDO_1 },
};

inline constexpr float PTS_LONG_0[] = { 4.0f, 9.0f, 4.0f, 3.0f, 16.0f, 3.0f, 16.0f, 9.0f };
inline constexpr float PTS_LONG_1[] = { 10.0f, 7.5f, 10.0f, 17.0f };
inline constexpr float PTS_LONG_2[] = { 6.5f, 13.5f, 10.0f, 17.0f, 13.5f, 13.5f };
inline constexpr IconOp PROG_LONG[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_LONG_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_LONG_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_LONG_2 },
};

inline constexpr float PTS_OCR_0[] = { 3.0f, 7.5f, 3.0f, 3.0f, 7.5f, 3.0f };
inline constexpr float PTS_OCR_1[] = { 12.5f, 3.0f, 17.0f, 3.0f, 17.0f, 7.5f };
inline constexpr float PTS_OCR_2[] = { 17.0f, 12.5f, 17.0f, 17.0f, 12.5f, 17.0f };
inline constexpr float PTS_OCR_3[] = { 7.5f, 17.0f, 3.0f, 17.0f, 3.0f, 12.5f };
inline constexpr float PTS_OCR_4[] = { 7.0f, 7.5f, 13.0f, 7.5f };
inline constexpr float PTS_OCR_5[] = { 10.0f, 7.5f, 10.0f, 13.5f };
inline constexpr IconOp PROG_OCR[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_OCR_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_OCR_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_OCR_2 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_OCR_3 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_OCR_4 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_OCR_5 },
};

inline constexpr float PTS_OCR_COPY_0[] = { 2.0f, 3.0f, 9.0f, 3.0f };
inline constexpr float PTS_OCR_COPY_1[] = { 5.5f, 3.0f, 5.5f, 11.5f };
inline constexpr float PTS_OCR_COPY_2[] = { 9.0f, 8.5f, 17.5f, 8.5f, 17.5f, 17.5f, 9.0f, 17.5f, 9.0f, 8.5f };
inline constexpr float PTS_OCR_COPY_3[] = { 11.25f, 6.5f, 15.25f, 6.5f, 15.25f, 10.0f, 11.25f, 10.0f };
inline constexpr IconOp PROG_OCR_COPY[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_OCR_COPY_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_OCR_COPY_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_OCR_COPY_2 },
    { OpKind::polygon, WidthMode::normal, 255, PTS_OCR_COPY_3 },
};

inline constexpr float PTS_REC_0[] = { 3.5f, 5.0f, 11.5f, 5.0f, 12.5f, 6.0f, 12.5f, 14.0f, 11.5f, 15.0f, 3.5f, 15.0f, 2.5f, 14.0f, 2.5f, 6.0f, 3.5f, 5.0f };
inline constexpr float PTS_REC_1[] = { 12.5f, 8.5f, 17.75f, 5.5f, 17.75f, 14.5f, 12.5f, 11.5f };
inline constexpr IconOp PROG_REC[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_REC_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_REC_1 },
};

inline constexpr float PTS_GIF_0[] = { 7.5f, 6.8f, 6.7f, 6.0f, 3.0f, 6.0f, 2.0f, 7.0f, 2.0f, 13.0f, 3.0f, 14.0f, 6.5f, 14.0f, 7.5f, 13.0f, 7.5f, 10.2f, 5.0f, 10.2f };
inline constexpr float PTS_GIF_1[] = { 10.2f, 6.0f, 10.2f, 14.0f };
inline constexpr float PTS_GIF_2[] = { 18.0f, 6.0f, 13.0f, 6.0f, 13.0f, 14.0f };
inline constexpr float PTS_GIF_3[] = { 13.0f, 10.0f, 17.2f, 10.0f };
inline constexpr IconOp PROG_GIF[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_GIF_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_GIF_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_GIF_2 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_GIF_3 },
};

inline constexpr float PTS_PIN_0[] = { 7.0f, 2.5f, 13.0f, 2.5f, 13.0f, 4.6f, 7.0f, 4.6f };
inline constexpr float PTS_PIN_1[] = { 8.2f, 4.6f, 11.8f, 4.6f, 12.8f, 10.6f, 7.2f, 10.6f };
inline constexpr float PTS_PIN_2[] = { 4.5f, 10.6f, 15.5f, 10.6f, 15.5f, 12.4f, 4.5f, 12.4f };
inline constexpr float PTS_PIN_3[] = { 10.0f, 12.4f, 10.0f, 17.8f };
inline constexpr IconOp PROG_PIN[] = {
    { OpKind::polygon, WidthMode::normal, 255, PTS_PIN_0 },
    { OpKind::polygon, WidthMode::normal, 255, PTS_PIN_1 },
    { OpKind::polygon, WidthMode::normal, 255, PTS_PIN_2 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_PIN_3 },
};

inline constexpr float PTS_SAVE_0[] = { 3.5f, 3.5f, 13.5f, 3.5f, 16.5f, 6.5f, 16.5f, 16.5f, 3.5f, 16.5f, 3.5f, 3.5f };
inline constexpr float PTS_SAVE_1[] = { 6.5f, 3.5f, 6.5f, 7.5f, 12.5f, 7.5f, 12.5f, 3.5f };
inline constexpr float PTS_SAVE_2[] = { 6.0f, 16.5f, 6.0f, 11.5f, 14.0f, 11.5f, 14.0f, 16.5f };
inline constexpr IconOp PROG_SAVE[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_SAVE_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_SAVE_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_SAVE_2 },
};

inline constexpr float PTS_CLOSE_0[] = { 5.5f, 5.5f, 14.5f, 14.5f };
inline constexpr float PTS_CLOSE_1[] = { 14.5f, 5.5f, 5.5f, 14.5f };
inline constexpr IconOp PROG_CLOSE[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_CLOSE_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_CLOSE_1 },
};

inline constexpr float PTS_OK_0[] = { 4.0f, 10.5f, 8.2f, 14.7f, 16.0f, 5.8f };
inline constexpr IconOp PROG_OK[] = {
    { OpKind::polyline, WidthMode::wide10, 255, PTS_OK_0 },
};

inline constexpr float PTS_FRONT_0[] = { 4.0f, 4.5f, 16.0f, 4.5f };
inline constexpr float PTS_FRONT_1[] = { 10.0f, 16.5f, 10.0f, 8.5f };
inline constexpr float PTS_FRONT_2[] = { 6.0f, 12.5f, 10.0f, 8.5f, 14.0f, 12.5f };
inline constexpr IconOp PROG_FRONT[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_FRONT_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_FRONT_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_FRONT_2 },
};

inline constexpr float PTS_BACK_0[] = { 4.0f, 15.5f, 16.0f, 15.5f };
inline constexpr float PTS_BACK_1[] = { 10.0f, 3.5f, 10.0f, 11.5f };
inline constexpr float PTS_BACK_2[] = { 6.0f, 7.5f, 10.0f, 11.5f, 14.0f, 7.5f };
inline constexpr IconOp PROG_BACK[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_BACK_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_BACK_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_BACK_2 },
};

inline constexpr float PTS_SAMPLER_0[] = { 9.7f, 6.6f, 4.6f, 11.7f, 4.35f, 13.0f, 4.8f, 14.2f, 5.8f, 15.2f, 7.2f, 15.05f, 13.35f, 8.9f };
inline constexpr float PTS_SAMPLER_1[] = { 5.2f, 14.8f, 2.7f, 17.3f };
inline constexpr float PTS_SAMPLER_2[] = { 12.65f, 7.35f, 15.6f, 4.4f };
inline constexpr float PTS_SAMPLER_3[] = { 8.8f, 5.4f, 14.6f, 11.2f };
inline constexpr IconOp PROG_SAMPLER[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_SAMPLER_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_SAMPLER_1 },
    { OpKind::polyline, WidthMode::marker5u, 255, PTS_SAMPLER_2 },
    { OpKind::polyline, WidthMode::wide15, 255, PTS_SAMPLER_3 },
};

inline constexpr float PTS_RANDOM_MOSAIC_0[] = { 4.5f, 2.5f, 15.5f, 2.5f, 17.5f, 4.5f, 17.5f, 15.5f, 15.5f, 17.5f, 4.5f, 17.5f, 2.5f, 15.5f, 2.5f, 4.5f, 4.5f, 2.5f };
inline constexpr float PTS_RANDOM_MOSAIC_1[] = { 6.25f, 6.25f, 6.25f, 6.55f };
inline constexpr float PTS_RANDOM_MOSAIC_2[] = { 6.25f, 13.45f, 6.25f, 13.75f };
inline constexpr float PTS_RANDOM_MOSAIC_3[] = { 13.75f, 6.25f, 13.75f, 6.55f };
inline constexpr float PTS_RANDOM_MOSAIC_4[] = { 13.75f, 13.45f, 13.75f, 13.75f };
inline constexpr float PTS_RANDOM_MOSAIC_5[] = { 10.0f, 9.85f, 10.0f, 10.15f };
inline constexpr IconOp PROG_RANDOM_MOSAIC[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_RANDOM_MOSAIC_0 },
    { OpKind::polyline, WidthMode::wide15, 255, PTS_RANDOM_MOSAIC_1 },
    { OpKind::polyline, WidthMode::wide15, 255, PTS_RANDOM_MOSAIC_2 },
    { OpKind::polyline, WidthMode::wide15, 255, PTS_RANDOM_MOSAIC_3 },
    { OpKind::polyline, WidthMode::wide15, 255, PTS_RANDOM_MOSAIC_4 },
    { OpKind::polyline, WidthMode::wide15, 255, PTS_RANDOM_MOSAIC_5 },
};

inline constexpr float PTS_MORE_0[] = { 3.4f, 10.0f, 4.2f, 8.6f, 5.8f, 8.6f, 6.6f, 10.0f, 5.8f, 11.4f, 4.2f, 11.4f };
inline constexpr float PTS_MORE_1[] = { 8.4f, 10.0f, 9.2f, 8.6f, 10.8f, 8.6f, 11.6f, 10.0f, 10.8f, 11.4f, 9.2f, 11.4f };
inline constexpr float PTS_MORE_2[] = { 13.4f, 10.0f, 14.2f, 8.6f, 15.8f, 8.6f, 16.6f, 10.0f, 15.8f, 11.4f, 14.2f, 11.4f };
inline constexpr IconOp PROG_MORE[] = {
    { OpKind::polygon, WidthMode::normal, 255, PTS_MORE_0 },
    { OpKind::polygon, WidthMode::normal, 255, PTS_MORE_1 },
    { OpKind::polygon, WidthMode::normal, 255, PTS_MORE_2 },
};

inline constexpr float PTS_FILL_OUTLINE_0[] = { 4.0f, 5.0f, 16.0f, 5.0f, 16.0f, 15.0f, 4.0f, 15.0f, 4.0f, 5.0f };
inline constexpr IconOp PROG_FILL_OUTLINE[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_FILL_OUTLINE_0 },
};

inline constexpr float PTS_FILL_SOLID_0[] = { 4.0f, 5.0f, 16.0f, 5.0f, 16.0f, 15.0f, 4.0f, 15.0f };
inline constexpr IconOp PROG_FILL_SOLID[] = {
    { OpKind::polygon, WidthMode::normal, 255, PTS_FILL_SOLID_0 },
};

inline constexpr float PTS_FILL_BORDERED_0[] = { 4.5f, 5.5f, 15.5f, 5.5f, 15.5f, 14.5f, 4.5f, 14.5f };
inline constexpr float PTS_FILL_BORDERED_1[] = { 4.0f, 5.0f, 16.0f, 5.0f, 16.0f, 15.0f, 4.0f, 15.0f, 4.0f, 5.0f };
inline constexpr IconOp PROG_FILL_BORDERED[] = {
    { OpKind::polygon, WidthMode::normal, 110, PTS_FILL_BORDERED_0 },
    { OpKind::polyline, WidthMode::wide15, 255, PTS_FILL_BORDERED_1 },
};

inline constexpr float PTS_PLAY_0[] = { 5.5f, 3.5f, 16.5f, 10.0f, 5.5f, 16.5f };
inline constexpr IconOp PROG_PLAY[] = {
    { OpKind::polygon, WidthMode::normal, 255, PTS_PLAY_0 },
};

inline constexpr float PTS_PAUSE_0[] = { 4.5f, 4.0f, 8.2f, 4.0f, 8.2f, 16.0f, 4.5f, 16.0f };
inline constexpr float PTS_PAUSE_1[] = { 11.8f, 4.0f, 15.5f, 4.0f, 15.5f, 16.0f, 11.8f, 16.0f };
inline constexpr IconOp PROG_PAUSE[] = {
    { OpKind::polygon, WidthMode::normal, 255, PTS_PAUSE_0 },
    { OpKind::polygon, WidthMode::normal, 255, PTS_PAUSE_1 },
};

inline constexpr float PTS_STOP_0[] = { 4.8f, 4.8f, 15.2f, 4.8f, 15.2f, 15.2f, 4.8f, 15.2f };
inline constexpr IconOp PROG_STOP[] = {
    { OpKind::polygon, WidthMode::normal, 255, PTS_STOP_0 },
};

inline constexpr float PTS_TRASH_0[] = { 3.5f, 5.5f, 16.5f, 5.5f };
inline constexpr float PTS_TRASH_1[] = { 7.5f, 5.5f, 7.5f, 3.3f, 12.5f, 3.3f, 12.5f, 5.5f };
inline constexpr float PTS_TRASH_2[] = { 5.0f, 5.5f, 6.0f, 16.5f, 14.0f, 16.5f, 15.0f, 5.5f };
inline constexpr float PTS_TRASH_3[] = { 8.3f, 8.2f, 8.6f, 13.8f };
inline constexpr float PTS_TRASH_4[] = { 11.7f, 8.2f, 11.4f, 13.8f };
inline constexpr IconOp PROG_TRASH[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_TRASH_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_TRASH_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_TRASH_2 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_TRASH_3 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_TRASH_4 },
};

inline constexpr float PTS_CURSOR_0[] = { 5.0f, 2.5f, 5.0f, 15.8f, 8.4f, 12.2f, 11.3f, 17.5f, 13.3f, 16.4f, 10.4f, 11.2f, 15.2f, 11.2f, 5.0f, 2.5f };
inline constexpr IconOp PROG_CURSOR[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_CURSOR_0 },
};

inline constexpr float PTS_VOLUME_0[] = { 3.0f, 8.0f, 6.2f, 8.0f, 10.5f, 4.5f, 10.5f, 15.5f, 6.2f, 12.0f, 3.0f, 12.0f, 3.0f, 8.0f };
inline constexpr float PTS_VOLUME_1[] = { 13.2f, 7.2f, 14.3f, 8.4f, 14.7f, 10.0f, 14.3f, 11.6f, 13.2f, 12.8f };
inline constexpr float PTS_VOLUME_2[] = { 15.5f, 5.2f, 17.1f, 7.2f, 17.6f, 10.0f, 17.1f, 12.8f, 15.5f, 14.8f };
inline constexpr IconOp PROG_VOLUME[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_VOLUME_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_VOLUME_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_VOLUME_2 },
};

inline constexpr float PTS_VOLUME_OFF_0[] = { 3.0f, 8.0f, 6.2f, 8.0f, 10.5f, 4.5f, 10.5f, 15.5f, 6.2f, 12.0f, 3.0f, 12.0f, 3.0f, 8.0f };
inline constexpr float PTS_VOLUME_OFF_1[] = { 13.3f, 7.5f, 17.7f, 12.5f };
inline constexpr float PTS_VOLUME_OFF_2[] = { 17.7f, 7.5f, 13.3f, 12.5f };
inline constexpr IconOp PROG_VOLUME_OFF[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_VOLUME_OFF_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_VOLUME_OFF_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_VOLUME_OFF_2 },
};

inline constexpr float PTS_MIC_0[] = { 7.6f, 5.2f, 8.4f, 3.2f, 11.6f, 3.2f, 12.4f, 5.2f, 12.4f, 9.8f, 11.6f, 11.8f, 8.4f, 11.8f, 7.6f, 9.8f, 7.6f, 5.2f };
inline constexpr float PTS_MIC_1[] = { 5.0f, 9.5f, 5.5f, 12.4f, 7.6f, 14.2f, 10.0f, 14.5f, 12.4f, 14.2f, 14.5f, 12.4f, 15.0f, 9.5f };
inline constexpr float PTS_MIC_2[] = { 10.0f, 14.5f, 10.0f, 17.5f };
inline constexpr float PTS_MIC_3[] = { 6.8f, 17.5f, 13.2f, 17.5f };
inline constexpr IconOp PROG_MIC[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_MIC_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_MIC_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_MIC_2 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_MIC_3 },
};

inline constexpr float PTS_MIC_OFF_4[] = { 3.2f, 3.2f, 16.8f, 16.8f };
inline constexpr IconOp PROG_MIC_OFF[] = {
    { OpKind::polyline, WidthMode::normal, 255, PTS_MIC_0 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_MIC_1 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_MIC_2 },
    { OpKind::polyline, WidthMode::normal, 255, PTS_MIC_3 },
    { OpKind::polyline, WidthMode::wide15, 255, PTS_MIC_OFF_4 },
};

std::span<const IconOp> program_for(IconKind kind) noexcept {
    switch (kind) {
        case IconKind::rect:          return PROG_RECT;
        case IconKind::ellipse:       return PROG_ELLIPSE;
        case IconKind::line:          return PROG_LINE;
        case IconKind::arrow:         return PROG_ARROW;
        case IconKind::arrow_uniform: return PROG_ARROW_UNIFORM;
        case IconKind::pen:           return PROG_PEN;
        case IconKind::marker:        return PROG_MARKER;
        case IconKind::text:          return PROG_TEXT;
        case IconKind::number:        return PROG_NUMBER;
        case IconKind::spot:          return PROG_SPOT;
        case IconKind::lens:          return PROG_LENS;
        case IconKind::star:          return PROG_STAR;
        case IconKind::undo:          return PROG_UNDO;
        case IconKind::redo:          return PROG_REDO;
        case IconKind::long_shot:     return PROG_LONG;
        case IconKind::ocr:           return PROG_OCR;
        case IconKind::ocr_copy:      return PROG_OCR_COPY;
        case IconKind::rec:           return PROG_REC;
        case IconKind::gif:           return PROG_GIF;
        case IconKind::pin:           return PROG_PIN;
        case IconKind::save:          return PROG_SAVE;
        case IconKind::close:         return PROG_CLOSE;
        case IconKind::ok:            return PROG_OK;
        case IconKind::front:         return PROG_FRONT;
        case IconKind::back:          return PROG_BACK;
        case IconKind::sampler:       return PROG_SAMPLER;
        case IconKind::random_mosaic: return PROG_RANDOM_MOSAIC;
        case IconKind::more:          return PROG_MORE;
        case IconKind::fill_outline:  return PROG_FILL_OUTLINE;
        case IconKind::fill_solid:    return PROG_FILL_SOLID;
        case IconKind::fill_bordered: return PROG_FILL_BORDERED;
        case IconKind::play:          return PROG_PLAY;
        case IconKind::pause:         return PROG_PAUSE;
        case IconKind::stop:          return PROG_STOP;
        case IconKind::trash:         return PROG_TRASH;
        case IconKind::cursor:        return PROG_CURSOR;
        case IconKind::volume:        return PROG_VOLUME;
        case IconKind::volume_off:    return PROG_VOLUME_OFF;
        case IconKind::mic:           return PROG_MIC;
        case IconKind::mic_off:       return PROG_MIC_OFF;
        case IconKind::mosaic:        return {};
    }
    return {};
}

} // namespace

void draw_icon(
    const graphics::draw::Surface* surf,
    IconKind kind,
    float ox,
    float oy,
    float side,
    uint32_t color_rgb,
    uint8_t global_alpha) noexcept {
    if (side < 6.0f || global_alpha == 0) return;

    const float u = side / 20.0f;
    const float sw = std::max(1.35f * u, 1.35f);

    // Special-case exact 4x4 checkerboard mosaic grid from draw_icons.inc (.Lic_mosaic_grid).
    if (kind == IconKind::mosaic) {
        constexpr float g[5] = { 3.0f, 6.5f, 10.0f, 13.5f, 17.0f };
        for (size_t ry = 0; ry < 4; ++ry) {
            for (size_t rx = 0; rx < 4; ++rx) {
                if (((rx + ry) & 1u) == 0u) {
                    const Rect cell{
                        iroundf(ox + g[rx] * u),
                        iroundf(oy + g[ry] * u),
                        iroundf(ox + g[rx + 1] * u),
                        iroundf(oy + g[ry + 1] * u),
                    };
                    draw::fill_rect_alpha(surf, cell, color_rgb, global_alpha);
                }
            }
        }
        return;
    }

    float scaled[32];
    for (const IconOp& op : program_for(kind)) {
        float stroke = sw;
        switch (op.width) {
            case WidthMode::normal:   stroke = sw; break;
            case WidthMode::wide15:   stroke = sw * 1.15f; break;
            case WidthMode::wide10:   stroke = sw * 1.10f; break;
            case WidthMode::marker5u: stroke = 5.0f * u; break;
        }
        const uint8_t eff_a = static_cast<uint8_t>(
            (static_cast<uint32_t>(op.alpha) * static_cast<uint32_t>(global_alpha) + 128u) / 255u);
        if (op.kind == OpKind::ellipse) {
            draw::draw_ellipse(
                surf,
                ox + op.pts[0] * u,
                oy + op.pts[1] * u,
                op.pts[2] * u,
                op.pts[3] * u,
                stroke,
                color_rgb,
                eff_a);
            continue;
        }
        const size_t n = std::min(op.pts_len, size_t{32});
        for (size_t i = 0; i + 1 < n; i += 2) {
            scaled[i] = ox + op.pts[i] * u;
            scaled[i + 1] = oy + op.pts[i + 1] * u;
        }
        if (op.kind == OpKind::polyline) {
            draw::draw_polyline(surf, scaled, n, stroke, color_rgb, eff_a, false);
        } else {
            draw::draw_convex_polygon(surf, scaled, n, color_rgb, eff_a);
        }
    }
}

void rotation_cursor(uint32_t* pixels, size_t side) noexcept {
    constexpr float kPi = 3.14159265358979323846f;
    std::array<std::array<uint8_t, 2>, 25> arc{};
    for (size_t i = 0; i < arc.size(); ++i) {
        const float angle = (static_cast<float>(i) - 14.0f) * (kPi / 20.0f);
        arc[i][0] = static_cast<uint8_t>(std::lround(120.0f + 77.0f * std::cos(angle)));
        arc[i][1] = static_cast<uint8_t>(std::lround(120.0f + 77.0f * std::sin(angle)));
    }
    std::array<std::array<uint8_t, 2>, 31> path{};
    path[0] = { 81, 23 };
    path[1] = arc[0];
    path[2] = { 113, 65 };
    for (size_t i = 0; i < arc.size(); ++i) {
        path[3 + i] = arc[i];
    }
    path[28] = { 148, 168 };
    path[29] = arc[arc.size() - 1];
    path[30] = { 151, 217 };

    const float scale = static_cast<float>(side) / 240.0f;
    float xy[path.size() * 2];
    for (size_t i = 0; i < path.size(); ++i) {
        xy[2 * i] = static_cast<float>(path[i][0]) * scale;
        xy[2 * i + 1] = static_cast<float>(path[i][1]) * scale;
    }

    const int32_t n = static_cast<int32_t>(side);
    draw::Surface surf{};
    surf.pixels = pixels;
    surf.stride = n;
    surf.clip = Rect{ 0, 0, n, n };
    std::memset(pixels, 0, side * side * sizeof(uint32_t));
    draw::draw_polyline(&surf, xy, path.size() * 2, 45.0f * scale, 0xFFFFFFu, 255, false);
    draw::draw_polyline(&surf, xy, path.size() * 2, 23.0f * scale, 0x141414u, 255, false);
}

void marker_cursor(uint32_t* pixels, size_t side) noexcept {
    const float center = static_cast<float>(side / 2);
    const float radius = std::max(1.0f, static_cast<float>(side - 4) * 0.5f);
    for (size_t y = 0; y < side; ++y) {
        const float dy = static_cast<float>(y) - center;
        for (size_t x = 0; x < side; ++x) {
            const float dx = static_cast<float>(x) - center;
            const float inner = radius - std::sqrt(dx * dx + dy * dy);
            const float ring = std::clamp(1.5f - std::fabs(inner), 0.0f, 1.0f);
            const uint32_t alpha = static_cast<uint32_t>(255.0f * ring + 0.5f);
            const uint32_t light = static_cast<uint32_t>(
                static_cast<float>(alpha) * std::clamp(inner + 0.5f, 0.0f, 1.0f) + 0.5f);
            pixels[y * side + x] = (alpha << 24) | (light * 0x010101u);
        }
    }
}

} // namespace snip::ui::icons
