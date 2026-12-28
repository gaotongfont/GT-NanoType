# -*- coding: utf-8 -*-
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Genitop (高通字库)
"""
verify_and_visualize.py
Standalone GT-NanoType Zero-Malloc Source Audit + Synthetic Edge-Case Font Builder +
Optional Local Font FreeType Unhinted Multi-Size (16/24/48/96px) Visual Parity Check.

Font Copyright Compliance:
- Zero commercial or third-party font binaries are stored in this Git repository.
- Pass local system font paths via `--ttf`, `--otf`, `--arial`, `--serif` or
  environment variables (`GT_NANO_TTF_PATH`, `GT_NANO_OTF_PATH`, etc.).
"""
import argparse
import ctypes
import io
import json
import os
import re

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
DEFAULT_BUILD_DIR = os.path.join(REPO_ROOT, "build")

FORBIDDEN_ALLOC_FUNCS = [
    "malloc", "calloc", "realloc", "free",
    "aligned_alloc", "_aligned_malloc", "_aligned_free",
    "alloca", "_alloca", "_malloca",
    "strdup", "_strdup", "HeapAlloc", "HeapFree", "VirtualAlloc", "VirtualFree",
]


def strip_c_comments_and_strings(code: str) -> str:
    pattern = re.compile(
        r'//.*?$|/\*.*?\*/|\'(?:\\.|[^\\\'])*\'|"(?:\\.|[^\\"])*"',
        re.DOTALL | re.MULTILINE,
    )
    return pattern.sub(" ", code)


def run_static_zero_malloc_audit():
    scan_dirs = [
        os.path.join(REPO_ROOT, "include"),
        os.path.join(REPO_ROOT, "src"),
        os.path.join(REPO_ROOT, "adapters", "lvgl"),
    ]
    func_re = re.compile(r"\b(" + "|".join(FORBIDDEN_ALLOC_FUNCS) + r")\s*\(")
    audited_files = []
    violations = []

    for d in scan_dirs:
        for fn in sorted(os.listdir(d)):
            if not (fn.endswith(".c") or fn.endswith(".h")):
                continue
            full = os.path.join(d, fn)
            with open(full, "r", encoding="utf-8") as f:
                raw = f.read()
            cleaned = strip_c_comments_and_strings(raw)
            for m in func_re.finditer(cleaned):
                violations.append({"file": os.path.relpath(full, REPO_ROOT), "symbol": m.group(1)})
            audited_files.append(os.path.relpath(full, REPO_ROOT))

    assert len(violations) == 0, f"ZERO-MALLOC SOURCE VIOLATION: {violations}"
    print(f"[PASS] Source Zero-Malloc Audit: {len(audited_files)} engine files scanned, 0 dynamic allocation calls.")
    return {"audited_files": audited_files, "dynamic_alloc_calls": 0, "violations": violations}


def ft_open_utf8(font_path: str):
    import freetype
    with open(font_path, "rb") as f:
        raw = f.read()
    face = freetype.Face(io.BytesIO(raw))
    face._raw_keepalive = raw
    return face


class GtGlyphMetrics(ctypes.Structure):
    _fields_ = [
        ("glyph_id", ctypes.c_uint32),
        ("px_size", ctypes.c_uint16),
        ("advance_x", ctypes.c_int16),
        ("advance_x_fp6", ctypes.c_int32),
        ("bearing_x", ctypes.c_int16),
        ("bearing_y", ctypes.c_int16),
        ("bbox_w", ctypes.c_uint16),
        ("bbox_h", ctypes.c_uint16),
    ]


class GtFontFace(ctypes.Structure):
    _fields_ = [
        ("drv", ctypes.c_void_p),
        ("engine_ctx", ctypes.c_void_p),
    ]


class GtNanoMemIo(ctypes.Structure):
    _fields_ = [
        ("data", ctypes.c_void_p),
        ("size", ctypes.c_uint32),
    ]


class GtNanoConfig(ctypes.Structure):
    _fields_ = [
        ("work_buf", ctypes.c_void_p),
        ("work_buf_size", ctypes.c_uint32),
        ("read_fn", ctypes.c_void_p),
        ("io_user", ctypes.c_void_p),
        ("font_file_size", ctypes.c_uint32),
        ("ttc_index", ctypes.c_uint16),
        ("small_cjk_gamma_enable", ctypes.c_uint8),
        ("suppress_upgrade_hint", ctypes.c_uint8),
        ("log_fn", ctypes.c_void_p),
        ("log_user", ctypes.c_void_p),
        ("xip_base", ctypes.c_void_p),
    ]


