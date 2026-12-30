#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# Copyright (c) 2026 Genitop (gaotongfont)
# SPDX-License-Identifier: Apache-2.0
"""
GT-NanoType v1.0.1 Public Benchmark Visualization Generator (220 DPI PNGs)

Generates three clean, reproducible engineering comparison charts under
`docs/assets/` for README.md and README_zh.md:
  1. benchmark_speed_cm4.png        : ARM Cortex-M4 (64MHz + 40MHz SPI / XIP) 24px CJK
                                      Per-Glyph Latency (CPU + SPI I/O) & 16..128px Speedup
  2. benchmark_ram_by_size.png      : 16px..128px Full-Range Runtime RAM Scaling Comparison
                                      (FreeType 2 vs. LVGL TinyTTF vs. GT-NanoType 2KB..8KB)
  3. benchmark_rom_flash_matrix.png : ARM Cortex-M4 (-Os) 6-Profile Modular Code ROM &
                                      gt_font_hal.h Dual-Engine External Flash BOM Matrix

Usage:
    python benchmarks/plot_benchmarks.py
"""

from pathlib import Path
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.patches as mpatches
import matplotlib.ticker as mticker
import numpy as np

NANOTYPE_VERSION = "v1.0.1"
DPI = 220
OUT_DIR = Path(__file__).resolve().parent.parent / "docs" / "assets"

# Locked commercial sibling GT-AtomType V3 uncompressed zero-tail F0 .bin sizes
ATOMTYPE_LOCK = {
    "name": "GT-AtomType V3",
    "lv1_bytes": 395358,       # 386.09 KiB (~386 KiB), 4,532 chars
    "gb2312_bytes": 522054,    # 509.82 KiB (~510 KiB), 7,540 chars
    "gbk_bytes": 1254858,      # 1,225.45 KiB (1.20 MiB / 1.25 MB), 21,875 chars
}

# Color Palette — High-contrast modern engineering theme (Light card safe on GitHub Dark/Light)
BG_CANVAS = "#F8FAFC"
BG_PANEL = "#FFFFFF"
GRID_COLOR = "#E2E8F0"
SPINE_COLOR = "#CBD5E1"
TEXT_DARK = "#0F172A"
TEXT_MUTED = "#475569"

C_FT_OTF = "#6D28D9"      # Deep Violet (FreeType 2 OTF)
C_FT_TTF = "#64748B"      # Slate Gray (FreeType 2 TTF / MPU)
C_TINY = "#DC2626"        # Crimson Red (LVGL TinyTTF dynamic heap)
C_TINY_FILL = "#FCA5A5"   # Soft Red Band (malloc churn range)
C_NANO_8K = "#1D4ED8"     # Royal Blue (GT-NanoType 8KB SPI)
C_NANO_4K = "#2563EB"     # Bright Blue (GT-NanoType 4KB XIP / Dual)
C_NANO_3K = "#3B82F6"     # Sky Blue (GT-NanoType 3KB SPI)
C_NANO_2K = "#0284C7"     # Cyan Blue (GT-NanoType 2KB XIP)
C_NANO_OTF = "#4338CA"    # Indigo Blue (GT-NanoType CID-CFF OTF)
C_ATOM = "#059669"        # Emerald Green (Shared-HAL Commercial Sibling GT-AtomType V3)
C_ATOM_XIP = "#0D9488"    # Teal Green (GT-AtomType V3 XIP)


def configure_style() -> None:
    plt.rcParams.update({
        "font.sans-serif": ["Microsoft YaHei", "Segoe UI", "SimHei", "Arial", "DejaVu Sans"],
        "axes.unicode_minus": False,
        "figure.facecolor": BG_CANVAS,
        "axes.facecolor": BG_PANEL,
        "axes.edgecolor": SPINE_COLOR,
        "axes.linewidth": 1.0,
        "grid.color": GRID_COLOR,
        "grid.linewidth": 0.8,
        "text.color": TEXT_DARK,
        "axes.labelcolor": TEXT_DARK,
        "xtick.color": TEXT_MUTED,
        "ytick.color": TEXT_MUTED,
    })


def calc_cm4_64m_spi40_ms(n_insn: float, io_calls: float = 0.0, io_bytes: float = 0.0):
    """
    Analytical projection for 64 MHz ARM Cortex-M4 (1.25 CPI) + 40 MHz 1x SPI NOR (2.0 us/cmd).
      T_cpu_ms = (N_insn * 1.25) / (64.0 * 1000)
      T_io_ms  = (io_calls * 2.0) / 1000 + (io_bytes * 8) / (40.0 * 1 * 1000)
    """
    t_cpu = (n_insn * 1.25) / 64000.0
    t_io = ((io_calls * 2.0) / 1000.0 + (io_bytes * 8.0) / 40000.0) if io_calls > 0 else 0.0
    return t_cpu, t_io, t_cpu + t_io


def style_panel(ax, grid_axis: str = "both") -> None:
    ax.set_facecolor(BG_PANEL)
    ax.spines["top"].set_visible(False)
    ax.spines["right"].set_visible(False)
    ax.spines["left"].set_color(SPINE_COLOR)
    ax.spines["bottom"].set_color(SPINE_COLOR)
    ax.grid(True, which="major", axis=grid_axis, linestyle="--", alpha=0.85, zorder=0)


