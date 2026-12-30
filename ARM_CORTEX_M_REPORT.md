# GT-NanoType ARM Cortex-M0+ / Cortex-M4 Modular ROM & QEMU Bare-Metal Report

- **Toolchain**: `arm-none-eabi-gcc (15:13.2.rel1-2) 13.2.1 20231009` (`-Os -mthumb -mfloat-abi=soft -std=c99 -ffunction-sections -fdata-sections -Wl,--gc-sections`)
- **Zero-Heap / Zero-Float / Zero-BSS**: **`0` heap symbols (`malloc/free/_sbrk == 0`), `0` float symbols, `0 B` `.data` / `0 B` `.bss`**
- **Zero 64-Bit Soft-Division on Cortex-M4**: **`0` references to `__aeabi_ldivmod` / `__aeabi_uldivmod`** (`0 B` `libgcc` 64-bit divider overhead)
- **Hardware Unaligned Trap (`SCB->CCR.UNALIGN_TRP = 1`)**: **PASSED** (`+0..+7` unaligned workspace offsets & `2KB XIP == 4KB XIP == 8KB SPI` bit-exact verified)

## 1. Linked Production ARM Code Flash (`.text + .rodata`, `--gc-sections`) Across All 6 Profiles

| Profile | Compile Macros | Cortex-M4 Linked Flash | Cortex-M0+ Linked Flash | `.data + .bss` |
| :--- | :--- | ---: | ---: | ---: |
| **Pure-TTF XIP** | `-DGT_NANO_DISABLE_CFF -DGT_NANO_XIP_ONLY` | **`13,648 B` (`13.33 KiB`)** | **`15,148 B` (`14.79 KiB`)** | `0 B` |
| **Pure-TTF SPI+XIP** | `-DGT_NANO_DISABLE_CFF` | **`14,788 B` (`14.44 KiB`)** | **`16,356 B` (`15.97 KiB`)** | `0 B` |
| **Pure-OTF XIP** | `-DGT_NANO_DISABLE_GLYF -DGT_NANO_XIP_ONLY` | **`16,736 B` (`16.34 KiB`)** | **`18,032 B` (`17.61 KiB`)** | `0 B` |
| **Pure-OTF SPI+XIP** | `-DGT_NANO_DISABLE_GLYF` | **`17,740 B` (`17.32 KiB`)** | **`19,132 B` (`18.68 KiB`)** | `0 B` |
| **Full TTF+OTF XIP** | `-DGT_NANO_XIP_ONLY` | **`20,244 B` (`19.77 KiB`)** | **`21,820 B` (`21.31 KiB`)** | `0 B` |
| **Full TTF+OTF SPI+XIP** | *(default)* | **`21,528 B` (`21.02 KiB`)** | **`23,228 B` (`22.68 KiB`)** | `0 B` |

## 2. Authentic 32-Bit ARM Bare-Metal Execution & Hardware MSP Stack Peak (`0xA5` Painted)

- **32-Bit ARM `8,192 B` Golden Workspace Ledger**: `ctx_header=416 B` | `P1_PageCache=2800 B` | `P2_MicroCache=1760 B` | `P3_Stack=1200 B` | `P4_Raster=2016 B` (`312` crossings) | `Slack=0 B`
- **`gt_nano_init()` Hardware Call-Stack Peak (TTF / CJK OTF)**: **`500 B` / `732 B`**
- **2x2 Affine Composite TTF `render_glyph_stream()` Stack Peak**: **`1208 B`**
- **48-Stroke CJK CID-CFF (`龘` U+9F98 with Subrs) `render_glyph_stream()` Stack Peak**: **`1228 B`**
- **`2KB` XIP Pure-TTF (`2,048 B`) & `4KB` XIP == `8KB` SPI Bit-Exactness on 32-Bit ARM**: **`True`** (`FNV-1a = 0x4AAA9BCD`, `1759` ink pixels)