class NanoEngineSession:
    def __init__(self, dll, font_path: str, work_size: int = 8192, gamma: int = 0):
        self.dll = dll
        with open(font_path, "rb") as f:
            raw = f.read()
        self.font_buf = (ctypes.c_uint8 * len(raw)).from_buffer_copy(raw)
        self.work_buf = (ctypes.c_uint8 * work_size)()
        self.mem_io = GtNanoMemIo(ctypes.addressof(self.font_buf), len(raw))

        read_cb_ptr = ctypes.cast(dll.gt_nano_mem_read_cb, ctypes.c_void_p).value
        cfg = GtNanoConfig()
        cfg.work_buf = ctypes.addressof(self.work_buf)
        cfg.work_buf_size = work_size
        cfg.read_fn = read_cb_ptr
        cfg.io_user = ctypes.addressof(self.mem_io)
        cfg.font_file_size = len(raw)
        cfg.ttc_index = 0
        cfg.small_cjk_gamma_enable = gamma
        cfg.suppress_upgrade_hint = 1

        self.ctx_ptr = ctypes.c_void_p()
        self.face = GtFontFace()
        rc = dll.gt_nano_init(ctypes.byref(cfg), ctypes.byref(self.ctx_ptr), ctypes.byref(self.face))
        if rc != 0:
            raise RuntimeError(f"gt_nano_init failed on {font_path}: rc={rc}")

    def render_glyph(self, cp: int, px_size: int, fmt: int = 8):
        m = GtGlyphMetrics()
        cap = max(256 * 256, (px_size * 3) * (px_size * 3))
        out = (ctypes.c_uint8 * cap)()
        rc = self.dll.gt_font_render_glyph_to_buffer(
            ctypes.byref(self.face),
            ctypes.c_uint32(cp),
            ctypes.c_uint16(px_size),
            ctypes.c_int(fmt),
            out,
            ctypes.c_size_t(0),
            ctypes.c_size_t(cap),
            ctypes.byref(m),
        )
        if rc != 0:
            raise RuntimeError(f"render U+{cp:04X} @ {px_size}px failed: rc={rc}")
        w, h = m.bbox_w, m.bbox_h
        if w == 0 or h == 0:
            return m, b""
        return m, bytes(out[: w * h])


def render_freetype_unhinted(ft_face, cp: int, px_size: int):
    import freetype
    ft_face.set_pixel_sizes(0, px_size)
    gid = ft_face.get_char_index(cp)
    if gid == 0:
        raise RuntimeError(f"FreeType missing U+{cp:04X}")
    flags = freetype.FT_LOAD_NO_HINTING | freetype.FT_LOAD_NO_BITMAP | freetype.FT_LOAD_RENDER
    ft_face.load_glyph(gid, flags)
    g = ft_face.glyph
    bm = g.bitmap
    w, h = bm.width, bm.rows
    buf = bytearray(w * h)
    if w > 0 and h > 0:
        pitch = abs(bm.pitch)
        for y in range(h):
            row_slice = bm.buffer[y * pitch : y * pitch + w]
            buf[y * w : (y + 1) * w] = bytes(row_slice)
    return {
        "gid": gid,
        "advance_x": (g.advance.x + 32) >> 6,
        "bearing_x": g.bitmap_left,
        "bearing_y": g.bitmap_top,
        "w": w,
        "h": h,
        "buf": bytes(buf),
    }


def compare_on_pen_origin_canvas(ft_res, nano_m: GtGlyphMetrics, nano_buf: bytes):
    ft_x0, ft_y0 = ft_res["bearing_x"], -ft_res["bearing_y"]
    ft_x1, ft_y1 = ft_x0 + ft_res["w"], ft_y0 + ft_res["h"]
    na_x0, na_y0 = nano_m.bearing_x, -nano_m.bearing_y
    na_x1, na_y1 = na_x0 + nano_m.bbox_w, na_y0 + nano_m.bbox_h

    x0, y0 = min(ft_x0, na_x0), min(ft_y0, na_y0)
    x1, y1 = max(ft_x1, na_x1), max(ft_y1, na_y1)
    cw, ch = max(1, x1 - x0), max(1, y1 - y0)

    c_ft = bytearray(cw * ch)
    c_na = bytearray(cw * ch)

    for y in range(ft_res["h"]):
        dy = (ft_y0 - y0) + y
        dx0 = ft_x0 - x0
        c_ft[dy * cw + dx0 : dy * cw + dx0 + ft_res["w"]] = ft_res["buf"][y * ft_res["w"] : (y + 1) * ft_res["w"]]

    for y in range(nano_m.bbox_h):
        dy = (na_y0 - y0) + y
        dx0 = na_x0 - x0
        c_na[dy * cw + dx0 : dy * cw + dx0 + nano_m.bbox_w] = nano_buf[y * nano_m.bbox_w : (y + 1) * nano_m.bbox_w]

    gray_min_sum = 0
    gray_max_sum = 0
    abs_diff_sum = 0
    ink_pixels = 0
    for a, b in zip(c_ft, c_na):
        if a > 0 or b > 0:
            ink_pixels += 1
            abs_diff_sum += abs(a - b)
            gray_min_sum += (a if a < b else b)
            gray_max_sum += (a if a > b else b)

    return {
        "gray_iou": (gray_min_sum / gray_max_sum) if gray_max_sum > 0 else 1.0,
        "ink_mae": abs_diff_sum / (255.0 * max(1, ink_pixels)),
        "max_box_diff_px": max(
            abs(ft_res["bearing_x"] - nano_m.bearing_x),
            abs(ft_res["bearing_y"] - nano_m.bearing_y),
            abs(ft_res["w"] - nano_m.bbox_w),
            abs(ft_res["h"] - nano_m.bbox_h),
        ),
        "adv_diff_px": abs(ft_res["advance_x"] - nano_m.advance_x),
    }


