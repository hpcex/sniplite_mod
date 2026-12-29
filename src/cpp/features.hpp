#pragma once

#ifndef SNIP_HAS_OCR
#define SNIP_HAS_OCR 1
#endif
#ifndef SNIP_HAS_RECORD
#define SNIP_HAS_RECORD 1
#endif
#ifndef SNIP_HAS_MCP
#define SNIP_HAS_MCP 1
#endif
#ifndef SNIP_HAS_UPDATE
#define SNIP_HAS_UPDATE 1
#endif
#ifndef SNIP_EDITION_NAME
#define SNIP_EDITION_NAME "installer"
#endif

namespace snip::features {
inline constexpr bool ocr    = (SNIP_HAS_OCR != 0);
inline constexpr bool record = (SNIP_HAS_RECORD != 0);
inline constexpr bool mcp    = (SNIP_HAS_MCP != 0);
inline constexpr bool update = (SNIP_HAS_UPDATE != 0);
inline constexpr const char* edition = SNIP_EDITION_NAME;
} // namespace snip::features
