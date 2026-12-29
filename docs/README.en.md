<div align="center">

<img src="../pics/icon-brown.png" width="96" alt="sniplite mod icon">

# sniplite mod

**A lightweight, fast pure C++20 Windows tool for screenshots and pinning**

[![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](../README.md) [![English](https://img.shields.io/badge/English-9a5528?style=flat-square)](README.en.md)

[![C++20](https://img.shields.io/badge/C%2B%2B-20-9a5528?style=flat-square)](#build) [![Compiler](https://img.shields.io/badge/compiler-MSVC%202022-7c4321?style=flat-square)](#build) [![System](https://img.shields.io/badge/system-Windows%2010%20%2F%2011%20x64-63341a?style=flat-square)](#build) [![License](https://img.shields.io/badge/license-MIT-4a2612?style=flat-square)](../LICENSE)

[What's Different in This Mod](#whats-different-in-this-mod) | [Default Shortcuts](#default-shortcuts) | [Build (MSVC)](#build) | [Changelog](../changelog.md)

<img src="../pics/demo-edit.png" alt="Select an area and draw circles, arrows, text and numbers right on it" width="66%">
<br>
<img src="../pics/demo-select.png" alt="Before a capture, the window or control under the mouse is found for you. The magnifier shows pixels and colors" width="32.5%"> <img src="../pics/demo-pin.png" alt="Pin a screenshot or text on top of the screen. The wheel zooms" width="32.5%">
<br>
<img src="../pics/demo-ocr.png" alt="Read the text of what you select. A table keeps its columns" width="66%">
<br>
<img src="../pics/demo-long.png" alt="Scroll a page and it is stitched into one long screenshot" width="66%">

</div>

## What's Different in This Mod

This fork ports `sniplite` 2.0 (Windows edition) to **100% pure C++20** built with **MSVC + CMake + Ninja**, with several workflow improvements:

- **Pure C++20 & MSVC Build** — The entire core and Win32/DXGI/DirectComposition/WGC/Media Foundation backend are pure C++20 (`src/cpp/` + `src/platform/windows/`), using runtime-dispatched AVX2/SSE2 intrinsics and static CRT (`/MT`) for a single zero-dependency `sniplite.exe`. No Zig or MinGW required.
- **Double-Click Selection to Pin** — After capturing a region, double-click the left mouse button anywhere on the captured image (outside text/number annotations) to immediately extract it as a floating, draggable, always-on-top pin window.
- **Larger Compact Toolbar Icons** — Enlarged toolbar icons (`24` DIP icons inside compact `32` DIP buttons with tightened padding) for clearer visibility and easier clicking, with the screen-recording button moved right before Save.
- **Distinct Identity** — Custom warm brown gradient app icon and `sniplite 2.0 mod` label in Preferences > About to clearly distinguish it from upstream builds.

## Features

- **Fast** — Native DXGI / DirectComposition / WGC capture and runtime AVX2/SSE2 pixel pipelines.
- **Zero Dependencies** — Single static-CRT Windows x64 executable (`dist/sniplite.exe`).
- **Capture** — Select a region, window, or UI control; capture across displays or stitch scrolling long screenshots; full HDR (scRGB / PQ RGB16 PNG) support.
- **Annotate** — 12 editable annotation tools (rectangle, ellipse, star, line, arrow, pen, highlighter, mosaic, text, numbered callouts, spotlight, magnifier) with full undo/redo.
- **Pin** — Double-click selection (or `Ctrl+T` / `F3`) to pin screenshots or clipboard text on top; drag anywhere, scroll to zoom, `Ctrl+Wheel` for opacity, `Space` to edit, double-click or `Esc` to close.
- **Pick Colors** — Click any pixel to copy its HEX or RGB value (`Tab` toggles format).
- **OCR** — Offline PP-OCR / Windows OCR / online OCR with automatic table column preservation.
- **Record** — Record any region to MP4 (H.264 / 10-bit HEVC HDR), GIF, or WMV with optional system/microphone audio.
- **MCP & CLI** — Built-in 15-tool MCP server and CLI automation.
- **8 Languages** — English, Simplified/Traditional Chinese, Japanese, Korean, French, German, and Spanish.

> [!IMPORTANT]
> Based on [sniplite](https://github.com/MrTangLuyao/sniplite) (inspired by Snipaste). Thanks to the original authors and contributors.

## Default Shortcuts

| Action | Shortcut |
| --- | --- |
| Start a capture | `F1` |
| Save the display under the pointer | `Shift+F1` |
| Pin an image or text from the clipboard | `F3` |
| Hide or show all pins | `Shift+F3` |
| Select an area for OCR | `F4` |
| Recognize text and copy it | `Shift+F4` |
| Select a recording area or stop recording (global) | `Ctrl+Shift+R` |
| Pin the captured selection (floating draggable patch) | `Double-click` or `Ctrl+T` |
| Copy the selection | `Enter` or `Ctrl+C` |
| Save the selection | `Ctrl+S` |
| Start a scrolling capture | `Ctrl+L` |
| Record the selection | `Ctrl+Shift+R` |
| Edit a pinned image | `Space` |
| Cancel / Close pin | `Esc` (or double-click pin) |

Open **Preferences > Hotkeys** from the Windows system tray to customize shortcuts.

<img src="../pics/ui/en.png" alt="sniplite preferences" width="66%">

## History

At the start of a capture, press `R` to restore the last selection or `PgUp` to open history.

Hover over a pin and use `PgUp` / `PgDn` (or `Alt+↑` / `Alt+↓`) to browse history, then press `Esc` to return to the original.

## Command Line and MCP

| Command | Action |
| --- | --- |
| `sniplite status` | Show resident instance status and active hotkeys |
| `sniplite capture` | Start a capture |
| `sniplite pin` | Pin the clipboard contents |
| `sniplite pick` | Open the color picker |
| `sniplite ocr` | Select an area for OCR |
| `sniplite record select` | Select a recording area |
| `sniplite mcp config` | Print the MCP configuration |
| `sniplite capture --full --out shot.png` | Save a full-screen capture |
| `sniplite capture --rect 0,0,800,600 --pin` | Capture and pin a region |

Run `sniplite help` for all commands or see the [automation guide](automation.md).

## Build

Requires **Windows 10/11 (x64)** with **Visual Studio 2022 Build Tools** (MSVC C++20, CMake, Ninja, Windows 10/11 SDK).

### One-click build & test

```bat
build.bat
```

This configures CMake with MSVC + Ninja, compiles all targets, runs the CTest suite (`sniplite_tests`, `recall_test`, `win_hdr_test`), and copies the standalone executable to `dist\sniplite.exe`.

### Manual CMake build

```bat
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

You can also select an edition via `-DSNIP_EDITION=installer|portable_full|portable_standard|portable_extreme`:

| Edition | Recording | OCR | MCP | In-app Updates |
| --- | --- | --- | --- | --- |
| `installer` (default) | Yes | On demand | Yes | Yes |
| `portable_full` | Yes | Yes | Yes | No |
| `portable_standard` | Yes | No | No | No |
| `portable_extreme` | No | No | No | No |

## License

sniplite is available under the [MIT License](../LICENSE). The optional [offline OCR package](https://github.com/MrTangLuyao/sniplite-ocr) uses:

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) (MIT) and the [VC++ runtime](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files).
- [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) models (Apache 2.0) converted to ONNX by [RapidOCR](https://github.com/RapidAI/RapidOCR).
