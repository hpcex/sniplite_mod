#pragma once

#include "features.hpp"
#include "platform_types.hpp"

#include <cwchar>

namespace snip::cli {

using Draw = snip_draw_t;
using Request = snip_command_t;

inline constexpr const char* help =
    "usage: sniplite command [options] [--json] [--notify]\n"
    "  capture [--full | --rect x,y,w,h] [--out path] [--clip] [--pin] [--wait] [--once]\n"
    "  pin [image] | pins copy|save|edit|reset|close|restore|last|text|thumbnail|toggle"
#if SNIP_HAS_OCR
    "|ocr"
#endif
    "\n"
    "  select x,y,w,h | draw tool x,y[,x2,y2] [--color RRGGBB] [--size n] [--text note] [--bend dx,dy] [--fill] | export file.png\n"
    "  edit rect|ellipse|line|arrow|pen|marker|mosaic|text|number|spot|lens|undo|redo|pin|copy|save|cancel|long"
#if SNIP_HAS_OCR
    "|ocr|ocr-copy"
#endif
#if SNIP_HAS_RECORD
    "|record"
#endif
    "\n"
#if SNIP_HAS_RECORD
    "  record start [--rect x,y,w,h] [--gif] [--out file] | select [--gif] | pause | resume | stop | status\n"
#endif
    "  long | pick | save-window | save-screen"
#if SNIP_HAS_OCR
    " | ocr [image | --rect x,y,w,h | --selection | --full] [--copy] [--allow-network]"
#endif
    "\n"
    "  start [--hotkey KEY] | status | quit | settings [page] | version"
#if SNIP_HAS_UPDATE
    " | update [--install]"
#endif
#if SNIP_HAS_MCP
    " | mcp [config|tools]"
#endif
    "\n";

bool parse(int argc, const wchar_t* const* argv, snip_command_t* out) noexcept;

} // namespace snip::cli