# =============================================================================
# CHART 1: benchmark_speed_cm4.png
# =============================================================================
def plot_speed_cm4() -> Path:
    fig, (ax_l, ax_r) = plt.subplots(
        1, 2, figsize=(17.0, 8.3), dpi=DPI,
        gridspec_kw={"width_ratios": [1.24, 1.0]}
    )
    fig.subplots_adjust(left=0.228, right=0.980, top=0.830, bottom=0.180, wspace=0.18)

    fig.suptitle(
        "ARM Cortex-M4 (64 MHz + 40 MHz SPI / XIP) Single-Glyph Speed & SPI I/O Breakdown",
        fontsize=15.8, fontweight="bold", x=0.5, y=0.955, color=TEXT_DARK
    )
    fig.text(
        0.5, 0.910,
        f"GT-NanoType {NANOTYPE_VERSION} (0 B Heap) Beats 61.3 KB-Heap Soft-Float LVGL TinyTTF by 2.4× – 2.7× @ 24px (Up to 3.6× – 4.8× Across 16–128px)",
        fontsize=10.1, ha="center", fontweight="bold", color="#1E40AF"
    )

    # --- Left Panel: 24px Common Hanzi (高/智/通) Warm-Stream End-to-End Latency ---
    # Exact locked numbers from T10.35 bare-metal QEMU Cortex-M4 (-Os -mfloat-abi=soft)
    rows_24 = [
        (
            "LVGL TinyTTF (stb_truetype)\n(Soft-Float · 61.3 KB Heap · .ttf)",
            720053, 6.67, 853.3, C_TINY,
            "1.00× • 61.3 KB Heap (No .otf)"
        ),
        (
            f"GT-NanoType {NANOTYPE_VERSION} (TTF 8KB SPI)\n(Pure-TTF · 8 KB Static · 0 Heap)",
            296987, 6.67, 853.3, C_NANO_8K,
            "2.38× Faster (2.4×) • 0 malloc"
        ),
        (
            f"GT-NanoType {NANOTYPE_VERSION} (TTF 4KB XIP)\n(Pure-TTF · 4 KB XIP · 0 Heap)",
            271840, 0.0, 0.0, C_NANO_2K,
            "2.68× Faster (2.7×) • 0 malloc"
        ),
        (
            f"GT-NanoType {NANOTYPE_VERSION} (OTF 8KB SPI)\n(Default Dual · SourceHanSans .otf)",
            184533, 11.67, 1493.3, C_NANO_OTF,
            "3.63× Faster • Native CID .otf"
        ),
        (
            f"GT-NanoType {NANOTYPE_VERSION} (OTF 4KB XIP)\n(Dual XIP · SourceHanSans .otf)",
            167947, 0.0, 0.0, "#4F46E5",
            "4.34× Faster • Native .otf XIP"
        ),
        (
            f"{ATOMTYPE_LOCK['name']} (8KB SPI Ref)\n(Shared HAL · 1.20 MiB GBK F0)",
            223427, 11.67, 1493.3, C_ATOM,
            "3.04× Faster • ~10× Less Flash"
        ),
        (
            f"{ATOMTYPE_LOCK['name']} (4KB/8KB XIP Ref)\n(Shared HAL · 1.20 MiB GBK F0)",
            206093, 0.0, 0.0, C_ATOM_XIP,
            "3.54× Faster • Low-Flash XIP"
        ),
    ]

    # Visual Y positions with a clean gap separating Track A (OpenType) and Track B (Shared-HAL Ref)
    y_pos = np.array([0.0, 1.0, 2.0, 3.0, 4.0, 5.35, 6.35])

    style_panel(ax_l, grid_axis="x")
    ax_l.invert_yaxis()
    ax_l.set_ylim(7.45, -0.60)
    ax_l.set_xlim(0, 29.8)
    ax_l.set_yticks(y_pos)
    ax_l.set_yticklabels([r[0] for r in rows_24], fontsize=8.65, fontweight="bold")
    ax_l.set_xlabel("24px End-to-End Glyph Time @ 64 MHz Cortex-M4 + 40 MHz 1×SPI (ms, Lower is Faster)",
                    fontsize=9.5, fontweight="bold", labelpad=7)
    ax_l.set_title("24px Common Hanzi Latency Breakdown (CPU Compute + SPI I/O)",
                   fontsize=11.3, fontweight="bold", pad=11, color=TEXT_DARK)

    # Divider line between Raw TTF/OTF engines and Shared-HAL Commercial Low-Flash Reference
    ax_l.axhline(4.70, color="#94A3B8", linestyle="--", lw=1.1, zorder=2)
    ax_l.text(
        12.75, 4.63,
        "▼  Shared gt_font_hal.h Low-Flash Commercial Sibling Reference (~10× Smaller Font ROM)  ▼",
        fontsize=7.75, fontweight="bold", color="#065F46", ha="center", va="bottom",
        bbox=dict(boxstyle="round,pad=0.16", facecolor="#ECFDF5", edgecolor="#A7F3D0", lw=0.8)
    )

    for idx_i, (y_val, (label, insns, calls, io_b, color, badge)) in enumerate(zip(y_pos, rows_24)):
        t_cpu, t_io, t_tot = calc_cm4_64m_spi40_ms(insns, calls, io_b)
        ax_l.barh(y_val, t_cpu, height=0.56, color=color, alpha=0.93, edgecolor="none", zorder=3)
        if t_io > 0:
            ax_l.barh(y_val, t_io, left=t_cpu, height=0.56, color="#F59E0B", edgecolor="#D97706",
                      hatch="///", linewidth=0.7, zorder=4)
        tc = C_TINY if color == C_TINY else ("#065F46" if idx_i >= 5 else "#1E3A8A")
        io_str = f" + {t_io:.2f}ms SPI" if t_io > 0 else ", XIP 0-SPI"
        ax_l.text(
            t_tot + 0.30, y_val,
            f"{t_tot:.2f} ms ({t_cpu:.2f}ms CPU{io_str})  •  {badge}",
            fontsize=8.0, fontweight="bold", color=tc, va="center"
        )

    cpu_patch = mpatches.Patch(facecolor="#334155", label="MCU CPU Compute (QEMU Thumb-2 N_insn × 1.25 / 64MHz)")
    spi_patch = mpatches.Patch(facecolor="#F59E0B", edgecolor="#D97706", hatch="///",
                               label="SPI Flash I/O (io_calls × 2.0µs + io_bytes × 8 / 40MHz)")
    ax_l.legend(handles=[cpu_patch, spi_patch], loc="lower right", bbox_to_anchor=(0.99, 0.01),
                ncol=2, fontsize=7.75, frameon=True, facecolor="#FFFFFF", edgecolor=SPINE_COLOR)

    # --- Right Panel: 16px..128px End-to-End Speedup over LVGL TinyTTF ---
    px_list = [16, 24, 32, 48, 128]
    xr = np.arange(len(px_list))

    tiny_tot = [calc_cm4_64m_spi40_ms(ins, 6.67, 853.3)[2]
                for ins in [590040, 720053, 884320, 1253733, 4374320]]
    nano_ttf_spi_tot = [calc_cm4_64m_spi40_ms(ins, 6.67, 853.3)[2]
                        for ins in [216280, 296987, 375467, 375213, 1219640]]
    nano_ttf_xip_tot = [calc_cm4_64m_spi40_ms(ins, 0.0, 0.0)[2]
                        for ins in [191120, 271840, 350333, 350067, 1194480]]
    nano_otf_spi_tot = [calc_cm4_64m_spi40_ms(ins, 11.67, 1493.3)[2]
                        for ins in [132933, 184533, 242627, 247813, 924627]]

    sp_ttf_spi = [t / n for t, n in zip(tiny_tot, nano_ttf_spi_tot)]
    sp_ttf_xip = [t / n for t, n in zip(tiny_tot, nano_ttf_xip_tot)]
    sp_otf_spi = [t / n for t, n in zip(tiny_tot, nano_otf_spi_tot)]

    style_panel(ax_r, grid_axis="both")
    ax_r.set_xlim(-0.35, 4.40)
    ax_r.set_ylim(0.50, 6.25)
    ax_r.set_xticks(xr)
    ax_r.set_xticklabels([f"{p}px" for p in px_list], fontsize=9.6, fontweight="bold")
    ax_r.set_ylabel("End-to-End Speedup vs. LVGL TinyTTF (× Faster)", fontsize=9.8, fontweight="bold")
    ax_r.set_xlabel("Rendered Glyph Pixel Size (px)", fontsize=9.6, fontweight="bold", labelpad=7)
    ax_r.set_title("Multi-Size Speedup over LVGL TinyTTF (16px – 128px)",
                   fontsize=11.3, fontweight="bold", pad=11, color=TEXT_DARK)

    ax_r.axhline(1.0, color=C_TINY, linestyle="--", lw=2.0, zorder=2,
                 label="LVGL TinyTTF Baseline (1.00× · 14.25 ms @ 24px · 61.3 KB Heap)")
    ax_r.text(2.0, 0.68, "LVGL TinyTTF = 1.00× (11.7 ms @ 16px → 85.6 ms @ 128px, 61.3–74.6 KB Heap)",
              fontsize=7.95, fontweight="bold", color=C_TINY, ha="center")

    ax_r.plot(xr, sp_otf_spi, "-.^", color=C_NANO_OTF, lw=2.5, ms=6.2, zorder=5,
              label=f"GT-NanoType {NANOTYPE_VERSION} (OTF 8KB SPI · 0 Heap): 3.45×–4.78×")
    ax_r.plot(xr, sp_ttf_xip, "--D", color=C_NANO_2K, lw=2.4, ms=5.8, zorder=4,
              label=f"GT-NanoType {NANOTYPE_VERSION} (TTF 4KB XIP · 0 Heap): 2.55×–3.67×")
    ax_r.plot(xr, sp_ttf_spi, "-o", color=C_NANO_8K, lw=2.9, ms=6.4, zorder=5,
              label=f"GT-NanoType {NANOTYPE_VERSION} (TTF 8KB SPI · 0 Heap): 2.32×–3.57×")

    for i, val in enumerate(sp_otf_spi):
        dx = -0.16 if i == 2 else 0.0
        ax_r.text(i + dx, val + 0.16, f"{val:.2f}×", fontsize=8.35, fontweight="bold",
                  color=C_NANO_OTF, ha="center")
    for i, val in enumerate(sp_ttf_xip):
        dx = -0.16 if i == 2 else 0.0
        ax_r.text(i + dx, val + 0.14, f"{val:.2f}×", fontsize=8.15, fontweight="bold",
                  color=C_NANO_2K, ha="center")
    for i, val in enumerate(sp_ttf_spi):
        ax_r.text(i, val - 0.27, f"{val:.2f}×", fontsize=8.35, fontweight="bold",
                  color=C_NANO_8K, ha="center")

    ax_r.legend(loc="upper left", fontsize=8.0, frameon=True, facecolor="#FFFFFF", edgecolor=SPINE_COLOR)

    fig.text(
        0.5, 0.044,
        "QEMU Instruction Simulation & Analytical SPI Model Disclosure (实测口径声明): All MCU engines compiled identically with "
        "arm-none-eabi-gcc 16.2.0 (-mcpu=cortex-m4 -mthumb -mfloat-abi=soft -Os -Wl,--gc-sections) and measured on QEMU mps2-an386 (-icount shift=0, Warm-Stream CJK 高/智/通).\n"
        "Projected latency T_total = N_insn×1.25/64MHz + io_calls×2.0µs + io_bytes×8/40MHz; XIP physical board timing also depends on internal/QSPI cache wait states "
        "and does NOT replace physical board DWT / oscilloscope measurements.",
        fontsize=8.05, ha="center", va="center", color="#78350F",
        bbox=dict(boxstyle="round,pad=0.44", facecolor="#FEF3C7", edgecolor="#F59E0B", lw=1.0)
    )

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    out_path = OUT_DIR / "benchmark_speed_cm4.png"
    fig.savefig(out_path, dpi=DPI)
    plt.close(fig)
    return out_path


