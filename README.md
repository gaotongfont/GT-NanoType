# GT-NanoType™

### Deterministic Zero-Malloc TTF & OTF/CFF Vector Font Engine in an 8KB Static Buffer

[![CI](https://github.com/gaotongfont/GT-NanoType/actions/workflows/ci.yml/badge.svg)](https://github.com/gaotongfont/GT-NanoType/actions/workflows/ci.yml)
[![License: Apache-2.0](https://img.shields.io/badge/License-Apache_2.0-2ea44f.svg)](./LICENSE)
[![Code Flash](https://img.shields.io/badge/ARM_Code_Flash-12.7KB_(TTF)_%7C_18.0KB_(TTF%2BCFF)-success.svg)](#multi-ecosystem-build--integration)
[![Zero-Malloc](https://img.shields.io/badge/Heap_Allocation-100%25_Zero--Malloc-critical.svg)](#why-gt-nanotype)
[![8KB Static Pool](https://img.shields.io/badge/Static_Workspace-8KB_Golden_(4KB_Min)-007ec6.svg)](#exact-static-ram-partition-ledger-0-bytes-slack)
[![TTF + OTF/CFF](https://img.shields.io/badge/Outlines-TTF_(glyf)_%2B_OTF_(CID_CFF)-8a2be2.svg)](#why-gt-nanotype)
[![LVGL Ready](https://img.shields.io/badge/LVGL-v8.x_%26_v9.x_Ready-ff69b4.svg)](#1-minute-drop-in-replacement-for-lv_tiny_ttf)
[![Cortex-M0 Safe](https://img.shields.io/badge/Targets-Cortex--M0%2B_%7C_RISC--V_%7C_ESP32-orange.svg)](#multi-ecosystem-build--integration)

**English** | **[简体中文](./README_zh.md)** | **[GitHub](https://github.com/gaotongfont/GT-NanoType)** | **[Gitee Mirror (国内镜像)](https://gitee.com/genitop/gt-nanotype)**

`GT-NanoType` is a deterministic, clean-room embedded vector font rasterizer engineered in pure C99 by **Genitop (高通字库)** for resource-constrained microcontrollers, RTOS devices, and HMI panels.

Hand it a fixed `static uint8_t workbuf[8192]` array and an unmodified `.ttf`, `.otf`, or `.ttc` file—including **CID-keyed CFF cubic Bézier CJK fonts like `SourceHanSansCN-Regular.otf`**—and render crisp grayscale typography across arbitrary pixel sizes (`12px` to `256px+`) with **zero calls to `malloc()`, `realloc()`, or `free()`** and **zero C recursion**.

---

## Why `GT-NanoType`?

Modern embedded GUIs—smart rotary knobs, wearables, two-wheeler clusters, portable medical devices, and industrial HMIs—are rapidly moving to high-DPI color displays (`240×240` to `800×480`) with multi-size typography and smooth zoom animations. Pre-baked bitmap font tables no longer scale.

Yet every embedded team reaching for standard vector font libraries hits four brutal walls in production:

1. **`FreeType` is an MPU luxury, not an MCU fit.**
   Pulling full `FreeType` into firmware typically costs `150–300 KB+` of code ROM and `80–200 KB+` of dynamic heap RAM. On an internal-SRAM Cortex-M0+/M3/M4/M33 or a PSRAM-less ESP32-C3 / RISC-V SoC, it blows past the entire UI memory budget before your first screen draws.
2. **`lv_tiny_ttf` / `stb_truetype` heap churn causes late-stage RTOS `HardFault` crashes.**
   `stb_truetype` (and LVGL's `lv_tiny_ttf` wrapper) flattens full glyph contours and active-edge structures via repeated dynamic `malloc()` / `free()` calls—routinely spiking `25–50 KB` of heap per complex CJK glyph. On MMU-less bare-metal or FreeRTOS / RT-Thread / Zephyr firmware, rapid list scrolling turns the heap into Swiss cheese, triggering allocation failures in your network stack or UI task days into soak testing.
3. **Unmodified `.otf` (CID-keyed CFF cubic Béziers) flat-out fails to load.**
   UI designers routinely deliver `SourceHanSansCN-Regular.otf` (Source Han Sans) or `AlibabaPuHuiTi.otf`. Because mainstream lightweight C parsers focus on TrueType `glyf` quadratic curves, they choke or silently fail on OpenType `CFF ` CID-keyed dictionaries, nested `Subrs`/`GlobalSubrs` Type 2 charstrings, and cubic Bézier splines—forcing firmware engineers into lossy third-party `.otf → .ttf` conversion hacks.
4. **Slow SPI NOR Flash stalls under scattered multi-table random reads.**
   Rendering one line of CJK text in a raw OpenType file triggers scattered random seeks across `cmap`, `loca`, `glyf` (or `CFF `), and `hmtx`. Over bandwidth-constrained SPI / QSPI NOR Flash without massive RAM caches, random read latency starves the GUI render loop and causes visible scroll stutter.

### How `GT-NanoType` Solves All Four

- **100% Zero-Malloc & Zero-Recursion Determinism**: Operates strictly inside a caller-provided static byte array (**`8 KB` golden default**, configurable `5–10 KB`, down to a **`4 KB` minimum floor**). Zero hidden heap allocations, zero fragmentation, Cortex-M0 alignment-hardened (`0` unaligned pointer casts, `0` signed-shift UB), trivial MISRA-C static auditability. *(Note: Total firmware RAM and frame render timing are always subject to target Cortex-M / RISC-V `.map` link reports and on-device benchmarks.)*
- **Native `.ttf` + `.otf` (CID-Keyed CFF) + `.ttc` Pipeline**: Directly interprets TrueType quadratic outlines (`glyf` simple + nested `2×2` affine composites) and OpenType CFF v1 cubic charstrings (`CFF `, including CID-keyed `FDArray`/`FDSelect` CJK fonts) with iterative fixed-depth stacks inside `work_buf`.
- **Non-Zero Winding Streaming Scanline Rasterizer + `20 × 128B` SPI Page Cache**: Evaluates scanlines in compact horizontal bands (`8×` vertical oversampling at `≤32px`, `4×` at `>32px`, direction-packed 32-bit crossings preventing stroke-overlap white holes) paired with a 20-way associative `128 B` SPI Flash LRU cache and `cmap`/metrics micro-LUT.
- **ROM-Resident CJK Small-Size Clarity LUT**: Optional `256 B` `.rodata` Gamma contrast LUT (`0 B` RAM) keeps dense multi-stroke CJK stems balanced and legible at `12px–20px` without heavy bytecode hinting engines.

---

## Architecture & Memory Model

The diagram below illustrates how `GT-NanoType` eliminates dynamic heap fragmentation compared to `lv_tiny_ttf`, and how its unified frontend driver ABI (`gt_font_face_t` / `gt_font_driver_t`) shares a zero-rewrite upgrade path with Genitop's commercial BOM-saving flagship **`GT-AtomType`**.

```mermaid
flowchart TD
    subgraph LEGACY ["1. lv_tiny_ttf / stb_truetype (Heap-Dependent)"]
        L_ROM["Raw TTF File in Flash (4-15 MB, weak/no CID CFF .otf)"]
        L_IO["Scattered Multi-Table Random SPI Reads (cmap / loca / glyf / hmtx)"]
        L_HEAP["Dynamic Heap malloc/free Spikes (25-50 KB Sawtooth -> Fragmentation Risk)"]
        L_OUT["Unenhanced Grayscale Bitmap -> lv_font_t"]
        L_ROM --> L_IO --> L_HEAP --> L_OUT
    end

    subgraph NANO ["2. GT-NanoType (Open-Source Zero-Malloc Engine)"]
        N_ROM["Unmodified Raw .ttf + CID-Keyed .otf (4-15 MB or Subset)"]
        N_CACHE["20x128B SPI Flash Page Cache + cmap/Metrics Micro-LUT"]
        N_POOL["Caller 8KB Fixed Static Array (5-10KB Config / 4KB Min, 100% Zero-Malloc)"]
        N_RAST["Non-Zero Winding Streaming Scanline Rasterizer + Small-CJK Clarity LUT"]
        N_ABI["Unified Frontend Driver ABI (gt_font_face_t / lv_font_t / GT-HMI-Engine)"]
        N_ROM --> N_CACHE --> N_POOL --> N_RAST --> N_ABI
    end

    subgraph V3 ["3. GT-AtomType (Commercial Flagship - ~10x Flash ROM Reduction)"]
        V_ROM["Uncompressed Atomic .bin (GB2312 6,763 chars: 434,790 B / ~425 KB; GBK: ~1 MB)"]
        V_COMP["Shared Original-Foundry Component Masters + 8-Byte Rigid Assembly"]
        V_SRAM["Deterministic Few-KB Static SRAM (100% Zero-Malloc)"]
        V_GQV["GQV-Gated Fidelity (16px Crisp Stems to 256px Original-Curve Hooks)"]
        V_ROM --> V_COMP --> V_SRAM --> V_GQV --> N_ABI
    end
```

### Exact Static RAM Partition Ledger (`0 Bytes` Slack)

Every byte of your `work_buf` is deterministically sliced at `gt_nano_init()`—verified by `gt_nano_get_diagnostics()` and binary `.obj` symbol table audits (`0` heap symbols). On 32-bit ARM Cortex-M / RISC-V targets, narrower 4-byte pointers shrink `ctx_header` even further, automatically expanding the scanline crossing pool.

| Workspace Partition | `4,096 B` Extreme Floor (`GT_NANO_WORKBUF_MIN`) | **`8,192 B` Golden Default (`GT_NANO_WORKBUF_RECOMMENDED`)** | `10,240 B` Extended (`10 KB`) | Engineering Role (at `8,192 B` Golden Tier, x64 Reference Layout) |
| :--- | ---: | ---: | ---: | :--- |
| **0. Engine Context Header (`ctx_header`)** | `472 B` (11.5%) | **`472 B`** (5.8%) | `472 B` (4.6%) | SFNT/CFF table directory, global metrics, partition pointers & I/O counters |
| **1. SPI Flash LRU Page Cache (`io_page_cache`)** | `1,120 B` (27.3%) | **`2,800 B`** (34.2%) | `3,920 B` (38.3%) | **`20-way × 128 B` associative Flash pages (`2,560 B`) + `240 B` LRU tags** (`8 × 128 B` at 4KB) |
| **2. Table & Lookup Micro-Cache (`table_micro_cache`)** | `688 B` (16.8%) | **`1,760 B`** (21.5%) | `2,704 B` (26.4%) | **48 `cmap` RAM guideposts + 32 `cmap` LRU + 22 tight-bbox metrics LRU + 8 CID `FDArray` LRU** |
| **3. Iterative Parse & VM Stacks (`parse_subr_stack`)** | `920 B` (22.5%) | **`1,192 B`** (14.5%) | `1,264 B` (12.3%) | **8-deep TTF `2×2` composite stack + CFF Type 2 VM (48 ops, 10 Subr frames, 32 transient) + 12-deep Bézier stack** (`0` C recursion) |
| **4. Streaming Scanline Raster (`scanline_raster`)** | `896 B` (21.9%) | **`1,968 B`** (24.0%) | `1,880 B` (18.4%) | **`256 px` coverage accumulator (`512 B`) + `256 B` packed line out + `300` direction-packed crossings (`1,200 B`)** |
| **Unused Slack (`unused_slack`)** | **`0 B`** (0.0%) | **`0 B`** (0.0%) | **`0 B`** (0.0%) | **100.00% deterministic utilization — `4,096 B` and `8,192 B` produce 100% bit-exact pixel output** |
| **Total Static Workspace (`work_buf_total`)** | **`4,096 B`** | **`8,192 B`** | **`10,240 B`** | **`malloc` / `calloc` / `realloc` / `free` calls = `0`** |

---

## Verified Visual Fidelity & Simulated SPI Flash I/O Benchmarks

### 1. FreeType Unhinted Multi-Size (`16px` – `96px`) Visual Parity

Benchmarked strictly against **FreeType 2** (`FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP`) placed directly on the **true pen/baseline origin `(0, 0)`** (`bearing_x = bitmap_left`, `bearing_y = bitmap_top`, zero post-hoc image shifting) across ASCII (`A, g, 8`), common Hanzi (`永, 国`), and 16–48 stroke torture Hanzi (`鬱, 餐, 赢, 龘, 齉`):

| Unmodified Font Asset | Pixel Size | Max BBox / Advance Diff (`max_box_diff` / `max_adv_diff`) | Continuous Grayscale Overlap `mean_gray_iou` (`min`) | 50% Threshold `mean_iou_50` | Mean Ink Grayscale Error `mean_ink_mae` | `4KB` vs `8KB` Workspace Parity |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **`SourceHanSansCN-Regular.otf`** (CID-keyed CFF OTF, `8.36 MB`, 19 `FDArray`, 641 `GSubrs`, 30,888 glyphs) | `16px` | **`0 px` / `0 px`** | **`0.9624`** (`0.9482`) | `0.9409` | **`1.95%`** (`5.0/255`) | **100% bit-exact** |
| ↳ *Same CID-CFF OTF* | `24px` | **`0 px` / `0 px`** | **`0.9765`** (`0.9620`) | `0.9644` | **`1.38%`** (`3.5/255`) | **100% bit-exact** |
| ↳ *Same CID-CFF OTF* | `48px` | **`0 px` / `0 px`** | **`0.9765`** (`0.9565`) | `0.9545` | **`1.68%`** (`4.3/255`) | **100% bit-exact** |
| ↳ *Same CID-CFF OTF* | `96px` | **`0 px` / `0 px`** | **`0.9875`** (`0.9767`) | `0.9813` | **`1.05%`** (`2.7/255`) | **100% bit-exact** |
| **`simhei.ttf`** (TrueType `glyf`, `9.75 MB`, `UPM=256`, 28,562 glyphs) | `16px` | **`0 px` / `0 px`** | **`0.9740`** (`0.9586`) | `0.9545` | **`1.35%`** (`3.4/255`) | **100% bit-exact** |
| ↳ *Same TrueType TTF* | `24px` | **`0 px` / `0 px`** | **`0.9819`** (`0.9676`) | `0.9829` | **`1.06%`** (`2.7/255`) | **100% bit-exact** |
| ↳ *Same TrueType TTF* | `48px` | **`0 px` / `0 px`** | **`0.9814`** (`0.9575`) | `0.9752` | **`1.35%`** (`3.4/255`) | **100% bit-exact** |
| ↳ *Same TrueType TTF* | `96px` | **`0 px` / `0 px`** | **`0.9902`** (`0.9803`) | `0.9885` | **`0.82%`** (`2.1/255`) | **100% bit-exact** |

![CID-CFF OTF SourceHanSans vs FreeType Unhinted 16-96px](./docs/images/otf_sourcehansans_vs_freetype_16_24_48_96.png)

![TrueType TTF vs FreeType Unhinted 16-96px](./docs/images/ttf_simhei_vs_freetype_16_24_48_96.png)

![Composites, Non-CID/CID CFF, 8/4/1bpp & Small-CJK Gamma Showcase](./docs/images/composites_serif_modes_gamma_showcase.png)

### 2. Simulated External SPI NOR Flash Cold/Warm I/O Behavior

Measured at `24px` `8bpp` in the `8,192 B` golden workspace (`20 × 128 B` associative Flash cache). *(Note: Desktop x64 microsecond figures in JSON test logs serve only as host algorithmic complexity checks and are intentionally omitted from MCU claims; measure real target cycles with [`benchmarks/mcu_board_harness/`](./benchmarks/mcu_board_harness/).)*

| Raw Font File | `gt_nano_init()` Flash Reads | Cold Common Glyph (`永` / `A`) Reads | Warm Common Glyph Re-Draw Reads | LVGL `5×` Layout `get_glyph_dsc()` Reads | Cold 48-Stroke Torture (`龘` / `Ö`) Reads | Mixed-Suite Warm Page Hit Rate |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **`SourceHanSansCN-Regular.otf`** (`7.98 MB` CID-OTF) | `70` (`8,960 B`) | **`20` (`2,560 B`)** | **`0` (`0 B`)** | **`0` (`0 B`)** | **`28` (`3,584 B`)** | **`98.91%`** |
| **`simhei.ttf`** (`9.29 MB` TTF) | `11` (`1,408 B`) | **`9` (`1,152 B`)** | **`0` (`0 B`)** | **`0` (`0 B`)** | **`15` (`1,920 B`)** | **`99.92%`** |
| **`arial.ttf`** (`1.00 MB` TTF) | `62` (`7,936 B`) | **`5` (`640 B`)** | **`0` (`0 B`)** | **`0` (`0 B`)** | **`12` (`1,536 B`)** | **`99.75%`** |
| **`SourceHanSerifCN-Regular.otf`** (`11.09 MB` CID-OTF) | `66` (`8,448 B`) | **`18` (`2,304 B`)** | **`0` (`0 B`)** | **`0` (`0 B`)** | `1,192` (`152.6 KB`)* | **`93.49%`** |

> *Engineering Insight*: Why `20 × 128 B` instead of `10 × 256 B`? Complex CID-CFF glyphs jump across a dozen `8–25 B` `GlobalSubrs`/`LocalSubrs`. Doubling cache associativity to **20 ways** at the same `2,560 B` payload cut `SourceHanSansCN` 48-stroke `龘` cold SPI reads by **89.9%** (`35,584 B → 3,584 B`). On `11.09 MB` heavy-serif `SourceHanSerifCN` (`4,087` total subroutines), common glyphs (`永`) fit in 18 pages (`0 B` warm I/O), whereas extreme 48-stroke `龘` spans >20 distinct subroutine pages—illustrating the physical random-seek ceiling of raw multi-MB CFF files over slow SPI Flash, which **`GT-AtomType`** eliminates completely via localized shared component addressing.

---

## 1-Minute Drop-in Replacement for `lv_tiny_ttf`

`GT-NanoType` is designed so you own every single byte of memory. Pass your static workspace buffer, point to a memory-mapped XIP address or register a `read_fn` for external SPI NOR Flash, and get back a standard `lv_font_t *` (LVGL v8.x / v9.x) or `GT-HMI-Engine` font handle.

> **API Alignment Note**: The snippet below matches the exact C99 headers in [`include/`](./include/) (`gt_font_hal.h`, `gt_nanotype.h`) and [`adapters/lvgl/lv_gt_nanotype.h`](./adapters/lvgl/lv_gt_nanotype.h)—**caller-injected `work_buf` static workspace + zero dynamic heap allocation + unified `gt_font_face_t` / `lv_font_t` frontend binding**.

```c
#include "lvgl.h"
#include "gt_nanotype.h"
#include "lv_gt_nanotype.h"

/* 1. Caller-owned deterministic static workspace: 8 KB golden configuration.
 *    Zero malloc() / free() will ever be invoked inside GT-NanoType. */
static uint8_t s_font_workbuf[GT_NANO_WORKBUF_RECOMMENDED] __attribute__((aligned(8)));
/* Static single-glyph bitmap scratch for LVGL's get_glyph_bitmap() contract
 * (Note: direct gt_font_render_glyph_stream() needs 0 glyph bitmap buffer!) */
static uint8_t s_lv_glyph_bmp[48 * 48] __attribute__((aligned(4)));

static gt_nano_ctx_t    *s_nt_ctx = NULL;
static gt_font_face_t    s_font_face;
static lv_gt_nano_font_t s_ui_font_24;

/* Custom SPI NOR Flash reader (or use built-in gt_nano_mem_read_cb for XIP Flash) */
static int spi_nor_font_read(void *io_user, uint32_t offset, void *dst, uint32_t len)
{
    uint32_t flash_base = *(const uint32_t *)io_user;
    return bsp_spi_flash_read(flash_base + offset, (uint8_t *)dst, len);
}

void ui_font_init_example(void)
{
    static const uint32_t k_otf_flash_addr = 0x00200000UL; /* Raw SourceHanSansCN-Regular.otf */

    /* 2. Bind static 8KB pool & raw .otf/.ttf/.ttc source (0 malloc) */
    gt_nano_config_t cfg = {
        .work_buf               = s_font_workbuf,
        .work_buf_size          = sizeof(s_font_workbuf), /* 8192 B (>= 4096 B min) */
        .read_fn                = spi_nor_font_read,      /* Or gt_nano_mem_read_cb for XIP */
        .io_user                = (void *)&k_otf_flash_addr,
        .font_file_size         = 8540000UL,              /* Raw .otf byte length */
        .small_cjk_gamma_enable = 1                       /* Lightweight 12..20px CJK clarity LUT */
    };

    if (gt_nano_init(&cfg, &s_nt_ctx, &s_font_face) != GT_FONT_OK) {
        return; /* Deterministic error code — never crashes on OOM */
    }

    /* 3. Bind polymorphic gt_font_face_t into a 24px 8bpp LVGL lv_font_t */
    if (lv_gt_nano_bind_face(&s_ui_font_24, &s_font_face, 24, 8,
                             s_lv_glyph_bmp, sizeof(s_lv_glyph_bmp)) != GT_FONT_OK) {
        return;
    }

    /* 4. Standard LVGL widget usage — 100% identical to lv_tiny_ttf */
    lv_obj_t *label = lv_label_create(lv_screen_active());
    lv_obj_set_style_text_font(label, &s_ui_font_24.lv_font, 0);
    lv_label_set_text(label, "GT-NanoType: 8KB Static RAM, 原生直读 .OTF 思源黑体");
}
```

### Verify Zero-Malloc Yourself in CI

Don't take our word for it. Link your firmware target with `-Wl,--wrap=malloc -Wl,--wrap=realloc -Wl,--wrap=free` (or run our binary `.obj` symbol auditor [`tests/build_and_run.ps1`](./tests/build_and_run.ps1) and on-target harness [`benchmarks/mcu_board_harness/`](./benchmarks/mcu_board_harness/)) and assert zero heap calls across the entire `gt_nano_*` lifecycle.

---

## Multi-Ecosystem Build & Integration

`GT-NanoType` ships as 5 self-contained C99 `.c` files (`0` third-party dependencies beyond `<stdint.h>`, `<stddef.h>`, `<string.h>`):

```text
GT-NanoType/
├── include/
│   ├── gt_font_hal.h                     # Polymorphic frontend HAL (GT-NanoType & GT-AtomType)
│   └── gt_nanotype.h                     # Public configuration, API & memory ledger diagnostics
├── src/
│   ├── gt_nanotype_internal.h            # Cortex-M0 safe big-endian helpers & static arena structs
│   ├── gt_nanotype_core.c                # Static workspace slicer, 20x128B LRU cache, SFNT/TTC/cmap/hmtx
│   ├── gt_nanotype_glyf.c                # 3-cursor zero-vertex-buffer TTF glyf + iterative 2x2 composites
│   ├── gt_nanotype_cff.c                 # OpenType CFF v1 + CID FDArray/FDSelect + Type 2 CharString VM
│   └── gt_nanotype_raster.c              # Non-Zero Winding 3-tier streaming scanline rasterizer + Gamma LUT
├── adapters/lvgl/
│   ├── lv_gt_nanotype.h                  # Zero-malloc LVGL v8/v9 lv_font_t drop-in adapter
│   └── lv_gt_nanotype.c
├── benchmarks/mcu_board_harness/         # Stack 0xA5 watermark, SPI I/O vs CPU split timer & lv_tiny_ttf A/B bench
├── examples/dual_engine_switch_poc/      # 1-line switch POC: GT-NanoType -> GT-AtomType (0 UI code change)
├── tests/                                # MSVC /W4 /WX zero-heap .obj auditor, C99 tests & FreeType parity script
├── CMakeLists.txt                        # CMake (STM32 / Zephyr / Desktop) + ESP-IDF component auto-detect
├── idf_component.yml                     # Espressif ESP-IDF Component Manager manifest
├── library.json                          # PlatformIO / Arduino library manifest
└── SConscript                            # RT-Thread SCons package build script
```

- **CMake (STM32 / Zephyr / Linux / Windows)**: `add_subdirectory(GT-NanoType)` and link `gt_nanotype::gt_nanotype`.
- **ESP-IDF (ESP32 / ESP32-S3 / ESP32-C3)**: Drop `GT-NanoType` into your project's `components/` directory—`CMakeLists.txt` and `idf_component.yml` auto-register the component.
- **PlatformIO / Arduino**: Add `GT-NanoType` to `lib_deps`; `library.json` configures include paths and sources automatically.
- **RT-Thread (`scons`)**: Include via `SConscript` (`CPPPATH` and sources exported automatically).
- **Keil MDK / IAR EWARM**: Add `src/*.c` and `adapters/lvgl/lv_gt_nanotype.c` to your project group, enable **C99 mode**, and add `include`, `src`, and `adapters/lvgl` to include paths.

---

## Full-Dimension Benchmark & Ecosystem Matrix

> **Engineering Measurement Disclosure**: In strict compliance with embedded engineering transparency, we never publish synthetic single-glyph timing claims divorced from bus/clock reality or exaggerated memory-free slogans. Actual glyph rasterization frame times and total firmware `.bss`/`.text`/stack consumption depend on clock speed, SPI bus width/frequency, compiler flags, and glyph density—**always subject to target Cortex-M / RISC-V `.map` link reports and on-device benchmarks** (see [`BOARD_VALIDATION_GUIDE.md`](./benchmarks/mcu_board_harness/BOARD_VALIDATION_GUIDE.md)). All ROM sizes below explicitly state character set coverage and **uncompressed** byte counts.

| Dimension | `FreeType` (Heavyweight Reference) | `lv_tiny_ttf` / `stb_truetype` (Legacy MCU Status Quo) | **`GT-NanoType`** (Genitop Open-Source Engine) | **`GT-AtomType`** *(Commercial Flagship)* |
| :--- | :--- | :--- | :--- | :--- |
| **Core Role** | Full desktop / Linux / Android MPU typography stack | Quick MCU prototype library (primary replacement target) | **Permissive open-source zero-malloc embedded TTF/OTF vector engine** | **Commercial atomic-component vector font solution for ~10× Flash BOM reduction** |
| **Font Asset Format & Uncompressed ROM / Flash Size** | Raw TTF/OTF:<br>• GB2312: `4–6 MB`<br>• GBK: `8–15 MB+` | Raw TTF/OTF (cannot shrink):<br>• GB2312: `4–6 MB`<br>• GBK: `8–15 MB+` | Direct raw TTF/OTF (or user-subsetted):<br>• GB2312: `4–6 MB`<br>• GBK: `8–15 MB+` | **Atom-reconstructed dedicated `.bin` (~10× smaller than raw TTF)**:<br>• **GB2312 full set (6,763 Hanzi) zero-tail uncompressed real `.bin`: `434,790 B` (`~425 KB`)**<br>• **GBK full set (21,000+ Hanzi) uncompressed: `~1 MB` class** *(hand-crafted V1 baseline `947,537 B` ~ `1.2 MB`; V3 evolving at parity)* |
| **External NOR Flash & Hardware BOM Impact** | Requires eMMC / NAND / `16 MB+` NOR + DRAM | Forces **`16 MB` external SPI NOR Flash** for full CJK | Ideal when Flash budget fits raw/subsetted TTF/OTF (e.g., Latin or small CJK subsets) | **Cuts external `16 MB` NOR down to `2 MB / 4 MB` (or fits inside MCU internal Flash)**—saving significant per-unit hardware BOM cost at scale |
| **Runtime SRAM & Allocation Model** | `80–200 KB+` dynamic heap; heavy `malloc/free` | `25–50 KB` dynamic heap spikes; frequent `malloc/free` fragmentation risk | **`8 KB` golden static workspace** (`5–10 KB` configurable, `4 KB` min floor)<br>**100% Zero-Malloc** *(total firmware RAM subject to target `.map`)* | **Deterministic few-KB static SRAM, 100% Zero-Malloc** *(exact footprint subject to target Cortex-M / RISC-V `.map` & on-device benchmarks)* |
| **Outline Curves & File Compatibility** | `.ttf` + `.otf` (at large code/RAM cost) | `.ttf` quadratic focus; **weak or broken support for CID-keyed CFF `.otf` (e.g., raw Source Han Sans)** | **Native `.ttf` (TrueType quadratic) + `.otf` (including unmodified CID-keyed CFF cubic CJK fonts)** | **100% reconstructed from licensed target commercial TTF/OTF outlines** via shared original-foundry component masters + `8B` rigid transforms |
| **Slow SPI NOR Flash I/O Behavior** | Expects OS filesystem / big RAM caches | Scattered random reads across `cmap/loca/glyf/hmtx`; scroll stutter on slow SPI | Streaming scanline rasterizer + **`20×128B` SPI Flash page cache & lookup micro-LUT** | **Compact localized shared-component addressing + `8B` rigid assembly** eliminates multi-table random seek thrashing *(FPS subject to on-device test)* |
| **Visual Fidelity (`16px` – `256px`)** | Mature bytecode/auto-hinting & AA | Small CJK sizes often blur or clump without CJK tuning | Non-Zero Winding grayscale AA + **lightweight CJK small-size clarity LUT** | **`256px` original-foundry curve/hook fidelity + `16px / 48px` balanced crisp stems** (verified by Genitop GQV two-tier visual gate) |
| **Font IP Licensing, Global Shaping & Anti-Cloning** | Engine OSS; font copyright & extraction risk 100% user's burden | Engine OSS; raw TTF sits exposed in Flash & copyright compliance is DIY | Engine Apache-2.0 OSS; load compliant OSS fonts (e.g., SIL OFL-1.1); commercial protection is DIY | **Turnkey commercial package**: clear commercial font IP license / custom conversion + **Arabic / Thai / Indic / Tibetan complex shaping** + **MCU UID lock / Genitop Encrypted Font IC** |
| **UI Framework Integration & Migration** | Custom integration effort | Built into LVGL, but switching to compact commercial formats requires UI rewrites | **1-minute drop-in for `lv_tiny_ttf`** (`lv_font_t` & `GT-HMI-Engine`) | **Shares identical frontend driver ABI with `GT-NanoType` — `0` lines of UI code rewrite!** |

> *Legacy Compatibility Note*: Genitop's classic stroke-based **`GT-LiteType`** (internal V1) remains maintained solely for existing legacy chip platforms and installed customer assets; all new embedded vector designs standardize on open-source **`GT-NanoType`** and commercial flagship **`GT-AtomType`**.

---

## When You Hit the 4MB Flash Wall: Seamless 0-UI-Rewrite Upgrade to `GT-AtomType`

`GT-NanoType` gives you 100% of our open-source rasterization engineering—no nag screens, no disabled CFF tables, no artificial glyph caps. For Western/Latin interfaces, subsetted CJK menus, or boards that already carry large Flash storage, **`GT-NanoType` alone is all you need in production.**

### Why Raw CJK `.ttf/.otf` Files Cannot Physically Fit in `500 KB`

The bottleneck appears when your product moves from prototype to **mass-production BOM lock** on a cost-sensitive MCU (for instance, an ESP32-C3 with `4 MB` total Flash split across Wi-Fi/BLE stacks and dual-OTA partitions, or an STM32 / RISC-V controller where dropping an external `16 MB` SPI NOR chip saves real hardware margin on every unit shipped).

Even though `GT-NanoType` shrinks runtime workspace RAM to `8 KB`, an unmodified Chinese `.ttf` or `.otf` file still demands **`4–6 MB` for GB2312** and **`10–15 MB` for GBK**. Why?
- OpenType stores independent outline control points for every radical occurrence across thousands of characters—encoding `氵`, `口`, `木`, `辶`, and `欠` hundreds of times over alongside `cmap`, `hmtx`, and index tables.
- Wrapping a `10 MB` font in generic block compression (`zlib`/`LZ4`) either requires big RAM decompression buffers or ruins random-access glyph seek latency over SPI Flash.

### Atomic Component Reconstruction: ~10× Uncompressed ROM Reduction

**`GT-AtomType`** solves the Flash wall at the geometric structure layer rather than with generic byte compression:
- **100% Target-Foundry Outline Fidelity**: Reconstructs glyphs directly from licensed original commercial TTF/OTF contours into **shared original-foundry component masters** assembled via **`8-byte` rigid placement transforms**—zero residual tail patches, preserving asymmetric hooks, smooth `256px` curves, and crisp `16px` stem balance under Genitop's two-tier GQV visual quality gate.
- **GB2312 Full Set (6,763 Hanzi)**: **`434,790 B` (`~425 KB`)** zero-tail **uncompressed** real `.bin` *(vs. `4–6 MB` raw TTF/OTF — ~10× smaller)*.
- **GBK Full Set (21,000+ Hanzi)**: **`~1 MB` class uncompressed** *(hand-crafted V1 baseline `947,537 B` ~ `1.2 MB`, V3 evolving at parity; vs. `10–15 MB` raw TTF/OTF — ~10× smaller)*.

### Swap 1 Driver Init Line — Rewrite `0` Lines of UI Code

Because `GT-NanoType` and `GT-AtomType` share the exact same `gt_font_face_t` / `lv_font_t` / `GT-HMI-Engine` frontend driver contract, your entire UI codebase stays untouched when hardware engineering tightens the Flash BOM (run the runnable POC in [`examples/dual_engine_switch_poc/`](./examples/dual_engine_switch_poc/) to see this live in terminal ASCII grayscale!):

```c
/* Prototype / Large-Flash Builds (Open-Source GT-NanoType populates s_font_face): */
// gt_nano_init(&nano_cfg, &s_nt_ctx, &s_font_face);

/* Mass-Production BOM Lock (Commercial GT-AtomType populates the SAME gt_font_face_t — 434,790 B / ~425 KB GB2312): */
gt_atomtype_init(&atom_cfg, &s_atom_ctx, &s_font_face);

/* Identical LVGL binding & every lv_label / style / animation file below changes 0 lines! */
lv_gt_nano_bind_face(&s_ui_font_24, &s_font_face, 24, 8, s_lv_glyph_bmp, sizeof(s_lv_glyph_bmp));
lv_obj_set_style_text_font(label, &s_ui_font_24.lv_font, 0);
```

### What Else Ships with `GT-AtomType` for Mass Production?

1. **Clear Commercial Font IP Licensing**: Choose from Genitop's self-developed commercial typeface families (such as `GT RouHei`, `GT Hei`, `GT Song`), audited open-source license compliance packages (e.g., SIL OFL-1.1), or dedicated structural conversion of third-party commercial fonts your company has already licensed—eliminating post-launch font copyright lawsuits.
2. **Global Complex-Script Shaping**: Turnkey embedded layout & shaping support for export SKUs—including **Arabic** (RTL contextual joining), **Thai** (multi-level tone mark stacking), **Indic / Devanagari**, and **Tibetan** (e.g., `GT Tibetan Uchen` complex subjoined stacks)—without porting heavyweight `HarfBuzz` onto tiny MCUs.
3. **Flexible Anti-Cloning Delivery (Software SDK or Encrypted Font IC)**:
   - **Pure Firmware Mode**: Pre-compiled static library (Keil MDK / IAR / GCC) + `.bin` bound to target MCU hardware UID.
   - **Turnkey Hardware Mode**: Pre-programmed **Genitop Encrypted Font IC**—drop it onto your SPI bus like a standard Flash part with hardware-grade anti-cloning and zero software provisioning overhead.

---

## Production Checklist, Licensing & On-Target Evaluation

- [ ] **Audit Heap Safety**: Confirm `malloc` call count `== 0` in your font rendering path under continuous multi-page scroll stress.
- [ ] **Verify Font License Rights**: `GT-NanoType` engine source code is licensed under **[Apache License 2.0](./LICENSE)** (commercial-friendly with explicit patent grant). Remember that an open-source *engine* does not make arbitrary `.ttf/.otf` files found online free for commercial firmware embedding—verify SIL OFL-1.1 terms (e.g., for Source Han Sans) or obtain commercial typeface licensing.
- [ ] **Check Flash Partition Budget**: Include dual-OTA firmware slots, wireless stacks, and UI assets when sizing `2 MB` / `4 MB` / `16 MB` SPI NOR Flash.
- [ ] **Benchmark on Real Silicon**: Use [`benchmarks/mcu_board_harness/`](./benchmarks/mcu_board_harness/) to measure `.text`/`.bss` in your compiler `.map` file, `0xA5` peak stack consumption, and SPI Flash vs. CPU split timing on your target Cortex-M / RISC-V board.

**Need to benchmark `GT-AtomType` on your board today?**
Grab our **No-NDA 200-Glyph On-Target Evaluation Kit** (includes 200 high-frequency Hanzi + ASCII `.bin` and Cortex-M / RISC-V evaluation static libraries) to measure exact `.map` footprint, `256px` curve quality, and SPI scroll smoothness on your own hardware before talking to sales.
