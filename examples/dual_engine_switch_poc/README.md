# Dual-Engine 1-Line Hot-Switch POC (`GT-NanoType` → `GT-AtomType`)

This standalone C99 example ([`demo_dual_engine_switch.c`](./demo_dual_engine_switch.c)) demonstrates how Genitop's polymorphic frontend HAL ([`include/gt_font_hal.h`](../../include/gt_font_hal.h)) decouples your entire UI typography & LVGL widget layer from the underlying vector font storage format:

- **`ui_draw_text(const gt_font_face_t *face, ...)`** and **`lv_gt_nano_bind_face(&lv_font, &active_face, ...)`** remain **100% untouched (`0` lines of UI code changed)**.
- **Mode A (`gt_nanotype_driver`)**: Renders unmodified multi-MB raw `.otf` / `.ttf` files (such as `SourceHanSansCN-Regular.otf`, `~8,168 KB`) inside an `8,192 B` static workspace (`0 malloc`).
- **Mode B (`gt_atomtype_demo_driver`)**: Swaps 1 initialization line to bind a clean-room illustrative shared-component stub driver (assembling `"高品中口"` from 4 shared geometric primitives via `8-byte` placement records—e.g., `"品"` reuses the exact same `"口"` master 3 times), illustrating how commercial **`GT-AtomType`** shrinks full uncompressed GB2312 (6,763 Hanzi) to **`434,790 B` (`~425 KB`)** without touching a single UI call site.

> **IP & Clean-Room Notice**: `gt_atomtype_demo_driver` is an educational public-domain stub written solely against `gt_font_hal.h` and contains **zero** proprietary Genitop commercial decoder algorithms or binary format internals.

## Build & Run

```powershell
# Executed automatically by the full-repo verification suite:
powershell -ExecutionPolicy Bypass -File "..\..\tests\build_and_run.ps1"

# Pass any local .otf / .ttf font explicitly:
..\..\build\demo_dual_engine_switch.exe "C:\Windows\Fonts\SourceHanSansCN-Regular.otf"
```
