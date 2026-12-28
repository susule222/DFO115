#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Lossless, zero-blur, zero-red-X localization for 115US loading/transition screens & map titles.

What this script does (strictly idempotent):
1. sprite_interface2_nowloading.NPK :: nowloading.img & (18)nowloading.img (v2, 11 frames)
   - Preserves US_CUR[0] (1600x900 狂怒之拳), US_CUR[3] (加载中), US_CUR[7] (载入中),
     US_CUR[8] (1600x900 帝国狂澜), and untouched ORIG[4,5,6].
   - Localizes [2] (774x240 in 800x600 transparent emblem: 第10季 第3幕 狂怒之拳) using 4x
     supersampled Source Han Serif SC Heavy + Noto Sans SC Bold + clean dark vignette & fire glow.
   - Localizes [10] (774x240 in 800x600 transparent emblem: 第10季 第3幕 帝国狂澜) using 4x
     supersampled Source Han Serif SC Heavy + Noto Sans SC Bold + clean water-wave arc from ORIG[10].
   - Localizes [1] (800x600) & [9] (800x600) from center-cropped 1200x900 of US_CUR[0]/[8] (LANCZOS).
   - Re-encodes ALL 11 frames uniformly with native Oodle Leviathan (8c 0c, compressor=13, level=4)
     with strict round-trip byte verification, eliminating the mixed OODLE+ZLIB anomaly!
2. Untransplanted 115CN loading/title NPKs (strict 1:1 no-scaling lossless ARGB8888+zlib):
   - sprite_map_title.NPK (176 same-frame-count diffs; skips 4 diff-count entries)
   - sprite_map_title_towerofdespair.NPK (43 floor title diffs)
   - sprite_contents_2022_elvenmere_title.NPK
   - sprite_map_fiendwar_kr_dungeon_loading.NPK
   - sprite_map_gcontents_180619_fiendwar_dungeon_loading.NPK
   - sprite_map_event_chn_3kingdoms_loading.NPK (3kingdoms_title.img only; skips 6f vs 5f loading)
   - sprite_map_event_chn_zombie_dungeon_loading.NPK
   - sprite_map_event_chn_proga_title.NPK
   - sprite_map_event_chn_zombie_dungeon_title.NPK
   (Explicitly skips sprite_live_event_kor_2025_1127_oracleresearchdgn_loading.NPK due to 2x res mismatch.)
3. US-only & Korean-residue loading banners (exact 1:1 size, crisp Chinese over original dark bar):
   - sprite_interface2_loading_dungeon.NPK :: loading_dungeon_univ.img (9 frames, 491x30 in 491x44)
   - sprite_interface2_loading_dungeon.NPK :: loadingjumpingserver.img (23 frames, 508x164)
   - sprite_interface2_dungeonloading.NPK :: dungeonloading.img [6, 7] (491x30)
   - sprite_interface2_nowloading_intro.NPK :: intro.img [12] (639x40 in 648x40)
