#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Lossless, high-precision localizer for sprite_interface_securitycard.NPK :: securitywarning.img.

Frames patched:
- [2] (83x34): 1:1 official 115CN frame 2 (`Reward` -> `奖励`).
- [3] (348x78): Seamless navy-blue halftone background rebuilt from clean US margin tiles,
                preserving the exact 1px outer border, bevel, and metallic left/right chains,
                with crisp Chinese title (`提升账号安全！ / 领取丰厚奖励！` in white + cyan gradient)
                and crisp 12px pixel-aliased subtitle (`绑定 OTP，收集安全印章即可领取多种奖励！`
                with yellow highlights).
"""
from __future__ import annotations

from pathlib import Path
import shutil
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import localize115_img_codec as codec
import patch_iconmark_badges as pim

OODLE_DLL = Path(r"D:\DNF\client\115US\DFO115US\oo2core_9_win64.dll")

ORIG_NPK = Path(r"D:\DNF\client\115US\DFO261006.zip\ImagePacks2\sprite_interface_securitycard.NPK")
CN_NPK = Path(r"D:\DNF\client\115CN\地下城与勇士：创新世纪\ImagePacks2\sprite_interface_securitycard.NPK")
TARGET_NPK = Path(r"D:\DNF\client\115US\DFO115US\ImagePacks2\sprite_interface_securitycard.NPK")
BACKUP_NPK = Path(r"d:\DNF project\service\115US服务端\runtime\ui-loc-backup-20261223\ImagePacks2\sprite_interface_securitycard.NPK")
AUDIT_DIR = Path(r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\scratch\security_banner_audit")

IMG_NAME = "sprite/interface/securitycard/securitywarning.img"
FONT_BOLD = r"C:\Windows\Fonts\Noto Sans SC Bold (TrueType).otf"
FONT_BOLD_FALLBACK = r"C:\Windows\Fonts\msyhbd.ttc"
FONT_SUB = r"C:\Windows\Fonts\simsun.ttc"


def build_clean_banner_bg(orig: Image.Image) -> Image.Image:
    """Rebuild clean 348x78 navy-blue halftone banner preserving exact border and chains."""
    arr = np.array(orig, dtype=np.uint8)
    h, w, _ = arr.shape
    assert (w, h) == (348, 78), f"unexpected size {w}x{h}"

    # Sample clean text-free right-side region (x=274..345, y=2..37) and mirror/tile across interior
    # Check median navy vertical gradient across clean vertical column x=68..74 (wait: inspect clean cols x=280..336)
    col_strip = arr[:, 284:320, :3].astype(np.float32)  # (78, 36, 3)
    # Build smooth row-by-row vertical navy gradient from the top-half clean background + mirror subtly
    grad_rgb = np.median(col_strip, axis=1)  # (78, 3)
    # For bottom rows where right chain enters (y>=38), sample left-side clean upper/mid gradient or clamp cleanly
    top_med = grad_rgb[3:36]
    # Fit gentle smooth gradient from y=2 (brighter navy) to y=75 (slightly deeper navy)
    clean_bg = np.zeros((h, w, 4), dtype=np.uint8)
    for y in range(h):
        if 2 <= y <= 36:
            rgb = grad_rgb[y]
        else:
            # Smoothly darken from y=36 to y=75 based on y=2..36 slope
            t = max(0.0, min(1.0, (y - 36) / 39.0))
            rgb = top_med[-1] * (1.0 - 0.14 * t)
        clean_bg[y, :, :3] = np.clip(rgb, 0, 255).astype(np.uint8)
        clean_bg[y, :, 3] = 255

    # Overlay subtle diagonal halftone diamond pattern copied from clean right-top region (x=280..344, y=4..36)
    # Extract luminance delta from clean halftone tile (280..344, 4..36)
    ht_patch = arr[4:36, 280:344, :3].astype(np.float32)
    ht_base = np.median(ht_patch, axis=1, keepdims=True)
    ht_delta = np.clip(ht_patch - ht_base, -18.0, 22.0)  # subtle texture only, no bright specks
    # Tile/blend subtle diamond halftone across the whole interior
    for y in range(2, h - 2):
        ty = (y - 2) % ht_delta.shape[0]
        for x in range(2, w - 2):
            tx = (x - 2) % ht_delta.shape[1]
            # Fade halftone softly near bottom subtitle band for maximum crispness
            fade = 1.0 if y < 52 else max(0.35, 1.0 - (y - 52) / 28.0)
            px = clean_bg[y, x, :3].astype(np.float32) + ht_delta[ty, tx] * fade
            clean_bg[y, x, :3] = np.clip(px, 0, 255).astype(np.uint8)

    # Restore exact continuous metallic chains seamlessly!
    # Left chain is a clean repeating diagonal chain going from (2,16) down-right to (62,75) (slope ~1.0).
    # Above y=55 (x=2..42), the chain is 100% text-free.
    # For the bottom segment (y=56..75) where English "Register" overlapped the chain,
    # clone the clean chain pixels shifted diagonally by (-20, -20) (exact link pitch!) so zero text bleeds and the chain is unbroken!
    yy, xx = np.mgrid[0:h, 0:w]
    d_left = np.abs((yy - 16) - (xx - 2) * (59.0 / 60.0))
    left_tube = (xx >= 2) & (xx <= 68) & (yy >= 12) & (yy <= 75) & (d_left <= 10.5)
    # Use original pixels for clean upper-left chain (y<=55)
    clean_left = left_tube & (yy <= 55)
    clean_bg[clean_left] = arr[clean_left]
    # Also keep bottom-most pure-chain edge below subtitle (y>=73)
    # For y=56..75 in left_tube, estimate chain opacity vs orig navy & copy shifted clean link
    bg_rgb = clean_bg[:, :, :3].astype(np.float32)
    orig_f = arr[:, :, :3].astype(np.float32)
    # Measure clean pitch along the left chain (search dx=dy in 16..28 for highest correlation on clean part y=36..54)
    best_p, best_err = 22, 1e18
    for p in range(15, 29):
        sub_a = arr[36:54, 22:40, :3].astype(np.float32)
        sub_b = arr[36 - p:54 - p, 22 - p:40 - p, :3].astype(np.float32)
        if sub_b.shape != sub_a.shape:
            continue
        err = float(np.mean(np.abs(sub_a - sub_b)))
        if err < best_err:
            best_err = err
            best_p = p
    print(f"  left chain detected link pitch={best_p}px (err={best_err:.2f})")
    for y in range(56, 76):
        for x in range(2, 69):
            if not left_tube[y, x]:
                continue
            sx, sy = x - best_p, y - best_p
            if sy >= 14 and sx >= 2 and sy <= 55 and sx <= 44:
                clean_bg[y, x, :3] = arr[sy, sx, :3]
            elif sy + best_p <= 75 and y >= 73:
                clean_bg[y, x, :3] = arr[y, x, :3]

    # Right chain goes diagonally from (345,38) down-left to (284,75) (slope -37/61).
    # Clean text-free upper-right segment is x>=325 or y<=54. Clone shifted clean link along (-dx, +dy) = (-22, +13)!
    d_right = np.abs((yy - 75) + (xx - 284) * (37.0 / 61.0))
    right_tube = (xx >= 278) & (xx <= 345) & (yy >= 34) & (yy <= 75) & (d_right <= 10.5)
    # Copy clean upper-right directly (y<=55 or x>=337)
    clean_right = right_tube & ((yy <= 55) | (xx >= 337))
    clean_bg[clean_right] = arr[clean_right]
    # Find clean pitch along right chain using pure-navy+chain region
    best_dx, best_dy, best_rerr = 22, -13, 1e18
    for dx in range(16, 28):
        dy = -int(round(dx * (37.0 / 61.0)))
        ya0, ya1 = 44, 55
        xa0, xa1 = 308, 326
        xb0, xb1 = xa0 + dx, xa1 + dx
        yb0, yb1 = ya0 + dy, ya1 + dy
        if xb1 <= 345 and yb0 >= 34 and yb1 <= 55:
            err = float(np.mean(np.abs(arr[ya0:ya1, xa0:xa1, :3].astype(np.float32) - arr[yb0:yb1, xb0:xb1, :3].astype(np.float32))))
            if err < best_rerr:
                best_rerr = err
                best_dx, best_dy = dx, dy
    print(f"  right chain detected pitch=({best_dx},{best_dy}) (err={best_rerr:.2f})")
    for y in range(56, 76):
        for x in range(278, 338):
            if not right_tube[y, x]:
                continue
            sx, sy = x + best_dx, y + best_dy
            if sx <= 345 and 34 <= sy <= 55:
                clean_bg[y, x, :3] = arr[sy, sx, :3]
            else:
                sx2, sy2 = x + best_dx * 2, y + best_dy * 2
                if sx2 <= 345 and 34 <= sy2 <= 55:
                    clean_bg[y, x, :3] = arr[sy2, sx2, :3]

    # Blend chains softly at their outer tube boundary with original background? Keep crisp!
    # Also restore exact 2px outer border & bevel from original
    clean_bg[0:2, :, :] = arr[0:2, :, :]
    clean_bg[h - 2:h, :, :] = arr[h - 2:h, :, :]
    clean_bg[:, 0:2, :] = arr[:, 0:2, :]
    clean_bg[:, w - 2:w, :] = arr[:, w - 2:w, :]

    # Re-ensure bottom corners remain neat dark bevel
    return Image.fromarray(clean_bg, mode="RGBA")


def draw_gradient_segment(base: Image.Image, text: str, font: ImageFont.FreeTypeFont, x: int, y: int,
                          top_rgb=(32, 248, 220), bot_rgb=(0, 196, 255), glow=True) -> int:
    """Draw a crisp title text segment with optional subtle cyan glow + dark drop shadow."""
    # Measure exact mask
    tmp = Image.new("L", base.size, 0)
    td = ImageDraw.Draw(tmp)
    td.text((x, y), text, font=font, fill=255)
    bbox = tmp.getbbox()
    if bbox is None:
        return x

    # Dark drop shadow (1, 2) + (2, 2)
    sh = Image.new("L", base.size, 0)
    sd = ImageDraw.Draw(sh)
    sd.text((x + 1, y + 2), text, font=font, fill=210)
    sd.text((x + 2, y + 2), text, font=font, fill=140)
    sh_rgba = Image.new("RGBA", base.size, (4, 8, 18, 0))
    sh_rgba.putalpha(sh)
    base.alpha_composite(sh_rgba)

    if glow:
        gl = tmp.filter(ImageFilter.GaussianBlur(radius=1.8))
        gl_arr = np.array(gl, dtype=np.float32) * 0.45
        gl_rgba = Image.new("RGBA", base.size, (0, 225, 225, 0))
        gl_rgba.putalpha(Image.fromarray(np.clip(gl_arr, 0, 255).astype(np.uint8), mode="L"))
        base.alpha_composite(gl_rgba)

    # Vertical gradient fill
    y0, y1 = bbox[1], max(bbox[1] + 1, bbox[3] - 1)
    grad = np.zeros((base.height, base.width, 4), dtype=np.uint8)
    for row in range(y0, bbox[3]):
        t = (row - y0) / float(y1 - y0)
        r = int(round(top_rgb[0] * (1 - t) + bot_rgb[0] * t))
        g = int(round(top_rgb[1] * (1 - t) + bot_rgb[1] * t))
        b = int(round(top_rgb[2] * (1 - t) + bot_rgb[2] * t))
        grad[row, :, 0] = r
        grad[row, :, 1] = g
        grad[row, :, 2] = b
    grad[:, :, 3] = np.array(tmp)
    base.alpha_composite(Image.fromarray(grad, mode="RGBA"))
    return int(round(td.textlength(text, font=font))) + x


def draw_title_line(base: Image.Image, segments, font: ImageFont.FreeTypeFont, y: int) -> None:
    d = ImageDraw.Draw(base)
    total_w = sum(int(round(d.textlength(t, font=font))) for t, _ in segments)
    cx = (base.width - total_w) // 2
    cur_x = cx
    for text, kind in segments:
        if kind == "white":
            cur_x = draw_gradient_segment(base, text, font, cur_x, y,
                                          top_rgb=(255, 255, 255), bot_rgb=(232, 240, 248), glow=False)
        else:
            cur_x = draw_gradient_segment(base, text, font, cur_x, y,
                                          top_rgb=(36, 250, 224), bot_rgb=(0, 198, 252), glow=True)


def draw_crisp_subtitle(base: Image.Image, segments, font: ImageFont.FreeTypeFont, y: int) -> None:
    """Render 12px pixel-aliased bitmap subtitle with crisp 1px black outline (zero blur)."""
    # Force non-antialiased 1-bit rendering for razor-sharp small Chinese glyphs
    d_meas = ImageDraw.Draw(Image.new("1", (1, 1), 0))
    total_w = sum(int(round(d_meas.textlength(t, font=font))) for t, _ in segments)
    assert total_w <= 278, f"subtitle too wide: {total_w}px (max 278px to stay clear of chains)"
    x0 = (base.width - total_w) // 2
    print(f"  subtitle total_w={total_w}px, x={x0}..{x0 + total_w}")

    # Combined 1-bit mask for solid 1px black outline
    all_mask = Image.new("1", base.size, 0)
    md = ImageDraw.Draw(all_mask)
    cur_x = x0
    seg_masks = []
    for text, color in segments:
        sm = Image.new("1", base.size, 0)
        sd = ImageDraw.Draw(sm)
        sd.fontmode = "1"
        sd.text((cur_x, y), text, font=font, fill=1)
        md.fontmode = "1"
        md.text((cur_x, y), text, font=font, fill=1)
        seg_masks.append((sm, color))
        cur_x += int(round(d_meas.textlength(text, font=font)))

    # 4- + diagonal-connected 1px solid black outline
    m_arr = np.array(all_mask, dtype=bool)
    out_arr = np.zeros((base.height, base.width, 4), dtype=np.uint8)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            if dx == 0 and dy == 0:
                continue
            shifted = np.zeros_like(m_arr)
            sy0 = max(0, dy)
            sy1 = base.height + min(0, dy)
            sx0 = max(0, dx)
            sx1 = base.width + min(0, dx)
            shifted[sy0:sy1, sx0:sx1] = m_arr[sy0 - dy:sy1 - dy, sx0 - dx:sx1 - dx]
            out_arr[shifted] = (0, 0, 0, 255)

    for sm, color in seg_masks:
        sa = np.array(sm, dtype=bool)
        out_arr[sa] = (color[0], color[1], color[2], 255)

    base.alpha_composite(Image.fromarray(out_arr, mode="RGBA"))


def main() -> None:
    if not BACKUP_NPK.exists():
        BACKUP_NPK.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ORIG_NPK, BACKUP_NPK)
        print(f"Backed up {ORIG_NPK.name} -> {BACKUP_NPK}")

    us_raw = codec.read_npk_entry(ORIG_NPK, IMG_NAME)
    cn_raw = codec.read_npk_entry(CN_NPK, IMG_NAME)
    assert us_raw and cn_raw
    oodle = pim.OodleCodec(OODLE_DLL)
    _, us_ents = pim.parse_v2_raw(us_raw)
    _, cn_ents = pim.parse_v2_raw(cn_raw)

    # Frame 2: 1:1 official CN `奖励`
    before_f2 = pim.decode_entry_rgba(us_ents[2], oodle)
    after_f2 = pim.decode_entry_rgba(cn_ents[2], oodle)
    assert before_f2 and after_f2 and after_f2.size == before_f2.size, f"f2 size mismatch"

    # Frame 3: High-precision Chinese banner
    before_f3 = pim.decode_entry_rgba(us_ents[3], oodle)
    assert before_f3
    canvas = build_clean_banner_bg(before_f3)

    font_path = FONT_BOLD if Path(FONT_BOLD).exists() else FONT_BOLD_FALLBACK
    title_font = ImageFont.truetype(font_path, 21)
    sub_font = ImageFont.truetype(FONT_SUB, 12)

    draw_title_line(canvas, [("提升", "white"), ("账号安全！", "cyan")], title_font, y=2)
    draw_title_line(canvas, [("领取", "white"), ("丰厚奖励！", "cyan")], title_font, y=27)
    draw_crisp_subtitle(
        canvas,
        [
            ("绑定 ", (255, 255, 255)),
            ("OTP", (255, 232, 0)),
            ("，收集", (255, 255, 255)),
            ("安全印章", (255, 232, 0)),
            ("即可领取多种奖励！", (255, 255, 255)),
        ],
        sub_font,
        y=60,
    )
    after_f3 = canvas

    # Patch IMG losslessly (ARGB8888+zlib, exact v2, 4 frames, strict round-trip check)
    patched_img = codec.patch_img_frames(us_raw, {2: after_f2, 3: after_f3})
    _, ver_ents = pim.parse_v2_raw(patched_img)
    assert len(ver_ents) == 4
    assert np.array_equal(np.array(pim.decode_entry_rgba(ver_ents[2], oodle)), np.array(after_f2))
    assert np.array_equal(np.array(pim.decode_entry_rgba(ver_ents[3], oodle)), np.array(after_f3))
    print(f"Patched securitywarning.img OK: {len(us_raw):,}B -> {len(patched_img):,}B (4 frames round-trip verified)")

    # Write NPK atomically
    codec.write_npk_atomic(ORIG_NPK, {IMG_NAME: patched_img}, TARGET_NPK)
    print(f"DEPLOYED ATOMICALLY: {TARGET_NPK} ({TARGET_NPK.stat().st_size:,}B)")

    # Visual verification sheet (2x NEAREST)
    AUDIT_DIR.mkdir(parents=True, exist_ok=True)
    sheet_w = max(348 * 2 + 24, 83 * 2 * 2 + 40)
    sheet_h = 34 * 2 + 26 + (78 * 2 + 26) * 2 + 20
    sheet = Image.new("RGBA", (sheet_w, sheet_h), (24, 26, 32, 255))
    dr = ImageDraw.Draw(sheet)
    dr.text((12, 4), "BEFORE f2 (Reward) -> AFTER f2 (1:1 CN)", fill=(220, 220, 170, 255))
    sheet.alpha_composite(before_f2.resize((before_f2.width * 2, before_f2.height * 2), Image.NEAREST), (12, 22))
    sheet.alpha_composite(after_f2.resize((after_f2.width * 2, after_f2.height * 2), Image.NEAREST), (12 + 83 * 2 + 24, 22))

    y_f3 = 22 + 34 * 2 + 14
    dr.text((12, y_f3), "BEFORE f3 (348x78)", fill=(255, 210, 140, 255))
    sheet.alpha_composite(before_f3.resize((348 * 2, 78 * 2), Image.NEAREST), (12, y_f3 + 18))

    y_f3a = y_f3 + 18 + 78 * 2 + 14
    dr.text((12, y_f3a), "AFTER f3 (348x78, 2x NEAREST)", fill=(140, 255, 190, 255))
    sheet.alpha_composite(after_f3.resize((348 * 2, 78 * 2), Image.NEAREST), (12, y_f3a + 18))

    out_path = AUDIT_DIR / "secwarn_ba.png"
    sheet.save(out_path)
    print(f"Saved {out_path}")


if __name__ == "__main__":
    main()