# =============================================================================
# CHART 2: benchmark_ram_by_size.png
# =============================================================================
def plot_ram_by_size() -> Path:
    sizes = [16, 24, 32, 48, 64, 96, 128]
    x = np.arange(len(sizes))
    x_labels = [f"{s}px" for s in sizes]

    # Decimal KB (1 KB = 1,000 B) matching registry/index.json & bare-metal heap audits
    ft_otf_kb = [b / 1000.0 for b in [878997, 879381, 878387, 898653, 906911, 925553, 945792]]   # ~878-946 KB
    ft_ttf_kb = [b / 1000.0 for b in [190737, 190745, 190753, 211733, 223165, 242083, 263234]]   # ~191-263 KB (212 KB @ 48px)

    # LVGL TinyTTF bare-metal Cortex-M4 dynamic heap: 61.2..63.6 KB common/mean up to 71.2..74.6 KB complex peak
    tiny_heap_min_kb = [61.21, 61.26, 61.38, 61.53, 62.10, 62.85, 63.63]
    tiny_heap_max_kb = [71.22, 71.38, 71.50, 71.53, 72.30, 73.45, 74.59]
    tiny_total_avg_kb = [(2048 + h * 1000.0) / 1000.0 for h in [61.21, 61.26, 61.38, 61.53, 62.10, 62.85, 63.63]]

    # GT-NanoType v1.0.1 constant static work_buf tiers (0 B dynamic heap!) [KiB = 1024 B shown in KB]
    nano_8k = [8.192] * len(sizes)
    nano_4k = [4.096] * len(sizes)
    nano_3k = [3.072] * len(sizes)
    nano_2k = [2.048] * len(sizes)

    fig, (ax_l, ax_r) = plt.subplots(
        1, 2, figsize=(16.8, 8.2), dpi=DPI,
        gridspec_kw={"width_ratios": [1.18, 1.0]}
    )
    fig.subplots_adjust(left=0.060, right=0.982, top=0.835, bottom=0.215, wspace=0.16)

    fig.suptitle(
        "16px – 128px Full-Range Rendering RAM Footprint Comparison (Log Scale)",
        fontsize=16, fontweight="bold", x=0.5, y=0.955, color=TEXT_DARK
    )
    fig.text(
        0.5, 0.910,
        f"FreeType 2 (~212–946 KB Dynamic Heap)  vs.  LVGL TinyTTF (61.3–74.6 KB Dynamic Heap, No .otf)  vs.  GT-NanoType {NANOTYPE_VERSION} (2–8 KB Constant Static RAM, 0 B Heap!)",
        fontsize=9.95, ha="center", color=TEXT_MUTED
    )

    # --- Left Panel: Continuous 16px..128px Workspace / Heap Scaling Curve ---
    style_panel(ax_l, grid_axis="both")
    ax_l.set_yscale("log", base=10)
    ax_l.set_ylim(1.5, 1450.0)
    ax_l.set_xlim(-0.25, 6.45)
    ax_l.set_xticks(x)
    ax_l.set_xticklabels(x_labels, fontsize=9.6, fontweight="bold")
    y_ticks = [2, 3, 4, 8, 16, 32, 64, 128, 256, 512, 1000]
    ax_l.set_yticks(y_ticks)
    ax_l.set_yticklabels(["2 KB", "3 KB", "4 KB", "8 KB", "16 KB", "32 KB", "64 KB", "128 KB", "256 KB", "512 KB", "1 MB"], fontsize=9.0)
    ax_l.yaxis.set_minor_locator(mticker.NullLocator())
    ax_l.set_xlabel("Rendered Glyph Pixel Size (px)", fontsize=10.0, fontweight="bold", labelpad=7)
    ax_l.set_ylabel("Engine Workspace + Dynamic Heap Peak (KB, Log Scale)", fontsize=9.9, fontweight="bold")
    ax_l.set_title("16px – 128px Engine Memory Scaling (0 B Heap Flat Line vs. malloc)",
                   fontsize=11.2, fontweight="bold", pad=11, color=TEXT_DARK)

    ax_l.axhspan(64.0, 1450.0, color="#FEE2E2", alpha=0.25, zorder=0)
    ax_l.axhline(64.0, color="#EF4444", linestyle=":", lw=1.2, alpha=0.85, zorder=1)
    ax_l.text(0.05, 82.0, "64 KB Entry MCU Total SRAM Ceiling", fontsize=8.2, fontweight="bold", color="#B91C1C")

    ax_l.plot(x, ft_otf_kb, "--^", color=C_FT_OTF, lw=2.1, ms=5.6,
              label="FreeType 2.15 (CID-CFF .otf · 878–946 KB Dynamic Heap)")
    ax_l.plot(x, ft_ttf_kb, "--v", color=C_FT_TTF, lw=2.1, ms=5.6,
              label="FreeType 2.15 (TrueType .ttf · 191–263 KB Dynamic Heap; ~212 KB @ 48px)")

    ax_l.fill_between(x, tiny_heap_min_kb, tiny_heap_max_kb, color=C_TINY_FILL, alpha=0.38, zorder=2,
                      label="LVGL TinyTTF Dynamic Heap Band (61.3–74.6 KB malloc Spikes)")
    ax_l.plot(x, tiny_total_avg_kb, "-s", color=C_TINY, lw=2.3, ms=5.5, zorder=3,
              label="LVGL TinyTTF (stb_truetype .ttf · Rejects CFF .otf)")

    ax_l.plot(x, nano_8k, "-o", color=C_NANO_8K, lw=2.9, ms=5.8, zorder=5,
              label=f"GT-NanoType {NANOTYPE_VERSION} (8 KB Golden Default: TTF+OTF SPI · 0 B Heap)")
    ax_l.plot(x, nano_4k, "-^", color=C_NANO_4K, lw=2.2, ms=5.2, zorder=5,
              label=f"GT-NanoType {NANOTYPE_VERSION} (4 KB Dual Min / XIP: TTF+OTF · 0 B Heap)")
    ax_l.plot(x, nano_3k, "-s", color=C_NANO_3K, lw=2.1, ms=4.8, zorder=5,
              label=f"GT-NanoType {NANOTYPE_VERSION} (3 KB Pure-TTF SPI · 0 B Heap)")
    ax_l.plot(x, nano_2k, "-D", color=C_NANO_2K, lw=2.5, ms=5.2, zorder=5,
              label=f"GT-NanoType {NANOTYPE_VERSION} (2 KB Pure-TTF XIP · 0 B Heap)")

    ax_l.text(3.0, 1020.0, "FreeType 2 (.otf): 878 → 946 KB (malloc)", fontsize=8.5, fontweight="bold", color=C_FT_OTF, ha="center")
    ax_l.text(3.0, 282.0, "FreeType 2 (.ttf): 191 → 263 KB (~212 KB @ 48px)", fontsize=8.5, fontweight="bold", color=C_FT_TTF, ha="center")
    ax_l.text(3.05, 43.0, "LVGL TinyTTF: 61.3–74.6 KB Dynamic Heap (No .otf)",
              fontsize=8.3, fontweight="bold", color=C_TINY, ha="center",
              bbox=dict(boxstyle="round,pad=0.22", facecolor="#FEF2F2", edgecolor="#FCA5A5", lw=0.8))

    ax_l.annotate(
        "Constant Static Workspace (0 B Dynamic Heap!)\n"
        "• Flat horizontal straight lines from 16px to 128px+\n"
        "• 8 KB (Default) / 4 KB (Dual) / 3 KB (TTF SPI) / 2 KB (TTF XIP)",
        xy=(4.8, 8.192), xytext=(1.35, 16.5),
        fontsize=8.2, fontweight="bold", color="#0F172A",
        bbox=dict(boxstyle="round,pad=0.34", facecolor="#EFF6FF", edgecolor="#93C5FD", lw=1.0),
        arrowprops=dict(arrowstyle="->", color=C_NANO_8K, lw=1.3, connectionstyle="arc3,rad=-0.15"),
        zorder=6
    )

    # --- Right Panel: Grouped Bar Comparison of Total End-to-End RAM @ 24px / 48px / 128px ---
    # Includes work_buf + bare-metal ARM32 call-stack (~1.1 KB) + dynamic heap + Mode A scanline buffer
    style_panel(ax_r, grid_axis="y")
    ax_r.set_yscale("log", base=10)
    ax_r.set_ylim(1.5, 3200.0)
    ax_r.set_yticks(y_ticks)
    ax_r.set_yticklabels(["2 KB", "3 KB", "4 KB", "8 KB", "16 KB", "32 KB", "64 KB", "128 KB", "256 KB", "512 KB", "1 MB"], fontsize=8.8)
    ax_r.yaxis.set_minor_locator(mticker.NullLocator())

    grp_labels = ["24px (Standard UI)", "48px (Headline)", "128px (Giant Dial)"]
    gx = np.arange(len(grp_labels))
    w = 0.155

    bars_ft_otf = [879.4, 898.7, 945.8]
    bars_ft_ttf = [190.7, 211.7, 263.2]
    bars_tiny = [74.56, 74.70, 77.77]      # 2KB cache + 1.13KB stack + 71.4..74.6KB peak heap
    bars_nano8_a = [9.30, 9.33, 9.41]      # 8192 + 1088 stack + 24..128B line_buf (Mode A stream)
    bars_nano2_a = [3.21, 3.24, 3.32]      # 2048 + 1140 stack + 24..128B line_buf (Mode A stream)

    b1 = ax_r.bar(gx - 2 * w, bars_ft_otf, width=w, color=C_FT_OTF, alpha=0.88, zorder=3)
    b2 = ax_r.bar(gx - 1 * w, bars_ft_ttf, width=w, color=C_FT_TTF, alpha=0.88, zorder=3)
    b3 = ax_r.bar(gx + 0 * w, bars_tiny, width=w, color=C_TINY, alpha=0.90, zorder=3)
    b4 = ax_r.bar(gx + 1 * w, bars_nano8_a, width=w, color=C_NANO_8K, alpha=0.95, zorder=4)
    b5 = ax_r.bar(gx + 2 * w, bars_nano2_a, width=w, color=C_NANO_2K, alpha=0.95, zorder=4)

    ax_r.set_xticks(gx)
    ax_r.set_xticklabels(grp_labels, fontsize=9.5, fontweight="bold")
    ax_r.set_xlabel("Target Font Size Tier (Mode A Scanline Stream Total RAM)", fontsize=9.6, fontweight="bold", labelpad=7)
    ax_r.set_title("Total RAM incl. ARM32 Stack (24px vs. 48px vs. 128px)",
                   fontsize=11.2, fontweight="bold", pad=11, color=TEXT_DARK)

    ax_r.axhspan(64.0, 3200.0, color="#FEE2E2", alpha=0.22, zorder=0)
    ax_r.axhline(64.0, color="#EF4444", linestyle=":", lw=1.2, alpha=0.85, zorder=1)

    for bars, col, fmt_fn in [
        (b1, C_FT_OTF, lambda v: f"{v:.0f}K"),
        (b2, C_FT_TTF, lambda v: f"{v:.0f}K"),
        (b3, C_TINY, lambda v: f"{v:.1f}K"),
        (b4, C_NANO_8K, lambda v: f"{v:.1f}K"),
        (b5, C_NANO_2K, lambda v: f"{v:.1f}K"),
    ]:
        for rect in bars:
            h_val = rect.get_height()
            ax_r.text(
                rect.get_x() + rect.get_width() / 2.0, h_val * 1.07,
                fmt_fn(h_val), ha="center", va="bottom",
                fontsize=7.35, fontweight="bold", color=col
            )

    ax_r.text(
        0.50, 0.925,
        "Zero Heap Growth Even at 128px! (Mode A Stream: 3.2–9.4 KB Constant)\n"
        "Mode B LVGL 8bpp: Adds Only Caller's Static W×H Glyph Slot (0 B malloc)",
        transform=ax_r.transAxes,
        fontsize=7.65, fontweight="bold", color="#1E3A8A", ha="center", va="center",
        bbox=dict(boxstyle="round,pad=0.30", facecolor="#EFF6FF", edgecolor="#93C5FD", lw=1.0),
        zorder=6
    )

    handles, labels = ax_l.get_legend_handles_labels()
    fig.legend(
        handles, labels,
        loc="lower center", bbox_to_anchor=(0.5, 0.044),
        ncol=3, frameon=True, facecolor="#FFFFFF", edgecolor=SPINE_COLOR,
        fontsize=8.35, columnspacing=1.4, handlelength=2.3
    )
    fig.text(
        0.5, 0.012,
        "Note: Static work_buf tiers are 2,048 B (2 KiB) / 3,072 B (3 KiB) / 4,096 B (4 KiB) / 8,192 B (8 KiB); bare-metal ARM32 call-stack peak is 1,088–1,140 B (0xA5 MSP audit). "
        f"GT-NanoType {NANOTYPE_VERSION} performs 0 dynamic heap allocations across all pixel sizes.",
        fontsize=8.1, ha="center", color=TEXT_MUTED
    )

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    out_path = OUT_DIR / "benchmark_ram_by_size.png"
    fig.savefig(out_path, dpi=DPI)
    plt.close(fig)
    return out_path


