<div align="center">

<img src="../pics/icon-mod.png" width="96" alt="sniplite mod 图标">

# sniplite mod

**纯 C++20 编写的轻量快速 Windows 截图贴图工具**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-9a5528?style=flat-square)](README.zh-CN.md)

[![C++20](https://img.shields.io/badge/C%2B%2B-20-9a5528?style=flat-square)](#编译) [![编译器](https://img.shields.io/badge/%E7%BC%96%E8%AF%91%E5%99%A8-MSVC%202022-7c4321?style=flat-square)](#编译) [![系统](https://img.shields.io/badge/%E7%B3%BB%E7%BB%9F-Windows%2010%20%2F%2011%20x64-63341a?style=flat-square)](#编译) [![许可证](https://img.shields.io/badge/%E8%AE%B8%E5%8F%AF%E8%AF%81-MIT-4a2612?style=flat-square)](../LICENSE)

[本版特性](#本版改造亮点) | [默认快捷键](#默认快捷键) | [贴图历史](#贴图历史) | [MSVC 编译](#编译) | [更新日志](../chagelog_cn.md)

<img src="../pics/zh/demo-edit.png" alt="框选一块区域，直接在上面画圈、箭头、文字和序号" width="66%">
<br>
<img src="../pics/zh/demo-select.png" alt="截图前自动识别鼠标下的窗口和控件，放大镜能看清像素和颜色" width="32.5%"> <img src="../pics/zh/demo-pin.png" alt="把截图或文字钉在屏幕最上层，滚轮缩放" width="32.5%">
<br>
<img src="../pics/zh/demo-ocr.png" alt="识别选区里的文字，表格保持分列" width="66%">
<br>
<img src="../pics/zh/demo-long.png" alt="滚动页面，自动拼成一张长截图" width="66%">

</div>

## 本版改造亮点

本仓库将 `sniplite` 2.0 Windows 版完整重构为 **100% 纯 C++20**（MSVC 2022 + CMake + Ninja），并针对日常截图贴片体验做了多项优化：

- **纯 C++20 & MSVC 静态编译**：共享核心（`src/cpp/`）与 Win32 / DXGI / DirectComposition / WGC / Media Foundation 平台层（`src/platform/windows/`）全部为纯 C++20，使用运行时 AVX2/SSE2 内联指令集与静态 CRT（`/MT`），生成无外部依赖的单个 `sniplite.exe`，不再依赖 Zig 或 MinGW。
- **截图选区双击左键提取贴片**：框选截图后，在所截区域上直接双击鼠标左键即可立即提取为置顶悬浮贴片，按住左键可自由拖动到屏幕任意位置（保留双击文字编辑、双击序号改数及画笔连画）。
- **工具栏大图标紧凑布局**：将工具栏与属性栏图标放大至 `24` DIP（按钮 `32` DIP、紧凑留白），清晰易点；并将低频的录屏按钮移至保存按钮前方。
- **独立视觉标识**：更换全新高辨识度应用图标，并在“首选项 → 关于”中标示 `sniplite 2.0 mod`，便于与原版区分。

## 特色功能

- **快**　原生 DXGI / DirectComposition / WGC 硬件捕获 + AVX2/SSE2 像素加速。
- **轻**　单文件 `dist/sniplite.exe` 无需额外运行库。
- **截图**　框选区域或自动识别窗口和控件，支持跨屏、HDR（scRGB / PQ 16-bit PNG）和滚动长截图。
- **标注**　12 种可二次编辑的标注工具（矩形、椭圆、星形、直线、箭头、画笔、荧光笔、马赛克、文字、序号、聚光灯、放大镜），支持完整撤销/重做。
- **贴图**　双击选区（或 `Ctrl+T` / `F3`）把图片或文字钉在屏幕最上层，左键拖动、滚轮缩放、`Ctrl+滚轮` 调透明度、空格再次编辑、双击或 `Esc` 关闭。
- **取色**　单击屏幕任意一点，复制 HEX 或 RGB 色值（`Tab` 切换）。
- **文字识别**　支持离线 PP-OCR、Windows 系统 OCR 及在线 OCR，自动保持表格分列。
- **录屏**　框选区域录成 MP4（H.264 / 10-bit HEVC HDR）、GIF 或 WMV，支持系统音与麦克风录音。
- **MCP 与命令行**　内置 15 个 MCP 工具与完整命令行自动化接口。
- **多语言**　内置 8 种语言，默认跟随系统。

> [!IMPORTANT]
> 本项目基于 [sniplite](https://github.com/MrTangLuyao/sniplite)（交互灵感源自 Snipaste）二次开发，向原作者与贡献者致敬。

## 默认快捷键

| 操作 | 快捷键 |
| --- | --- |
| 截图 | `F1` |
| 保存鼠标所在屏幕 | `Shift+F1` |
| 贴出剪贴板图片或文字 | `F3` |
| 隐藏或显示所有贴图 | `Shift+F3` |
| 框选识字 | `F4` |
| 识字后直接复制 | `Shift+F4` |
| 选择录屏区域，录制中再按停止 | `Ctrl+Shift+R` |
| 将选区提取为悬浮贴片（可拖动） | `双击左键` 或 `Ctrl+T` |
| 复制选区 | `Enter` 或 `Ctrl+C` |
| 保存选区 | `Ctrl+S` |
| 开始滚动截图 | `Ctrl+L` |
| 录制当前选区 | `Ctrl+Shift+R` |
| 编辑贴图 | `空格` |
| 取消 / 关闭贴图 | `Esc`（或双击贴图） |

从 Windows 托盘打开“首选项 > 快捷键”即可修改。

<img src="../pics/ui/zh-CN.png" alt="sniplite 首选项" width="66%">

## 贴图历史

截图时按 `R` 恢复上次选区，按 `PgUp` 打开历史。

鼠标移到贴图上，用 `PgUp` 和 `PgDn`（或 `Alt+↑` / `Alt+↓`）翻页，按 `Esc` 回到原图。

## 命令行与 MCP

| 命令 | 作用 |
| --- | --- |
| `sniplite status` | 查看后台实例状态与当前快捷键 |
| `sniplite capture` | 开始截图 |
| `sniplite pin` | 贴出剪贴板里的图片或文字 |
| `sniplite pick` | 打开取色器 |
| `sniplite ocr` | 框选识别文字 |
| `sniplite record select` | 选择录屏区域 |
| `sniplite mcp config` | 输出 MCP 配置 |
| `sniplite capture --full --out shot.png` | 全屏截图并保存 |
| `sniplite capture --rect 0,0,800,600 --pin` | 截取指定区域并贴图 |

用 `sniplite help` 查看全部命令，更多示例见[自动化指南](automation.md)。

## 编译

环境要求：**Windows 10/11 (x64)** + **Visual Studio 2022 Build Tools**（MSVC C++20、CMake、Ninja、Windows 10/11 SDK）。

### 一键编译与测试

在项目根目录直接运行：

```bat
build.bat
```

脚本会自动定位 VS 2022 `vcvars64.bat`，用 MSVC + Ninja 编译全部目标并运行 CTest 单元测试（`sniplite_tests`、`recall_test`、`win_hdr_test`），最终单文件产物输出至 `dist\sniplite.exe`。

### 手动 CMake 编译

```bat
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

支持通过 `-DSNIP_EDITION=installer|portable_full|portable_standard|portable_extreme` 切换不同特性组合：

| 版本 | 录屏 | 文字识别 | MCP | 应用内更新 |
| --- | --- | --- | --- | --- |
| `installer`（默认） | 有 | 按需下载 | 有 | 有 |
| `portable_full` | 有 | 有 | 有 | 无 |
| `portable_standard` | 有 | 无 | 无 | 无 |
| `portable_extreme` | 无 | 无 | 无 | 无 |

## 许可证

sniplite 以 [MIT](../LICENSE) 协议开源。[离线 OCR 资源](https://github.com/MrTangLuyao/sniplite-ocr) 使用以下组件：

- [ONNX Runtime](https://github.com/microsoft/onnxruntime)（MIT）及 [VC++ 运行库](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files)。
- [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) 模型（Apache 2.0），由 [RapidOCR](https://github.com/RapidAI/RapidOCR) 转换为 ONNX 格式。
