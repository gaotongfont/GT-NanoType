# GT-NanoType™

### 8KB 固定静态内存 · 100% 零 `malloc` · 原生直读 TTF 与 OTF/CFF 的嵌入式微矢量字库引擎

[![CI](https://github.com/gaotongfont/GT-NanoType/actions/workflows/ci.yml/badge.svg)](https://github.com/gaotongfont/GT-NanoType/actions/workflows/ci.yml)
[![开源协议](https://img.shields.io/badge/License-Apache_2.0-2ea44f.svg)](./LICENSE)
[![ARM代码体积](https://img.shields.io/badge/ARM_Code_Flash-12.7KB_(纯TTF)_%7C_18.0KB_(TTF%2BCFF全开)-success.svg)](#多生态开箱即用构建与移植指南)
[![零动态内存](https://img.shields.io/badge/Zero--Malloc-100%25_零动态堆分配-critical.svg)](#为什么我们要重造-gt-nanotype)
[![8KB静态池](https://img.shields.io/badge/Static_RAM-8KB_黄金静态池_(极限4KB)-007ec6.svg)](#静态-ram-五分区精确字节账单0-b-尾差浪费)
[![双格式直读](https://img.shields.io/badge/格式支持-TTF_(二次曲线)_%2B_OTF_(CID_CFF三次曲线)-8a2be2.svg)](#为什么我们要重造-gt-nanotype)
[![LVGL开箱即用](https://img.shields.io/badge/LVGL-v8.x_%26_v9.x_1分钟平替-ff69b4.svg)](#1-分钟无痛平替-lv_tiny_ttf)
[![目标芯片](https://img.shields.io/badge/MCU-Cortex--M0%2B_%7C_RISC--V_%7C_ESP32-orange.svg)](#多生态开箱即用构建与移植指南)

**[English](./README.md)** | **简体中文** | **[GitHub 主仓](https://github.com/gaotongfont/GT-NanoType)** | **[Gitee 国内高速镜像](https://gitee.com/genitop/gt-nanotype)**

`GT-NanoType` 是由 **高通字库（Genitop）** 以纯 C99 净室架构面向无 MMU 单片机（MCU）、RTOS 实时系统与工业/消费级彩屏 HMI 打造的轻量级开源矢量字体渲染引擎。

只需在 `.bss` 段划出一块 **`static uint8_t workbuf[8192]`（8KB 黄金静态数组）**，无需任何格式转换即可**直接加载原版 `.ttf`、`.otf` 与 `.ttc` 字体文件（原生支持 `SourceHanSansCN-Regular.otf` 思源黑体、思源宋体、阿里普惠体等 CID-keyed CFF 三次贝塞尔曲线字库）**，全程 **0 次 `malloc / realloc / free` 调用、0 层 C 函数递归**，并针对不支持非对齐内存访问的 **ARM Cortex-M0/M0+** 完成严格硬件安全加固，彻底终结嵌入式矢量字库的内存碎片与死机隐患。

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

- **8KB 黄金静态内存池 · 100% Zero-Malloc & Zero-Recursion**：所有轮廓栈、流式边表与工作区严格收敛在调用方传入的固定静态数组内（**推荐 `8 KB`，`5~10 KB` 可调，极限 `4 KB` 即可跑通且输出逐像素 100% bit-exact 一致**），源码与 `.obj` 符号表双重审计零堆分配，无非对齐指针强转与有符号移位未定义行为，天然契合车规/工控 MISRA-C 禁堆规范。*（注：具体固件总 RAM 占用与渲染耗时，统一以目标 Cortex-M / RISC-V 硬件编译 `.map` 与实机测试为准。）*
- **原生通吃 `.ttf` + `.otf`（含 CID-keyed CFF 三次曲线）+ `.ttc`**：内置无顶点缓冲三游标 `glyf` 解码器（含多层 `2×2` 仿射复合字定深栈）与有界栈 Type 2 Charstring 解释器，原版思源黑体 `.otf` 零转换直读。
- **非零环绕逐行流式扫描线光栅化 + `20 × 128B` SPI 页缓存/微缓存**：摒弃整字大位图/全顶点一次性堆展开，32 位交点最低位内嵌方向位实现零额外 RAM 开销的 **Non-Zero Winding** 填充（根除笔画叠压处的交叉漏白洞）；配合 20 路关联 `128 B` SPI Flash 页窗口缓存与 `cmap`/紧致包围盒微缓存，大幅收敛跨表随机 I/O。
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

    subgraph S_NANO ["2. 高通开源引擎 GT-NanoType (100% Zero-Malloc)"]
        N1["原版 .ttf + 思源黑体等 CID-Keyed .otf 直读 (4~15 MB 或子集)"]
        N2["20x128B SPI Flash 页缓存 + cmap/字宽微缓存 (收敛离散随机 I/O)"]
        N3["调用方 8KB 固定静态数组 (5~10KB 可配 / 极限 4KB, 零 malloc 永无碎片)"]
        N4["非零环绕流式扫描线光栅化 + 轻量 CJK 小字号清晰度增强"]
        N5["统一前端渲染驱动接口 (gt_font_face_t / lv_font_t / GT-HMI-Engine)"]
        N1 --> N2 --> N3 --> N4 --> N5
    end

    subgraph S_V3 ["3. 高通商业旗舰 GT-AtomType (~10倍 Flash 降本交钥匙方案)"]
        V1["基元重构非压缩真 .bin (GB2312 6,763字: 434,790 B / 约425 KB; GBK: ~1 MB量级)"]
        V2["100% 原厂轮廓共享部件母版 + 8B 刚性摆放组装 (零尾巴)"]
        V3["几 KB 级确定性静态 SRAM (100% Zero-Malloc)"]
        V4["GQV 双层视觉门控 (16px 清晰均衡 + 256px 大字弯钩原厂级保真)"]
        V1 --> V2 --> V3 --> V4 --> N5
    end
```

### 静态 RAM 五分区精确字节账单（`0 B` 尾差浪费）

调用 `gt_nano_init()` 时，引擎在 `work_buf` 内按 8 字节严格对齐完成一次性静态切片（可通过 `gt_nano_get_diagnostics()` 实时读取对账）。以下为 x64 实测结构体账单（在 32 位 ARM Cortex-M / RISC-V 上因指针仅 4 字节，`ctx_header` 更紧凑，省出的空间自动并入扫描线交点池）：

| 静态工作区分区项 | `4,096 B` 极限档 (`GT_NANO_WORKBUF_MIN`) | **`8,192 B` 黄金推荐档 (`GT_NANO_WORKBUF_RECOMMENDED`)** | `10,240 B` 扩展档 (`10 KB`) | 分区职责与容量配置说明（以 `8,192 B` 黄金档为准） |
| :--- | ---: | ---: | ---: | :--- |
| **0. 引擎上下文头 (`ctx_header`)** | `472 B` (11.5%) | **`472 B`** (5.8%) | `472 B` (4.6%) | SFNT/CFF 表目录、全局排版度量、8B 对齐分区指针与 I/O 诊断计数器 |
| **① SPI Flash 页缓存 (`io_page_cache`)** | `1,120 B` (27.3%) | **`2,800 B`** (34.2%) | `3,920 B` (38.3%) | **`20 路 × 128 B` 多路关联数据页 (`2,560 B`) + `240 B` LRU 标签**（4KB 档为 `8 × 128 B`） |
| **② 查表热点微缓存 (`table_micro_cache`)** | `688 B` (16.8%) | **`1,760 B`** (21.5%) | `2,704 B` (26.4%) | **48 项 `cmap` RAM 路标 + 32 项 `cmap` LRU + 22 项度量/紧致包围盒缓存 + 8 项 CID `FDArray` 缓存** |
| **③ 解析/复合字/子程序栈 (`parse_subr_stack`)** | `920 B` (22.5%) | **`1,192 B`** (14.5%) | `1,264 B` (12.3%) | **8 层 TTF `2×2` 仿射复合字栈 + CFF Type 2 VM（48 操作数 + 10 层 Subr + 32 瞬态槽）+ 12 层迭代 Bézier 栈**（`0` C 递归） |
| **④ 流式扫描线光栅区 (`scanline_raster`)** | `896 B` (21.9%) | **`1,968 B`** (24.0%) | `1,880 B` (18.4%) | **`256 px` 覆盖率累加行 (`512 B`) + `256 B` 打包输出行 + `300` 个方向编码交点 (`1,200 B`)** |
| **未用碎片尾差 (`unused_slack`)** | **`0 B`** (0.0%) | **`0 B`** (0.0%) | **`0 B`** (0.0%) | **100.00% 精确切片利用，`4,096 B` 与 `8,192 B` 渲染输出 100% 逐字节一致** |
| **总计 (`work_buf_total`)** | **`4,096 B`** | **`8,192 B`** | **`10,240 B`** | **源码扫描 + `.obj` 符号表审计动态堆分配调用数 = `0`** |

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
| **`SourceHanSansCN-Regular.otf`** (`7.98 MB` CID-OTF) | `70` 次 (`8,960 B`) | **`20` 次 (`2,560 B`)** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | **`28` 次 (`3,584 B`)** | **`98.91%`** |
| **`simhei.ttf`** (`9.29 MB` TTF) | `11` 次 (`1,408 B`) | **`9` 次 (`1,152 B`)** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | **`15` 次 (`1,920 B`)** | **`99.92%`** |
| **`arial.ttf`** (`1.00 MB` TTF) | `62` 次 (`7,936 B`) | **`5` 次 (`640 B`)** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | **`12` 次 (`1,536 B`)** | **`99.75%`** |
| **`SourceHanSerifCN-Regular.otf`** (`11.09 MB` CID-OTF) | `66` 次 (`8,448 B`) | **`18` 次 (`2,304 B`)** | **`0` 次 (`0 B`)** | **`0` 次 (`0 B`)** | `1,192` 次 (`152.6 KB`)* | **`93.49%`** |

> *缓存架构工程洞察*：为什么采用 `20 × 128 B` 而非传统的 `10 × 256 B`？思源黑体复杂汉字单字会跨 `GlobalSubrs` 与 `LocalSubrs` 随机调用十余个仅 `8~25 B` 的微小子程序。在保持 `2,560 B` 总缓存载荷不变的前提下提升至 **20 路关联度**，使思源黑体 48 画 `龘` 的冷启动 SPI Flash 读取量从 `35,584 B` 骤降至 **`3,584 B`（下降 89.9%）**！而在重衬线 `SourceHanSerifCN`（`11.09 MB`，4,087 个子程序）中，常用字 `永` 完美驻留于 18 页缓存（热重绘 `0` 次 Flash I/O），仅 48 画极端字 `龘` 因单字跨页超过 20 路暴露出原生超大型 CFF 在串行 Flash 上的物理寻址离散瓶颈——这正是高通商业旗舰 **`GT-AtomType`** 通过共享几何部件紧凑局部寻址彻底根除的底层痛点。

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

    /* 2. 注入 8KB 静态池与字体数据源（支持 SPI 回调或 XIP gt_nano_mem_read_cb） */
    gt_nano_config_t cfg = {
        .work_buf               = s_font_workbuf,
        .work_buf_size          = sizeof(s_font_workbuf), /* 8192 B（最低 4096 B 即可运行） */
        .read_fn                = spi_nor_font_read,
        .io_user                = (void *)&k_otf_flash_addr,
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
├── benchmarks/mcu_board_harness/         # MCU 上板实测套件：0xA5 栈水位探针、SPI I/O 与 CPU 拆分计时、lv_tiny_ttf 同板 A/B 对决
├── examples/dual_engine_switch_poc/      # 双引擎 1 行热切 POC：开源 GT-NanoType -> 商业 GT-AtomType (0 UI 改动)
├── tests/                                # MSVC /W4 /WX 编译、.obj 零堆符号审计与 FreeType 多字号对账套件
├── CMakeLists.txt                        # 标准 CMake + ESP-IDF 组件自动识别构建脚本
├── idf_component.yml                     # 乐鑫 ESP-IDF 组件管理器描述文件
├── library.json                          # PlatformIO / Arduino 库描述文件
└── SConscript                            # RT-Thread SCons 软件包构建脚本
```

- **CMake（STM32 / Zephyr / 桌面 CI）**：`add_subdirectory(GT-NanoType)` 并链接 `gt_nanotype::gt_nanotype`。
- **乐鑫 ESP-IDF（ESP32 / ESP32-S3 / ESP32-C3）**：直接放入工程 `components/GT-NanoType` 目录，`CMakeLists.txt` 与 `idf_component.yml` 自动完成组件注册。
- **PlatformIO / Arduino**：加入 `lib_deps`，`library.json` 自动挂载头文件与源文件过滤规则。
- **RT-Thread（SCons）**：通过根目录 `SConscript` 一键纳入构建组。
- **Keil MDK / IAR EWARM**：将 `src/*.c` 与 `adapters/lvgl/lv_gt_nanotype.c` 加入工程组，开启 **C99 模式**，添加 `include`、`src`、`adapters/lvgl` 三个头文件路径即可零警告编译。

---

## 全维度技术选型与生态对比矩阵

> **工程实测口径声明**：高通坚持严谨的嵌入式工程诚实准则，绝不编造脱离硬件上下文的虚构单字耗时噱头或夸大内存宣传。由于主频、SPI 总线位宽/速率、编译优化等级不同，**具体 MCU 渲染帧率与固件总 RAM 占用统一以目标 Cortex-M / RISC-V 硬件编译 `.map` 与实机测试为准**（详见板测操作手册 [`BOARD_VALIDATION_GUIDE.md`](./benchmarks/mcu_board_harness/BOARD_VALIDATION_GUIDE.md)）；表中所有字库容量均明确标注字符集范围与**非压缩**真实口径。

| 对比维度 | 传统重型方案 `FreeType` | 现有轻量开源 `lv_tiny_ttf` / `stb_truetype` | 高通开源破局引擎 **`GT-NanoType`** | 高通收费商业旗舰 **`GT-AtomType`**（高通原子矢量） |
| :--- | :--- | :--- | :--- | :--- |
| **核心定位** | Linux / Android / 大内存 MPU 通用基准 | 现有 MCU 开源凑合方案（核心平替对象） | **宽松开源、零堆分配嵌入式微矢量 TTF/OTF 引擎** | **新一代基元结构复用商业矢量字库（极致省 Flash BOM + 合规交钥匙旗舰）** |
| **字库格式与非压缩体积（ROM / Flash）** | 原生 TTF/OTF：<br>• GB2312 约 `4~6 MB`<br>• GBK 约 `8~15 MB+` | 原生 TTF/OTF（无法缩小）：<br>• GB2312 约 `4~6 MB`<br>• GBK 约 `8~15 MB+` | 直读原生 TTF/OTF（或用户子集化）：<br>• GB2312 约 `4~6 MB`<br>• GBK 约 `8~15 MB+` | **基元结构重构专属 `.bin`（较原生 TTF 暴降 ~10 倍）**：<br>• **GB2312 全集（6,763 汉字）零尾巴非压缩真 `.bin` 仅 `434,790 B`（约 `425 KB`）**<br>• **GBK 全集（21,000+ 汉字）非压缩仅 `~1 MB` 量级** *（手工 V1 基线 `947,537 B` ~ `1.2 MB`，V3 同级演进中）* |
| **硬件 Flash 选型与单机 BOM 影响** | 需 eMMC / NAND / `16MB+` NOR 及大 DRAM | 全量中文迫使外挂 **`16MB SPI NOR Flash`**，BOM 成本高昂 | 适合已有大 Flash、西文或小字集场景；全量中文仍受限于原生 TTF 物理体积 | **直接将外挂 `16MB NOR` 砍至 `2MB / 4MB`，甚至省去外挂塞入 MCU 片内 Flash！单机净省 `1~3 元` 硬件 BOM** |
| **运行时 SRAM 与内存分配模型** | 动态堆 `80~200 KB+`，强依赖 `malloc/free` | 动态堆 `25~50 KB` 峰值抖动，频繁 `malloc/free` 易致碎片死机 | **`8KB` 黄金静态内存池**（`5~10 KB` 可配，极限 `4 KB` 可跑）<br>**100% Zero-Malloc（零动态堆分配）** *（总固件 RAM 以目标硬件 `.map` 为准）* | **几 KB 级确定性静态 SRAM，100% Zero-Malloc** *（具体资源占用以目标 Cortex-M / RISC-V 硬件 `.map` 与实机测试为准）* |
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
- **100% 原厂商业字库轮廓母版复用 + `8B` 刚性组装**：完全源自目标商业正版 TTF/OTF 原厂外轮廓解构出高复用共享部件母版，单字实例仅需极紧凑的 `8 Bytes` 刚性变换摆放记录，**零尾巴数据**，完美保留原厂非对称捺脚、尖钩与 `256px` 大字号顺滑曲线，并通过高通 GQV 两层严苛视觉门控。
- **GB2312 全集（6,763 汉字）**：零尾巴**非压缩**真 `.bin` 仅 **`434,790 B`（约 `425 KB`）** *（对比原生中文 TTF/OTF `4~6 MB`，体积暴降约 10 倍）*。
- **GBK 全集（21,000+ 汉字）**：**非压缩仅 `~1 MB` 量级** *（手工 V1 基线 `947,537 B` ~ `1.2 MB`，V3 同级演进中；对比原生 GBK TTF/OTF `10~15 MB`，体积暴降约 10 倍）*。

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
