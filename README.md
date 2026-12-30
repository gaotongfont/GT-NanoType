# GT-NanoType™ `v1.0.1`

### Deterministic Zero-Malloc, Zero-Float TTF & OTF/CFF Vector Font Engine in 2KB–8KB Static RAM

[![CI](https://github.com/gaotongfont/GT-NanoType/actions/workflows/ci.yml/badge.svg)](https://github.com/gaotongfont/GT-NanoType/actions/workflows/ci.yml)
[![Release](https://img.shields.io/badge/Release-v1.0.1-blue.svg)](#core-engineering-highlights)
[![License: Apache-2.0](https://img.shields.io/badge/License-Apache_2.0-2ea44f.svg)](./LICENSE)
[![Code Flash](https://img.shields.io/badge/ARM_Code_Flash-11.85_KiB_(Minimal)_%7C_19.35_KiB_(Default)-success.svg)](#how-to-choose-your-configuration-arm-cortex-m-performance)
[![Zero-Malloc](https://img.shields.io/badge/Determinism-0_malloc_%7C_0_float_%7C_0_.bss-critical.svg)](#why-gt-nanotype)
[![Static Pool](https://img.shields.io/badge/Static_Workspace-2KB_(XIP)_%7C_3KB_%7C_4KB_%7C_8KB-007ec6.svg)](#exact-static-ram-partition-ledger-0-bytes-slack)
[![TTF + OTF/CFF](https://img.shields.io/badge/Outlines-TTF_(glyf)_%2B_OTF_(CID_CFF)_%2B_XIP-8a2be2.svg)](#why-gt-nanotype)
[![LVGL Ready](https://img.shields.io/badge/LVGL-v8.x_%26_v9.x_Ready-ff69b4.svg)](#1-minute-drop-in-replacement-for-lv_tiny_ttf)
[![Cortex-M0 Safe](https://img.shields.io/badge/Targets-Cortex--M0%2B_%7C_M4_%7C_RISC--V_%7C_ESP32-orange.svg)](#multi-ecosystem-build--integration)

**English** | **[简体中文](./README_zh.md)** | **[GitHub](https://github.com/gaotongfont/GT-NanoType)** | **[Gitee Mirror (国内镜像)](https://gitee.com/genitop/gt-nanotype)**

`GT-NanoType` is a deterministic, clean-room embedded vector font rasterizer engineered in pure C99 by **[Shenzhen Genitop Semiconductor Co., Ltd.](https://www.gaotongfont.cn) (Genitop / 高通字库)** for resource-constrained microcontrollers, RTOS devices, and HMI panels.

Hand it a fixed static array—as small as **`2 KB` (`2,048 B`) for Pure-TTF XIP**, **`3 KB` (`3,072 B`) for Pure-TTF SPI**, **`4 KB` (`4,096 B`) Dual-Format Minimum**, or **`8 KB` (`8,192 B`) Golden Default**—and an unmodified `.ttf`, `.otf`, or `.ttc` file (including **CID-keyed CFF cubic Bézier CJK fonts like `SourceHanSansCN-Regular.otf`**), and render crisp grayscale typography across arbitrary pixel sizes (`12px` to `256px+`) with **zero `malloc`/`realloc`/`free`**, **zero floating-point instructions**, **zero `.bss` globals**, and **zero C recursion**.

---

## Core Engineering Highlights

- **`2.4×–2.7×` Faster than `LVGL TinyTTF` @ `24px` (Up to `3.6×–4.8×` Across `16px–128px`) in `0 B` Heap**: Single-pass compact 26.6 contour caching (`P4 → P3`) decodes glyph outlines once inside idle workspace RAM instead of re-reading Flash across scanline bands. Under identical bare-metal **ARM Cortex-M4 (`64 MHz + 40 MHz SPI / XIP`, `arm-none-eabi-gcc -Os -mfloat-abi=soft`)** benchmarks, `GT-NanoType v1.0.1` renders `24px` TrueType Hanzi in **`5.31 ms` (4KB XIP) / `5.98 ms` (8KB SPI)** and CID-CFF `.otf` in **`3.28 ms` (4KB XIP) / `3.93 ms` (8KB SPI)**—beating `61.3 KB`-heap `LVGL TinyTTF` (`14.25 ms`) with **`0 B` dynamic heap**.
- **Zero Dynamic Heap, Zero Float & Zero 64-Bit Soft-Division**: Strict `0` `malloc`/`free`, `0` floating-point instructions, `0 B` global `.data`/`.bss`, and `0` `libgcc` 64-bit software division calls (`__aeabi_ldivmod == 0` on Cortex-M4).
- **Native Raw `.ttf` + CID-Keyed CFF `.otf` + `.ttc`**: Directly renders both TrueType quadratic curves and unmodified OpenType CID-CFF cubic Bézier CJK fonts (such as `SourceHanSansCN-Regular.otf`) that `lv_tiny_ttf` fails to load.
- **All 6 Modular ROM Profiles Smaller than `LVGL TinyTTF` (`20.09 KiB`)**: Out-of-the-box full `.ttf + .otf` SPI+XIP links to **`19.35 KiB` (`19,812 B`)**, while optional compile-time trim macros (`-DGT_NANO_DISABLE_CFF`, `-DGT_NANO_DISABLE_GLYF`, `-DGT_NANO_XIP_ONLY`) scale down to **`11.85 KiB` (`12,138 B`) + `2 KB` static RAM**.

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

- **100% Zero-Malloc, Zero-Float, Zero-`.bss` & Zero-Recursion Determinism**: Operates strictly inside a caller-provided static byte array (**`8 KB` golden default**, **`4 KB` dual-format floor**, **`3 KB` Pure-TTF SPI**, or **`2 KB` Pure-TTF XIP**). Zero hidden heap allocations, zero floating-point instructions, zero 64-bit soft-division (`__aeabi_ldivmod`) on Cortex-M4, Cortex-M0/M0+ alignment-hardened (verified under hardware `SCB->CCR.UNALIGN_TRP = 1` in QEMU), trivial MISRA-C static auditability. *(Note: Actual board frame render timing and full-firmware RAM are always subject to target Cortex-M / RISC-V `.map` link reports and on-device benchmarks.)*
- **Native `.ttf` + `.otf` (CID-Keyed CFF) + `.ttc` Pipeline with Modular Cropping**: Directly interprets TrueType quadratic outlines (`glyf` simple + nested `2×2` affine composites) and OpenType CFF v1 cubic charstrings (`CFF `, including CID-keyed `FDArray`/`FDSelect` CJK fonts) with iterative fixed-depth stacks inside `work_buf`. Strip unused parsers or SPI cache at compile time via `-DGT_NANO_DISABLE_CFF`, `-DGT_NANO_DISABLE_GLYF`, and `-DGT_NANO_XIP_ONLY`.
- **Single-Pass Compact Contour Cache (`P4 → P3`) + Streaming Non-Zero Winding Rasterizer + SPI MRU/LRU or Zero-Cache XIP**: Decodes outlines once into compact 26.6 fixed-point segments inside `work_buf`, then evaluates scanlines in tight bands (`8×` vertical oversampling at `≤32px`, `4×` at `>32px`, direction-packed 32-bit crossings preventing stroke-overlap white holes). Supports both **Zero-Cache Memory-Mapped XIP (`cfg.xip_base`, `0 B` page cache)** and **External SPI NOR Flash (`20 × 128 B` O(1) MRU + associative LRU page cache)**.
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

    subgraph NANO ["2. GT-NanoType v1.0.1 (Open-Source Zero-Malloc Engine)"]
        N_ROM["Unmodified Raw .ttf + CID-Keyed .otf (SPI Flash or Zero-Cache XIP)"]
        N_CACHE["O(1) MRU + 20x128B SPI Page Cache (or 0B XIP Direct) + Micro-LUT"]
        N_POOL["Caller 2KB/3KB/4KB/8KB Static Pool (0 malloc, 0 float, 0 .bss)"]
        N_RAST["P4->P3 Single-Pass Contour Cache + Non-Zero Winding Rasterizer + Gamma LUT"]
        N_ABI["Unified Frontend Driver ABI (gt_font_face_t / lv_font_t / GT-HMI-Engine)"]
        N_ROM --> N_CACHE --> N_POOL --> N_RAST --> N_ABI
    end

    subgraph V3 ["3. GT-AtomType V3 (Commercial Flagship - ~10x Flash ROM Reduction)"]
        V_ROM["Uncompressed F0 .bin (LV1: 386 KiB | GB2312: 510 KiB | GBK-Full: 1.20 MiB)"]
        V_COMP["Shared Original-Foundry Component Masters + Rigid Assembly (0 Tail)"]
        V_SRAM["Deterministic 2KB XIP / 3KB-8KB SPI Static SRAM (100% Zero-Malloc)"]
        V_GQV["GQV-Gated Fidelity (16px Crisp Stems to 256px Original-Curve Hooks)"]
        V_ROM --> V_COMP --> V_SRAM --> V_GQV --> N_ABI
    end
```

### Exact Static RAM Partition Ledger (`0 Bytes` Slack)

Every byte of your `work_buf` is deterministically sliced at `gt_nano_init()`—verified by `gt_nano_get_diagnostics()`, MSVC `.obj` audits, and ARM Cortex-M0+ QEMU runs (`0` heap symbols, `0` float, `0 B` `.bss`). On 32-bit ARM Cortex-M / RISC-V targets, narrower 4-byte pointers shrink `ctx_header` even further (`416 B` in Full Dual 8KB, `288 B` in Pure-TTF XIP), automatically expanding the scanline crossing pool (`312` crossings in 8KB Dual, `1,236` in 8KB Pure-TTF XIP).

| Workspace Partition | `2,048 B` Pure-TTF XIP (`GT_NANO_WORKBUF_XIP_TINY_TTF`) | `3,072 B` Pure-TTF SPI (`GT_NANO_WORKBUF_TINY_TTF`) | `4,096 B` Dual Floor (`GT_NANO_WORKBUF_MIN`) | **`8,192 B` Golden Default (`GT_NANO_WORKBUF_RECOMMENDED`)** | `10,240 B` Extended (`10 KB`) |
| :--- | ---: | ---: | ---: | ---: | ---: |
| **0. Engine Context Header (`ctx_header`)** | `352 B` (17.2%) | `400 B` (13.0%) | `496 B` (12.1%) | **`496 B`** (6.1%) *(ARM32: `416 B`)* | `496 B` (4.8%) |
| **1. SPI Flash LRU Page Cache (`io_page_cache`)** | **`0 B`** (XIP Direct) | `840 B` (`6×128 B`) | `1,120 B` (`8×128 B`) | **`2,800 B`** (`20×128 B`, 34.2%) | `3,920 B` (`28×128 B`) |
| **2. Table & Lookup Micro-Cache (`table_micro_cache`)** | `288 B` (14.1%) | `400 B` (13.0%) | `688 B` (16.8%) | **`1,760 B`** (21.5%) | `2,448 B` (23.9%) |
| **3. Iterative Parse & VM Stacks (`parse_subr_stack`)** | `432 B` (21.1%) | `432 B` (14.1%) | `936 B` (22.9%) | **`1,208 B`** (14.7%) *(ARM32: `1,200 B`)* | `1,280 B` (12.5%) |
| **4. Streaming Scanline Raster (`scanline_raster`)** | `976 B` (`196` cross) | `1,000 B` (`202` cross) | `856 B` (`118` cross) | **`1,928 B`** (`290` cross; *ARM32: `2,016 B` / `312`*) | `2,096 B` (`332` cross) |
| **Unused Slack (`unused_slack`)** | **`0 B`** (0.0%) | **`0 B`** (0.0%) | **`0 B`** (0.0%) | **`0 B`** (0.0%) | **`0 B`** (0.0%) |
| **Total Static Workspace (`work_buf_total`)** | **`2,048 B`** | **`3,072 B`** | **`4,096 B`** | **`8,192 B`** | **`10,240 B`** |

> *Bit-Exact Invariant*: Verified in CI across Windows MSVC and 32-bit ARM Cortex-M0+ QEMU (`SCB->CCR.UNALIGN_TRP = 1`): **`2 KB XIP == 3 KB SPI == 4 KB XIP/SPI == 8 KB SPI` produce 100% bit-exact pixel output** (`malloc` / `calloc` / `realloc` / `free` == `0`).

### `16px` – `128px` Full-Range Runtime RAM Scaling Comparison

In the raw `.ttf / .otf` engine arena, `FreeType 2` requires `~212–946 KB` of dynamic heap (`malloc`) and `LVGL TinyTTF` (`stb_truetype`) triggers `61.3–74.6 KB` of dynamic `malloc/free` sawtooth spikes on Cortex-M4 (with no native scanline streaming and no CFF `.otf` support). By contrast, **`GT-NanoType v1.0.1`** operates strictly inside a **constant `2 KB` (TTF XIP) / `3 KB` (TTF SPI) / `4 KB – 8 KB` static workspace with `0 B` dynamic heap**—holding a flat horizontal straight line across `16px` to `128px+`:

![16px-128px Full-Range Rendering RAM Footprint Comparison](./docs/assets/benchmark_ram_by_size.png)

---

## How to Choose Your Configuration & ARM Cortex-M Performance

> **Measurement Methodology & Scope Disclosure**: Code Flash sizes, symbol audits, and hardware MSP call-stack peaks below are produced automatically by [`benchmarks/mcu_board_harness/qemu_cortex_m/run_arm_ci_audit.py`](./benchmarks/mcu_board_harness/qemu_cortex_m/run_arm_ci_audit.py) (`arm-none-eabi-gcc -Os -mthumb -mfloat-abi=soft -ffunction-sections -fdata-sections -Wl,--gc-sections`) and bare-metal QEMU (`mps2-an385` / `mps2-an386`). Emulated QEMU instruction counts reflect pure CPU algorithmic efficiency and are **not** substitutes for physical MCU board wall-clock timing (which also depends on Flash wait states, ART/I-Cache, SPI bus clock/quad mode, and DMA). Always validate physical board timing with [`benchmarks/mcu_board_harness/`](./benchmarks/mcu_board_harness/).

### 1. How to Choose Your Configuration? (One Codebase, Zero-Config Default, 2 Optional Trim Macros)

You do **not** need to manage multiple firmware branches. `GT-NanoType v1.0.1` is a single C99 codebase that works out of the box with zero configuration macros, plus two optional compile-time switches when squeezing into ultra-tiny MCUs:

| Target Scenario | Compile Macro(s) / CMake Option | Supported Formats & Flash Bus | Cortex-M4 Linked ROM (`GNU ld .map` Engine + LVGL) | Recommended Static Workspace |
| :--- | :--- | :--- | ---: | :--- |
| **1. Default Out-of-the-Box (90% of Projects)** | **None (`0` macros)** | `.ttf` + `.otf` (CID-CFF) + `.ttc` over **SPI NOR & XIP** | **`19.35 KiB`** (`19,812 B`) | **`8 KB`** golden (`4 KB` min) |
| **2. Pure `.ttf` Only (Strip CFF Parser)** | `-DGT_NANO_DISABLE_CFF` | `.ttf` over **SPI NOR & XIP** *(all profiles `< TinyTTF 20.09 KiB`)* | **`12.92 KiB`** (`13,234 B`) | **`3 KB` – `8 KB`** |
| **3. Pure `.otf` Only (Strip `glyf` Parser)** | `-DGT_NANO_DISABLE_GLYF` | CID-CFF `.otf` over **SPI NOR & XIP** | **`15.75 KiB`** (`16,128 B`; XIP: `14.84 KiB`) | **`4 KB` – `8 KB`** |
| **4. Internal Flash / QSPI XIP Direct Mode** | Add `-DGT_NANO_XIP_ONLY` *(or `cfg.xip_base`)* | Zero-page-cache memory-mapped XIP (`18.16 KiB` Dual XIP; **`11.85 KiB` Pure-TTF XIP**) | **`11.85 – 18.16 KiB`** (`12,138 – 18,598 B`) | **`2 KB`** (TTF XIP) / **`4 KB`** (Dual XIP) |

- **Zero-Allocation & Alignment Guarantees Across All Builds**: **`0` heap symbols (`malloc/free/_sbrk == 0`)**, **`0` soft-float symbols (`__aeabi_f*/__aeabi_d* == 0`)**, **`0 B` `.data` / `0 B` `.bss`**, and **`0` 64-bit soft-division calls (`__aeabi_ldivmod == 0`) on Cortex-M4**.
- **Authentic 32-Bit ARM Bare-Metal Call-Stack Peak (`0xA5` MSP watermark in QEMU with `SCB->CCR.UNALIGN_TRP = 1`)**: `gt_nano_init()` **`436 B`–`780 B`**; `gt_font_render_glyph_stream()` @ `24px` **`1,080 B`–`1,236 B`**.

<details>
<summary><b>Appendix: Complete 6-Combination ARM Cortex-M4 / Cortex-M0+ GNU ld .map Byte Breakdown (Click to Expand)</b></summary>

<br>

| Build Combination | Compile Macros / CMake Options | Cortex-M4 Pure Kernel (`.text+.rodata`) | Cortex-M4 Kernel + LVGL Adapter (`GNU ld .map`) | Cortex-M4 Full QEMU Harness ELF (incl. `newlib-nano`) | Cortex-M0+ Full QEMU Harness ELF | Min Static Workspace | `.data + .bss` |
| :--- | :--- | ---: | ---: | ---: | ---: | :---: | ---: |
| **Minimal: Pure-TTF XIP** | `-DGT_NANO_DISABLE_CFF -DGT_NANO_XIP_ONLY` | `11,636 B` (`11.36 KiB`) | **`12,138 B` (`11.85 KiB`)** | `13,588 B` (`13.27 KiB`) | `14,428 B` (`14.09 KiB`) | **`2,048 B` (`2 KB`)** | `0 B` |
| **Pure-TTF SPI+XIP** | `-DGT_NANO_DISABLE_CFF` | `12,732 B` (`12.43 KiB`) | **`13,234 B` (`12.92 KiB`)** | `14,740 B` (`14.39 KiB`) | `15,672 B` (`15.30 KiB`) | **`3,072 B` (`3 KB`)** | `0 B` |
| **Pure-OTF XIP** | `-DGT_NANO_DISABLE_GLYF -DGT_NANO_XIP_ONLY` | `14,696 B` (`14.35 KiB`) | **`15,198 B` (`14.84 KiB`)** | `16,652 B` (`16.26 KiB`) | `17,512 B` (`17.10 KiB`) | `4,096 B` (`4 KB`) | `0 B` |
| **Pure-OTF SPI+XIP** | `-DGT_NANO_DISABLE_GLYF` | `15,626 B` (`15.26 KiB`) | **`16,128 B` (`15.75 KiB`)** | `17,636 B` (`17.22 KiB`) | `18,588 B` (`18.15 KiB`) | `4,096 B` (`4 KB`) | `0 B` |
| **Full TTF+OTF XIP** | `-DGT_NANO_XIP_ONLY` | `18,096 B` (`17.67 KiB`) | **`18,598 B` (`18.16 KiB`)** | `20,084 B` (`19.61 KiB`) | `21,104 B` (`20.61 KiB`) | `4,096 B` (`4 KB`) | `0 B` |
| **Default: Full TTF+OTF SPI+XIP** | *(default, `0` macros)* | `19,310 B` (`18.86 KiB`) | **`19,812 B` (`19.35 KiB`)** | `21,356 B` (`20.86 KiB`) | `22,552 B` (`22.02 KiB`) | `4,096 B` (`8 KB` rec.) | `0 B` |

</details>

### 2. Bare-Metal ARM Cortex-M4 (`64 MHz + 40 MHz SPI / XIP`) `24px` Single-Glyph Speed Breakdown

Compiled under identical bare-metal flags (`arm-none-eabi-gcc 16.2.0 -mcpu=cortex-m4 -mthumb -mfloat-abi=soft -Os -Wl,--gc-sections`) and executed in `qemu-system-arm 11.2.0 (-M mps2-an386 -cpu cortex-m4 -icount shift=0)` on Warm-Stream common Hanzi (`高 / 智 / 通`, `8bpp` anti-aliased). End-to-end latency decomposes **MCU CPU Compute (`N_insn × 1.25 / 64 MHz`) + SPI Flash I/O (`io_calls × 2.0 µs + io_bytes × 8 / 40 MHz`)**:

![ARM Cortex-M4 24px Single-Glyph Speed and SPI I/O Breakdown](./docs/assets/benchmark_speed_cm4.png)

| Engine & Build Configuration | Font Asset | Dynamic Heap Peak | `24px` Thumb-2 Instructions | `24px` Warm SPI Reads (`128 B` Page) | End-to-End `24px` Latency (`CPU + SPI`) | Speedup vs. `LVGL TinyTTF` (`24px` / `16–128px`) |
| :--- | :---: | ---: | ---: | ---: | ---: | :--- |
| `LVGL TinyTTF` (`stb_truetype v1.28`, soft-fp + `2 KB` cache) | Raw `.ttf` *(Rejects `.otf`)* | **`61.3 KB` (`74.6 KB` max)** | `720,053` | `6.67` (`853 B`) | `14.06 + 0.18 = 14.25 ms` | **`1.00×` baseline** *(heavy `malloc` churn)* |
| **`GT-NanoType v1.0.1` (Pure-TTF, `8 KB` SPI)** | Raw `.ttf` (SPI) | **`0 B`** | **`296,987`** | `6.67` (`853 B`) | **`5.80 + 0.18 = 5.98 ms`** | **`2.38×` (`~2.4×`)** @ `24px` (`2.32×–3.57×`) |
| **`GT-NanoType v1.0.1` (Pure-TTF, `4 KB` XIP)** | Raw `.ttf` (XIP) | **`0 B`** | **`271,840`** | **`0` (`0 B`)** | **`5.31 + 0.00 = 5.31 ms`** | **`2.68×` (`~2.7×`)** @ `24px` (`2.55×–3.67×`) |
| **`GT-NanoType v1.0.1` (Pure-TTF Minimal, `2 KB` XIP)** | Raw `.ttf` (XIP) | **`0 B`** | **`332,053`** | **`0` (`0 B`)** | **`6.49 + 0.00 = 6.49 ms`** | **`2.20×` faster** @ `24px` (`2 KB` static floor) |
| **`GT-NanoType v1.0.1` (Default Dual, `8 KB` SPI)** | Raw CID-CFF `.otf` | **`0 B`** | **`184,533`** | `11.67` (`1,493 B`) | **`3.60 + 0.32 = 3.93 ms`** | **`3.63×` faster** @ `24px` (`3.45×–4.78×`, native `.otf`) |
| **`GT-NanoType v1.0.1` (Dual XIP, `4 KB` XIP)** | Raw CID-CFF `.otf` | **`0 B`** | **`167,947`** | **`0` (`0 B`)** | **`3.28 + 0.00 = 3.28 ms`** | **`4.34×` faster** @ `24px` (zero-cache `.otf` XIP) |
| *Shared-`gt_font_hal.h` Ref*: **`GT-AtomType V3` (`8 KB` SPI)** | `1.20 MiB` GBK `F0 .bin` | **`0 B`** | `223,427` | `11.67` (`1,493 B`) | **`4.36 + 0.32 = 4.69 ms`** | `3.04×` faster · **`~10×` smaller external Flash** |
| *Shared-`gt_font_hal.h` Ref*: **`GT-AtomType V3` (`4/8 KB` XIP)** | `1.20 MiB` GBK `F0 .bin` | **`0 B`** | `206,093` | `0` (`0 B`) | **`4.03 + 0.00 = 4.03 ms`** | `3.54×` faster · low-Flash commercial sibling |

> *QEMU Instruction Simulation & Analytical SPI Model Scope Note*: `N_insn` and `128 B` SPI Flash transactions are exact bare-metal instruction-level measurements; projected millisecond figures follow `T_total = N_insn × 1.25 / 64 MHz + io_calls × 2.0 µs + io_bytes × 8 / 40 MHz` (XIP physical board timing also depends on internal/QSPI cache wait states) and do **not** replace physical board DWT/oscilloscope measurements.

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
| **`SourceHanSansCN-Regular.otf`** (`7.98 MB` CID-OTF) | `70` (`8,960 B`) | **`20` (`2,560 B`)** | **`0` (`0 B`)** | **`0` (`0 B`)** | **`25` (`3,200 B`)** | `57.74%` *(single-pass contour cache)* |
| **`simhei.ttf`** (`9.29 MB` TTF) | `11` (`1,408 B`) | **`9` (`1,152 B`)** | **`0` (`0 B`)** | **`0` (`0 B`)** | **`15` (`1,920 B`)** | **`99.09%`** |
| **`arial.ttf`** (`1.00 MB` TTF) | `62` (`7,936 B`) | **`5` (`640 B`)** | **`0` (`0 B`)** | **`0` (`0 B`)** | **`12` (`1,536 B`)** | **`96.19%`** |
| **`SourceHanSansCN` / `simhei` (XIP Direct Mode)** | **`0` (`0 B`)** | **`0` (`0 B`)** | **`0` (`0 B`)** | **`0` (`0 B`)** | **`0` (`0 B`)** | **Zero-Cache XIP (`0 B` page RAM)** |

> *Engineering Insight*: `P4 → P3` single-pass compact contour caching eliminates redundant multi-band Flash page re-reads (holding 48-stroke `SourceHanSansCN` `龘` cold SPI reads down to just **`25` calls / `3,200 B`** because outlines are parsed once into RAM). When your font resides in memory-mapped internal or QSPI XIP Flash, simply set `cfg.xip_base = font_ptr` (and optionally `-DGT_NANO_XIP_ONLY`) to bypass the `20 × 128 B` page cache completely (`0 B` page-cache RAM, unlocking **`2 KB`** Pure-TTF XIP). When hardware Flash BOM cannot accommodate multi-MB raw OpenType files, Genitop's complementary sibling **`GT-AtomType`** shrinks full CJK storage by `~10×` behind the exact same `gt_font_face_t` HAL.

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

    /* 2. Bind static workspace & raw .otf/.ttf/.ttc source (0 malloc)
     *    - External SPI Flash: set .read_fn + .io_user (3KB pure-TTF / 4KB dual / 8KB golden)
     *    - Memory-Mapped XIP : set .xip_base = flash_ptr, .read_fn = NULL (down to 2KB pure-TTF!) */
    gt_nano_config_t cfg = {
        .work_buf               = s_font_workbuf,
        .work_buf_size          = sizeof(s_font_workbuf), /* 8192 B (or 2048 B XIP pure-TTF / 3072 B SPI pure-TTF / 4096 B min) */
        .read_fn                = spi_nor_font_read,      /* Set NULL when using .xip_base */
        .io_user                = (void *)&k_otf_flash_addr,
        .xip_base               = NULL,                   /* Set Flash XIP pointer for 0B page-cache direct mode */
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
├── benchmarks/
│   ├── plot_benchmarks.py                # Reproducible 220-DPI benchmark chart generator (docs/assets/)
│   └── mcu_board_harness/                # Stack 0xA5 watermark, SPI I/O vs CPU split timer & lv_tiny_ttf A/B bench
├── docs/
│   ├── assets/                           # RAM scaling, Cortex-M4 glyph speed & Flash/ROM BOM comparison charts
│   └── images/                           # Multi-size FreeType parity & composite/Gamma visual atlases
├── examples/dual_engine_switch_poc/      # 1-line switch POC: GT-NanoType -> GT-AtomType (0 UI code change)
├── tests/                                # MSVC /W4 /WX zero-heap .obj auditor, C99 tests & FreeType parity script
├── CMakeLists.txt                        # CMake (STM32 / Zephyr / Desktop) + ESP-IDF component auto-detect
├── idf_component.yml                     # Espressif ESP-IDF Component Manager manifest
├── library.json                          # PlatformIO / Arduino library manifest
└── SConscript                            # RT-Thread SCons package build script
```

- **CMake (STM32 / Zephyr / Linux / Windows)**: `add_subdirectory(GT-NanoType)` and link `gt_nanotype::gt_nanotype`. Optional modular cropping options: `-DGT_NANOTYPE_DISABLE_CFF=ON`, `-DGT_NANOTYPE_DISABLE_GLYF=ON`, `-DGT_NANOTYPE_XIP_ONLY=ON`.
- **ESP-IDF (ESP32 / ESP32-S3 / ESP32-C3)**: Drop `GT-NanoType` into your project's `components/` directory—`CMakeLists.txt` and `idf_component.yml` auto-register the component.
- **PlatformIO / Arduino**: Add `GT-NanoType` to `lib_deps`; `library.json` configures include paths and sources automatically.
- **RT-Thread (`scons`)**: Include via `SConscript` (`CPPPATH` and sources exported automatically).
- **Keil MDK / IAR EWARM**: Add `src/*.c` and `adapters/lvgl/lv_gt_nanotype.c` to your project group, enable **C99 mode**, and add `include`, `src`, and `adapters/lvgl` to include paths.

---

## Full-Dimension Benchmark & Ecosystem Matrix

> **Engineering Measurement Disclosure**: In strict compliance with embedded engineering transparency, we never publish synthetic single-glyph timing claims divorced from bus/clock reality or exaggerated memory-free slogans. Actual glyph rasterization frame times and total firmware `.bss`/`.text`/stack consumption depend on clock speed, SPI bus width/frequency, compiler flags, and glyph density—**always subject to target Cortex-M / RISC-V `.map` link reports and on-device benchmarks** (see [`BOARD_VALIDATION_GUIDE.md`](./benchmarks/mcu_board_harness/BOARD_VALIDATION_GUIDE.md)). All ROM sizes below explicitly state character set coverage and **uncompressed** byte counts.

![ARM Cortex-M4 Modular Code ROM Tiers and Dual-Engine Ecosystem](./docs/assets/benchmark_rom_flash_matrix.png)

| Dimension | `FreeType 2` (Heavyweight MPU Reference) | `lv_tiny_ttf` / `stb_truetype` (Legacy MCU Status Quo) | **`GT-NanoType v1.0.1`** (Genitop Open-Source Engine) | **`GT-AtomType V3`** *(Complementary Shared-HAL Commercial Sibling)* |
| :--- | :--- | :--- | :--- | :--- |
| **Core Role** | Full desktop / Linux / Android MPU typography stack | Quick MCU prototype library (primary replacement target) | **Permissive open-source zero-malloc embedded raw TTF/OTF engine** | **Shared-HAL commercial sibling for `< 512 KB – 2 MB` tight full-CJK Flash BOM** |
| **MCU Internal Code ROM (`Cortex-M4 -Os`)** | `~180–324 KiB` | `20.09 KiB` (`20,577 B`) + pulls in `newlib malloc` & `29` soft-float helpers | **All 6 profiles `< 20.09 KiB`**: Pure-TTF `11.85–12.92 KiB` / Pure-OTF `14.84–15.75 KiB` / Full Dual `18.16–19.35 KiB` (`0 B` `.data/.bss`) | Compact zero-malloc C99 commercial engine sharing `gt_font_hal.h` (`0 B` `.data/.bss`) |
| **Font Asset Format & Uncompressed ROM / Flash Size** | Raw TTF/OTF:<br>• GB2312: `4–6 MB`<br>• Full OTF/TTF: `8.36–11.70 MB+` | Raw TTF (cannot shrink, rejects CFF `.otf`):<br>• GB2312: `4–6 MB`<br>• Full TTF: `8–11.70 MB+` | Direct raw TTF/OTF (or user-subsetted):<br>• GB2312: `4–6 MB`<br>• Full OTF/TTF: `8.36–11.70 MB+` | **Uncompressed zero-tail `F0 .bin` (~10× smaller than raw TTF/OTF)**:<br>• **GB2312-LV1 (`4,532` chars): `~386 KiB` (`395,358 B`)**<br>• **GB2312-Full (`7,540` chars): `~510 KiB` (`522,054 B`)**<br>• **GBK-Full (`21,875` chars): `1.20 MiB` (`1,254,858 B`)** |
| **External NOR Flash & Hardware BOM Impact** | Requires eMMC / NAND / `16 MB+` NOR + DRAM | Forces **`16 MB` external SPI NOR Flash** for full CJK | Ideal when Flash budget fits raw/subsetted TTF/OTF (e.g., Latin or small CJK subsets) | **Cuts external `16 MB` NOR down to `1–2 MB` (or fits inside `512 KB–1 MB` MCU internal Flash)**—saving significant per-unit BOM cost |
| **Runtime SRAM & Allocation Model** | `~212–946 KB` dynamic heap; heavy `malloc/free` | `61.3–74.6 KB` dynamic heap spikes on M4; fragmentation risk | **`2 KB` (Pure-TTF XIP) / `3 KB` (Pure-TTF SPI) / `4 KB` (Dual Min) / `8 KB` (Golden)**<br>**0 malloc, 0 float, 0 `.bss`** | **`2 KB` (XIP) / `3 KB–8 KB` (SPI) static workspace**<br>**0 malloc, 0 float, 0 `.bss`** |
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
- **100% Target-Foundry Outline Fidelity**: Reconstructs glyphs directly from licensed original commercial TTF/OTF contours into **shared original-foundry component masters** assembled via compact rigid placement transforms—zero residual tail patches, preserving asymmetric hooks, smooth `256px` curves, and crisp `16px` stem balance under Genitop's two-tier GQV visual quality gate.
- **GB2312-LV1 Practical Tier (`4,532` chars: 3,755 LV1 Hanzi + 682 symbols + 95 ASCII)**: **`~386 KiB` (`395,358 B`)** zero-tail **uncompressed** `F0 .bin` *(fits directly inside `512 KB–1 MB` MCU internal Flash with zero external NOR!)*.
- **GB2312 Full Commercial Set (`7,540` chars: 6,763 Hanzi + 682 symbols + 95 ASCII)**: **`~510 KiB` (`522,054 B`)** zero-tail **uncompressed** `F0 .bin` *(pure 6,763-Hanzi subset: `~425–427 KiB`; ~10× smaller than `4–6 MB` raw TTF/OTF)*.
- **GBK Full Commercial Set (`21,875` chars: 20,911 GBK Hanzi + 869 symbols + 95 ASCII)**: **`1.20 MiB` (`1,254,858 B` / `1.25 MB`)** zero-tail **uncompressed** `F0 .bin` *(~9.4×–10× smaller than `8.36–11.70 MB+` raw OTF/TTF; cuts `16 MB` external NOR down to `2 MB`)*.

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

---

## Origin & Maintainer

**GT-NanoType** is engineered and open-sourced under the `Apache-2.0` license by **Shenzhen Genitop Semiconductor Co., Ltd.** (**深圳高通半导体有限公司**, brand **Genitop / 高通字库**, website: [www.gaotongfont.cn](https://www.gaotongfont.cn)).

With over 30 years of deep focus on Chinese and multilingual embedded display technologies, the Genitop team spans from embedded standard font ICs (`GT20 / GT23 / GT30 / GT60` series bitmap, grayscale, and vector font chips covering 180+ global languages) to the MCU-oriented `GT-HMI` GUI framework and font development toolchains. Our solutions widely serve **consumer electronics, smart home appliances, industrial control, medical instruments, automotive & two-wheeler clusters, commercial equipment (POS / ticketing / smart logistics terminals), and wearables**. Through years of collaborating with frontline embedded hardware engineers, we know firsthand the real-world pain of rendering crisp typography and UI graphics inside a few kilobytes of MCU SRAM over external SPI NOR Flash.

That is why we open-sourced this production-hardened, **pure C99, zero-malloc (`0 malloc`), zero-float (`0 float`) embedded vector font engine** with no artificial limits—with sibling zero-heap embedded engines (`GT-NanoSVG` for color vector SVG rendering and `GT-NanoPix` for PSRAM-free lossless UI bitmaps) also in progressive open-source preparation. We hope `GT-NanoType` helps embedded and GUI developers avoid heap fragmentation and Flash budget surprises. Issues and pull requests from the community are warmly welcome:

- **GitHub Repository**: [https://github.com/gaotongfont/GT-NanoType](https://github.com/gaotongfont/GT-NanoType)
- **Gitee Mirror**: [https://gitee.com/genitop/gt-nanotype](https://gitee.com/genitop/gt-nanotype)
- **Official Website & Embedded Font / GUI Resources**: [https://www.gaotongfont.cn](https://www.gaotongfont.cn)
