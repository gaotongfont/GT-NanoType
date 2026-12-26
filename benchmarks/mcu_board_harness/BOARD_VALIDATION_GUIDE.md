# `GT-NanoType` 一页纸 MCU 开发板实测操作与回传验收清单 (`BOARD_VALIDATION_GUIDE.md`)

本指南面向在真实硬件开发板（**STM32 Cortex-M0+/M3/M4/M33 + SPI NOR Flash** 或 **ESP32-S3 / ESP32-C3**）上对 `GT-NanoType` 与 `lv_tiny_ttf` 进行同板实测对账的嵌入式工程师。

---

## 一、 硬件接线与测试字库烧录（SPI NOR Flash）

1. **推荐测试板卡组合**：
   - **Cortex-M0+ 极限验证**：`STM32G071RB`（64 MHz, 36 KB SRAM）+ 外挂 `W25Q64 / W25Q128`（Standard SPI 16~32 MHz）
   - **主流 HMI 验证**：`STM32F407 / STM32H750 / GD32F4` + SPI / QSPI NOR Flash，或 `ESP32-S3 / ESP32-C3`（4 MB / 16 MB Flash）
2. **SPI 引脚与信号检查**：
   - 连接 `CS`、`SCK`、`MISO`、`MOSI`（四线 QSPI 连接 `IO0..IO3`），确保 `CS` 上拉稳定、SPI 时钟边沿（Mode 0 / Mode 3）与 Flash 手册一致。
   - **裸字库烧录偏移**（示例偏移 `0x00200000`）：将未经任何转换的原版开源 `SourceHanSansCN-Regular.otf`（约 `8.36 MB`）直接烧录至外部 Flash：
     ```bash
     # ESP32-S3 / ESP32-C3 示例：
     esptool.py --chip esp32s3 write_flash 0x200000 SourceHanSansCN-Regular.otf
     ```
     *（STM32 可使用 `STM32CubeProgrammer` External Loader 或 SD 卡启动一次性转存至 W25Q128 `0x00200000` 扇区。）*

---

## 二、 固件静态 ROM / RAM 精确提取方法（`.map` / `size`）

严禁估算，统一从编译器生成的链接产物提取 **`gt_nanotype_*.o` + `lv_gt_nanotype.o`** 精确字节数：

1. **ARM GCC / RISC-V GCC (`arm-none-eabi-size`)**：
   ```bash
   arm-none-eabi-size -A -d build/firmware.elf
   # 单独查看 GT-NanoType 5 个目标文件的 .text / .rodata / .data / .bss：
   arm-none-eabi-size -t build/**/gt_nanotype_*.o build/**/lv_gt_nanotype.o
   ```
   - **Flash (ROM)** = `.text` + `.rodata` + `.data`
   - **Static RAM** = `.data` + `.bss`（含调用方 `static uint8_t s_workbuf[8192]`）
2. **Keil MDK (`armcc` / `armclang`) `.map` 文件**：
   打开工程输出目录下的 `<project>.map`，搜索 `Image component sizes` 表：
   ```text
         Code (inc. data)   RO Data    RW Data    ZI Data      Debug   Object Name
         xxxx          xx       256          0          0       xxxx   gt_nanotype_raster.o
   ```
   - **Flash (ROM)** = `Code` + `RO Data` + `RW Data`
   - **Static RAM** = `RW Data` + `ZI Data`
3. **ESP-IDF**：
   ```bash
   idf.py size-components | grep -E "Archive|GT-NanoType|gt_nanotype"
   ```

---

## 三、 3 步运行板载测试套件（含同板 A/B 对决 `lv_tiny_ttf`）

1. 将 `src/*.c`、`adapters/lvgl/lv_gt_nanotype.c` 与 `benchmarks/mcu_board_harness/gt_nano_mcu_bench.c` 加入固件工程。
2. 在板测源文件顶部实例化计时器宏（`gt_nano_mcu_bench.h` 已内置现成模板）：
   - **Cortex-M3/M4/M7/M33**：`GT_BENCH_DEFINE_CORTEX_M_DWT_TIMER(dwt_init, dwt_get_cycles)`（`ticks_per_sec = SystemCoreClock`）
   - **Cortex-M0/M0+**（无 DWT）：`GT_BENCH_DEFINE_CORTEX_M0_SYSTICK_TIMER(m0_get_cycles, uwTick)`（`ticks_per_sec = SystemCoreClock`）
   - **ESP32 系列**：`GT_BENCH_DEFINE_ESP32_US_TIMER(esp32_get_us)`（`ticks_per_sec = 1000000ULL`）
3. **（可选）开启 `lv_tiny_ttf` 同板 A/B 对决**：
   - 添加编译宏 `-DGT_BENCH_COMPARE_LV_TINY_TTF=1`；
   - 在 `lv_tiny_ttf.c` 中覆盖 `#define STBTT_malloc(x,u) gt_bench_tracked_malloc(x)` 与 `#define STBTT_free(x,u) gt_bench_tracked_free(x)`（或 GCC 链接参数加 `-DGT_BENCH_ENABLE_LINKER_WRAP -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--wrap=realloc -Wl,--wrap=calloc`）；
   - 调用 `gt_bench_run_suite(&cfg, &report)` 与 `gt_bench_print_report(&report, NULL, NULL)`。

---

## 四、 串口回传验收清单与标准 JSON 模板

打开串口终端（`115200 8N1`），复制 `<<<GT_BENCH_JSON_BEGIN>>>` 至 `<<<GT_BENCH_JSON_END>>>` 之间的完整 JSON 及 `.map` 提取值回传归档：

- [ ] **硬指标 1（零堆铁律）**：`GT-NanoType` 项 `"malloc_calls": 0` 且 `"peak_heap_bytes": 0`
- [ ] **硬指标 2（Cortex-M0 对齐与零爆栈）**：全程无 `HardFault`，`0xA5` 硬件栈峰值水位 `"render_peak_stack_bytes" < 1536`
- [ ] **硬指标 3（跨档位逐像素一致）**：`"bit_exact_4kb_vs_8kb": true`（4KB 档与 8KB 档 FNV-1a 哈希完全相同）
- [ ] **硬指标 4（I/O 与 CPU 精确解耦）**：冷/热 30 汉字刷屏的 `spi_io_ms + pure_cpu_ms == total_ms`

```json
{
  "schema": "gt-nanotype-mcu-bench-v1",
  "compiler_and_flags": "arm-none-eabi-gcc 13.2 -Os -mcpu=cortex-m0plus -mthumb",
  "linker_map_footprint": {
    "code_text_bytes": 0,
    "rodata_bytes": 256,
    "data_bytes": 0,
    "bss_engine_only_bytes": 0,
    "caller_static_workbuf_bytes": 8192
  },
  "uart_captured_bench_json": "Paste <<<GT_BENCH_JSON_BEGIN>>> ... <<<GT_BENCH_JSON_END>>> payload here"
}
```