# =============================================================================
# CHART 3: benchmark_rom_flash_matrix.png
# =============================================================================
def plot_rom_flash_matrix() -> Path:
    fig, (ax_rom, ax_bom) = plt.subplots(
        1, 2, figsize=(17.2, 8.2), dpi=DPI,
        gridspec_kw={"width_ratios": [1.05, 1.15]}
    )
    fig.subplots_adjust(left=0.205, right=0.982, top=0.815, bottom=0.165, wspace=0.41)

    fig.suptitle(
        "ARM Cortex-M4 (-Os) Modular Code ROM Tiers  &  gt_font_hal.h Dual-Engine Ecosystem",
        fontsize=15.8, fontweight="bold", x=0.5, y=0.955, color=TEXT_DARK
    )
    fig.text(
        0.5, 0.908,
        f"Left: All 6 GT-NanoType {NANOTYPE_VERSION} Profiles Beat TinyTTF 20.09 KiB (0 B .data/.bss)   |   Right: 0-UI-Rewrite Upgrade from Raw 8–12 MB TTF/OTF to 386 KiB–1.20 MiB GT-AtomType",
        fontsize=9.8, ha="center", color=TEXT_MUTED
    )

    # --- Left Panel: 6 Modular GT-NanoType Profiles vs TinyTTF (20.09 KiB) & FreeType 2 ---
    rom_items = [
        ("GT-NanoType · Pure-TTF XIP\n(DISABLE_CFF + XIP_ONLY)", 12138 / 1024.0, C_NANO_2K, "11.85 KiB (12,138 B) · Min 2KB RAM"),
        ("GT-NanoType · Pure-TTF SPI+XIP\n(-DGT_NANO_DISABLE_CFF)", 13234 / 1024.0, C_NANO_3K, "12.92 KiB (13,234 B) · Min 3KB RAM"),
        ("GT-NanoType · Pure-OTF XIP\n(DISABLE_GLYF + XIP_ONLY)", 15198 / 1024.0, "#6366F1", "14.84 KiB (15,198 B) · CID-CFF XIP"),
        ("GT-NanoType · Pure-OTF SPI+XIP\n(-DGT_NANO_DISABLE_GLYF)", 16128 / 1024.0, C_NANO_OTF, "15.75 KiB (16,128 B) · CID-CFF SPI"),
        ("GT-NanoType · Full Dual XIP\n(-DGT_NANO_XIP_ONLY)", 18598 / 1024.0, C_NANO_4K, "18.16 KiB (18,598 B) · TTF+OTF XIP"),
        ("GT-NanoType · Full Dual SPI+XIP\n(Default · 0 Macros Out-of-Box)", 19812 / 1024.0, C_NANO_8K, "19.35 KiB (19,812 B) · Default 8KB"),
        ("LVGL TinyTTF (stb_truetype)\n(TTF Only · Rejects CFF .otf)", 20577 / 1024.0, C_TINY, "20.09 KiB (+ malloc & 29 soft-fp!)"),
        ("FreeType 2 (Full TTF+CFF)\n(Desktop / MPU Reference)", 180.0, C_FT_TTF, "~180–324 KiB (+ 212–946 KB Heap)"),
    ]

    style_panel(ax_rom, grid_axis="x")
    y_rom = np.arange(len(rom_items))
    ax_rom.invert_yaxis()
    ROM_CAP = 27.5
    ax_rom.set_xlim(0, 52.5)
    ax_rom.set_ylim(7.85, -0.65)
    ax_rom.set_yticks(y_rom)
    ax_rom.set_yticklabels([r[0] for r in rom_items], fontsize=8.35, fontweight="bold")
    ax_rom.set_xlabel("MCU Code Flash: .text + .rodata (KiB, GNU ld .map Engine + LVGL Adapter)",
                      fontsize=9.3, fontweight="bold", labelpad=7)
    ax_rom.set_title("ARM Cortex-M4 (-Os) Modular Code ROM Cropping",
                     fontsize=11.3, fontweight="bold", pad=22, color=TEXT_DARK)

    # Vertical reference line at TinyTTF 20.09 KiB
    tiny_kib = 20577 / 1024.0
    ax_rom.axvline(tiny_kib, color=C_TINY, linestyle=":", lw=1.4, alpha=0.85, zorder=2)
    ax_rom.text(tiny_kib, -0.70, "TinyTTF 20.09 KiB", fontsize=7.8, fontweight="bold",
                color=C_TINY, ha="center", va="bottom")

    for i, (name, kib, col, note) in enumerate(rom_items):
        if kib > ROM_CAP:
            ax_rom.barh(i, ROM_CAP, height=0.58, color=col, alpha=0.82, zorder=3)
            ax_rom.text(ROM_CAP - 0.95, i, "//", fontsize=13, fontweight="bold", color="#FFFFFF",
                        va="center", ha="center", zorder=5)
            ax_rom.text(ROM_CAP + 0.65, i, note, fontsize=8.0, fontweight="bold", color=TEXT_MUTED, va="center")
        else:
            ax_rom.barh(i, kib, height=0.58, color=col, alpha=0.93, zorder=3)
            tc = C_TINY if col == C_TINY else "#1E3A8A"
            ax_rom.text(kib + 0.65, i, note, fontsize=8.0, fontweight="bold", color=tc, va="center")

    # --- Right Panel: Dual-Engine External Flash BOM Architecture (gt_font_hal.h) ---
    lv1_kib = ATOMTYPE_LOCK["lv1_bytes"] / 1024.0
    gb2312_kib = ATOMTYPE_LOCK["gb2312_bytes"] / 1024.0
    gbk_mib = ATOMTYPE_LOCK["gbk_bytes"] / 1048576.0

    lv1_mb_dec = ATOMTYPE_LOCK["lv1_bytes"] / 1e6
    gb2312_mb_dec = ATOMTYPE_LOCK["gb2312_bytes"] / 1e6
    gbk_mb_dec = ATOMTYPE_LOCK["gbk_bytes"] / 1e6

    bom_items = [
        (
            "Track A · GT-NanoType (OSS)\nRaw TrueType .ttf (25,185 chars)",
            11.70, C_NANO_8K,
            "11.70 MB (11.16 MiB) → Direct on 16 MB SPI NOR"
        ),
        (
            "Track A · GT-NanoType (OSS)\nRaw CID-CFF .otf (30,888 chars)",
            8.36, C_NANO_OTF,
            "8.36 MB (7.98 MiB) → Direct on 16 MB NOR (TinyTTF N/A)"
        ),
        (
            "Track A · GT-NanoType (OSS)\nRaw GB2312 .ttf/.otf (6,763 Hanzi)",
            5.00, "#64748B",
            "4.0–6.0 MB Raw → 8–16 MB NOR (or UI Subset <1 MB)"
        ),
        (
            f"Track B · {ATOMTYPE_LOCK['name']}\nGBK-Full F0 .bin (21,875 chars)",
            gbk_mb_dec, C_ATOM,
            f"{gbk_mib:.2f} MiB ({gbk_mb_dec:.2f} MB) • ~9.4× Smaller → Cuts 16MB to 2MB NOR!"
        ),
        (
            f"Track B · {ATOMTYPE_LOCK['name']}\nGB2312-Full F0 .bin (7,540 chars)",
            gb2312_mb_dec, "#10B981",
            f"{gb2312_kib:.0f} KiB ({gb2312_mb_dec:.2f} MB) • ~10× Smaller → Fits 1MB NOR / Internal!"
        ),
        (
            f"Track B · {ATOMTYPE_LOCK['name']}\nGB2312-LV1 F0 .bin (4,532 chars)",
            lv1_mb_dec, C_ATOM_XIP,
            f"{lv1_kib:.0f} KiB ({lv1_mb_dec:.2f} MB) • Fits 512KB–1MB MCU Internal Flash!"
        ),
    ]

    style_panel(ax_bom, grid_axis="x")
    y_bom = np.arange(len(bom_items))
    ax_bom.invert_yaxis()
    ax_bom.set_ylim(7.15, -0.65)
    ax_bom.set_xlim(0, 24.4)
    ax_bom.set_yticks(y_bom)
    ax_bom.set_yticklabels([b[0] for b in bom_items], fontsize=8.35, fontweight="bold")
    ax_bom.set_xlabel("Uncompressed Font Asset Footprint (Decimal MB = 1,000,000 B; Binary KiB/MiB noted)",
                      fontsize=9.3, fontweight="bold", labelpad=7)
    ax_bom.set_title("Dual-Track External Flash BOM Synergy (Unified gt_font_hal.h)",
                     fontsize=11.3, fontweight="bold", pad=22, color=TEXT_DARK)

    thresh_specs = [
        (1.0, "1 MB Internal →", "#059669", "right", -0.15),
        (2.0, "← 2 MB NOR", "#0284C7", "left", 0.15),
        (16.0, "16 MB NOR Chip", "#DC2626", "center", 0.0),
    ]
    for thresh_mb, t_lbl, t_col, ha_align, dx in thresh_specs:
        ax_bom.axvline(thresh_mb, color=t_col, linestyle=":", lw=1.3, alpha=0.85, zorder=2)
        ax_bom.text(thresh_mb + dx, -0.70, t_lbl, fontsize=7.8, fontweight="bold",
                    color=t_col, ha=ha_align, va="bottom")

    for i, (name, mb_val, col, note) in enumerate(bom_items):
        ax_bom.barh(i, mb_val, height=0.52, color=col, alpha=0.92, zorder=3)
        tc = "#065F46" if i >= 3 else "#1E3A8A" if i <= 1 else TEXT_DARK
        ax_bom.text(mb_val + 0.30, i, note, fontsize=7.95, fontweight="bold", color=tc, va="center")

    ax_bom.text(
        0.985, 0.025,
        "0-UI-Rewrite Architecture (gt_font_hal.h / lv_font_t):\n"
        f"• Track A (Apache-2.0 GT-NanoType): Raw 8–12 MB TTF/OTF\n"
        f"• Track B (Commercial {ATOMTYPE_LOCK['name']}): 386 KiB–1.20 MiB (~10× cut)",
        transform=ax_bom.transAxes,
        fontsize=7.75, fontweight="bold", color="#064E3B", ha="right", va="bottom",
        bbox=dict(boxstyle="round,pad=0.36", facecolor="#ECFDF5", edgecolor="#6EE7B7", lw=1.0),
        zorder=5
    )

    fig.text(
        0.5, 0.035,
        f"Notes: (1) All 6 GT-NanoType {NANOTYPE_VERSION} profiles have 0 B .data/.bss, 0 heap symbols, 0 soft-float symbols, and 0 64-bit soft-division calls on Cortex-M4.\n"
        "(2) All font sizes on the right panel are 100% UNCOMPRESSED random-access binaries (F0, zero LZ4/zlib block-decompression RAM overhead).",
        fontsize=8.05, ha="center", va="center", color=TEXT_MUTED
    )

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    out_path = OUT_DIR / "benchmark_rom_flash_matrix.png"
    fig.savefig(out_path, dpi=DPI)
    plt.close(fig)
    return out_path


def main() -> None:
    configure_style()
    p1 = plot_speed_cm4()
    p2 = plot_ram_by_size()
    p3 = plot_rom_flash_matrix()
    for p in (p1, p2, p3):
        print(f"[OK] Generated {p.relative_to(OUT_DIR.parent.parent)} ({p.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
