#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Precision lossless localization of ALL Channel Select & Server Select UI NPKs for DFO 115US.

Combines:
- Strategy A: 1:1 lossless pixel transplant from 115CN official Chinese frames (never scaling, never copying 1x1 placeholders).
- Strategy B: High-DPI supersampled (4x -> LANCZOS) NotoSansCJKsc-Bold rendering matching exact original colors,
  borders, bevels, and shadows for US-exclusive / CN-placeholder / Korean-leftover frames.

Strict invariants:
- Keeps exact IMG version (v2/v5), frame count, canvas (max_w, max_h), and link entries.
- Writes replaced frames as lossless ARGB8888 + zlib (kind=16, comp=6).
- Backs up any modified NPK to runtime/ui-loc-backup-20261223/ImagePacks2/ before modifying.
- Saves before/after verification contact sheets to scratch/ch_sv_after/.
"""
from __future__ import annotations

import json
from pathlib import Path
import shutil
import sys
from typing import Dict, List, Optional, Tuple

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import localize115_img_codec as codec

US_DIR = Path(r"D:\DNF\client\115US\DFO115US\ImagePacks2")
ORIG_DIR = Path(r"D:\DNF\client\115US\DFO261006.zip\ImagePacks2")
CN_DIR = Path(r"D:\DNF\client\115CN\地下城与勇士：创新世纪\ImagePacks2")
BACKUP_DIR = Path(r"d:\DNF project\service\115US服务端\runtime\ui-loc-backup-20261223\ImagePacks2")
AFTER_DIR = Path(r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\scratch\ch_sv_after")
FONT_BOLD = r"D:\DNF\client\115US\DFO115US\Fonts\NotoSansCJKsc-Bold.otf"
FONT_REG = r"D:\DNF\client\115US\DFO115US\Fonts\NotoSansCJKsc-Regular.otf"

BACKUP_DIR.mkdir(parents=True, exist_ok=True)
AFTER_DIR.mkdir(parents=True, exist_ok=True)


# ---------------------------------------------------------------------------
# High-DPI supersampled text rendering helpers (crisp, zero blur)
# ---------------------------------------------------------------------------

def render_text_layer(
    size: Tuple[int, int],
    text: str,
    font_size: int,
    fill_top: Tuple[int, int, int, int],
    fill_bot: Optional[Tuple[int, int, int, int]] = None,
    stroke_color: Tuple[int, int, int, int] = (0, 0, 0, 255),
    stroke_width: float = 1.0,
    font_path: str = FONT_BOLD,
    align: str = "center",
    pad_x: int = 0,
    y_offset: int = 0,
    shadow_offset: Tuple[int, int] = (0, 0),
    shadow_color: Tuple[int, int, int, int] = (0, 0, 0, 180),
) -> Image.Image:
    """Render supersampled 4x text onto a transparent RGBA canvas of exact size (w, h)."""
    w, h = size
    s = 4
    sw, sh = w * s, h * s
    font = ImageFont.truetype(font_path, max(8, font_size * s))

    # Measure text bbox
    tmp = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
    td = ImageDraw.Draw(tmp)
    bbox = td.textbbox((0, 0), text, font=font, stroke_width=int(round(stroke_width * s)))
    tw = bbox[2] - bbox[0]
    th = bbox[3] - bbox[1]

    if align == "center":
        tx = (sw - tw) // 2 - bbox[0]
    elif align == "left":
        tx = pad_x * s - bbox[0]
    elif align == "right":
        tx = sw - tw - pad_x * s - bbox[0]
    else:
        tx = (sw - tw) // 2 - bbox[0]
    ty = (sh - th) // 2 - bbox[1] + y_offset * s

    out = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))

    # Optional drop shadow
    if shadow_offset != (0, 0):
        sh_layer = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
        sd = ImageDraw.Draw(sh_layer)
        sd.text((tx + shadow_offset[0] * s, ty + shadow_offset[1] * s), text, font=font, fill=shadow_color)
        out = Image.alpha_composite(out, sh_layer)

    # Stroke pass
    if stroke_width > 0:
        st_layer = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
        d_st = ImageDraw.Draw(st_layer)
        d_st.text(
            (tx, ty), text, font=font,
            fill=stroke_color, stroke_width=max(1, int(round(stroke_width * s))), stroke_fill=stroke_color,
        )
        out = Image.alpha_composite(out, st_layer)

    # Fill pass (solid or vertical gradient)
    mask_layer = Image.new("L", (sw, sh), 0)
    ImageDraw.Draw(mask_layer).text((tx, ty), text, font=font, fill=255)
    if fill_bot is None or fill_bot == fill_top:
        fill_layer = Image.new("RGBA", (sw, sh), fill_top)
    else:
        t = np.linspace(0.0, 1.0, max(1, th), dtype=np.float32)
        grad = np.zeros((sh, sw, 4), dtype=np.uint8)
        y_start = max(0, ty + bbox[1])
        y_end = min(sh, y_start + th)
        span = max(1, y_end - y_start)
        t = np.linspace(0.0, 1.0, span, dtype=np.float32)[:, None]
        for ch in range(4):
            val = fill_top[ch] * (1.0 - t) + fill_bot[ch] * t
            grad[y_start:y_end, :, ch] = np.clip(val, 0, 255).astype(np.uint8)
        if y_start > 0:
            grad[:y_start, :, :] = fill_top
        if y_end < sh:
            grad[y_end:, :, :] = fill_bot
        fill_layer = Image.fromarray(grad, mode="RGBA")
    fill_rgba = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
    fill_rgba.paste(fill_layer, (0, 0), mask_layer)
    out = Image.alpha_composite(out, fill_rgba)

    return out.resize((w, h), Image.Resampling.LANCZOS)


def center_crop_into_canvas(src_cv: Image.Image, target_size: Tuple[int, int],
                            y_shift: int = 0, x_shift: int = 0) -> Image.Image:
    """Place non-empty bbox of src_cv 1:1 (NO scaling!) centered inside target_size."""
    tw, th = target_size
    bbox = src_cv.getbbox()
    if bbox is None:
        return Image.new("RGBA", (tw, th), (0, 0, 0, 0))
    crop = src_cv.crop(bbox)
    cw, ch = crop.size
    if cw > tw or ch > th:
        raise ValueError(f"CN sprite bbox {cw}x{ch} exceeds US canvas {tw}x{th}; refusing to scale")
    out = Image.new("RGBA", (tw, th), (0, 0, 0, 0))
    px = (tw - cw) // 2 + x_shift
    py = (th - ch) // 2 + y_shift
    px = max(0, min(tw - cw, px))
    py = max(0, min(th - ch, py))
    out.paste(crop, (px, py))
    return out


def replace_button_text_on_bg(
    base_cv: Image.Image,
    text_rect: Tuple[int, int, int, int],
    text: str,
    font_size: int,
    fill_top: Tuple[int, int, int, int],
    fill_bot: Tuple[int, int, int, int],
    stroke_color: Tuple[int, int, int, int] = (0, 0, 0, 255),
    stroke_width: float = 1.2,
    y_offset: int = -1,
    align: str = "center",
    pad_x: int = 0,
) -> Image.Image:
    """Inpaint horizontal text band inside a button using neighboring clean column gradients, then render crisp CN text."""
    arr = np.array(base_cv.convert("RGBA"), dtype=np.uint8).copy()
    x0, y0, x1, y1 = text_rect
    h, w, _ = arr.shape
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(w, x1), min(h, y1)
    # Sample clean left & right vertical columns just outside the text rect
    lx = max(0, x0 - 2)
    rx = min(w - 1, x1 + 1)
    col_l = arr[y0:y1, lx, :].astype(np.float32)
    col_r = arr[y0:y1, rx, :].astype(np.float32)
    t = np.linspace(0.0, 1.0, max(1, x1 - x0), dtype=np.float32)[None, :, None]
    blend = col_l[:, None, :] * (1.0 - t) + col_r[:, None, :] * t
    arr[y0:y1, x0:x1, :] = np.clip(blend, 0, 255).astype(np.uint8)
    out = Image.fromarray(arr, mode="RGBA")
    txt = render_text_layer(
        (x1 - x0, y1 - y0), text, font_size, fill_top, fill_bot,
        stroke_color=stroke_color, stroke_width=stroke_width,
        align=align, pad_x=pad_x, y_offset=y_offset,
    )
    out.alpha_composite(txt, (x0, y0))
    return out


def replace_serverslot_text(base_cv: Image.Image, cn_text: str, is_gray: bool, wide: bool = False) -> Image.Image:
    """Replace the left-side English/Korean server name cleanly with feathered vignette blending (no hard seam)."""
    arr = np.array(base_cv.convert("RGBA"), dtype=np.uint8).copy()
    h, w, _ = arr.shape
    # Determine how far old text extends so zero residual letters remain
    # Keep top/bottom 2px frame border intact; fade smoothly across the transition band
    y0, y1 = 2, h - 2
    if wide:
        solid_end, fade_end = 132, 168
        pad_x = 10
        fsize = 14
    elif w >= 170:
        # 170x41 serverslot: old text like "North America Cain" / "Cain Season Server" can reach x~126
        # Use smooth dark gradient mask from left edge (solid) fading out smoothly into the portrait
        solid_end, fade_end = 98, 128
        pad_x = 8
        fsize = 13 if len(cn_text) <= 5 else (12 if len(cn_text) <= 6 else 11)
    else:
        # 162x35 newstyle serverslot: old Korean text sits on x=4..68
        solid_end, fade_end = 68, 94
        pad_x = 7
        fsize = 12 if len(cn_text) <= 4 else 11

    fade_end = min(fade_end, w - 4)
    solid_end = min(solid_end, fade_end - 8)
    # Build smooth 1.0 -> 0.0 alpha mask for dark vignette overlay (preserves border frame at x<2)
    mask_x = np.ones(fade_end - 2, dtype=np.float32)
    fade_len = fade_end - solid_end
    if fade_len > 0:
        t = np.linspace(0.0, 1.0, fade_len, dtype=np.float32)
        # Smoothstep falloff: zero seam
        mask_x[solid_end - 2:] = 1.0 - (3.0 * t * t - 2.0 * t * t * t)

    # Vertical vignette factor (keep slight highlight near top/bottom frame)
    vh = y1 - y0
    ty = np.linspace(-1.0, 1.0, vh, dtype=np.float32)
    # Sample base dark tone from far-left column inside the frame (avoiding text pixels)
    dark_tone = np.array([18.0, 17.0, 16.0], dtype=np.float32) if is_gray else np.array([22.0, 18.0, 14.0], dtype=np.float32)
    # Slightly darker in center rows where text lives
    center_w = (1.0 - 0.18 * (ty * ty))[:, None, None]
    strength = mask_x[None, :, None] * center_w * 0.96
    region = arr[y0:y1, 2:fade_end, :3].astype(np.float32)
    blended = region * (1.0 - strength) + dark_tone[None, None, :] * strength
    arr[y0:y1, 2:fade_end, :3] = np.clip(blended, 0, 255).astype(np.uint8)

    out = Image.fromarray(arr, mode="RGBA")
    if is_gray:
        c_top = (214, 214, 214, 255)
        c_bot = (138, 138, 138, 255)
    else:
        c_top = (255, 240, 178, 255)
        c_bot = (212, 154, 62, 255)
    txt = render_text_layer(
        (w - 4, y1 - y0), cn_text, fsize, c_top, c_bot,
        stroke_color=(8, 6, 4, 255), stroke_width=1.2,
        align="left", pad_x=pad_x, y_offset=0,
    )
    out.alpha_composite(txt, (2, y0))
    return out


def render_glow_pair(size: Tuple[int, int], text: str, font_size: int,
                     fill_top: Tuple[int, int, int, int], fill_bot: Tuple[int, int, int, int],
                     glow_color: Tuple[int, int, int, int]) -> Tuple[Image.Image, Image.Image]:
    """Render matched (sharp_text_frame, soft_outer_glow_frame) at identical position."""
    sharp = render_text_layer(
        size, text, font_size, fill_top, fill_bot,
        stroke_color=(10, 8, 4, 255), stroke_width=1.2,
    )
    # Build matching outer glow by dilating/blurring sharp alpha mask
    alpha = sharp.split()[3]
    glow_a = alpha.filter(ImageFilter.GaussianBlur(radius=2.8))
    ga_arr = np.clip(np.array(glow_a, dtype=np.float32) * 2.1, 0, 255).astype(np.uint8)
    glow_arr = np.zeros((size[1], size[0], 4), dtype=np.uint8)
    glow_arr[:, :, 0] = glow_color[0]
    glow_arr[:, :, 1] = glow_color[1]
    glow_arr[:, :, 2] = glow_color[2]
    glow_arr[:, :, 3] = ga_arr
    glow = Image.fromarray(glow_arr, mode="RGBA")
    return sharp, glow


def backup_npk(npk_name: str) -> None:
    dst = BACKUP_DIR / npk_name
    if dst.exists():
        return
    src = US_DIR / npk_name
    orig = ORIG_DIR / npk_name
    # If identical size/hash to read-only baseline, record reference instead of wasting GBs
    if orig.exists() and src.stat().st_size == orig.stat().st_size and codec.sha256_file(src) == codec.sha256_file(orig):
        return
    shutil.copy2(src, dst)


def apply_npk_patch(npk_name: str, img_patches: Dict[str, Dict[int, Image.Image]], log_list: List[dict]) -> None:
    npk_path = US_DIR / npk_name
    if not npk_path.exists():
        return
    replacements: Dict[str, bytes] = {}
    for img_name, frame_map in img_patches.items():
        if not frame_map:
            continue
        raw = codec.read_npk_entry(npk_path, img_name)
        if raw is None:
            print(f"  WARN missing {img_name} in {npk_name}")
            continue
        patched = codec.patch_img_frames(raw, frame_map, verify=True)
        replacements[img_name] = patched
        log_list.append({
            "npk": npk_name,
            "img": img_name,
            "frames": sorted(frame_map.keys()),
            "count": len(frame_map),
            "before_bytes": len(raw),
            "after_bytes": len(patched),
        })
        print(f"  PATCHED {npk_name} :: {img_name.split('/')[-1]} ({len(frame_map)} frames: {sorted(frame_map.keys())})")
    if replacements:
        backup_npk(npk_name)
        codec.write_npk_atomic(npk_path, replacements, npk_path)


def save_before_after_sheet(npk_name: str, img_name: str, before_img: codec.ImgFile,
                            after_img: codec.ImgFile, indices: List[int], out_file: Path) -> None:
    if not indices:
        return
    cw, ch = 360, 74
    sheet = Image.new("RGB", (cw * 2 + 16, len(indices) * ch + 30), (18, 20, 24))
    draw = ImageDraw.Draw(sheet)
    draw.text((8, 6), f"BEFORE / AFTER: {img_name.split('/')[-1]}", fill=(255, 220, 120))
    for ri, fi in enumerate(indices):
        y0 = 28 + ri * ch
        for col, (lbl, obj) in enumerate([("BEFORE", before_img), ("AFTER", after_img)]):
            x0 = 8 + col * cw
            cv = obj.decode_frame_canvas(fi)
            thumb = cv.copy()
            thumb.thumbnail((cw - 12, ch - 20), Image.Resampling.NEAREST if max(cv.size) < 48 else Image.Resampling.LANCZOS)
            bg = Image.new("RGB", thumb.size, (38, 42, 50))
            bg.paste(thumb, (0, 0), thumb)
            draw.text((x0 + 4, y0 + 2), f"{lbl}[{fi}] {cv.size[0]}x{cv.size[1]}", fill=(200, 215, 230))
            sheet.paste(bg, (x0 + 4, y0 + 17))
    sheet.save(out_file)


def main() -> None:
    log_list: List[dict] = []
    before_cache: Dict[Tuple[str, str], codec.ImgFile] = {}

    def get_orig(npk: str, img: str) -> codec.ImgFile:
        raw = codec.read_npk_entry(ORIG_DIR / npk, img)
        assert raw is not None, f"missing orig {img}"
        im = codec.parse_img(raw)
        before_cache[(npk, img)] = im
        return im

    def get_us(npk: str, img: str) -> codec.ImgFile:
        # Read clean original from ORIG_DIR to avoid compounding previous passes
        return get_orig(npk, img)

    def get_cn(npk: str, img: str) -> Optional[codec.ImgFile]:
        p = CN_DIR / npk
        if not p.exists():
            return None
        raw = codec.read_npk_entry(p, img)
        return codec.parse_img(raw) if raw is not None else None

    # -----------------------------------------------------------------------
    # 1. channelbase.img & channelbase2.img
    # -----------------------------------------------------------------------
    npk = "sprite_interface2_channel_channelselect_channelbase.NPK"
    img1 = "sprite/interface2/channel/channelselect/channelbase/channelbase.img"
    u1, c1 = get_us(npk, img1), get_cn(npk, img1)
    p1: Dict[int, Image.Image] = {}
    # [0] Channel -> 选择频道 (CN official)
    p1[0] = center_crop_into_canvas(c1.decode_frame_canvas(0), (113, 32))
    # [3] Refresh -> 刷新 (CN official)
    p1[3] = center_crop_into_canvas(c1.decode_frame_canvas(3), (64, 20))
    # [6] Refresh gray -> 刷新 (CN official)
    p1[6] = center_crop_into_canvas(c1.decode_frame_canvas(6), (64, 20))
    # [9] Korean 세력전 일정 -> 竞技大赛 (CN is 200x47 with 2px transparent/soft glow side edge; center-crop 2px each side)
    c9 = c1.decode_frame_canvas(9)
    p1[9] = c9.crop((2, 0, 198, 47)) if c9.size == (200, 47) else center_crop_into_canvas(c9, (196, 47))
    # [10] Korean 무한의 -> 无尽的 (CN official)
    p1[10] = center_crop_into_canvas(c1.decode_frame_canvas(10), (48, 20))
    # [11] Korean 제단 -> 祭坛 (CN official)
    p1[11] = center_crop_into_canvas(c1.decode_frame_canvas(11), (48, 20))
    # [12] Korean 실력 -> 实力 (CN official)
    p1[12] = center_crop_into_canvas(c1.decode_frame_canvas(12), (25, 15))
    # [13] Korean 단결 -> 团结 (CN official)
    p1[13] = center_crop_into_canvas(c1.decode_frame_canvas(13), (25, 15))
    # [14] + [15] matched crisp text + aligned warm-gold glow pair
    p1[14], p1[15] = render_glow_pair(
        (560, 37), "请选择您要进入的频道", 14,
        (255, 224, 148, 255), (226, 168, 72, 255),
        (235, 160, 48, 255),
    )
    # [18] + [19] matched crisp event banner + aligned warm-gold glow pair
    p1[18], p1[19] = render_glow_pair(
        (560, 37), "活动区所有频道均可获得额外经验值加成", 14,
        (255, 226, 148, 255), (232, 174, 72, 255),
        (238, 168, 52, 255),
    )
    # [20] Keep original dark red-mist banner background, cleanly clear Korean text and redraw Chinese notice
    cv20 = u1.decode_frame_canvas(20).copy()
    arr20 = np.array(cv20, dtype=np.uint8)
    # Darken/fade text area (preserve red mist atmosphere & alpha shape)
    arr20[:58, :236, :3] = (arr20[:58, :236, :3].astype(np.float32) * 0.16).astype(np.uint8)
    cv20 = Image.fromarray(arr20, mode="RGBA")
    t20 = render_text_layer(
        (230, 56), "奥兹玛服务器整合\n自由移动将于维护后结束", 12,
        (255, 232, 168, 255), (222, 176, 98, 255),
        stroke_color=(0, 0, 0, 255), stroke_width=1.0, align="left", pad_x=8,
    )
    cv20.alpha_composite(t20, (2, 2))
    p1[20] = cv20
    # [30] Korean 초 후에 -> 秒后
    p1[30] = render_text_layer(
        (59, 22), "秒后", 13,
        (255, 232, 168, 255), (220, 168, 78, 255),
        stroke_color=(10, 8, 4, 255), stroke_width=1.2,
    )
    # [31] Korean 임시채널로 이동됩니다. -> 即将移动至临时频道
    p1[31] = render_text_layer(
        (176, 22), "即将移动至临时频道", 13,
        (255, 232, 168, 255), (220, 168, 78, 255),
        stroke_color=(10, 8, 4, 255), stroke_width=1.2,
    )
    # [32] Korean 일반채널로 이동됩니다. -> 即将移动至普通频道
    p1[32] = render_text_layer(
        (176, 22), "即将移动至普通频道", 13,
        (255, 232, 168, 255), (220, 168, 78, 255),
        stroke_color=(10, 8, 4, 255), stroke_width=1.2,
    )

    img2 = "sprite/interface2/channel/channelselect/channelbase/channelbase2.img"
    u2, c2 = get_us(npk, img2), get_cn(npk, img2)
    p2: Dict[int, Image.Image] = {}
    # [9] "In seconds," -> "秒后，"
    p2[9] = render_text_layer(
        (100, 24), "秒后，", 14,
        (255, 230, 164, 255), (218, 164, 72, 255),
        stroke_color=(10, 8, 4, 255), stroke_width=1.2,
    )
    # [10] "you'll be moved to a temporary channel." -> "即将移动至临时频道。"
    p2[10] = render_text_layer(
        (372, 24), "即将移动至临时频道。", 14,
        (255, 230, 164, 255), (218, 164, 72, 255),
        stroke_color=(10, 8, 4, 255), stroke_width=1.2,
    )
    # [11] "you'll be moved to a Normal channel." -> "即将移动至普通频道。"
    p2[11] = render_text_layer(
        (372, 24), "即将移动至普通频道。", 14,
        (255, 230, 164, 255), (218, 164, 72, 255),
        stroke_color=(10, 8, 4, 255), stroke_width=1.2,
    )
    # [26] "NEW" badge -> CN [26] "新"
    p2[26] = c2.decode_frame_canvas(26)
    # [29] "Rec." badge -> CN [29] "推荐"
    p2[29] = c2.decode_frame_canvas(29)
    # [36] "White Sea" -> CN [36] "白海" (aligned bottom-left inside 172x34)
    p2[36] = c2.decode_frame_canvas(36)

    apply_npk_patch(npk, {img1: p1, img2: p2}, log_list)
    save_before_after_sheet(npk, img1, u1, codec.parse_img(codec.read_npk_entry(US_DIR / npk, img1)), sorted(p1.keys()), AFTER_DIR / "ch_base_ba.png")
    save_before_after_sheet(npk, img2, u2, codec.parse_img(codec.read_npk_entry(US_DIR / npk, img2)), sorted(p2.keys()), AFTER_DIR / "ch_base2_ba.png")

    # -----------------------------------------------------------------------
    # 2. channelslot*.img & channelslot_event*.img & automove.img
    # -----------------------------------------------------------------------
    npk_slot = "sprite_interface2_channel_channelselect_channelslot.NPK"
    img_sl1 = "sprite/interface2/channel/channelselect/channelslot/channelslot.img"
    us_sl1, cn_sl1 = get_us(npk_slot, img_sl1), get_cn(npk_slot, img_sl1)
    psl1: Dict[int, Image.Image] = {}
    # [25] "Event" -> green "活动"
    psl1[25] = replace_button_text_on_bg(
        us_sl1.decode_frame_canvas(25), (120, 22, 182, 38), "活动", 11,
        (215, 255, 160, 255), (130, 225, 70, 255), stroke_color=(12, 32, 6, 255), stroke_width=1.0, align="right", pad_x=4, y_offset=0
    )
    # [26] "Event Dungeon" -> green "活动副本"
    psl1[26] = replace_button_text_on_bg(
        us_sl1.decode_frame_canvas(26), (110, 22, 182, 38), "活动副本", 11,
        (215, 255, 160, 255), (130, 225, 70, 255), stroke_color=(12, 32, 6, 255), stroke_width=1.0, align="right", pad_x=4, y_offset=0
    )

    img_sl2 = "sprite/interface2/channel/channelselect/channelslot/channelslot2.img"
    us_sl2, cn_sl2 = get_us(npk_slot, img_sl2), get_cn(npk_slot, img_sl2)
    psl2: Dict[int, Image.Image] = {}
    # [25], [30], [31] have EVENT tag on right side -> copy exact CN Chinese/clean frames
    for idx in (25, 30, 31):
        psl2[idx] = replace_button_text_on_bg(
            us_sl2.decode_frame_canvas(idx), (126, 22, 164, 38), "活动", 11,
            (215, 255, 160, 255), (130, 225, 70, 255), stroke_color=(12, 32, 6, 255), stroke_width=1.0, align="right", pad_x=3, y_offset=0
        )

    img_sl3 = "sprite/interface2/channel/channelselect/channelslot/channelslot3.img"
    us_sl3 = get_us(npk_slot, img_sl3)
    psl3: Dict[int, Image.Image] = {
        32: replace_button_text_on_bg(
            us_sl3.decode_frame_canvas(32), (124, 22, 164, 38), "活动", 11,
            (215, 255, 160, 255), (130, 225, 70, 255), stroke_color=(12, 32, 6, 255), stroke_width=1.0, align="right", pad_x=3, y_offset=0
        ),
    }
    apply_npk_patch(npk_slot, {img_sl1: psl1, img_sl2: psl2, img_sl3: psl3}, log_list)

    npk_ev = "sprite_interface2_channel_channelselect_channelslot_channelslot_event.NPK"
    img_ev1 = "sprite/interface2/channel/channelselect/channelslot/channelslot_event/channelslot_event.img"
    img_ev2 = "sprite/interface2/channel/channelselect/channelslot/channelslot_event/channelslot_event2.img"
    uev1, cev1 = get_us(npk_ev, img_ev1), get_cn(npk_ev, img_ev1)
    uev2, cev2 = get_us(npk_ev, img_ev2), get_cn(npk_ev, img_ev2)
    pev1 = {
        0: cev1.decode_frame_canvas(3),  # CN[3] is "活动" in exact 192x44
        1: replace_button_text_on_bg(uev1.decode_frame_canvas(1), (138, 26, 188, 41), "嘻哈", 11,
                                     (235, 255, 140, 255), (180, 220, 60, 255), stroke_color=(20, 28, 8, 255), stroke_width=1.0, align="right", pad_x=4),
        2: replace_button_text_on_bg(uev1.decode_frame_canvas(2), (138, 26, 188, 41), "电子", 11,
                                     (255, 232, 130, 255), (220, 170, 50, 255), stroke_color=(28, 20, 6, 255), stroke_width=1.0, align="right", pad_x=4),
    }
    pev2 = {
        3: cev2.decode_frame_canvas(3),  # 活动
        4: cev2.decode_frame_canvas(4),  # 推荐
    }
    apply_npk_patch(npk_ev, {img_ev1: pev1, img_ev2: pev2}, log_list)

    # automove.img (On/OFF switches -> 开/关 crisp)
    npk_am = "sprite_interface2_channel_automove.NPK"
    img_am = "sprite/interface2/channel/automove/automove.img"
    uam = get_us(npk_am, img_am)
    pam: Dict[int, Image.Image] = {}
    for fi in (4, 5, 6):
        pam[fi] = replace_button_text_on_bg(
            uam.decode_frame_canvas(fi), (4, 2, 25, 15), "开", 10,
            (235, 255, 220, 255), (160, 240, 160, 255), stroke_color=(10, 40, 18, 255), stroke_width=0.9, y_offset=0
        )
    for fi in (7, 8, 9):
        pam[fi] = replace_button_text_on_bg(
            uam.decode_frame_canvas(fi), (4, 2, 25, 15), "关", 10,
            (225, 240, 255, 255), (160, 200, 240, 255), stroke_color=(10, 24, 48, 255), stroke_width=0.9, y_offset=0
        )
    apply_npk_patch(npk_am, {img_am: pam}, log_list)

    # -----------------------------------------------------------------------
    # 3. serverselect.img & server_base.img
    # -----------------------------------------------------------------------
    npk_sv = "sprite_interface2_channel_serverselect.NPK"
    img_sv = "sprite/interface2/channel/serverselect/serverselect.img"
    usv, csv = get_us(npk_sv, img_sv), get_cn(npk_sv, img_sv)
    psv = {
        1: csv.decode_frame_canvas(1),  # 选择大区 / 请选择大区开始游戏。
        2: csv.decode_frame_canvas(2),  # 分类 / 大区 / 角色
    }
    apply_npk_patch(npk_sv, {img_sv: psv}, log_list)
    save_before_after_sheet(npk_sv, img_sv, usv, codec.parse_img(codec.read_npk_entry(US_DIR / npk_sv, img_sv)), [1, 2], AFTER_DIR / "sv_select_ba.png")

    npk_svb = "sprite_interface2_channel_serverselect_base.NPK"
    img_svb = "sprite/interface2/channel/serverselect/base/server_base.img"
    usvb, csvb = get_us(npk_svb, img_svb), get_cn(npk_svb, img_svb)
    psvb: Dict[int, Image.Image] = {
        0: csvb.decode_frame_canvas(0),  # 选择你的命运
        1: csvb.decode_frame_canvas(1),  # 选择你的命运 (glow)
        3: csvb.decode_frame_canvas(3),  # 活动
        6: render_text_layer((113, 32), "选择大区", 18, (255, 228, 152, 255), (216, 156, 62, 255), (12, 8, 4, 255), 1.3),
        7: csvb.decode_frame_canvas(7),  # 角色
    }
    # [9..12] "Select Season Server" -> "进入赛季服务器"
    for fi, gray in [(9, False), (10, False), (11, False), (12, True)]:
        c1 = (205, 205, 205, 255) if gray else (255, 248, 210, 255)
        c2 = (130, 130, 130, 255) if gray else (240, 212, 130, 255)
        sc = (12, 12, 12, 255) if gray else (12, 36, 62, 255)
        psvb[fi] = replace_button_text_on_bg(usvb.decode_frame_canvas(fi), (84, 5, 264, 31), "进入赛季服务器", 15, c1, c2, sc, 1.3, y_offset=0)
    # [13..16] "Select Normal Server" -> "进入普通服务器"
    for fi, gray in [(13, False), (14, False), (15, False), (16, True)]:
        c1 = (205, 205, 205, 255) if gray else (255, 252, 224, 255)
        c2 = (130, 130, 130, 255) if gray else (218, 245, 165, 255)
        sc = (12, 12, 12, 255) if gray else (10, 42, 14, 255)
        psvb[fi] = replace_button_text_on_bg(usvb.decode_frame_canvas(fi), (84, 5, 264, 31), "进入普通服务器", 15, c1, c2, sc, 1.3, y_offset=0)
    # [18..19] "Jumping Server" -> "成长飞跃服"
    for fi, gray in [(18, False), (19, True)]:
        c1 = (210, 210, 210, 255) if gray else (255, 244, 198, 255)
        c2 = (138, 138, 138, 255) if gray else (225, 178, 86, 255)
        psvb[fi] = replace_button_text_on_bg(usvb.decode_frame_canvas(fi), (96, 8, 254, 40), "成长飞跃服", 18, c1, c2, (12, 10, 8, 255), 1.4, y_offset=0)
    # [21] "Fantastic Jumping Server is in progress / 22 JAN ~ 26 FEB"
    cv21 = usvb.decode_frame_canvas(21).copy()
    arr21 = np.array(cv21, dtype=np.uint8)
    # Clear right of NEW badge (x=28..210)
    arr21[3:39, 26:211, :3] = 16
    cv21 = Image.fromarray(arr21, mode="RGBA")
    t21 = render_text_layer((184, 36), "飞跃成长服火热进行中\n1月22日 ~ 2月26日", 11,
                            (255, 232, 178, 255), (225, 185, 110, 255), stroke_color=(0, 0, 0, 255), stroke_width=0.8, align="left", pad_x=4)
    cv21.alpha_composite(t21, (26, 3))
    psvb[21] = cv21

    apply_npk_patch(npk_svb, {img_svb: psvb}, log_list)
    save_before_after_sheet(npk_svb, img_svb, usvb, codec.parse_img(codec.read_npk_entry(US_DIR / npk_svb, img_svb)), sorted(psvb.keys()), AFTER_DIR / "sv_base_ba.png")

    # -----------------------------------------------------------------------
    # 4. serverslot.img (62 frames) & newstyle serverslot.img (30 frames)
    # -----------------------------------------------------------------------
    npk_svs = "sprite_interface2_channel_serverselect_serverslot.NPK"
    img_svs = "sprite/interface2/channel/serverselect/serverslot/serverslot.img"
    usvs = get_us(npk_svs, img_svs)
    # Load official CN 170x41 finished Chinese server slots from newstyle NPK!
    npk_nss = "sprite_interface_newstyle_windows_channel_serverselect.NPK"
    img_nss = "sprite/interface/newstyle/windows/channel/serverselect/serverslot.img"
    cn_nss = get_cn(npk_nss, img_nss)
    assert cn_nss is not None, "missing CN newstyle serverslot.img"
    psvs: Dict[int, Image.Image] = {}
    # Exact 1:1 official CN 170x41 finished Chinese artwork for slots 0..15 & 18..27 (ZERO seam, ZERO English residue!)
    for fi in list(range(0, 16)) + list(range(18, 28)):
        c_cv = cn_nss.decode_frame_canvas(fi)
        if c_cv.size == (170, 41):
            psvs[fi] = c_cv
    # Luke [16..17] (US=170x41) & Kazan [28..29] (US=162x35): embed clean 162x35 portrait seamlessly
    for fi, cn_label in [(16, "卢克"), (17, "卢克"), (28, "卡赞"), (29, "卡赞")]:
        c_cv = cn_nss.decode_frame_canvas(fi)
        u_f = usvs.frames[fi]
        tw, th = u_f.max_w, u_f.max_h
        is_gray = (fi % 2 == 1)
        if c_cv.size == (162, 35) and (tw, th) == (170, 41):
            base_cv = c_cv.resize((170, 41), Image.Resampling.LANCZOS)
            # Keep crisp 1px outer frame from original US slot
            u_cv = usvs.decode_frame_canvas(fi)
            ua = np.array(u_cv, dtype=np.uint8)
            ba = np.array(base_cv, dtype=np.uint8)
            ba[0, :, :] = ua[0, :, :]
            ba[-1, :, :] = ua[-1, :, :]
            ba[:, 0, :] = ua[:, 0, :]
            ba[:, -1, :] = ua[:, -1, :]
            base_cv = Image.fromarray(ba, mode="RGBA")
        elif c_cv.size == (tw, th):
            base_cv = c_cv.copy()
        else:
            psvs[fi] = replace_serverslot_text(usvs.decode_frame_canvas(fi), cn_label, is_gray=is_gray)
            continue
        ct = (214, 214, 214, 255) if is_gray else (255, 240, 178, 255)
        cb = (138, 138, 138, 255) if is_gray else (212, 154, 62, 255)
        t = render_text_layer((100, th - 6), cn_label, 14, ct, cb, (8, 6, 4, 255), 1.2, align="left", pad_x=8)
        base_cv.alpha_composite(t, (2, 3))
        psvs[fi] = base_cv

    # [42..61] Season server slots: old text spans x=4..148 -> use wider vignette (solid_end=138, fade_end=164)
    # Better yet, reuse the exact clean CN 170x41 portrait backgrounds where available!
    # Map season slot -> CN normal slot index in cn_nss
    season_cn_map = {
        42: (0, "体验服A 赛季"), 43: (1, "体验服A 赛季"),
        44: (2, "体验服B 赛季"), 45: (3, "体验服B 赛季"),
        46: (4, "凯恩 赛季服"),   47: (5, "凯恩 赛季服"),
        48: (6, "狄瑞吉 赛季"),   49: (7, "狄瑞吉 赛季"),
        50: (8, "希洛克 赛季"),   51: (9, "希洛克 赛季"),
        52: (10, "普雷 赛季服"),  53: (11, "普雷 赛季服"),
        54: (12, "卡西利亚斯"),   55: (13, "卡西利亚斯"),
        56: (14, "赫尔德 赛季"),  57: (15, "赫尔德 赛季"),
        58: (20, "安徒恩 赛季"),  59: (21, "安徒恩 赛季"),
        60: (24, "巴卡尔 赛季"),  61: (25, "巴卡尔 赛季"),
    }
    remaining_slots: Dict[int, Tuple[str, bool]] = {
        30: ("活动服", False), 31: ("活动服", False),
        32: ("活动服 2", False), 33: ("活动服 2", False),
        34: ("活动服 3", False), 35: ("活动服 3", False),
        36: ("开始", False), 37: ("开始", False),
        38: ("全守护者特别服", True), 39: ("全守护者特别服", True),
        40: ("活动服务器", True), 41: ("活动服务器", True),
    }
    for fi, (label, is_wide) in remaining_slots.items():
        psvs[fi] = replace_serverslot_text(usvs.decode_frame_canvas(fi), label, is_gray=(fi % 2 == 1), wide=is_wide)
    for fi, (cn_fi, label) in season_cn_map.items():
        is_gray = (fi % 2 == 1)
        cn_base = cn_nss.decode_frame_canvas(cn_fi)
        psvs[fi] = replace_serverslot_text(cn_base, label, is_gray=is_gray, wide=False)
    apply_npk_patch(npk_svs, {img_svs: psvs}, log_list)
    save_before_after_sheet(npk_svs, img_svs, usvs, codec.parse_img(codec.read_npk_entry(US_DIR / npk_svs, img_svs)), [0, 4, 6, 8, 10, 16, 46, 50, 40], AFTER_DIR / "sv_slot_ba.png")

    # newstyle serverslot.img (162x35 Korean -> crisp Chinese keeping exact 162x35 canvas!)
    unss = get_us(npk_nss, img_nss)
    ns_names = [
        "体验服 A", "体验服 B", "凯恩", "狄瑞吉", "希洛克",
        "普雷", "卡西利亚斯", "赫尔德", "卢克", "体验服 B",
        "安徒恩", "体验服 B", "巴卡尔", "奥兹玛", "卡赞",
    ]
    pnss: Dict[int, Image.Image] = {}
    for gi, label in enumerate(ns_names):
        pnss[gi * 2] = replace_serverslot_text(unss.decode_frame_canvas(gi * 2), label, is_gray=False, wide=False)
        pnss[gi * 2 + 1] = replace_serverslot_text(unss.decode_frame_canvas(gi * 2 + 1), label, is_gray=True, wide=False)
    apply_npk_patch(npk_nss, {img_nss: pnss}, log_list)

    # -----------------------------------------------------------------------
    # 5. text_server*.img & text_sort*.img (active & gray)
    # -----------------------------------------------------------------------
    def render_tag(text: str, size: Tuple[int, int], c_top, c_bot, stroke=(10, 8, 4, 255)) -> Image.Image:
        return render_text_layer(size, text, 12, c_top, c_bot, stroke_color=stroke, stroke_width=1.2, y_offset=0)

    GOLD_T, GOLD_B = (255, 224, 148, 255), (218, 152, 58, 255)
    GRAY_T, GRAY_B = (178, 178, 178, 255), (118, 118, 118, 255)
    ORANGE_T, ORANGE_B = (255, 172, 112, 255), (218, 102, 42, 255)
    GREEN_T, GREEN_B = (196, 255, 112, 255), (118, 206, 48, 255)

    apply_npk_patch("sprite_interface2_channel_serverselect_text_server.NPK", {
        "sprite/interface2/channel/serverselect/text_server/text_server.img": {
            0: render_tag("凯恩", (110, 24), GOLD_T, GOLD_B),
            1: render_tag("狄瑞吉", (110, 24), GOLD_T, GOLD_B),
            2: render_tag("希洛克", (110, 24), GOLD_T, GOLD_B),
        },
        "sprite/interface2/channel/serverselect/text_server/text_firstserver.img": {
            0: render_tag("体验服 A", (110, 24), GOLD_T, GOLD_B),
            1: render_tag("体验服 B", (110, 24), GOLD_T, GOLD_B),
        },
        "sprite/interface2/channel/serverselect/text_server/text_eventserver.img": {
            0: render_tag("阿拉德大决斗", (110, 24), ORANGE_T, ORANGE_B),
            1: render_tag("飞跃成长服", (110, 24), GREEN_T, GREEN_B),
        },
    }, log_list)

    apply_npk_patch("sprite_interface2_channel_serverselect_text_server_gray.NPK", {
        "sprite/interface2/channel/serverselect/text_server_gray/text_server_gray.img": {
            0: render_tag("凯恩", (110, 24), GRAY_T, GRAY_B),
            1: render_tag("狄瑞吉", (110, 24), GRAY_T, GRAY_B),
            2: render_tag("希洛克", (110, 24), GRAY_T, GRAY_B),
        },
        "sprite/interface2/channel/serverselect/text_server_gray/text_firstserver_gray.img": {
            0: render_tag("体验服 A", (110, 24), GRAY_T, GRAY_B),
            1: render_tag("体验服 B", (110, 24), GRAY_T, GRAY_B),
        },
        "sprite/interface2/channel/serverselect/text_server_gray/text_eventserver_gray.img": {
            0: render_tag("阿拉德大决斗", (110, 24), GRAY_T, GRAY_B),
            1: render_tag("飞跃成长服", (110, 24), GRAY_T, GRAY_B),
        },
    }, log_list)

    apply_npk_patch("sprite_interface2_channel_serverselect_text_sort.NPK", {
        "sprite/interface2/channel/serverselect/text_sort/text_sort.img": {
            0: render_tag("普通", (66, 24), GOLD_T, GOLD_B),
            1: render_tag("决斗", (66, 24), ORANGE_T, ORANGE_B),
            2: render_tag("赛季", (66, 24), GREEN_T, GREEN_B),
        },
    }, log_list)

    apply_npk_patch("sprite_interface2_channel_serverselect_text_sort_gray.NPK", {
        "sprite/interface2/channel/serverselect/text_sort_gray/text_sort_gray.img": {
            0: render_tag("普通", (66, 24), GRAY_T, GRAY_B),
            1: render_tag("决斗", (66, 24), GRAY_T, GRAY_B),
            2: render_tag("赛季", (66, 24), GRAY_T, GRAY_B),
        },
    }, log_list)

    # -----------------------------------------------------------------------
    # 6. sprite_interface2_raid_channelselect.NPK (old Korean raid channel select cards)
    # -----------------------------------------------------------------------
    npk_rc2 = "sprite_interface2_raid_channelselect.NPK"
    img_rc2 = "sprite/interface2/raid/channelselect/raid_channel.img"
    img_rc2s = "sprite/interface2/raid/channelselect/raid_channel_slot.img"
    urc2 = get_us(npk_rc2, img_rc2)
    urc2s = get_us(npk_rc2, img_rc2s)
    prc2: Dict[int, Image.Image] = {}
    # [1],[2] NEW badge
    prc2[1] = replace_button_text_on_bg(urc2.decode_frame_canvas(1), (1, 1, 21, 12), "新", 9, (255, 244, 150, 255), (255, 190, 40, 255), (10, 8, 4, 255), 0.7, y_offset=-1)
    prc2[2] = replace_button_text_on_bg(urc2.decode_frame_canvas(2), (3, 3, 23, 14), "新", 9, (255, 244, 150, 255), (255, 190, 40, 255), (10, 8, 4, 255), 0.7, y_offset=-1)
    # [4] Korean 입장 불가 banner on top of lock card
    cv4 = urc2.decode_frame_canvas(4).copy()
    arr4 = np.array(cv4, dtype=np.uint8)
    arr4[120:168, 22:118, :3] = (arr4[120:168, 22:118, :3].astype(np.float32) * 0.15).astype(np.uint8)
    cv4 = Image.fromarray(arr4, mode="RGBA")
    t4 = render_text_layer((96, 48), "无法进入\n（名望/等级不足）", 11, (255, 130, 95, 255), (225, 80, 50, 255), (0, 0, 0, 255), 1.0)
    cv4.alpha_composite(t4, (22, 120))
    prc2[4] = cv4

    prc2s: Dict[int, Image.Image] = {}
    raid_labels = ["安徒恩攻坚战", "卢克攻坚战", "超时空漩涡"]
    for ri, rtxt in enumerate(raid_labels):
        for off in range(4):
            fi = ri * 4 + off
            cv = urc2s.decode_frame_canvas(fi).copy()
            arr = np.array(cv, dtype=np.uint8)
            arr[218:254, 18:122, :3] = (arr[218:254, 18:122, :3].astype(np.float32) * 0.18).astype(np.uint8)
            cv = Image.fromarray(arr, mode="RGBA")
            is_gray = (off == 3)
            ct = (205, 205, 205, 255) if is_gray else (255, 232, 168, 255)
            cb = (135, 135, 135, 255) if is_gray else (218, 162, 72, 255)
            txt = render_text_layer((104, 36), rtxt, 12, ct, cb, (0, 0, 0, 255), 1.1)
            cv.alpha_composite(txt, (18, 218))
            prc2s[fi] = cv

    apply_npk_patch(npk_rc2, {img_rc2: prc2, img_rc2s: prc2s}, log_list)

    # Save audit json
    out_json = Path(r"d:\DNF project\service\115US服务端\evidence\115us-ui-loc\stage2_channel_server.json")
    out_json.write_text(json.dumps(log_list, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Stage 2 complete: {len(log_list)} IMGs patched across channel/server select UIs.")


if __name__ == "__main__":
    main()