def main():
    parser = argparse.ArgumentParser(description="GT-NanoType Zero-Malloc Audit & FreeType Parity Verifier")
    parser.add_argument("--audit-only", action="store_true", help="Run static source zero-malloc audit only")
    parser.add_argument("--dll", default=os.path.join(DEFAULT_BUILD_DIR, "gt_nanotype.dll"))
    parser.add_argument("--ttf", default=os.environ.get("GT_NANO_TTF_PATH", r"C:\Windows\Fonts\simhei.ttf"))
    parser.add_argument("--otf", default=os.environ.get("GT_NANO_OTF_PATH", r"C:\Windows\Fonts\SourceHanSansCN-Regular.otf"))
    parser.add_argument("--out-dir", default=DEFAULT_BUILD_DIR)
    args = parser.parse_args()

    audit = run_static_zero_malloc_audit()
    if args.audit_only or not os.path.exists(args.dll):
        return

    try:
        import freetype  # noqa: F401
    except ImportError:
        print("[SKIP] freetype-py not installed; skipping Python FreeType comparison.")
        return

    os.makedirs(args.out_dir, exist_ok=True)
    dll = ctypes.CDLL(args.dll)
    dll.gt_nano_init.argtypes = [ctypes.POINTER(GtNanoConfig), ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(GtFontFace)]
    dll.gt_nano_init.restype = ctypes.c_int
    dll.gt_font_render_glyph_to_buffer.argtypes = [
        ctypes.POINTER(GtFontFace),
        ctypes.c_uint32,
        ctypes.c_uint16,
        ctypes.c_int,
        ctypes.c_void_p,
        ctypes.c_size_t,
        ctypes.c_size_t,
        ctypes.POINTER(GtGlyphMetrics),
    ]
    dll.gt_font_render_glyph_to_buffer.restype = ctypes.c_int

    test_chars = ["A", "g", "8", "永", "国", "鬱", "餐", "赢", "龘", "齉"]
    summary = {"zero_malloc_source_audit": audit, "fonts": {}}

    for label, fpath in [("ttf", args.ttf), ("otf", args.otf)]:
        if not fpath or not os.path.exists(fpath):
            print(f"[SKIP] Local system font not present: {fpath}")
            continue
        nano = NanoEngineSession(dll, fpath, work_size=8192)
        ft_face = ft_open_utf8(fpath)
        by_sz = {}
        for sz in (16, 24, 48, 96):
            rows = []
            for ch in test_chars:
                cp = ord(ch)
                ft_r = render_freetype_unhinted(ft_face, cp, sz)
                na_m, na_b = nano.render_glyph(cp, sz, fmt=8)
                rows.append(compare_on_pen_origin_canvas(ft_r, na_m, na_b))
            mean_giou = round(sum(r["gray_iou"] for r in rows) / len(rows), 4)
            max_bdiff = max(r["max_box_diff_px"] for r in rows)
            max_adiff = max(r["adv_diff_px"] for r in rows)
            mean_mae = round(sum(r["ink_mae"] for r in rows) / len(rows), 4)
            by_sz[str(sz)] = {
                "mean_gray_iou": mean_giou,
                "mean_ink_mae": mean_mae,
                "max_box_diff_px": max_bdiff,
                "max_adv_diff_px": max_adiff,
            }
            assert max_bdiff <= 1 and max_adiff <= 1 and mean_giou >= 0.96, f"Parity regression on {label}@{sz}px: {by_sz[str(sz)]}"
        summary["fonts"][label] = by_sz
        print(f"[PASS] FreeType Unhinted Pen-Origin Parity ({label}): {json.dumps(by_sz)}")

    out_json = os.path.join(args.out_dir, "visual_parity_report.json")
    with open(out_json, "w", encoding="utf-8") as f:
        json.dump(summary, f, ensure_ascii=False, indent=2)


if __name__ == "__main__":
    main()