"""
from __future__ import annotations

import json
from pathlib import Path
import shutil
import struct
import sys
import zlib
from typing import Dict, List, Optional, Tuple

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import localize115_img_codec as codec
import patch_iconmark_badges as pim

US_DIR = Path(r"D:\DNF\client\115US\DFO115US\ImagePacks2")
ORIG_DIR = Path(r"D:\DNF\client\115US\DFO261006.zip\ImagePacks2")
CN_DIR = Path(r"D:\DNF\client\115CN\地下城与勇士：创新世纪\ImagePacks2")
BAK_DIR = Path(r"d:\DNF project\service\115US服务端\runtime\ui-loc-backup-20261223\ImagePacks2")
REPORT_PATH = Path(r"d:\DNF project\service\115US服务端\evidence\115us-ui-loc\stage_loading_screens.json")
AUDIT_DIR = Path(r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\scratch\loading_audit")
OODLE_DLL = Path(r"D:\DNF\client\115US\DFO115US\oo2core_9_win64.dll")
USER_WESTCOAST_SHOT = Path(
    r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\.user_uploaded\media_1798433103165_a1e4f83f.jpg"
)

FONT_SERIF_HEAVY = Path(r"C:\Windows\Fonts\Source Han Serif SC Heavy (TrueType).ttf")
FONT_SANS_BOLD = Path(r"C:\Windows\Fonts\Noto Sans SC Bold (TrueType).otf")
FONT_MSYH_BOLD = Path(r"C:\Windows\Fonts\msyhbd.ttc")

BAK_DIR.mkdir(parents=True, exist_ok=True)
REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
AUDIT_DIR.mkdir(parents=True, exist_ok=True)


def backup_once(npk_name: str, use_current: bool = False) -> None:
    """Back up an NPK if no backup exists yet. Never overwrites existing backups."""
    dst = BAK_DIR / npk_name
    if dst.exists():
        return
    src = (US_DIR / npk_name) if use_current else (ORIG_DIR / npk_name)
    if not src.exists():
        src = US_DIR / npk_name
    shutil.copy2(src, dst)


def decode_v2_entry_canvas(e: dict, oodle: pim.OodleCodec) -> Image.Image:
    im = pim.decode_entry_rgba(e, oodle)
    if im is None:
        return Image.new("RGBA", (e["mw"], e["mh"]), (0, 0, 0, 0))
    cv = Image.new("RGBA", (e["mw"], e["mh"]), (0, 0, 0, 0))
    cv.paste(im, (e["x"], e["y"]))
    return cv


def pack_v2_oodle_img(res: int, entries: List[dict]) -> bytes:
    """Pack IMG v2 table + blobs identically to original format."""
    tbl = bytearray()
    blobs = bytearray()
    for e in entries:
        if e["kind"] == 17:
            tbl += struct.pack("<II", 17, e["link"])
        else:
            blob = e["blob"]
            tbl += struct.pack(
                "<IIIIIIIII",
                e["kind"], e["comp"],
                e["w"], e["h"], len(blob),
                e["x"], e["y"], e["mw"], e["mh"],
            )
            blobs += blob
    hdr = codec.IMG_MAGIC + struct.pack("<IIII", len(tbl), res, 2, len(entries))
    return bytes(hdr + tbl + blobs)


def rgba_to_bgra_crop(canvas: Image.Image, x: int, y: int, w: int, h: int) -> bytes:
    crop = canvas.convert("RGBA").crop((x, y, x + w, y + h))
    return crop.tobytes("raw", "BGRA")


def make_vertical_gradient(w: int, h: int, stops: List[Tuple[float, Tuple[int, int, int]]]) -> Image.Image:
    ys = np.linspace(0.0, 1.0, h, dtype=np.float32)
    arr = np.zeros((h, w, 3), dtype=np.uint8)
    for c in range(3):
        xp = [s[0] for s in stops]
        fp = [float(s[1][c]) for s in stops]
        col = np.interp(ys, xp, fp).clip(0, 255).astype(np.uint8)
        arr[:, :, c] = col[:, None]
    return Image.fromarray(arr, mode="RGB")


def render_styled_text(
    canvas_size: Tuple[int, int],
    text: str,
    font_path: Path,
    font_size: int,
    center_xy: Tuple[float, float],
    fill_stops: List[Tuple[float, Tuple[int, int, int]]],
    stroke_color: Tuple[int, int, int, int],
    stroke_px: int,
    glow_color: Optional[Tuple[int, int, int, int]] = None,
    glow_radius: float = 0.0,
    shear: float = 0.0,
    char_spacing: int = 0,
    shadow_offset: Tuple[int, int] = (0, 2),
    shadow_alpha: int = 180,
) -> Image.Image:
    """Render ultra-sharp 4x supersampled gradient + stroked + glowing text layer."""
    ss = 4
    sw, sh = canvas_size[0] * ss, canvas_size[1] * ss
    font = ImageFont.truetype(str(font_path), font_size * ss)

    # Measure total width with optional tracking
    tmp = Image.new("L", (16, 16), 0)
    td = ImageDraw.Draw(tmp)
    advs = []
    for ch in text:
        bb = td.textbbox((0, 0), ch, font=font)
        advs.append(td.textlength(ch, font=font))
    total_w = sum(advs) + char_spacing * ss * max(0, len(text) - 1)
    asc, desc = font.getmetrics()
    text_h = asc + desc

    # Work on a local padded buffer so shear stays crisp and centered
    pad = max(stroke_px * ss * 3, int(glow_radius * ss * 3), 64)
    lw = int(total_w + pad * 2 + abs(shear) * text_h + 16)
    lh = int(text_h + pad * 2 + 16)
    x_start = (lw - total_w) / 2.0
    y_start = (lh - text_h) / 2.0

    fill_mask = Image.new("L", (lw, lh), 0)
    stroke_mask = Image.new("L", (lw, lh), 0)
    df = ImageDraw.Draw(fill_mask)
    ds = ImageDraw.Draw(stroke_mask)

    cx_cur = x_start
    for ch, adv in zip(text, advs):
        df.text((cx_cur, y_start), ch, font=font, fill=255)
        ds.text((cx_cur, y_start), ch, font=font, fill=255, stroke_width=stroke_px * ss, stroke_fill=255)
        cx_cur += adv + char_spacing * ss

    # Compute ink bbox for tight gradient mapping
    bb = fill_mask.getbbox()
    if bb is None:
        return Image.new("RGBA", canvas_size, (0, 0, 0, 0))

    # Build RGB gradient clipped strictly to ink bbox
    grad = make_vertical_gradient(lw, max(1, bb[3] - bb[1]), fill_stops)
    grad_full = Image.new("RGB", (lw, lh), fill_stops[0][1])
    grad_full.paste(grad, (0, bb[1]))

    # Compose local RGBA: drop shadow -> outer glow -> crisp stroke -> gradient fill
    local = Image.new("RGBA", (lw, lh), (0, 0, 0, 0))
    if shadow_alpha > 0:
        sh_mask = stroke_mask.filter(ImageFilter.GaussianBlur(radius=1.8 * ss))
        sh_layer = Image.new("RGBA", (lw, lh), (10, 4, 2, shadow_alpha))
        sh_layer.putalpha(sh_mask.point(lambda a: int(a * shadow_alpha / 255)))
        local.alpha_composite(sh_layer, (shadow_offset[0] * ss, shadow_offset[1] * ss))

    if glow_color is not None and glow_radius > 0:
        gm = stroke_mask.filter(ImageFilter.GaussianBlur(radius=glow_radius * ss))
        gl = Image.new("RGBA", (lw, lh), (glow_color[0], glow_color[1], glow_color[2], 0))
        gl.putalpha(gm.point(lambda a: int(a * glow_color[3] / 255)))
        local.alpha_composite(gl)

    st_layer = Image.new("RGBA", (lw, lh), (stroke_color[0], stroke_color[1], stroke_color[2], 0))
    st_layer.putalpha(stroke_mask.point(lambda a: int(a * stroke_color[3] / 255)))
    local.alpha_composite(st_layer)

    fg_layer = grad_full.convert("RGBA")
    fg_layer.putalpha(fill_mask)
    local.alpha_composite(fg_layer)

    # Apply subtle forward italic shear around center if requested
    if abs(shear) > 1e-4:
        cy_l = lh / 2.0
        # PIL AFFINE maps output (x, y) -> input (a*x + b*y + c)
        local = local.transform(
            (lw, lh),
            Image.Transform.AFFINE,
            (1.0, shear, -shear * cy_l, 0.0, 1.0, 0.0),
            resample=Image.Resampling.BICUBIC,
        )

    # Paste centered onto ss canvas, then downsample cleanly to 1x
    full = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
    px = int(round(center_xy[0] * ss - lw / 2.0))
    py = int(round(center_xy[1] * ss - lh / 2.0))
    full.alpha_composite(local, (px, py))
    return full.resize(canvas_size, Image.Resampling.LANCZOS)


def build_clean_vignette(orig_cv: Image.Image) -> Image.Image:
    """Reconstruct smooth bottom dark elliptical vignette matching ORIG[2]/CN[2] with zero text."""
    w, h = orig_cv.size  # 800x600
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    # Match bbox (44, 421)..(759, 599), center x=401, bottom y=599
    dx = (xx - 401.0) / 362.0
    dy = (yy - 599.0) / 182.0
    r = np.sqrt(dx * dx + dy * dy)
    # Smooth falloff matching DFO's dark loading-logo backdrop
    alpha = np.clip((1.0 - r) / 0.72, 0.0, 1.0) ** 1.45
    alpha = np.where(yy < 415, 0.0, alpha)
    alpha_u8 = np.clip(alpha * 226.0, 0, 255).astype(np.uint8)
    arr = np.zeros((h, w, 4), dtype=np.uint8)
    arr[:, :, 0] = 10
    arr[:, :, 1] = 8
    arr[:, :, 2] = 12
    arr[:, :, 3] = alpha_u8
    return Image.fromarray(arr, mode="RGBA")


def build_fists_of_fury_logo(orig_f02: Image.Image) -> Image.Image:
    """Create crisp 800x600 transparent overlay for frame [2]: 第10季 第3幕 / 狂怒之拳."""
    w, h = orig_f02.size
    cv = build_clean_vignette(orig_f02)

    # Fiery crimson-orange radial glow behind title (matching ORIG[2] & US_CUR[0])
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    dx = (xx - 402.0) / 155.0
    dy = (yy - 532.0) / 56.0
    r = np.sqrt(dx * dx + dy * dy)
    glow_a = np.clip(1.0 - r, 0.0, 1.0) ** 1.9
    g_arr = np.zeros((h, w, 4), dtype=np.uint8)
    g_arr[:, :, 0] = np.clip(220 + 35 * glow_a, 0, 255).astype(np.uint8)
    g_arr[:, :, 1] = np.clip(45 + 75 * (glow_a ** 1.4), 0, 255).astype(np.uint8)
    g_arr[:, :, 2] = np.clip(12 + 20 * (glow_a ** 2.0), 0, 255).astype(np.uint8)
    g_arr[:, :, 3] = np.clip(glow_a * 165.0, 0, 255).astype(np.uint8)
    cv.alpha_composite(Image.fromarray(g_arr, mode="RGBA"))

    # Add subtle golden fire sparks outside the old English text bbox
    rng = np.random.default_rng(20261228)
    sp = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    sd = ImageDraw.Draw(sp)
    for _ in range(42):
        sx = float(rng.normal(402.0, 82.0))
        sy = float(rng.normal(530.0, 34.0))
        if not (240 <= sx <= 565 and 462 <= sy <= 592):
            continue
        sr = float(rng.uniform(0.8, 2.2))
        col = (255, int(rng.integers(140, 235)), int(rng.integers(40, 110)), int(rng.integers(140, 240)))
        sd.ellipse((sx - sr, sy - sr, sx + sr, sy + sr), fill=col)
    sp = sp.filter(ImageFilter.GaussianBlur(radius=0.5))
    cv.alpha_composite(sp)

    # Top subtitle: 第10季 第3幕 (orange-gold gradient, dark brown stroke)
    sub = render_styled_text(
        (w, h),
        "第10季 第3幕",
        FONT_SANS_BOLD,
        16,
        (402, 474),
        fill_stops=[(0.0, (255, 224, 140)), (0.55, (255, 134, 42)), (1.0, (218, 66, 20))],
        stroke_color=(42, 12, 4, 255),
        stroke_px=2,
        glow_color=(255, 92, 24, 150),
        glow_radius=2.5,
        char_spacing=1,
        shadow_offset=(0, 2),
        shadow_alpha=180,
    )
    cv.alpha_composite(sub)

    # Main title: 狂怒之拳 (slight italic action slant, fiery gold-crimson gradient)
    main = render_styled_text(
        (w, h),
        "狂怒之拳",
        FONT_SERIF_HEAVY,
        58,
        (404, 531),
        fill_stops=[
            (0.0, (255, 244, 178)),
            (0.32, (255, 194, 72)),
            (0.68, (242, 102, 26)),
            (1.0, (198, 42, 18)),
        ],
        stroke_color=(48, 12, 6, 255),
        stroke_px=3,
        glow_color=(255, 68, 16, 170),
        glow_radius=4.0,
        shear=0.14,
        char_spacing=3,
        shadow_offset=(0, 3),
        shadow_alpha=210,
    )
    cv.alpha_composite(main)

    # Subtle bottom-right/left ember highlights overlaid softly across lower strokes
    ember = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ed = ImageDraw.Draw(ember)
    for _ in range(14):
        sx = float(rng.normal(402.0, 68.0))
        sy = float(rng.normal(548.0, 16.0))
        sr = float(rng.uniform(0.7, 1.8))
        ed.ellipse((sx - sr, sy - sr, sx + sr, sy + sr), fill=(255, 232, 150, 210))
    cv.alpha_composite(ember.filter(ImageFilter.GaussianBlur(radius=0.35)))
    return cv


def build_imperial_wave_logo(orig_f10: Image.Image) -> Image.Image:
    """Create crisp 800x600 transparent overlay for frame [10]: 第10季 第3幕 / 帝国狂澜."""
    w, h = orig_f10.size
    cv = build_clean_vignette(orig_f10)

    # Preserve clean cyan-blue wave arc on the LEFT & BOTTOM of ORIG[10], erasing central English text!
    oarr = np.array(orig_f10, dtype=np.uint8).copy()
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    # Central text removal mask (soft ellipse covering "Season 10 Act 3. / Imperial Wave" letter area)
    # Keep the sweeping left water splash (x < 306) and far-bottom wave curve (y > 550)
    dx_t = (xx - 404.0) / 106.0
    dy_t = (yy - 512.0) / 42.0
    r_t = np.sqrt(dx_t * dx_t + dy_t * dy_t)
    # Remove pinkish "Season 10 Act 3." tightly around (390..440, 456..482)
    dx_s = (xx - 402.0) / 86.0
    dy_s = (yy - 469.0) / 16.0
    r_s = np.sqrt(dx_s * dx_s + dy_s * dy_s)
    keep = np.clip((r_t - 0.85) / 0.35, 0.0, 1.0) * np.clip((r_s - 0.85) / 0.35, 0.0, 1.0)
    # Also suppress vignette double-darkening from ORIG[10]: only keep colorful wave/spark pixels
    rgb = oarr[:, :, :3].astype(np.float32)
    chroma = rgb.max(axis=-1) - rgb.min(axis=-1)
    bright = rgb.max(axis=-1)
    wave_mask = np.clip((bright - 45.0) / 60.0, 0.0, 1.0) * np.clip((chroma - 20.0) / 45.0, 0.0, 1.0)
    # Restrict wave keep zone to the left/bottom arc around the logo
    zone = np.clip(1.0 - np.sqrt(((xx - 340.0) / 190.0) ** 2 + ((yy - 525.0) / 95.0) ** 2), 0.0, 1.0)
    oarr[:, :, 3] = np.clip(oarr[:, :, 3].astype(np.float32) * keep * wave_mask * (zone > 0.05), 0, 255).astype(np.uint8)
    cv.alpha_composite(Image.fromarray(oarr, mode="RGBA"))

    # Cyan-blue ambient glow behind title
    dx = (xx - 404.0) / 160.0
    dy = (yy - 524.0) / 54.0
    r = np.sqrt(dx * dx + dy * dy)
    glow_a = np.clip(1.0 - r, 0.0, 1.0) ** 2.0
    g_arr = np.zeros((h, w, 4), dtype=np.uint8)
    g_arr[:, :, 0] = 28
    g_arr[:, :, 1] = np.clip(165 + 75 * glow_a, 0, 255).astype(np.uint8)
    g_arr[:, :, 2] = 245
    g_arr[:, :, 3] = np.clip(glow_a * 145.0, 0, 255).astype(np.uint8)
    cv.alpha_composite(Image.fromarray(g_arr, mode="RGBA"))

    # Top subtitle: 第10季 第3幕 (pink-magenta gradient matching US_CUR[8])
    sub = render_styled_text(
        (w, h),
        "第10季 第3幕",
        FONT_SANS_BOLD,
        16,
        (402, 470),
        fill_stops=[(0.0, (255, 198, 224)), (0.55, (242, 92, 148)), (1.0, (192, 46, 108))],
        stroke_color=(42, 8, 28, 255),
        stroke_px=2,
        glow_color=(240, 72, 138, 135),
        glow_radius=2.2,
        char_spacing=1,
        shadow_offset=(0, 2),
        shadow_alpha=180,
    )
    cv.alpha_composite(sub)

    # Main title: 帝国狂澜 (icy silver-white to ocean-cyan metallic gradient)
    main = render_styled_text(
        (w, h),
        "帝国狂澜",
        FONT_SERIF_HEAVY,
        58,
        (404, 526),
        fill_stops=[
            (0.0, (246, 253, 255)),
            (0.38, (186, 240, 255)),
            (0.72, (74, 196, 238)),
            (1.0, (34, 128, 198)),
        ],
        stroke_color=(8, 32, 62, 255),
        stroke_px=3,
        glow_color=(36, 208, 255, 160),
        glow_radius=4.0,
        shear=0.06,
        char_spacing=4,
        shadow_offset=(0, 3),
        shadow_alpha=210,
    )
    cv.alpha_composite(main)
    return cv


def patch_nowloading_npk(report: dict) -> None:
    npk_name = "sprite_interface2_nowloading.NPK"
    backup_once(npk_name, use_current=False)
    oodle = pim.OodleCodec(OODLE_DLL)

    orig_img_raw = codec.read_npk_entry(ORIG_DIR / npk_name, "sprite/interface2/nowloading/nowloading.img")
    cur_img_raw = codec.read_npk_entry(US_DIR / npk_name, "sprite/interface2/nowloading/nowloading.img")
    res_o, o_entries = pim.parse_v2_raw(orig_img_raw)
    res_c, c_entries = pim.parse_v2_raw(cur_img_raw)
    assert len(o_entries) == 11 and len(c_entries) == 11

    # Decode source frames we need
    us_f00 = decode_v2_entry_canvas(c_entries[0], oodle)
    us_f03 = decode_v2_entry_canvas(c_entries[3], oodle)
    us_f07 = decode_v2_entry_canvas(c_entries[7], oodle)
    us_f08 = decode_v2_entry_canvas(c_entries[8], oodle)
    orig_f01 = decode_v2_entry_canvas(o_entries[1], oodle)
    orig_f02 = decode_v2_entry_canvas(o_entries[2], oodle)
    orig_f09 = decode_v2_entry_canvas(o_entries[9], oodle)
    orig_f10 = decode_v2_entry_canvas(o_entries[10], oodle)

    # Build localized frames
    new_f02 = build_fists_of_fury_logo(orig_f02)
    new_f10 = build_imperial_wave_logo(orig_f10)
    # 800x600 loading screens from crisp 1600x900 Chinese paintings (exact 4:3 center crop -> LANCZOS)
    new_f01 = us_f00.crop((200, 0, 1400, 900)).resize((800, 600), Image.Resampling.LANCZOS)
    new_f09 = us_f08.crop((200, 0, 1400, 900)).resize((800, 600), Image.Resampling.LANCZOS)

    # Build verification previews BEFORE packing
    def save_checker_preview(im_cv: Image.Image, path: Path, crop_box: Tuple[int, int, int, int]) -> None:
        cr = im_cv.crop(crop_box)
        bg = Image.new("RGB", cr.size, (34, 38, 46))
        d = ImageDraw.Draw(bg)
        for y in range(0, cr.height, 16):
            for x in range(0, cr.width, 16):
                if ((x // 16) + (y // 16)) % 2 == 0:
                    d.rectangle((x, y, x + 15, y + 15), fill=(48, 53, 64))
        bg.paste(cr, (0, 0), cr)
        bg.save(path)

    save_checker_preview(new_f02, AUDIT_DIR / "verify_f02_checker.png", (150, 415, 650, 600))
    save_checker_preview(new_f10, AUDIT_DIR / "verify_f10_checker.png", (150, 415, 650, 600))

    # Overlay new_f02 directly onto user's West Coast screenshot (bottom area) for visual review!
    if USER_WESTCOAST_SHOT.exists():
        shot = Image.open(USER_WESTCOAST_SHOT).convert("RGBA")
        sw, sh = shot.size
        # Compare clean sky/water patch: replace only the bottom English logo band with new_f02 scaled to shot width
        # First render the exact West Coast bottom region scaled uniformly so we see proportion & contrast
        scale = sw / 800.0
        target_h = int(round(600 * scale))
        # Align bottom of 800x600 emblem with bottom of screenshot
        logo_crop = new_f02.crop((0, 415, 800, 600))
        logo_scaled = logo_crop.resize((sw, int(round(185 * scale))), Image.Resampling.LANCZOS)
        # Draw on a clean sample background copied from left-bottom water pixels (no old English logo)
        sim = shot.copy()
        w_patch = shot.crop((int(sw * 0.25), sh - int(logo_scaled.height), int(sw * 0.42), sh))
        # Tile clean water/dock patch gently across center-bottom to hide old logo in simulation only
        clean_strip = w_patch.resize((int(sw * 0.24), logo_scaled.height), Image.Resampling.BILINEAR)
        sim.paste(clean_strip, (int(sw * 0.38), sh - logo_scaled.height))
        sim.alpha_composite(logo_scaled, (0, sh - logo_scaled.height))
        # Save side-by-side bottom crop: BEFORE (real user shot) vs AFTER (simulated in-game)
        ch = int(round(200 * scale))
        bx0, bx1 = int(sw * 0.20), int(sw * 0.80)
        pair = Image.new("RGB", ((bx1 - bx0) * 2 + 12, ch + 28), (20, 22, 26))
        pd = ImageDraw.Draw(pair)
        pd.text((6, 5), "BEFORE (User West Coast screenshot)", fill=(255, 160, 140))
        pd.text((bx1 - bx0 + 18, 5), "AFTER (Simulated new_f02 overlay)", fill=(140, 255, 175))
        pair.paste(shot.crop((bx0, sh - ch, bx1, sh)).convert("RGB"), (0, 26))
        pair.paste(sim.crop((bx0, sh - ch, bx1, sh)).convert("RGB"), (bx1 - bx0 + 12, 26))
        pair.save(AUDIT_DIR / "verify_westcoast_sim.png")

    # Side-by-side 1:1 checks for [1] and [9]
    for idx, oim, nim in [(1, orig_f01, new_f01), (9, orig_f09, new_f09)]:
        c = Image.new("RGB", (oim.width * 2 + 10, oim.height + 26), (20, 22, 26))
        cd = ImageDraw.Draw(c)
        cd.text((6, 5), f"ORIG[{idx}] (800x600)", fill=(255, 180, 140))
        cd.text((oim.width + 16, 5), f"AFTER[{idx}] (800x600)", fill=(140, 255, 175))
        c.paste(oim.convert("RGB"), (0, 24))
        c.paste(nim.convert("RGB"), (oim.width + 10, 24))
        c.save(AUDIT_DIR / f"verify_f{idx:02d}_compare.png")

    # Re-encode ALL modified/zlib frames uniformly with Oodle Leviathan (8c 0c)
    replacements_canvas: Dict[int, Image.Image] = {
        0: us_f00,
        1: new_f01,
        2: new_f02,
        3: us_f03,
        7: us_f07,
        8: us_f08,
        9: new_f09,
        10: new_f10,
    }
    out_entries: List[dict] = []
    for i, oe in enumerate(o_entries):
        ne = dict(oe)
        if i in replacements_canvas:
            raw_bgra = rgba_to_bgra_crop(replacements_canvas[i], oe["x"], oe["y"], oe["w"], oe["h"])
            cbytes = oodle.compress_verified(raw_bgra)
            assert cbytes[:2] == b"\x8c\x0c", f"Unexpected Oodle magic {cbytes[:2]!r} on frame {i}"
            ne["kind"] = 16
            ne["comp"] = 6
            ne["blob"] = cbytes
        else:
            # Verify untouched ORIG[4,5,6] are already Oodle 8c 0c
            assert oe["blob"][:2] == b"\x8c\x0c", f"Untouched frame {i} not Oodle!"
        out_entries.append(ne)

    new_img_bytes = pack_v2_oodle_img(res_o, out_entries)
    # Round-trip parse verification!
    _, chk_entries = pim.parse_v2_raw(new_img_bytes)
    assert len(chk_entries) == 11
    for ce in chk_entries:
        assert ce["blob"][:2] == b"\x8c\x0c", f"Post-pack frame {ce['idx']} not Oodle!"

    codec.write_npk_atomic(
        US_DIR / npk_name,
        {
            "sprite/interface2/nowloading/nowloading.img": new_img_bytes,
            "sprite/interface2/nowloading/(18)nowloading.img": new_img_bytes,
        },
        US_DIR / npk_name,
    )
    print(f"[OK] {npk_name}: 2 IMGs patched, all 11 frames uniform Oodle 8c 0c ({len(new_img_bytes):,} bytes)")
    report["nowloading"] = {
        "npk": npk_name,
        "imgs": [
            "sprite/interface2/nowloading/nowloading.img",
            "sprite/interface2/nowloading/(18)nowloading.img",
        ],
        "frames_total": 11,
        "frames_patched": sorted(replacements_canvas.keys()),
        "compression": "Oodle Leviathan (8c 0c) uniform",
        "img_bytes": len(new_img_bytes),
    }


def is_placeholder_frame(f: codec.FrameEntry, cv: Image.Image) -> bool:
    if f.w <= 2 and f.h <= 2:
        return True
    a = np.array(cv.split()[3], dtype=np.uint8)
    return int(a.max()) == 0


def place_cn_1to1(cn_cv: Image.Image, us_size: Tuple[int, int], max_dw: int = 12, max_dh: int = 16) -> Optional[Image.Image]:
    uw, uh = us_size
    cw, ch = cn_cv.size
    if (cw, ch) == (uw, uh):
        return cn_cv
    if abs(cw - uw) > max_dw or abs(ch - uh) > max_dh:
        return None
    bbox = cn_cv.getbbox()
    if bbox is None:
        return None
    crop = cn_cv.crop(bbox)
    bw, bh = crop.size
    if bw > uw or bh > uh:
        return None
    out = Image.new("RGBA", (uw, uh), (0, 0, 0, 0))
    out.paste(crop, ((uw - bw) // 2, (uh - bh) // 2))
    return out


def patch_cn_transplant_npks(report: dict) -> None:
    targets = [
        ("sprite_map_title.NPK", None, 12, 16),
        ("sprite_map_title_towerofdespair.NPK", None, 12, 16),
        ("sprite_contents_2022_elvenmere_title.NPK", None, 12, 16),
        ("sprite_map_fiendwar_kr_dungeon_loading.NPK", None, 12, 16),
        ("sprite_map_gcontents_180619_fiendwar_dungeon_loading.NPK", None, 12, 16),
        ("sprite_map_event_chn_3kingdoms_loading.NPK", {"sprite/map/event/chn_3kingdoms/loading/3kingdoms_title.img"}, 120, 16),
        ("sprite_map_event_chn_zombie_dungeon_loading.NPK", None, 12, 16),
        ("sprite_map_event_chn_proga_title.NPK", None, 12, 16),
        ("sprite_map_event_chn_zombie_dungeon_title.NPK", None, 12, 16),
    ]
    total_npks = 0
    total_imgs = 0
    total_frames = 0
    details = []
    map_title_samples: List[Tuple[str, Image.Image, Image.Image]] = []

    for npk_name, img_whitelist, max_dw, max_dh in targets:
        up = US_DIR / npk_name
        op = ORIG_DIR / npk_name
        cp = CN_DIR / npk_name
        if not up.exists() or not op.exists() or not cp.exists():
            print(f"[SKIP] {npk_name} missing")
            continue
        o_recs = {r.name: r for r in codec.read_npk_records(op)}
        c_recs = {r.name: r for r in codec.read_npk_records(cp)}
        npk_repls: Dict[str, bytes] = {}
        img_infos = []
        skipped_diffcnt = 0
        skipped_v46 = 0
        with op.open("rb") as of, cp.open("rb") as cf:
            for nm in sorted(set(o_recs) & set(c_recs)):
                if img_whitelist is not None and nm not in img_whitelist:
                    continue
                orr, crr = o_recs[nm], c_recs[nm]
                of.seek(orr.offset); o_raw = of.read(orr.size)
                cf.seek(crr.offset); c_raw = cf.read(crr.size)
                if o_raw == c_raw:
                    continue
                if not o_raw.startswith(codec.IMG_MAGIC) or not c_raw.startswith(codec.IMG_MAGIC):
                    continue
                _, _, ov, oc = struct.unpack_from("<iiii", o_raw, 16)
                _, _, cv, cc = struct.unpack_from("<iiii", c_raw, 16)
                if ov not in (2, 5) or cv not in (2, 5):
                    skipped_v46 += 1
                    continue
                if oc != cc:
                    skipped_diffcnt += 1
                    continue
                try:
                    oi = codec.parse_img(o_raw)
                    ci = codec.parse_img(c_raw)
                except Exception as e:
                    print(f"  [ERR] {npk_name} :: {nm}: {e}")
                    continue
                frepls: Dict[int, Image.Image] = {}
                for fi in range(oc):
                    ofr = oi.frames[fi]
                    cfr = ci.frames[fi]
                    if ofr.kind == codec.FMT_LINK or cfr.kind == codec.FMT_LINK:
                        continue
                    ocv = oi.decode_frame_canvas(fi)
                    ccv = ci.decode_frame_canvas(fi)
                    if is_placeholder_frame(cfr, ccv) and not is_placeholder_frame(ofr, ocv):
                        continue
                    placed = place_cn_1to1(ccv, ocv.size, max_dw=max_dw, max_dh=max_dh)
                    if placed is None:
                        continue
                    mad = float(np.mean(np.abs(np.array(ocv, dtype=np.int16) - np.array(placed, dtype=np.int16))))
                    if mad < 1.5:
                        continue
                    frepls[fi] = placed
                    if npk_name == "sprite_map_title.NPK" and fi == 0 and Path(nm).name in {
                        "westcoast.img", "westcoastalliancecamp.img", "alfhlyra.img",
                        "aeterna_banner.img", "1stbackborn.img", "activeskycastle.img",
                        "townstormpass.img", "amonhigh.img",
                    }:
                        map_title_samples.append((Path(nm).name, ocv, placed))
                if frepls:
                    patched = codec.patch_img_frames(o_raw, frepls, verify=True)
                    npk_repls[nm] = patched
                    img_infos.append({"img": nm, "frames": len(frepls)})
                    total_frames += len(frepls)

        if npk_repls:
            backup_once(npk_name, use_current=False)
            codec.write_npk_atomic(op, npk_repls, up)
            total_npks += 1
            total_imgs += len(npk_repls)
            details.append({
                "npk": npk_name,
                "imgs": img_infos,
                "skipped_diffcnt": skipped_diffcnt,
                "skipped_v46": skipped_v46,
            })
            print(f"[OK] {npk_name}: {len(npk_repls)} IMGs, {sum(x['frames'] for x in img_infos)} frames (skip_cnt={skipped_diffcnt}, skip_v46={skipped_v46})")

    # Save visual audit sheet for map_title samples
    if map_title_samples:
        sh = Image.new("RGB", (980, len(map_title_samples) * 80 + 26), (24, 26, 32))
        d = ImageDraw.Draw(sh)
        d.text((8, 5), "sprite_map_title.NPK patched verification: BEFORE (left) vs AFTER (right)", fill=(255, 220, 120))
        for i, (bn, bf, af) in enumerate(map_title_samples):
            y0 = 26 + i * 80
            d.text((8, y0), f"{bn} ({bf.size[0]}x{bf.size[1]})", fill=(200, 220, 240))
            for col, im in enumerate((bf, af)):
                t = im.copy()
                t.thumbnail((470, 58), Image.Resampling.LANCZOS)
                bg = Image.new("RGB", (470, 58), (48, 52, 62))
                bg.paste(t, (0, 0), t)
                sh.paste(bg, (8 + col * 484, y0 + 16))
        sh.save(AUDIT_DIR / "verify_map_title_patched.png")

    report["cn_transplants"] = {
        "npks_patched": total_npks,
        "imgs_patched": total_imgs,
        "frames_patched": total_frames,
        "details": details,
    }


def render_banner_bar(
    base_cv: Image.Image,
    text: str,
    y_crop_start: int,
    bar_h: int,
    text_color: Tuple[int, int, int] = (242, 212, 148),
    badge_text: Optional[str] = None,
    badge_color: Tuple[int, int, int] = (176, 232, 72),
    font_size: int = 13,
) -> Image.Image:
    """Cleanly clear old text inside horizontal loading banner and render crisp Chinese text."""
    arr = np.array(base_cv.convert("RGBA"), dtype=np.uint8).copy()
    h, w, _ = arr.shape
    y0, y1 = y_crop_start + 2, y_crop_start + bar_h - 2
    # Sample clean text-free interior columns near left/right bar margins (RGB AND Alpha!)
    # so ZERO old glyph pixels or alpha silhouettes ever leak in!
    clean_cols_rgba = np.concatenate([
        arr[y0:y1, 24:48, :].astype(np.float32),
        arr[y0:y1, max(48, w - 48):max(49, w - 24), :].astype(np.float32),
    ], axis=1)
    row_bg_rgb = np.median(clean_cols_rgba[:, :, :3], axis=1)  # (y1-y0, 3)
    # Build smooth horizontal alpha envelope from the clean margin alpha + gentle center opacity
    left_a = np.median(arr[y0:y1, :, 3], axis=0).astype(np.float32)  # (w,)
    # Smoothly max out interior alpha (where margins drop off or old text created holes/spikes)
    margin_a = float(np.median(clean_cols_rgba[:, :, 3]))
    xs = np.linspace(0.0, 1.0, w, dtype=np.float32)
    edge_ramp = np.minimum(xs / 0.08, (1.0 - xs) / 0.08).clip(0.0, 1.0)
    row_alpha_peak = max(margin_a, 185.0)
    clean_row_a = np.clip(edge_ramp * row_alpha_peak, 0, 255).astype(np.uint8)
    center_boost = 1.0 + 0.16 * np.exp(-((xs - 0.5) / 0.34) ** 2)
    for ry in range(y0, y1):
        base_rgb = row_bg_rgb[ry - y0]
        arr[ry, :, :3] = np.clip(base_rgb[None, :] * center_boost[:, None], 0, 255).astype(np.uint8)
        arr[ry, :, 3] = clean_row_a
    out = Image.fromarray(arr, mode="RGBA")

    # 2x supersampled crisp Chinese text
    ss = 2
    layer = Image.new("RGBA", (w * ss, h * ss), (0, 0, 0, 0))
    dr = ImageDraw.Draw(layer)
    font = ImageFont.truetype(str(FONT_MSYH_BOLD), font_size * ss)
    cy = (y_crop_start + bar_h / 2.0) * ss

    if badge_text:
        bfont = ImageFont.truetype(str(FONT_MSYH_BOLD), max(10, font_size - 1) * ss)
        bw = dr.textlength(badge_text, font=bfont)
        tw = dr.textlength(text, font=font)
        gap = 8 * ss
        tot = bw + gap + tw
        x0 = (w * ss - tot) / 2.0
        dr.text((x0, cy), badge_text, font=bfont, fill=badge_color + (255,), anchor="lm", stroke_width=2, stroke_fill=(12, 8, 6, 255))
        dr.text((x0 + bw + gap, cy), text, font=font, fill=text_color + (255,), anchor="lm", stroke_width=2, stroke_fill=(12, 8, 6, 255))
    else:
        dr.text((w * ss / 2.0, cy), text, font=font, fill=text_color + (255,), anchor="mm", stroke_width=2, stroke_fill=(12, 8, 6, 255))

    out.alpha_composite(layer.resize((w, h), Image.Resampling.LANCZOS))
    return out


def render_jumping_card(base_cv: Image.Image, top_label: str, bottom_label: str) -> Image.Image:
    """Cleanly clear old NEXT Stage text inside 508x164 dark glow card and draw crisp Chinese."""
    arr = np.array(base_cv.convert("RGBA"), dtype=np.uint8).copy()
    h, w, _ = arr.shape
    # Rebuild smooth dark elliptical glow matching original backdrop (zero old text residue)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    dx = (xx - w / 2.0) / (w * 0.44)
    dy = (yy - h / 2.0) / (h * 0.42)
    r = np.sqrt(dx * dx + dy * dy)
    a = np.clip((1.0 - r) / 0.78, 0.0, 1.0) ** 1.6
    out_arr = np.zeros((h, w, 4), dtype=np.uint8)
    out_arr[:, :, 0] = 16
    out_arr[:, :, 1] = 14
    out_arr[:, :, 2] = 14
    out_arr[:, :, 3] = np.clip(a * 218.0, 0, 255).astype(np.uint8)
    out = Image.fromarray(out_arr, mode="RGBA")

    ss = 2
    layer = Image.new("RGBA", (w * ss, h * ss), (0, 0, 0, 0))
    dr = ImageDraw.Draw(layer)
    f_top = ImageFont.truetype(str(FONT_SANS_BOLD), 20 * ss)
    f_bot = ImageFont.truetype(str(FONT_MSYH_BOLD), 22 * ss)
    dr.text((w * ss / 2.0, 62 * ss), top_label, font=f_top, fill=(255, 196, 48, 255), anchor="mm", stroke_width=3, stroke_fill=(24, 10, 4, 255))
    dr.text((w * ss / 2.0, 98 * ss), bottom_label, font=f_bot, fill=(246, 206, 118, 255), anchor="mm", stroke_width=3, stroke_fill=(24, 10, 4, 255))
    out.alpha_composite(layer.resize((w, h), Image.Resampling.LANCZOS))
    return out


def patch_us_and_kr_banners(report: dict) -> None:
    patched_items = []
    preview_rows: List[Tuple[str, Image.Image, Image.Image]] = []

    # 1. sprite_interface2_loading_dungeon.NPK
    npk_ld = "sprite_interface2_loading_dungeon.NPK"
    backup_once(npk_ld, use_current=False)
    op_ld = ORIG_DIR / npk_ld
    up_ld = US_DIR / npk_ld

    # 1a. loading_dungeon_univ.img (9 frames, 491x30 in 491x44, y=14..44)
    img_univ = "sprite/interface2/loading_dungeon/loading_dungeon_univ.img"
    raw_univ = codec.read_npk_entry(op_ld, img_univ)
    im_univ = codec.parse_img(raw_univ)
    univ_specs = [
        (0, "活动", "鬼剑士(男)组队：地下城通关经验值加成"),
        (1, "活动", "魔法师(女)组队：地下城通关经验值加成"),
        (2, "活动", "神枪手(男)组队：地下城通关经验值加成"),
        (3, "活动", "格斗家(女)组队：地下城通关经验值加成"),
        (4, "活动", "暗夜使者组队：狩猎经验值加成"),
        (5, "活动", "影舞者组队：地下城通关经验值加成"),
        (6, "活动", "外传职业组队：地下城通关经验值加成"),
        (7, "活动", "当前正与新晋公会成员组队中"),
        (8, None, "三次觉醒活动组队 - 地下城通关经验值加成"),
    ]
    repl_univ: Dict[int, Image.Image] = {}
    for fi, badge, txt in univ_specs:
        ocv = im_univ.decode_frame_canvas(fi)
        ncv = render_banner_bar(ocv, txt, y_crop_start=14, bar_h=30, badge_text=badge, font_size=13)
        repl_univ[fi] = ncv
        if fi in (0, 7, 8):
            preview_rows.append((f"loading_dungeon_univ[{fi}]", ocv.crop((0, 14, 491, 44)), ncv.crop((0, 14, 491, 44))))

    # 1b. loadingjumpingserver.img (23 frames, 508x164)
    img_js = "sprite/interface2/loading_dungeon/loadingjumpingserver.img"
    raw_js = codec.read_npk_entry(op_ld, img_js)
    im_js = codec.parse_img(raw_js)
    js_labels = [
        "阶段 0：新手教程",
        "阶段 1：格兰之森",
        "阶段 2：天空之城",
        "阶段 3：天帷巨兽",
        "阶段 4：阿法利亚",
        "阶段 5：诺伊佩拉",
        "阶段 6：万年雪山",
        "阶段 7：诺斯玛尔",
        "阶段 8：亚诺法森林",
        "阶段 9：厄运之城",
        "阶段 10：逆流瀑布",
        "阶段 11：安特贝鲁峡谷",
        "阶段 12：海上列车",
        "阶段 13：时空之门",
        "阶段 14：能源中心",
        "阶段 15：安徒恩",
        "阶段 16：寂静城",
        "阶段 17：魔界中心",
        "阶段 18：卢克实验室",
        "最终阶段：达成满级",
        "跃迁：异次元裂缝",
        "跃迁：安徒恩单人模式",
        "跃迁：深渊派对活动地下城",
    ]
    repl_js: Dict[int, Image.Image] = {}
    for fi, lbl in enumerate(js_labels):
        ocv = im_js.decode_frame_canvas(fi)
        ncv = render_jumping_card(ocv, "下一阶段", lbl)
        repl_js[fi] = ncv
        if fi in (0, 15, 19, 22):
            preview_rows.append((f"loadingjumpingserver[{fi}]", ocv.crop((60, 35, 448, 129)), ncv.crop((60, 35, 448, 129))))

    codec.write_npk_atomic(
        op_ld,
        {
            img_univ: codec.patch_img_frames(raw_univ, repl_univ, verify=True),
            img_js: codec.patch_img_frames(raw_js, repl_js, verify=True),
        },
        up_ld,
    )
    print(f"[OK] {npk_ld}: 2 IMGs, 32 frames localized")
    patched_items.append({"npk": npk_ld, "imgs": [{"img": img_univ, "frames": 9}, {"img": img_js, "frames": 23}]})

    # 2. sprite_interface2_dungeonloading.NPK :: dungeonloading.img [6, 7] (491x30)
    npk_dl = "sprite_interface2_dungeonloading.NPK"
    backup_once(npk_dl, use_current=True)
    img_dl = "sprite/interface2/dungeonloading/dungeonloading.img"
    raw_dl = codec.read_npk_entry(ORIG_DIR / npk_dl, img_dl)
    im_dl = codec.parse_img(raw_dl)
    repl_dl: Dict[int, Image.Image] = {}
    for fi, txt in [
        (6, "正与回归冒险家组队中。  通关经验值+20% / 黄金翻牌免费"),
        (7, "正与回归冒险家组队中。  通关经验值+20% / 黄金翻牌1+1"),
    ]:
        ocv = im_dl.decode_frame_canvas(fi)
        ncv = render_banner_bar(ocv, txt, y_crop_start=0, bar_h=30, font_size=13)
        repl_dl[fi] = ncv
        preview_rows.append((f"dungeonloading[{fi}]", ocv, ncv))
    codec.write_npk_atomic(
        US_DIR / npk_dl,
        {img_dl: codec.patch_img_frames(codec.read_npk_entry(US_DIR / npk_dl, img_dl), repl_dl, verify=True)},
        US_DIR / npk_dl,
    )
    print(f"[OK] {npk_dl}: 1 IMG, 2 frames localized")
    patched_items.append({"npk": npk_dl, "imgs": [{"img": img_dl, "frames": 2}]})

    # 3. sprite_interface2_nowloading_intro.NPK :: intro.img [12] (639x40 in 648x40)
    npk_in = "sprite_interface2_nowloading_intro.NPK"
    backup_once(npk_in, use_current=True)
    img_in = "sprite/interface2/nowloading/intro/intro.img"
    raw_in = codec.read_npk_entry(ORIG_DIR / npk_in, img_in)
    im_in = codec.parse_img(raw_in)
    ocv_12 = im_in.decode_frame_canvas(12)
    ncv_12 = render_banner_bar(
        ocv_12,
        "付费概率型道具的获取概率可在官方网站概率公示栏中查看。",
        y_crop_start=0,
        bar_h=40,
        text_color=(244, 214, 152),
        font_size=16,
    )
    preview_rows.append(("intro[12]", ocv_12, ncv_12))
    codec.write_npk_atomic(
        US_DIR / npk_in,
        {img_in: codec.patch_img_frames(codec.read_npk_entry(US_DIR / npk_in, img_in), {12: ncv_12}, verify=True)},
        US_DIR / npk_in,
    )
    print(f"[OK] {npk_in}: 1 IMG, 1 frame localized")
    patched_items.append({"npk": npk_in, "imgs": [{"img": img_in, "frames": 1}]})

    # Save visual check sheet
    max_w = max(max(a.width, b.width) for _, a, b in preview_rows)
    row_h = 84
    sh = Image.new("RGB", (max_w * 2 + 24, len(preview_rows) * row_h + 28), (22, 24, 30))
    d = ImageDraw.Draw(sh)
    d.text((8, 5), "US-only / KR loading banners BEFORE (left) vs AFTER (right)", fill=(255, 220, 120))
    for i, (lbl, bf, af) in enumerate(preview_rows):
        y0 = 26 + i * row_h
        d.text((8, y0), lbl, fill=(195, 225, 250))
        for col, im in enumerate((bf, af)):
            t = im.copy()
            t.thumbnail((max_w, row_h - 22), Image.Resampling.LANCZOS)
            bg = Image.new("RGB", t.size, (44, 48, 56))
            bg.paste(t, (0, 0), t)
            sh.paste(bg, (8 + col * (max_w + 8), y0 + 16))
    sh.save(AUDIT_DIR / "verify_banners_compare.png")

    report["banners"] = patched_items


def main() -> None:
    report: dict = {}
    patch_nowloading_npk(report)
    patch_cn_transplant_npks(report)
    patch_us_and_kr_banners(report)
    REPORT_PATH.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Saved report to {REPORT_PATH}")


if __name__ == "__main__":
    main()
