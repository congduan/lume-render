# lume-render

Zero-malloc, integer-only, draw-list 2D rendering engine for microcontrollers (C11, RGB565).
Extracted from [Lume](https://github.com/congduan/lume-esp) as a standalone, zero-dependency library.

零堆分配、纯整数运算、面向 MCU 的 Draw-List 2D 渲染引擎（C11，RGB565），从 [Lume](https://github.com/congduan/lume-esp) 抽取为独立开源库。

[![CI](https://github.com/congduan/lume-render/actions/workflows/ci.yml/badge.svg)](https://github.com/congduan/lume-render/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

---

## Architecture & Methodology / 架构与方法论

`lume-render` separates UI geometry, invalidation, rasterization, and hardware display transport into four pure, caller-owned C11 layers with **zero `malloc`**, **zero floating-point math**, and **zero OS/SDK headers** in the core:

1. **Draw-List Execution (`include/lume/render.h`, `src/lume_render.c`)**: Callers record flat commands (`RECT`, `ROUNDED_RECT`, `ARC`, `TEXT`, `IMAGE`) into a fixed-capacity buffer. Commands carry exact bounds so off-clip primitives and arc inner holes are culled before touching pixels.
2. **Y-X Banded Damage Tracking (`lume_damage_t` / `lume_damage_bands_t`)**: Dirty rectangles are decomposed into SkRegion-style pairwise-disjoint horizontal scanline bands with opaque-occlusion subtraction and 2-pixel coordinate alignment (for panels such as CO5300). Every damaged pixel is rasterized and flushed at most once.
3. **Integer-Only RGB565 Anti-Aliased Rasterizer (`include/lume/raster.h`)**: Header-only integer coverage rasterizer (`alpha/256` rounding blend, integer square root, no per-pixel float) for lines, rings, annulus arcs, rounded rectangles, circles, ellipses, spans, and sprite blits.
4. **Flex Layout, UTF-8 Text, Retained Hit Testing & Transitions**:
   - Iterative, non-recursive flex layout solver (`include/lume/layout.h`, `src/lume_render_layout.c`) with fixed-point basis-point percentages (`100% = 10000`) and bounded convergence.
   - Packed 4bpp Latin (kerning-aware) and 2bpp CJK UTF-8 glyph blitter (`include/lume/font.h`, `src/lume_render_text.c`, `fonts/gen_fonts.py`).
   - Reverse paint-order hit testing with pointer capture and scroll latching (`include/lume/hit.h`, `src/lume_render_hit.c`).
   - Band-pipelined RGB565 crossfade blending and finite state machine (`include/lume/transition.h`).
5. **Minimal Platform Abstraction (`platform/platform.h`)**: Three injection hooks — `lume_plat_now_us()`, `lume_plat_flush_rect()`, and `lume_plat_log()` — with a host reference port (`platform/host/`) and an ESP32-S3 async QSPI GDMA ring-buffer reference port (`platform/esp32/`).

`lume-render` 将布局求解、脏区裁剪、光栅化与硬件显示传输解耦：核心算法层（`include/lume/` + `src/`）完全不依赖 `malloc`、浮点运算或任何 RTOS/ESP-IDF 头文件。通过 **Draw-List 命令录制 → Y-X 互不相交扫描带（Damage Bands）与不透明遮挡剔除 → 纯整数 RGB565 抗锯齿光栅化** 三段流水，把无效重绘压到最低，并可通过 3 个最小平台注入点（时间源、矩形提交、日志）移植到任意 MCU 或宿主机。

---

## Performance Benchmarks (vs LVGL in Lume) / 性能实测（Lume 集成口径）

> **Measurement Scope / 口径声明**: All instruction counts, frame latencies, GDMA overlap ratios, and pixel audits below come from **`esp32sim` emulation** (ESP32-S3, Waveshare 2.16 480×480 RGB565 configuration) and **ESP-IDF v5.5.5 `idf.py size`** in the [lume-esp](https://github.com/congduan/lume-esp) repository. **On-device hardware acceptance is deferred to board bring-up** — emulator timings are not claims of physical panel, touch, or QSPI hardware measurements.

| Metric / 指标 | Measured Range / 实测结果 | Evidence Report / 出处报告 |
|---|---|---|
| **Core 0 Instruction Reduction vs LVGL** | **1.7–2.7× fewer instructions** (`1.67–2.28×` with 60 FPS transitions; `1.94–2.66×` steady baseline across 10 apps; 82/82 runnable apps faster) | [r294-report.md](https://github.com/congduan/lume-esp/blob/main/docs/r294-report.md) · [r290-report.md](https://github.com/congduan/lume-esp/blob/main/docs/r290-report.md) · [r288-report.md](https://github.com/congduan/lume-esp/blob/main/docs/r288-report.md) |
| **Steady-State Frame Latency (p95)** | **Up to −90.8%** vs LVGL (`watchface` p50 `347 µs`, `mario` `121 µs`, `games_breakout` `267 µs`; `--spi2-timing` 40 MHz QSPI model p50 `114–926 µs`, CPU/GDMA overlap `83–92%`) | [r289-report.md](https://github.com/congduan/lume-esp/blob/main/docs/r289-report.md) · [r294-report.md](https://github.com/congduan/lume-esp/blob/main/docs/r294-report.md) |
| **Firmware Footprint & RAM** | **−41% DIRAM** (`247,191 → 145,671 B`, −101.5 KiB) · **−17% total image size** (`3,052,187 → 2,523,643 B`, −528.5 KiB; r294 final `2,533,139 B`, −17.0%) | [r290-report.md](https://github.com/congduan/lume-esp/blob/main/docs/r290-report.md) · [r294-report.md](https://github.com/congduan/lume-esp/blob/main/docs/r294-report.md) |
| **84-App Pixel Audit** | **65/84 apps ≥95% pixel-identical** to LVGL (`69/84 ≥90%`, all 15 `<90%` gaps attributed, 0 unexplained regressions; anchor apps `100.0000%` bit-exact across rounds) | [r287-report.md](https://github.com/congduan/lume-esp/blob/main/docs/r287-report.md) · [r294-report.md](https://github.com/congduan/lume-esp/blob/main/docs/r294-report.md) |
| **Native Snapshot Crossfade** | **60 FPS** (`10.5–13.5 ms` p50 across 6 UI apps @ 16 ms pacing, band-pipelined blend+swap without extra PSRAM writeback) | [r291-report.md](https://github.com/congduan/lume-esp/blob/main/docs/r291-report.md) |

---

## Directory Layout / 目录结构

```text
lume-render/
├── include/lume/         # Public headers (render, text, font, layout, hit, transition, raster)
├── src/                  # Pure C11 algorithm core (zero OS/MCU dependencies, zero malloc)
├── platform/
│   ├── platform.h        # 3-hook platform interface (now_us, flush_rect, log)
│   ├── host/             # Host port (libc monotonic clock, stderr log, framebuffer + PPM writer)
│   └── esp32/            # ESP32-S3 QSPI async DMA ring-buffer reference port
├── fonts/gen_fonts.py    # LVGL font C-array -> packed lume_font_t table generator
├── tests/                # Freestanding C11 test harnesses + CI runner (run_all.sh)
├── examples/             # Standalone host example rendering a 480x480 dashboard to PPM
├── CMakeLists.txt        # Dual-mode CMake (host static lib/tests + ESP-IDF component)
└── LICENSE               # MIT License
```

---

## Quick Start / 快速开始

### 1. Build, Test & Run Example on Host (Linux / macOS)

```bash
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure

# Render a 480x480 RGB565 dashboard UI to a binary P6 PPM image:
./build/hello_ppm hello.ppm
```

Or run the full CI suite (including PPM validation and optional ASan):

```bash
bash tests/run_all.sh
CFLAGS="-O1 -g -fsanitize=address -fno-omit-frame-pointer" bash tests/run_all.sh build-asan
```

### 2. Use as an ESP-IDF Component

Add `lume-render` as a git submodule inside your ESP-IDF project's `components/` directory (or wrap it behind your own Kconfig gate as [lume-esp](https://github.com/congduan/lume-esp/tree/main/firmware/components/lume-render) does):

```bash
git submodule add https://github.com/congduan/lume-render components/lume-render
```

Include headers via `#include <lume/render.h>`, `#include <lume/layout.h>`, `#include <lume/hit.h>`, `#include <lume/raster.h>`. To use the ESP32-S3 QSPI async DMA reference port, wire `platform/esp32/lume_plat_esp32.c` to your initialized half-duplex `spi_device_handle_t` and call `lume_plat_esp32_init()`.

### 3. Regenerating Font Tables

```bash
python3 fonts/gen_fonts.py \
  --lvgl-font-dir /path/to/lvgl/src/font \
  --output src/lume_render_fonts.c \
  --check
```

---

## License

MIT License — Copyright (c) 2026 congduan. See [LICENSE](LICENSE).
