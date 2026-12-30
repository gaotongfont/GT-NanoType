# GT-NanoType™ `v1.0.1`

### 2KB–8KB 确定性静态内存 · 零 `malloc` / 零浮点 / 零 `.bss` · 原生直读 TTF 与 OTF/CFF 的嵌入式微矢量字库引擎

[![CI](https://github.com/gaotongfont/GT-NanoType/actions/workflows/ci.yml/badge.svg)](https://github.com/gaotongfont/GT-NanoType/actions/workflows/ci.yml)
[![版本](https://img.shields.io/badge/Release-v1.0.1-blue.svg)](#核心技术亮点)
[![开源协议](https://img.shields.io/badge/License-Apache_2.0-2ea44f.svg)](./LICENSE)
[![ARM代码体积](https://img.shields.io/badge/ARM_Code_Flash-11.85_KiB_(极简档)_%7C_19.35_KiB_(默认全功能)-success.svg)](#如何选择配置与-arm-cortex-m-性能实测)
[![零动态内存](https://img.shields.io/badge/Determinism-0_malloc_%7C_0_float_%7C_0_.bss-critical.svg)](#为什么我们要重造-gt-nanotype)
[![静态池](https://img.shields.io/badge/Static_RAM-2KB_(XIP)_%7C_3KB_%7C_4KB_%7C_8KB-007ec6.svg)](#静态-ram-五分区精确字节账单0-b-尾差浪费)
[![双格式直读](https://img.shields.io/badge/格式支持-TTF_(二次曲线)_%2B_OTF_(CID_CFF)_%2B_XIP直读-8a2be2.svg)](#为什么我们要重造-gt-nanotype)
[![LVGL开箱即用](https://img.shields.io/badge/LVGL-v8.x_%26_v9.x_1分钟平替-ff69b4.svg)](#1-分钟无痛平替-lv_tiny_ttf)
[![目标芯片](https://img.shields.io/badge/MCU-Cortex--M0%2B_%7C_M4_%7C_RISC--V_%7C_ESP32-orange.svg)](#多生态开箱即用构建与移植指南)

**[English](./README.md)** | **简体中文** | **[GitHub 主仓](https://github.com/gaotongfont/GT-NanoType)** | **[Gitee 国内高速镜像](https://gitee.com/genitop/gt-nanotype)**

`GT-NanoType` 是由 **[深圳高通半导体有限公司](https://www.gaotongfont.cn)（Genitop · 高通字库）** 以纯 C99 净室研发并开源维护、面向无 MMU 单片机（MCU）、RTOS 实时系统与工业/消费级彩屏 HMI 打造的轻量级嵌入式矢量字体渲染引擎。

只需在 `.bss` 段划出一块固定静态数组——低至 **`2 KB`（`2,048 B`，纯 TTF XIP 直读）**、**`3 KB`（`3,072 B`，纯 TTF SPI）**、**`4 KB`（`4,096 B`，TTF+OTF 双引擎极限）** 或 **`8 KB`（`8,192 B`，黄金推荐档）**——无需任何格式转换即可**直接加载原版 `.ttf`、`.otf` 与 `.ttc` 字体文件（原生支持 `SourceHanSansCN-Regular.otf` 思源黑体、思源宋体、阿里普惠体等 CID-keyed CFF 三次贝塞尔曲线字库）**，全程 **0 次 `malloc / realloc / free`、0 浮点指令、0 字节全局 `.bss`、0 层 C 函数递归**，并在 ARM Cortex-M0+ QEMU 硬件非对齐陷阱（`SCB->CCR.UNALIGN_TRP = 1`）下全量通过验证，彻底终结嵌入式矢量字库的内存碎片与死机隐患。

---

## 核心技术亮点

- **零动态堆内存正面比 `LVGL TinyTTF` 快 `2.4× ~ 2.7×`（`16~128px` 最高达 `3.6× ~ 4.8×`）**：采用单趟紧凑 26.6 轮廓缓存（`P4 → P3`），解码阶段直接复用空闲扫描线工作区一次性缓存轮廓段，彻底免去跨条带重读 Flash。在同处理器规格裸机 **ARM Cortex-M4（`64 MHz + 40 MHz SPI / XIP`，`arm-none-eabi-gcc -Os -mfloat-abi=soft`）** 基准下，`GT-NanoType v1.0.1` 渲染 `24px` 常用汉字 TTF 仅需 **`5.31 ms`（4KB XIP）/ `5.98 ms`（8KB SPI）**、原生思源黑体 `.otf` 仅需 **`3.28 ms`（4KB XIP）/ `3.93 ms`（8KB SPI）**——以 **`0 B` 动态堆**正面击败吃掉 **`61.3 KB`** 动态堆的软浮点 `LVGL TinyTTF`（`14.25 ms`）。
- **100% 零 `malloc`、零浮点、零 `.bss`、零 64 位软除**：全生命周期 `0` 次动态堆分配、`0` 条浮点指令、`0 B` 全局 `.data/.bss`，并在 Cortex-M4 上彻底清零内循环 64 位软除（`__aeabi_ldivmod == 0`）。
- **原版 `.ttf` + 思源黑体等 CID-Keyed CFF `.otf` + `.ttc` 免转码直读**：原生通吃 TrueType 二次曲线与 OpenType CFF 三次贝塞尔曲线（解决 `lv_tiny_ttf` 无法加载原版 `.otf` 的痛点）。
- **全 6 档模块化代码 ROM 均小于 `LVGL TinyTTF`（`20.09 KiB`）**：默认开箱即用双格式 SPI+XIP 仅 **`19.35 KiB`（`19,812 B`）**；按需开启 `-DGT_NANO_DISABLE_CFF` / `-DGT_NANO_DISABLE_GLYF` / `-DGT_NANO_XIP_ONLY` 编译裁剪宏，最低可压至 **`11.85 KiB`（`12,138 B`）+ `2 KB` 静态工作区**。

---

## 为什么我们要重造 `GT-NanoType`？

当智能旋钮屏、穿戴手表、两轮车/汽车数字仪表、便携医疗与工控 HMI 全面升级至 `240×240 ~ 800×480` 高分彩屏后，`16px / 24px / 48px / 120px` 多级字号混排与丝滑无级缩放动画成为标配，传统多档位点阵字库已捉襟见肘。

但一线嵌入式工程师一旦尝试在 MCU 上跑传统开源 TTF 矢量方案，往往会在联调和量产老化阶段踩中**四大深坑**：

1. **`FreeType` 体量过重，小资源 MCU 根本塞不下**
   完整版 `FreeType` 动辄吃掉 `150~300 KB+` 代码体积与 `80~200 KB+` 动态堆内存。在片内 SRAM 仅几十到上百 KB 的 Cortex-M0+/M3/M4/M33，或未外挂 PSRAM 的 ESP32-C3 / 国产 RISC-V 芯片上，光字库就足以挤爆整个系统的内存预算。
2. **`lv_tiny_ttf` / `stb_truetype` 高频动态 `malloc` 埋下死机定时炸弹**
   `stb_truetype`（以及基于它封装的 LVGL `lv_tiny_ttf`）在展开复杂汉字轮廓与扫描线边表时，会高频触发动态 `malloc/free`，峰值堆占用高达 `25~50 KB`。在无 MMU 的 FreeRTOS / RT-Thread / 裸机环境中，长按列表快速滚屏几个小时就会把堆切得千疮百孔，最终导致协议栈或 UI 线程分配失败触发 `HardFault`，成为测试部最难复现的一级 Bug。
3. **UI 设计师给的原版思源黑体 `.otf`（CID-keyed CFF）直接报错罢工**
   国内 UI 设计稿十有八九使用思源黑体（`SourceHanSansCN-Regular.otf`）或阿里普惠体原版 `.otf` 文件。主流轻量单头文件库仅聚焦 TrueType `glyf` 二次曲线，遇到 OpenType `CFF ` 表中的 CID 字典、嵌套 `Subrs/GlobalSubrs` 指令流与三次贝塞尔曲线直接无法解析，逼着开发到处找第三方工具残缺转码 `.ttf`。
4. **慢速 SPI NOR Flash 跨表离散随机读，滚屏严重掉帧**
   原生 OpenType 渲染一行汉字需要反复横跳读取 `cmap`、`loca`、`glyf`/`CFF `、`hmtx` 等多个离散表区。在外挂普通 SPI / QSPI NOR Flash 且缺乏大容量 RAM 缓存的小 MCU 上，大量跨页随机读会直接拖垮刷屏帧率。

### `GT-NanoType` 的硬核破局方案

- **2KB–8KB 确定性静态内存池 · 0 `malloc` / 0 浮点 / 0 `.bss` / 0 递归**：所有轮廓栈、流式边表与工作区严格收敛在调用方传入的固定静态数组内（**`8 KB` 黄金推荐、`4 KB` 双格式极限、`3 KB` 纯 TTF SPI、`2 KB` 纯 TTF XIP，跨档位渲染输出 100% bit-exact 一致**），源码、MSVC `.obj` 与 ARM `.o` 三重审计零堆、零浮点、零 `.bss`，Cortex-M4 零 64 位软除（`__aeabi_ldivmod`），并在 QEMU 硬件非对齐陷阱（`SCB->CCR.UNALIGN_TRP = 1`）下通过 `+0..+7` 偏移全检，天然契合车规/工控 MISRA-C 规范。*（注：实际硬件板级帧率与整机 RAM 占用，统一以目标 Cortex-M / RISC-V 编译 `.map` 与实机测试为准。）*
- **原生通吃 `.ttf` + `.otf`（含 CID-keyed CFF 三次曲线）+ `.ttc` 并支持模块化裁剪**：内置无顶点缓冲三游标 `glyf` 解码器（含多层 `2×2` 仿射复合字定深栈）与有界栈 Type 2 Charstring 解释器，原版思源黑体 `.otf` 零转换直读；支持通过 `-DGT_NANO_DISABLE_CFF`、`-DGT_NANO_DISABLE_GLYF`、`-DGT_NANO_XIP_ONLY` 一键裁剪未用模块。
- **`P4 → P3` 单趟轮廓缓存 + 非零环绕流式光栅化 + O(1) MRU/LRU SPI 页缓存或零缓存 XIP**：轮廓单趟解码缓存于 `work_buf`，避免分带重复读 Flash；32 位交点内嵌方向位实现零额外 RAM 开销的 **Non-Zero Winding** 填充（根除笔画叠压漏白洞）；原生支持 **零缓存 XIP 内存映射直读（`cfg.xip_base`，页缓存 `0 B`）** 与 **外挂 SPI NOR Flash（O(1) MRU 短路 + `20 × 128 B` 关联 LRU 页缓存）**。
- **纯 ROM 轻量 CJK 小字号清晰度增强**：内置 `256 B` `.rodata`（`0 B` RAM）感知对比度 Gamma LUT，针对 `12px~20px` 密集笔画汉字增强灰度层次，告别小字号发虚糊团。

---

## 架构设计与内存模型对比

下图直观对比了传统 `lv_tiny_ttf`（动态堆锯齿抖动）、开源 **`GT-NanoType`**（8KB 静态流式管线）与高通收费商业旗舰 **`GT-AtomType`**（共享原厂原子基元部件母版实现 `~10 倍` Flash 容量暴降）的三代架构演进：

```mermaid
flowchart TD
    subgraph S_TINY ["1. 传统轻量开源 lv_tiny_ttf / stb_truetype"]
        T1["原生 TTF 字库文件 (4~15 MB, 弱支持或不支持 CID CFF .otf)"]
        T2["慢速 SPI Flash 跨多表随机跳读 (cmap / loca / glyf / hmtx)"]
        T3["动态堆频繁 malloc/free (25~50 KB 锯齿峰值 -> 内存碎片死机隐患)"]
        T4["普通灰度位图输出 (无 CJK 小字号针对性增强)"]
        T1 --> T2 --> T3 --> T4
    end

    subgraph S_NANO ["2. 高通开源引擎 GT-NanoType v1.0.1 (0 malloc / 0 float / 0 .bss)"]
        N1["原版 .ttf + 思源黑体等 CID-Keyed .otf 直读 (SPI Flash 或零缓存 XIP)"]
        N2["O(1) MRU + 20x128B SPI 页缓存 (或 0B XIP 直读) + 查表微缓存"]
        N3["调用方 2KB/3KB/4KB/8KB 静态池 (0 malloc / 0 float / 0 .bss)"]
        N4["P4->P3 单趟轮廓缓存 + 非零环绕流式光栅化 + CJK 小字号清晰度增强"]
        N5["统一前端渲染驱动接口 (gt_font_face_t / lv_font_t / GT-HMI-Engine)"]
        N1 --> N2 --> N3 --> N4 --> N5
    end

    subgraph S_V3 ["3. 高通商业旗舰 GT-AtomType V3 (~10倍 Flash 降本交钥匙方案)"]
        V1["基元重构非压缩 F0 .bin (LV1: 386 KiB | GB2312: 510 KiB | GBK全集: 1.20 MiB)"]
        V2["100% 原厂轮廓共享部件母版 + 刚性摆放组装 (零尾巴)"]
        V3["2KB XIP / 3KB~8KB SPI 确定性静态 SRAM (100% Zero-Malloc)"]
        V4["GQV 双层视觉门控 (16px 清晰均衡 + 256px 大字弯钩原厂级保真)"]
        V1 --> V2 --> V3 --> V4 --> N5
    end
```

### 静态 RAM 五分区精确字节账单（`0 B` 尾差浪费）

调用 `gt_nano_init()` 时，引擎在 `work_buf` 内按 8 字节严格对齐完成一次性静态切片（可通过 `gt_nano_get_diagnostics()` 实时读取对账）。以下为实测结构体字节账单（在 32 位 ARM Cortex-M / RISC-V 上因指针仅 4 字节，`ctx_header` 更紧凑——全双引擎 8KB 档仅 `416 B`、纯 TTF XIP 仅 `288 B`，省出的空间自动并入扫描线交点池，使 8KB 档交点池扩至 `312` 项、纯 TTF XIP 8KB 档高达 `1,236` 项）：

| 静态工作区分区项 | `2,048 B` 纯 TTF XIP (`GT_NANO_WORKBUF_XIP_TINY_TTF`) | `3,072 B` 纯 TTF SPI (`GT_NANO_WORKBUF_TINY_TTF`) | `4,096 B` 双引擎极限 (`GT_NANO_WORKBUF_MIN`) | **`8,192 B` 黄金推荐档 (`GT_NANO_WORKBUF_RECOMMENDED`)** | `10,240 B` 扩展档 (`10 KB`) |
| :--- | ---: | ---: | ---: | ---: | ---: |
| **0. 引擎上下文头 (`ctx_header`)** | `352 B` (17.2%) | `400 B` (13.0%) | `496 B` (12.1%) | **`496 B`** (6.1%) *（ARM32: `416 B`）* | `496 B` (4.8%) |
| **① SPI Flash 页缓存 (`io_page_cache`)** | **`0 B`** (XIP 直读) | `840 B` (`6×128 B`) | `1,120 B` (`8×128 B`) | **`2,800 B`** (`20×128 B`, 34.2%) | `3,920 B` (`28×128 B`) |
| **② 查表热点微缓存 (`table_micro_cache`)** | `288 B` (14.1%) | `400 B` (13.0%) | `688 B` (16.8%) | **`1,760 B`** (21.5%) | `2,448 B` (23.9%) |
| **③ 解析/复合字/子程序栈 (`parse_subr_stack`)** | `432 B` (21.1%) | `432 B` (14.1%) | `936 B` (22.9%) | **`1,208 B`** (14.7%) *（ARM32: `1,200 B`）* | `1,280 B` (12.5%) |
| **④ 流式扫描线光栅区 (`scanline_raster`)** | `976 B` (`196` 交点) | `1,000 B` (`202` 交点) | `856 B` (`118` 交点) | **`1,928 B`** (`290` 交点；*ARM32: `2,016 B` / `312`*) | `2,096 B` (`332` 交点) |
| **未用碎片尾差 (`unused_slack`)** | **`0 B`** (0.0%) | **`0 B`** (0.0%) | **`0 B`** (0.0%) | **`0 B`** (0.0%) | **`0 B`** (0.0%) |
| **总计 (`work_buf_total`)** | **`2,048 B`** | **`3,072 B`** | **`4,096 B`** | **`8,192 B`** | **`10,240 B`** |

> *位一致保证*：经 Windows MSVC 与 32 位 ARM Cortex-M0+ QEMU（硬件 `SCB->CCR.UNALIGN_TRP = 1`）联合验证：**`2KB XIP == 3KB SPI == 4KB XIP/SPI == 8KB SPI` 渲染像素 100% bit-exact 一致**，动态堆分配数 `== 0`。

### `16px ~ 128px` 全字号渲染总 RAM 占用对比（`0 B` 动态堆水平锁死 vs 动态堆暴涨）

在原生 `.ttf / .otf` 渲染赛道上，重型 `FreeType 2` 需要 `~212~946 KB` 动态堆（`malloc`），而 `LVGL TinyTTF (stb_truetype)` 在 Cortex-M4 裸机下存在 `61.3~74.6 KB` 动态堆分配峰值（且不支持 `.otf`）。相比之下，**`GT-NanoType v1.0.1`** 全程严格运行在**恒定 `2 KB (TTF XIP) / 3 KB (TTF SPI) / 4 KB ~ 8 KB` 静态工作区内，`0 B` 动态堆，全字号呈水平直线，绝不随字号暴涨**：

![16px-128px 全字号渲染总 RAM 占用对比](./docs/assets/benchmark_ram_by_size.png)

---

## 如何选择配置与 ARM Cortex-M 性能实测

> **实测口径与边界说明**：以下 ARM 代码体积、零堆/零浮点符号审计与硬件 MSP 栈水位均由 [`benchmarks/mcu_board_harness/qemu_cortex_m/run_arm_ci_audit.py`](./benchmarks/mcu_board_harness/qemu_cortex_m/run_arm_ci_audit.py)（`arm-none-eabi-gcc -Os -mthumb -mfloat-abi=soft -ffunction-sections -fdata-sections -Wl,--gc-sections`）及 QEMU `mps2-an385` / `mps2-an386` 裸机实测自动生成。**QEMU 仿真指令数仅反映纯 CPU 算法指令开销，不等同于物理 MCU 开发板实测微秒/毫秒耗时**（真实板级时序还受 Flash 等待周期、ART/I-Cache、SPI 总线速率/四线模式与 DMA 影响）；物理开发板实测请运行 [`benchmarks/mcu_board_harness/`](./benchmarks/mcu_board_harness/)。

### 1. 如何选择配置？（一套源码，默认零配置，2 个可选裁剪宏）

无需维护多套固件分支！`GT-NanoType v1.0.1` 全程只有**同一套 C99 源码**：绝大多数项目直接零宏默认编译即可，仅在极致抠省几 KB Flash/RAM 的超小单片机上按需开启两个可选裁剪宏：

| 项目目标场景 | 编译宏选型速查 | 支持格式与读取方式 | Cortex-M4 链接体积（`GNU ld .map` 引擎+LVGL） | 推荐静态工作区 |
| :--- | :--- | :--- | ---: | :--- |
| **① 默认开箱即用（90% 常规项目）** | **无需任何宏（`0` 宏）** | `.ttf` + `.otf` (CID-CFF) + `.ttc` 及 **SPI / XIP** | **`19.35 KiB`** (`19,812 B`) | **`8 KB`** 推荐（最低 `4 KB`） |
| **② 纯 `.ttf` 项目（裁剪 CFF 解析器）** | `-DGT_NANO_DISABLE_CFF` | `.ttf` 支持 **SPI & XIP** *（全档均 `< TinyTTF 20.09 KiB`）* | **`12.92 KiB`** (`13,234 B`) | **`3 KB` ~ `8 KB`** |
| **③ 纯 `.otf` 项目（裁剪 `glyf` 解析器）** | `-DGT_NANO_DISABLE_GLYF` | 思源黑体等 CID-CFF `.otf` 支持 **SPI & XIP** | **`15.75 KiB`** (`16,128 B`；XIP `14.84 KiB`) | **`4 KB` ~ `8 KB`** |
| **④ 片内 Flash / QSPI XIP 直读项目** | 加 `-DGT_NANO_XIP_ONLY` *（或设 `cfg.xip_base`）* | 零页缓存内存映射直读（双格式 XIP `18.16 KiB`；**纯 TTF XIP `11.85 KiB`**） | **`11.85 ~ 18.16 KiB`** (`12,138 ~ 18,598 B`) | **`2 KB`** 纯TTF XIP / **`4 KB`** 双格式 |

- **全配置统一铁律审计**：**`0` 动态堆符号（`malloc/free/_sbrk == 0`）**、**`0` 软浮点符号（`__aeabi_f*/__aeabi_d* == 0`）**、**`0 B` `.data` / `0 B` `.bss`**，且 Cortex-M4 全配置 **`0` 次 64 位软除调用（`__aeabi_ldivmod == 0`）**。
- **32 位 ARM 裸机硬件 MSP 调用栈峰值（QEMU `0xA5` 染色回扫，`SCB->CCR.UNALIGN_TRP = 1`）**：`gt_nano_init()` **`436 B`~`780 B`**；`gt_font_render_glyph_stream()` @ `24px` **`1,080 B`~`1,236 B`**。

<details>
<summary><b>附录：6 种完整编译组合 ARM Cortex-M4 / Cortex-M0+ GNU ld .map 精确字节详表（点击展开）</b></summary>

<br>

| 编译组合档位 | 编译宏 / CMake 选项 | Cortex-M4 纯内核 (`.text+.rodata`) | Cortex-M4 内核+LVGL 插件 (`GNU ld .map`) | Cortex-M4 完整测试 ELF (含 `newlib-nano`) | Cortex-M0+ 完整测试 ELF | 最低静态工作区 | `.data + .bss` |
| :--- | :--- | ---: | ---: | ---: | ---: | :---: | ---: |
| **Minimal：纯 TTF XIP** | `-DGT_NANO_DISABLE_CFF -DGT_NANO_XIP_ONLY` | `11,636 B` (`11.36 KiB`) | **`12,138 B` (`11.85 KiB`)** | `13,588 B` (`13.27 KiB`) | `14,428 B` (`14.09 KiB`) | **`2,048 B` (`2 KB`)** | `0 B` |
| **纯 TTF SPI+XIP** | `-DGT_NANO_DISABLE_CFF` | `12,732 B` (`12.43 KiB`) | **`13,234 B` (`12.92 KiB`)** | `14,740 B` (`14.39 KiB`) | `15,672 B` (`15.30 KiB`) | **`3,072 B` (`3 KB`)** | `0 B` |
| **纯 OTF XIP** | `-DGT_NANO_DISABLE_GLYF -DGT_NANO_XIP_ONLY` | `14,696 B` (`14.35 KiB`) | **`15,198 B` (`14.84 KiB`)** | `16,652 B` (`16.26 KiB`) | `17,512 B` (`17.10 KiB`) | `4,096 B` (`4 KB`) | `0 B` |
| **纯 OTF SPI+XIP** | `-DGT_NANO_DISABLE_GLYF` | `15,626 B` (`15.26 KiB`) | **`16,128 B` (`15.75 KiB`)** | `17,636 B` (`17.22 KiB`) | `18,588 B` (`18.15 KiB`) | `4,096 B` (`4 KB`) | `0 B` |
| **全双引擎 XIP** | `-DGT_NANO_XIP_ONLY` | `18,096 B` (`17.67 KiB`) | **`18,598 B` (`18.16 KiB`)** | `20,084 B` (`19.61 KiB`) | `21,104 B` (`20.61 KiB`) | `4,096 B` (`4 KB`) | `0 B` |
| **Default：全双引擎 SPI+XIP** | *（默认，`0` 宏）* | `19,310 B` (`18.86 KiB`) | **`19,812 B` (`19.35 KiB`)** | `21,356 B` (`20.86 KiB`) | `22,552 B` (`22.02 KiB`) | `4,096 B`（推荐 `8 KB`） | `0 B` |

</details>

### 2. 同处理器规格（ARM Cortex-M4 `64 MHz + 40 MHz SPI / XIP`）`24px` 常用汉字单字速度拆解

所有 MCU 引擎均在严格相同的工具链参数（`arm-none-eabi-gcc 16.2.0 -mcpu=cortex-m4 -mthumb -mfloat-abi=soft -Os -Wl,--gc-sections`）与 `qemu-system-arm 11.2.0 (-M mps2-an386 -cpu cortex-m4 -icount shift=0)` 下实测热流（Warm-Stream）常用汉字（`高 / 智 / 通`，`8bpp` 抗锯齿）单字指令数与 `128 B` SPI 事务，透明拆解 **`MCU CPU 计算耗时 + SPI Flash I/O 耗时`**：

![同处理器规格 ARM Cortex-M4 24px 单字渲染速度与 SPI Flash I/O 耗时拆解](./docs/assets/benchmark_speed_cm4.png)

| 对比引擎与构建档位 | 字库格式 | 动态堆峰值 | `24px` 单字指令数 (`N_insn`) | `24px` 热流 SPI 读取 (`128 B` 页) | `24px` 端到端耗时 (`CPU + SPI`) | 相对 `LVGL TinyTTF` 加速比 (`24px` / `16~128px`) |
| :--- | :---: | ---: | ---: | ---: | ---: | :--- |
| `LVGL TinyTTF` (`stb_truetype v1.28` 软浮点 + `2 KB` 缓存) | 原生 `.ttf` *(拒绝 `.otf`)* | **`61.3 KB`（峰值 `74.6 KB`）** | `720,053` | `6.67` 次 (`853 B`) | `14.06 + 0.18 = 14.25 ms` | **`1.00×` 对照基线** *（高频 `malloc` 碎片隐患）* |
| **`GT-NanoType v1.0.1`（纯 TTF，`8 KB` SPI）** | 原生 `.ttf` (SPI) | **`0 B`** | **`296,987`** | `6.67` 次 (`853 B`) | **`5.80 + 0.18 = 5.98 ms`** | **`2.38×`（`~2.4×`）** @ `24px` (`2.32×~3.57×`) |
| **`GT-NanoType v1.0.1`（纯 TTF，`4 KB` XIP）** | 原生 `.ttf` (XIP) | **`0 B`** | **`271,840`** | **`0` 次 (`0 B`)** | **`5.31 + 0.00 = 5.31 ms`** | **`2.68×`（`~2.7×`）** @ `24px` (`2.55×~3.67×`) |
| **`GT-NanoType v1.0.1`（纯 TTF 极简，`2 KB` XIP）** | 原生 `.ttf` (XIP) | **`0 B`** | **`332,053`** | **`0` 次 (`0 B`)** | **`6.49 + 0.00 = 6.49 ms`** | **`2.20×` 领先** @ `24px`（`2 KB` 静态内存下限） |
| **`GT-NanoType v1.0.1`（默认双格式，`8 KB` SPI）** | 思源 CID `.otf` | **`0 B`** | **`184,533`** | `11.67` 次 (`1,493 B`) | **`3.60 + 0.32 = 3.93 ms`** | **`3.63×` 领先** @ `24px`（`3.45×~4.78×`，原生直读 `.otf`） |
| **`GT-NanoType v1.0.1`（双格式 XIP，`4 KB` XIP）** | 思源 CID `.otf` | **`0 B`** | **`167,947`** | **`0` 次 (`0 B`)** | **`3.28 + 0.00 = 3.28 ms`** | **`4.34×` 领先** @ `24px`（零页缓存 `.otf` XIP） |
| *同 `gt_font_hal.h` 生态参考*：**`GT-AtomType V3` (`8 KB` SPI)** | `1.20 MiB` GBK `F0 .bin` | **`0 B`** | `223,427` | `11.67` 次 (`1,493 B`) | **`4.36 + 0.32 = 4.69 ms`** | `3.04×` 领先 · **省 `~10×` 外部 Flash 字库容量** |
| *同 `gt_font_hal.h` 生态参考*：**`GT-AtomType V3` (`4/8 KB` XIP)** | `1.20 MiB` GBK `F0 .bin` | **`0 B`** | `206,093` | `0` 次 (`0 B`) | **`4.03 + 0.00 = 4.03 ms`** | `3.54×` 领先 · 商业低 Flash 互补兄弟引擎 |

> *QEMU 指令级仿真与 SPI 总线时序模型口径声明*：表中 `N_insn` 与 `128 B` SPI 事务数为裸机精确指令级实测值；毫秒级耗时由透明公式 `T_total = N_insn × 1.25 / 64 MHz + io_calls × 2.0 µs + io_bytes × 8 / 40 MHz` 换算（XIP 物理板级还受片内/QSPI Cache 未命中等待周期影响），**不替代物理 MCU 开发板 DWT / 示波器板级实测**。

---

## 视觉精度与模拟 SPI Flash I/O 实测数据

### 1. FreeType 无 Hinting 多字号（`16px ~ 96px`）笔尖原点对齐实测

严格以 **FreeType 2**（`FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP`）为黄金参照，在**真实笔尖/基线原点 `(0, 0)` 画布**直接按 `bearing_x`（`bitmap_left`）与 `bearing_y`（`bitmap_top`）贴图逐像素对账（**不做任何事后图像平移凑分**），测试集覆盖 ASCII（`A, g, 8`）、常用汉字（`永, 国`）及 16~48 画高复杂度汉字（`鬱, 餐, 赢, 龘, 齉`）：

| 实测未改动原厂字库 | 字号 | 包围盒/步进最大像素偏差 (`max_box_diff` / `max_adv_diff`) | 灰阶连续重合度 `mean_gray_iou` (`min`) | 50% 硬阈值 `mean_iou_50` | 墨迹平均灰阶误差 `mean_ink_mae` | `4KB` vs `8KB` 逐字节一致性 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **`SourceHanSansCN-Regular.otf`**（思源黑体 CID-CFF OTF，`8.36 MB`，19 `FDArray`，641 `GSubrs`，30,888 字） | `16px` | **`0 px` / `0 px`** | **`0.9624`** (`0.9482`) | `0.9409` | **`1.95%`** (`5.0/255`) | **100% bit-exact** |
| ↳ *同上思源黑体 OTF* | `24px` | **`0 px` / `0 px`** | **`0.9765`** (`0.9620`) | `0.9644` | **`1.38%`** (`3.5/255`) | **100% bit-exact** |
| ↳ *同上思源黑体 OTF* | `48px` | **`0 px` / `0 px`** | **`0.9765`** (`0.9565`) | `0.9545` | **`1.68%`** (`4.3/255`) | **100% bit-exact** |
| ↳ *同上思源黑体 OTF* | `96px` | **`0 px` / `0 px`** | **`0.9875`** (`0.9767`) | `0.9813` | **`1.05%`** (`2.7/255`) | **100% bit-exact** |
| **`simhei.ttf`**（黑体 TTF，`9.75 MB`，`UPM=256`，28,562 字） | `16px` | **`0 px` / `0 px`** | **`0.9740`** (`0.9586`) | `0.9545` | **`1.35%`** (`3.4/255`) | **100% bit-exact** |
| ↳ *同上黑体 TTF* | `24px` | **`0 px` / `0 px`** | **`0.9819`** (`0.9676`) | `0.9829` | **`1.06%`** (`2.7/255`) | **100% bit-exact** |
| ↳ *同上黑体 TTF* | `48px` | **`0 px` / `0 px`** | **`0.9814`** (`0.9575`) | `0.9752` | **`1.35%`** (`3.4/255`) | **100% bit-exact** |
| ↳ *同上黑体 TTF* | `96px` | **`0 px` / `0 px`** | **`0.9902`** (`0.9803`) | `0.9885` | **`0.82%`** (`2.1/255`) | **100% bit-exact** |

![思源黑体 CID-CFF OTF vs FreeType 无 Hinting 16-96px 逐像素对比](./docs/images/otf_sourcehansans_vs_freetype_16_24_48_96.png)

![TrueType TTF vs FreeType 无 Hinting 16-96px 逐像素对比](./docs/images/ttf_simhei_vs_freetype_16_24_48_96.png)

![仿射复合字、非CID/CID CFF、8/4/1bpp 三位深与小字号 CJK Gamma 对比度增强图集](./docs/images/composites_serif_modes_gamma_showcase.png)

### 2. 模拟外部 SPI NOR Flash 冷/热渲染 I/O 实测表

测试条件：`8,192 B` 黄金工作区（`20 × 128 B` 多路关联页缓存），`24px` `8bpp`。*（注：桌面 x64 微秒数仅用于回归校验，不冒充 MCU 硬件时序；目标开发板真实 SPI I/O 与 CPU 周期拆分请直接运行 [`benchmarks/mcu_board_harness/`](./benchmarks/mcu_board_harness/) 板测套件。）*

| 原厂未改动字库文件 | `gt_nano_init()` 初始化读取 | 常用字 `永` / `A` 冷渲染 I/O | 常用字 `永` / `A` 热重绘 I/O | LVGL `5×` 重复排版 `get_glyph_dsc()` I/O | 48 画极限字 `龘` / `Ö` 冷渲染 I/O | 混合字集热缓存页命中率 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **`SourceHanSansCN-Regular.otf`** (`7.98 MB` CID-OTF) | `70` 次 (`8,960 B`) | **`20` 次 (`2,560 B`)** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | **`25` 次 (`3,200 B`)** | `57.74%` *（单趟轮廓缓存）* |
| **`simhei.ttf`** (`9.29 MB` TTF) | `11` 次 (`1,408 B`) | **`9` 次 (`1,152 B`)** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | **`15` 次 (`1,920 B`)** | **`99.09%`** |
| **`arial.ttf`** (`1.00 MB` TTF) | `62` 次 (`7,936 B`) | **`5` 次 (`640 B`)** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | **`12` 次 (`1,536 B`)** | **`96.19%`** |
| **`SourceHanSansCN` / `simhei`（XIP 直读模式）** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | **零缓存 XIP（页缓存 `0 B`）** |

> *缓存架构工程洞察*：`P4 → P3` 单趟紧凑轮廓缓存一次性将轮廓解析至静态工作区，彻底消除了分带光栅化时的重复 Flash 页重读——思源黑体 48 画 `龘` 冷启动 SPI 读取仅需 **`25` 次 / `3,200 B`**。若字库位于片内或 QSPI XIP 内存映射空间，直接配置 `cfg.xip_base = font_ptr`（并可选开启 `-DGT_NANO_XIP_ONLY`）即可彻底省去 `20 × 128 B` 页缓存（页缓存 **`0 B`**，解锁 **`2 KB`** 纯 TTF XIP 极简档）。而当硬件 BOM 要求把全套中文字库塞进 `512 KB ~ 2 MB` 小容量 Flash 时，同享 `gt_font_face_t` HAL 的高通商业兄弟引擎 **`GT-AtomType`** 可实现零改 UI 代码无缝升级与 `~10 倍` 字库瘦身。

---

## 1 分钟无痛平替 `lv_tiny_ttf`

`GT-NanoType` 把每一字节内存的控制权彻底交还给固件工程师。在 `.bss` 段传入静态缓冲区，绑定片内/XIP 地址或外挂 SPI NOR Flash 读回调，即可直接拿到标准 LVGL `lv_font_t *`（兼容 LVGL v8.x / v9.x）或接入 `GT-HMI-Engine`。

> **接口对齐说明**：以下代码严格对齐仓库 [`include/`](./include/)（`gt_font_hal.h`、`gt_nanotype.h`）与 [`adapters/lvgl/lv_gt_nanotype.h`](./adapters/lvgl/lv_gt_nanotype.h) 真实 C99 头文件签名——**调用方静态内存池 `work_buf` 注入 + 100% 零动态堆分配 + 多态 `gt_font_face_t` / `lv_font_t` 统一前端接口**。

```c
#include "lvgl.h"
#include "gt_nanotype.h"
#include "lv_gt_nanotype.h"

/* 1. 调用方静态工作池：8KB 黄金配置（位于固定 .bss 段，全生命周期 0 次 malloc） */
static uint8_t s_font_workbuf[GT_NANO_WORKBUF_RECOMMENDED] __attribute__((aligned(8)));
/* LVGL 单字位图静态槽（注：若直接走 gt_font_render_glyph_stream 流式回调则无需此缓冲） */
static uint8_t s_lv_glyph_bmp[48 * 48] __attribute__((aligned(4)));

static gt_nano_ctx_t    *s_nt_ctx = NULL;
static gt_font_face_t    s_font_face;
static lv_gt_nano_font_t s_ui_font_24;

/* 外挂非 XIP 模式 SPI NOR Flash 读取回调（若支持 XIP 内存映射可直接用内置 gt_nano_mem_read_cb） */
static int spi_nor_font_read(void *io_user, uint32_t offset, void *dst, uint32_t len)
{
    uint32_t flash_base = *(const uint32_t *)io_user;
    return bsp_spi_flash_read(flash_base + offset, (uint8_t *)dst, len);
}

void ui_font_init_demo(void)
{
    /* Flash 中直接烧录未经转换的原版 SourceHanSansCN-Regular.otf */
    static const uint32_t k_otf_flash_addr = 0x00200000UL;

    /* 2. 注入静态工作池与字体数据源（0 malloc）
     *    - 外挂 SPI Flash：配置 .read_fn 与 .io_user（纯 TTF 最低 3KB / 双引擎 4KB / 黄金 8KB）
     *    - 内存映射 XIP  ：配置 .xip_base = flash_ptr 且 .read_fn = NULL（纯 TTF 最低仅 2KB！） */
    gt_nano_config_t cfg = {
        .work_buf               = s_font_workbuf,
        .work_buf_size          = sizeof(s_font_workbuf), /* 8192 B（支持 2048 B XIP纯TTF / 3072 B SPI纯TTF / 4096 B 双引擎极限） */
        .read_fn                = spi_nor_font_read,      /* 若使用 .xip_base 可置 NULL */
        .io_user                = (void *)&k_otf_flash_addr,
        .xip_base               = NULL,                   /* 填入 XIP Flash 指针即开启 0B 页缓存直读模式 */
        .font_file_size         = 8540000UL,
        .small_cjk_gamma_enable = 1                       /* 开启 12~20px 轻量 CJK 小字号对比度增强 */
    };

    if (gt_nano_init(&cfg, &s_nt_ctx, &s_font_face) != GT_FONT_OK) {
        return; /* 确定性错误码返回，绝无动态内存耗尽崩溃风险 */
    }

    /* 3. 将统一 HAL 句柄 gt_font_face_t 绑定为标准 24px LVGL lv_font_t */
    if (lv_gt_nano_bind_face(&s_ui_font_24, &s_font_face, 24, 8,
                             s_lv_glyph_bmp, sizeof(s_lv_glyph_bmp)) != GT_FONT_OK) {
        return;
    }

    /* 4. 上层 UI 控件写法与原生 LVGL 完全一致，零学习成本 */
    lv_obj_t *label = lv_label_create(lv_screen_active());
    lv_obj_set_style_text_font(label, &s_ui_font_24.lv_font, 0);
    lv_label_set_text(label, "GT-NanoType：8KB 静态内存，零 malloc 直驱原版思源黑体 .OTF");
}
```

---

## 多生态开箱即用构建与移植指南

`GT-NanoType` 全库仅 5 个纯 C99 `.c` 源文件（除 `<stdint.h>`、`<stddef.h>`、`<string.h>` 外**零外部依赖**）：

```text
GT-NanoType/
├── include/
│   ├── gt_font_hal.h                     # 高通统一矢量字库前端多态 HAL (GT-NanoType & GT-AtomType)
│   └── gt_nanotype.h                     # 引擎公共 API、4KB/8KB 配置宏与精确内存/I/O 诊断账单
├── src/
│   ├── gt_nanotype_internal.h            # Cortex-M0 安全字节序辅助、定点数与静态切片结构体
│   ├── gt_nanotype_core.c                # 8B 对齐静态切片器、20x128B 页缓存、SFNT/TTC/cmap/hmtx
│   ├── gt_nanotype_glyf.c                # 无顶点缓冲三游标 TTF glyf 简单字与迭代式 2x2 仿射复合字
│   ├── gt_nanotype_cff.c                 # OTF CFF v1 / CID FDArray/FDSelect 与 Type 2 CharString 虚拟机
│   └── gt_nanotype_raster.c              # 非零环绕三级子行批处理流式扫描线光栅器 + ROM 小字号 Gamma 表
├── adapters/lvgl/
│   ├── lv_gt_nanotype.h                  # LVGL v8/v9 零侵入零分配 lv_font_t 插件（含无 LVGL 独立编译桩）
│   └── lv_gt_nanotype.c
├── benchmarks/
│   ├── plot_benchmarks.py                # 220-DPI 工程实测可视化图表生成器（输出至 docs/assets/）
│   └── mcu_board_harness/                # MCU 上板实测套件：0xA5 栈水位探针、SPI I/O 与 CPU 拆分计时、lv_tiny_ttf 同板 A/B 对决
├── docs/
│   ├── assets/                           # 多字号 RAM 曲线、Cortex-M4 单字速度与 Flash/ROM BOM 对比图
│   └── images/                           # FreeType 多字号像素对账与复合字/Gamma 视觉图集
├── examples/dual_engine_switch_poc/      # 双引擎 1 行热切 POC：开源 GT-NanoType -> 商业 GT-AtomType (0 UI 改动)
├── tests/                                # MSVC /W4 /WX 编译、.obj 零堆符号审计与 FreeType 多字号对账套件
├── CMakeLists.txt                        # 标准 CMake + ESP-IDF 组件自动识别构建脚本
├── idf_component.yml                     # 乐鑫 ESP-IDF 组件管理器描述文件
├── library.json                          # PlatformIO / Arduino 库描述文件
└── SConscript                            # RT-Thread SCons 软件包构建脚本
```

- **CMake（STM32 / Zephyr / 桌面 CI）**：`add_subdirectory(GT-NanoType)` 并链接 `gt_nanotype::gt_nanotype`；支持模块化裁剪选项 `-DGT_NANOTYPE_DISABLE_CFF=ON`、`-DGT_NANOTYPE_DISABLE_GLYF=ON`、`-DGT_NANOTYPE_XIP_ONLY=ON`。
- **乐鑫 ESP-IDF（ESP32 / ESP32-S3 / ESP32-C3）**：直接放入工程 `components/GT-NanoType` 目录，`CMakeLists.txt` 与 `idf_component.yml` 自动完成组件注册。
- **PlatformIO / Arduino**：加入 `lib_deps`，`library.json` 自动挂载头文件与源文件过滤规则。
- **RT-Thread（SCons）**：通过根目录 `SConscript` 一键纳入构建组。
- **Keil MDK / IAR EWARM**：将 `src/*.c` 与 `adapters/lvgl/lv_gt_nanotype.c` 加入工程组，开启 **C99 模式**，添加 `include`、`src`、`adapters/lvgl` 三个头文件路径即可零警告编译。

---

## 全维度技术选型与生态对比矩阵

> **工程实测口径声明**：高通坚持严谨的嵌入式工程诚实准则，绝不编造脱离硬件上下文的虚构单字耗时噱头或夸大内存宣传。由于主频、SPI 总线位宽/速率、编译优化等级不同，**具体 MCU 渲染帧率与固件总 RAM 占用统一以目标 Cortex-M / RISC-V 硬件编译 `.map` 与实机测试为准**（详见板测操作手册 [`BOARD_VALIDATION_GUIDE.md`](./benchmarks/mcu_board_harness/BOARD_VALIDATION_GUIDE.md)）；表中所有字库容量均明确标注字符集范围与**非压缩**真实口径。

![ARM Cortex-M4 模块化代码 ROM 裁剪档位与双引擎生态定位图](./docs/assets/benchmark_rom_flash_matrix.png)

| 对比维度 | 传统重型方案 `FreeType 2` | 现有轻量开源 `lv_tiny_ttf` / `stb_truetype` | 高通开源破局引擎 **`GT-NanoType v1.0.1`** | 同源 HAL 商业互补兄弟 **`GT-AtomType V3`** |
| :--- | :--- | :--- | :--- | :--- |
| **核心定位** | Linux / Android / 大内存 MPU 通用基准 | 现有 MCU 开源凑合方案（核心平替对象） | **宽松开源、零堆分配嵌入式原生 TTF/OTF 引擎** | **与 `GT-NanoType` 同源互补：专攻 `< 512KB ~ 2MB` 小 Flash 全量中文 BOM 降本** |
| **MCU 内部代码 ROM (`Cortex-M4 -Os`)** | `~180~324 KiB` | `20.09 KiB` (`20,577 B`) + 强依赖 `newlib malloc` 与 `29` 个软浮点函数 | **全 6 档均 `< 20.09 KiB`**：纯 TTF `11.85~12.92 KiB` / 纯 OTF `14.84~15.75 KiB` / 双格式 `18.16~19.35 KiB`（`0 B` `.data/.bss`） | 共享 `gt_font_hal.h` 接口的紧凑零堆 C99 商业内核（`0 B` `.data/.bss`） |
| **字库格式与非压缩体积（ROM / Flash）** | 原生 TTF/OTF：<br>• GB2312 约 `4~6 MB`<br>• 全集 OTF/TTF `8.36~11.70 MB+` | 原生 TTF（无法缩小，不支持 CFF `.otf`）：<br>• GB2312 约 `4~6 MB`<br>• 全集 TTF `8~11.70 MB+` | 直读原生 TTF/OTF（或用户子集化）：<br>• GB2312 约 `4~6 MB`<br>• 全集 OTF/TTF `8.36~11.70 MB+` | **基元重构零尾巴非压缩 `F0 .bin`（较原生 TTF/OTF 暴降 ~10 倍）**：<br>• **GB2312-LV1 一级常用包（`4,532` 字）：`~386 KiB` (`395,358 B`)**<br>• **GB2312 商业全集（`7,540` 字）：`~510 KiB` (`522,054 B`)**<br>• **GBK 商业全集（`21,875` 字）：`1.20 MiB` (`1,254,858 B`)** |
| **硬件 Flash 选型与单机 BOM 影响** | 需 eMMC / NAND / `16MB+` NOR 及大 DRAM | 全量中文迫使外挂 **`16MB SPI NOR Flash`**，BOM 成本高昂 | 适合已有大 Flash、西文或小字集场景；全量中文仍受限于原生 TTF 物理体积 | **直接将外挂 `16MB NOR` 砍至 `1~2MB`，甚至省去外挂塞入 `512KB~1MB` MCU 片内 Flash！单机净省 `1~3 元` BOM** |
| **运行时 SRAM 与内存分配模型** | 动态堆 `~212~946 KB`，强依赖 `malloc/free` | 动态堆 `61.3~74.6 KB` 峰值抖动，易致碎片死机 | **`2KB`（纯TTF XIP）/ `3KB`（纯TTF SPI）/ `4KB`（双引擎极限）/ `8KB`（黄金推荐）**<br>**0 malloc / 0 浮点 / 0 `.bss`** | **`2KB`（XIP）/ `3KB~8KB`（SPI）确定性静态工作区**<br>**0 malloc / 0 浮点 / 0 `.bss`** |
| **曲线算法与格式兼容** | `.ttf` + `.otf` 全支持（代码/内存开销巨大） | 主打 `.ttf` 二次曲线；**弱支持或不支持原版 `.otf`（如思源黑体 CID-keyed CFF 三次曲线）** | **原生通吃 `.ttf`（二次曲线）+ `.otf`（含 CID-keyed CFF 三次曲线原版中文字体）** | **100% 源自目标商业正版 TTF/OTF 原厂轮廓重构**，共享原厂部件母版 + `8B` 刚性摆放组装 |
| **慢速 SPI Flash I/O 与滚屏表现** | 需文件系统与大缓存配合，小 MCU 难承受 | 跨 `cmap/loca/glyf/hmtx` 离散随机读，慢速 SPI 滚屏易卡顿 | 逐行流式扫描线光栅化 + **`20×128B` SPI 页缓存 / 查表微缓存**，大幅收敛随机 I/O | **高频共享部件紧凑局部寻址 + `8B` 刚性组装**，彻底告别跨多表随机寻址灾难 *（帧率以目标硬件实测为准）* |
| **字形视觉品质（`16px ~ 256px`）** | 成熟 Hinting 与抗锯齿 | 小字号汉字易发虚粘连，无 CJK 针对性调优 | 非零环绕灰度抗锯齿 + **轻量 CJK 小字号清晰度增强** | **`256px` 大字号曲线弯钩原厂级高保真 + `16px / 48px` 笔画均衡清晰锐利**（经高通 GQV 两层严苛视觉门控） |
| **商业版权合规、出海多语种与防抄板** | 引擎开源，字体版权与防提取完全自理 | 引擎开源，字体侵权隐患与裸 TTF 被拆机抄板风险完全裸露 | 引擎 Apache-2.0 宽松开源；可加载 SIL OFL 等合规开源字体，商用闭源保护需自行处理 | **一站式交钥匙**：高通清晰正版商用字库授权/合规定制 + **阿/泰/印/藏等出海复杂文字 Shaping** + **高通加密字库芯片 / MCU UID 绑定防抄板** |
| **UI 框架接入与量产升级路径** | 需重度移植适配 | LVGL 内置，但后期换紧凑商业字库需推翻重写 UI 字体层 | **1 分钟平替 `lv_tiny_ttf`**，原生适配 `lv_font_t` 与 `GT-HMI-Engine` | **与 `GT-NanoType` 共享统一前端渲染接口，切换底层驱动 `0` 行 UI 代码重写！** |

> *存量产品线兼容脚注*：高通经典笔画复用格式 **`GT-LiteType`**（内部 V1）仅面向既有老芯片平台与存量手工字库资产客户提供持续兼容维护；所有新立项嵌入式矢量项目统一基于开源 **`GT-NanoType`** 与新一代商业旗舰 **`GT-AtomType`** 构建。

---

## 当 5~12MB 原生字库撞上 4MB Flash 墙：`0` 行 UI 代码无缝升级 `GT-AtomType`

高通对开源社区的承诺简单直接：**`GT-NanoType` 没有任何功能阉割、没有任何运行时弹窗广告、不锁 CFF 三次曲线、不限字数**。如果你的硬件本身带有大容量存储，或者仅渲染英文/少量裁剪汉字子集，直接用免费的 `GT-NanoType` 量产即可。

### 为什么原生中文 TTF/OTF 物理上压不进 `500 KB`？

真正的工程瓶颈往往出现在**从 Demo 走向硬件立项锁 BOM 的那一刻**——例如采用 `4 MB` Flash 的 ESP32-C3（扣掉 Wi-Fi/BLE 协议栈和双 OTA 分区后，留给全套 UI 与字库的余量不到 `1 MB`），或者硬件总监要求把外挂 `16 MB` SPI NOR Flash 砍到 `2 MB / 4 MB` 甚至直接塞进 MCU 片内富余 Flash 来抢回每台机器 `1~3 元` 的毛利。

即便 `GT-NanoType` 已经把运行态工作内存压到了 `8 KB`，但**原生未改动的中文 `.ttf/.otf` 文件本身依然重达 `4~6 MB`（GB2312）乃至 `10~15 MB`（GBK）**：
- 原生 OpenType 为成千上万个汉字独立存储全套轮廓控制点——同一个“氵、口、木、辶、欠”在几千个字里被重复编码成百上千次，外加庞大的多表索引开销；
- 若对整包 TTF 硬套通用压缩（如 `LZ4 / zlib`），要么需要几十 KB 解压缓存撑爆 SRAM，要么彻底破坏 SPI Flash 上的单字随机寻址效率。

### 汉字基元结构重构：非压缩体积直降 ~10 倍，单机净省 `1~3 元` 硬件 BOM

**`GT-AtomType`** 从汉字几何拓扑底层重构了矢量存储范式：
- **100% 原厂商业字库轮廓母版复用 + 紧凑刚性组装**：完全源自目标商业正版 TTF/OTF 原厂外轮廓解构出高复用共享部件母版，单字实例通过极紧凑刚性变换摆放记录实时拼装，**零尾巴数据**，完美保留原厂非对称捺脚、尖钩与 `256px` 大字号顺滑曲线，并通过高通 GQV 两层严苛视觉门控。
- **GB2312-LV1 一级常用商业包（`4,532` 字：3,755 一级汉字 + 682 符号 + 95 ASCII）**：零尾巴**非压缩** `F0 .bin` 仅 **`~386 KiB`（`395,358 B`）** *（可直接塞入 `512KB~1MB` MCU 片内富余 Flash，省去外挂 NOR 芯片！）*。
- **GB2312 完整商业全集（`7,540` 字：6,763 汉字 + 682 符号 + 95 ASCII）**：零尾巴**非压缩** `F0 .bin` 仅 **`~510 KiB`（`522,054 B`）** *（纯 6,763 汉字子集 `~425~427 KiB`；对比原生中文 TTF/OTF `4~6 MB`，体积暴降约 10 倍）*。
- **GBK 完整商业全集（`21,875` 字：20,911 GBK 汉字 + 869 符号 + 95 ASCII）**：零尾巴**非压缩** `F0 .bin` 仅 **`1.20 MiB`（`1,254,858 B` / `1.25 MB`）** *（对比原生全集 OTF/TTF `8.36~11.70 MB+`，体积暴降约 `9.4~10 倍`，将外挂 `16MB NOR` 直接砍至 `2MB`）*。

### 仅改 1 行底层初始化，上层 UI 代码 `0` 行重写

得益于 `GT-NanoType` 与 `GT-AtomType` 同构的前端驱动层契约（`gt_font_face_t` / `gt_font_driver_t`），前期团队用开源 `GT-NanoType` 敏捷验证原型，量产定 BOM 时只需替换一行底层绑定函数（可直接编译运行 [`examples/dual_engine_switch_poc/`](./examples/dual_engine_switch_poc/) 在终端直观体验双引擎 1 行热切与灰度字符画输出！）：

```c
/* 原型开发阶段（使用开源 GT-NanoType 初始化统一句柄 s_font_face）： */
// gt_nano_init(&nano_cfg, &s_nt_ctx, &s_font_face);

/* 量产锁 BOM 阶段（无缝切换商业版 GT-AtomType —— 434,790 B / ~425KB 非压缩全集 GB2312 6,763 字）： */
gt_atomtype_init(&atom_cfg, &s_atom_ctx, &s_font_face);

/* 绑定逻辑与全工程所有页面、样式、动效及 lv_obj_set_style_text_font() 调用 0 行修改！ */
lv_gt_nano_bind_face(&s_ui_font_24, &s_font_face, 24, 8, s_lv_glyph_bmp, sizeof(s_lv_glyph_bmp));
lv_obj_set_style_text_font(label, &s_ui_font_24.lv_font, 0);
```

### `GT-AtomType` 量产商业交钥匙包还为你一次解决什么？

1. **商用字库授权清晰无忧**：提供高通自研商用字库正版授权（如 `高通柔黑`、`高通黑体`、`高通宋体` 等）、合规开源许可交付包（严格履行 SIL OFL-1.1 等开源合规义务）以及客户已获授权第三方商业字体的专属定制转换，彻底规避爆款产品上市后遭遇百万级字体侵权索赔或海外渠道下架。
2. **全球出海复杂文字 Shaping 开箱即用**：内置轻量级嵌入式复杂文字变形排版引擎，一次配齐**阿拉伯语**（从右向左连写变形）、**泰语**（上下多层音标精准叠放）、**印地语（天城文）**、**藏文**（如 `高通藏文乌金` 复杂上下叠加）等出海刚需语种，无需在几 KB 内存的小 MCU 上痛苦硬啃 `HarfBuzz`。
3. **“纯软件 UID 授权 / 高通加密字库芯片”双形态防抄板交付**：
   - **纯固件升级形态**：不改 PCB，交付对应编译器（Keil MDK / IAR / GCC）静态库 + 绑定 MCU 硬件 UID 的加密 `.bin`，防止外挂 Flash 被华强北拆机读片直接抄板；
   - **硬件贴片交钥匙形态**：直接选用预烧录正版 `GT-AtomType` 的**高通加密字库芯片**，采购部像买普通阻容一样贴片即用，硬件级防盗版与版权背书一步到位。

---

## 量产上线合规清单、开源协议与实机评估

- [ ] **堆内存安全审计**：在连续切页与长列表高速滚屏压力测试下，通过链接器 `--wrap=malloc` 钩子或 `.obj` 符号审计确认字体渲染链路动态分配次数 `== 0`。
- [ ] **开源协议与字体商业版权核验**：`GT-NanoType` 引擎源码采用商业友好且含明确专利授权保护的 **[Apache License 2.0](./LICENSE)** 协议开源。请注意“渲染引擎开源”不等于“网上随便下载的 `.ttf/.otf` 字体文件可免费商用嵌入固件”——使用思源黑体等开源字体需确认遵守 SIL OFL-1.1 许可证条款；商业闭源或品牌定制字体请确保取得清晰正版授权。
- [ ] **Flash 分区水位核算**：将无线协议栈、双 OTA 升级备份分区、UI 贴图与字库容量一并纳入 `2MB / 4MB / 16MB` NOR Flash BOM 核算。
- [ ] **目标板实机 `.map` 验收**：使用 [`benchmarks/mcu_board_harness/`](./benchmarks/mcu_board_harness/) 在真实目标 Cortex-M / RISC-V 开发板上提取编译 `.map` 报告、`0xA5` 硬件栈峰值水位及 SPI Flash I/O 与纯 CPU 光栅耗时拆分报表。

**想在自己的目标开发板上先跑真数据？**
无需漫长商务流程，欢迎直接获取 **《免门槛 200 高频汉字 `GT-AtomType` 实机体验评估包》**（含 200 高频汉字 + 英文数字 `.bin` 及主流 MCU 预编译评估库），在您的板卡上亲手测出 `.map` 资源占用、`256px` 大字曲线画质与 SPI 滚屏表现！

---

## 项目渊源与维护团队

**GT-NanoType** 由 **深圳高通半导体有限公司**（**Shenzhen Genitop Semiconductor Co., Ltd.**，品牌简称 **高通字库 / GENITOP**，官网：[www.gaotongfont.cn](https://www.gaotongfont.cn)）研发并以 `Apache-2.0` 协议开源维护。

高通团队长期深耕嵌入式汉字与多语种信息显示技术——从早期的中文汉显与嵌入式标准字库芯片（`GT20 / GT23 / GT30 / GT60` 系列点阵、灰度与矢量字库 IC，覆盖全球 180+ 语言），到面向 MCU 的嵌入式人机交互 GUI 框架（`GT-HMI`）与字库开发工具链。产品与方案广泛服务于**消费电子、智能小家电、工业控制、医疗仪器、车载与两轮车仪表、商用设备（金融 POS / 打票终端 / 智慧物流）及智能穿戴**等领域。在多年与一线硬件工程师协作的过程中，我们深知小资源单片机在几 KB SRAM 与外挂 SPI NOR Flash 上做高清字体与 UI 渲染的真实痛点。

因此，我们将这套在工程实践中打磨出的**纯 C99、零动态内存（0 `malloc`）、零浮点（0 `float`）嵌入式矢量字库引擎**无保留开源（同系零堆嵌入式彩色 SVG 引擎 `GT-NanoSVG` 与免 PSRAM 无损 UI 位图引擎 `GT-NanoPix` 亦在陆续开源推进中），希望能帮更多嵌入式与 GUI 开发者少踩内存碎片与存储爆仓的坑，欢迎社区提交 Issue 与 PR 共同打磨：

- **GitHub 主仓**：[https://github.com/gaotongfont/GT-NanoType](https://github.com/gaotongfont/GT-NanoType)
- **Gitee 国内镜像**：[https://gitee.com/genitop/gt-nanotype](https://gitee.com/genitop/gt-nanotype)
- **官方网站与更多嵌入式字库/GUI 资源**：[https://www.gaotongfont.cn](https://www.gaotongfont.cn)
