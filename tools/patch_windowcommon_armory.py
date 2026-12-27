#!/usr/bin/env python3
"""Restore missing '装备库' label on Inventory right-side button (windowcommon.img[655..658]).

Root cause:
- In 115CN, ui/inventory/item_pocket.xui renders '装备库' dynamically via ButtonName,
  so CN's windowcommon.img[655..658] has a blank bottom text region.
- In 115US, ui/inventory/item_pocket.xui has no ButtonName on ID="STR:EquipmentJournal"
  and relies on baked bitmap text in windowcommon.img[655..658].
- Copying 115CN's blank 655..658 frames left the 2nd button label empty.

Fix:
- Keep all other Stage-3 localized frames from live sprite_interface.NPK.
- Use 115CN's clean text-free windowcommon.img[655..658] as idempotent base canvases.
- Stamp 1-bit pixel-aliased 12px SimSun '装备库' (fontmode="1", zero blur) using exact
  foreground RGBA values and baseline measured from live sibling frames 648..651.
- Patch losslessly as ARGB8888 + zlib (IMG v2, 680 frames), rebuild & verify NpkIndex.etc,
  and render a 3x NEAREST side-by-side verification sheet.
"""

from __future__ import annotations

import shutil
import sys
from pathlib import Path
from typing import Dict, List, Tuple

from PIL import Image, ImageDraw, ImageFont

TOOLS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS_DIR))
import localize115_img_codec as codec  # noqa: E402

LIVE_NPK = Path(r"D:\DNF\client\115US\DFO115US\ImagePacks2\sprite_interface.NPK")
CN_NPK = Path(r"D:\DNF\client\115CN\地下城与勇士：创新世纪\ImagePacks2\sprite_interface.NPK")
ORIG_NPK = Path(r"D:\DNF\client\115US\DFO261006.zip\ImagePacks2\sprite_interface.NPK")
BACKUP_NPK = Path(r"d:\DNF project\service\115US服务端\runtime\ui-loc-backup-20261223\ImagePacks2\sprite_interface.NPK")
IMG_NAME = "sprite/interface/windowcommon.img"
FONT_PATH = Path(r"C:\Windows\Fonts\simsun.ttc")
LABEL_TEXT = "装备库"
VERIFY_PNG = Path(
    r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\scratch\hud_fix\windowcommon_armory_verify.png"
)

# Exact measured specs from live sibling frames 648..651 ('装备模拟')
STATE_SPECS: List[Tuple[int, str, int, Tuple[int, int, int, int]]] = [
    (655, "Up",      32, (185, 148,  96, 255)),
    (656, "Over",    32, (227, 212, 154, 255)),
    (657, "Down",    33, (227, 212, 154, 255)),
    (658, "Disable", 32, (140, 140, 140, 255)),
]


def render_1bit_glyph_mask(text: str, font_path: Path, size: int = 12) -> Image.Image:
    """Render tight-cropped 1-bit pixel-aliased glyph mask (zero anti-aliasing)."""
    font = ImageFont.truetype(str(font_path), size)
    canvas = Image.new("1", (64, 24), 0)
    draw = ImageDraw.Draw(canvas)
    draw.fontmode = "1"
    draw.text((0, 0), text, fill=1, font=font)
    bbox = canvas.getbbox()
    if bbox is None:
        raise RuntimeError(f"Rendered empty mask for {text!r}")
    cropped = canvas.crop(bbox)
    return cropped


def stamp_mask(base: Image.Image, mask: Image.Image, x_left: int, y_top: int,
               rgba: Tuple[int, int, int, int]) -> Image.Image:
    out = base.convert("RGBA").copy()
    mw, mh = mask.size
    mpx = mask.load()
    for gy in range(mh):
        for gx in range(mw):
            if mpx[gx, gy]:
                out.putpixel((x_left + gx, y_top + gy), rgba)
    return out


def build_verify_sheet(live_img_after: codec.ImgFile, cn_img: codec.ImgFile, out_path: Path) -> None:
    """Build 3x NEAREST visual verification sheet comparing 5 rows x 4 states."""
    scale = 3
    cw, ch = 45, 51
    pad = 8
    label_w = 135
    header_h = 26

    rows = [
        ("315..318 百科辞典", live_img_after, [315, 316, 317, 318]),
        ("655..658 BEFORE(CN)", cn_img,       [655, 656, 657, 658]),
        ("655..658 AFTER(装备库)", live_img_after, [655, 656, 657, 658]),
        ("648..651 装备模拟", live_img_after, [648, 649, 650, 651]),
        ("609..612 冒险图鉴", live_img_after, [609, 610, 611, 612]),
    ]
    col_names = ["Up", "Over", "Down (+1px)", "Disable"]

    cell_w = cw * scale
    cell_h = ch * scale
    total_w = label_w + len(col_names) * (cell_w + pad) + pad
    total_h = header_h + len(rows) * (cell_h + pad) + pad

    sheet = Image.new("RGBA", (total_w, total_h), (28, 30, 36, 255))
    draw = ImageDraw.Draw(sheet)
    ui_font = ImageFont.truetype(str(FONT_PATH), 14)

    for ci, cname in enumerate(col_names):
        cx = label_w + ci * (cell_w + pad) + 4
        draw.text((cx, 6), cname, fill=(230, 230, 230, 255), font=ui_font)

    for ri, (rlabel, img_obj, idxs) in enumerate(rows):
        ry = header_h + ri * (cell_h + pad)
        draw.text((8, ry + cell_h // 2 - 8), rlabel, fill=(220, 220, 220, 255), font=ui_font)
        for ci, idx in enumerate(idxs):
            frame = img_obj.decode_frame_canvas(idx).convert("RGBA")
            up = frame.resize((cell_w, cell_h), Image.Resampling.NEAREST)
            cx = label_w + ci * (cell_w + pad)
            # Checker/dark tile behind transparent corners
            tile = Image.new("RGBA", (cell_w, cell_h), (16, 18, 22, 255))
            tile.alpha_composite(up)
            sheet.alpha_composite(tile, (cx, ry))
            draw.rectangle([cx - 1, ry - 1, cx + cell_w, ry + cell_h], outline=(70, 75, 90, 255))

    out_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out_path)


def main() -> int:
    # 1. Ensure original baseline backup exists (read-only ORIG_NPK untouched)
    if not BACKUP_NPK.exists():
        BACKUP_NPK.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ORIG_NPK, BACKUP_NPK)
        print(f"Backed up original NPK -> {BACKUP_NPK}")
    else:
        print(f"Backup already exists: {BACKUP_NPK}")

    # 2. Read live IMG (preserves all other 676 localized frames) & CN IMG (clean blank 655..658)
    live_raw = codec.read_npk_entry(LIVE_NPK, IMG_NAME)
    cn_raw = codec.read_npk_entry(CN_NPK, IMG_NAME)
    if live_raw is None:
        raise FileNotFoundError(f"{IMG_NAME} not found in {LIVE_NPK}")
    if cn_raw is None:
        raise FileNotFoundError(f"{IMG_NAME} not found in {CN_NPK}")

    live_img = codec.parse_img(live_raw)
    cn_img = codec.parse_img(cn_raw)
    print(f"Live {IMG_NAME}: v{live_img.version}, frames={len(live_img.frames)}")
    print(f"CN   {IMG_NAME}: v{cn_img.version}, frames={len(cn_img.frames)}")

    # 3. Render 1-bit crisp SimSun 12px mask for '装备库'
    mask = render_1bit_glyph_mask(LABEL_TEXT, FONT_PATH, size=12)
    gw, gh = mask.size
    print(f"Glyph mask {LABEL_TEXT!r}: size=({gw}, {gh})")
    assert gw <= 39, f"Glyph width {gw} exceeds max 39px"
    assert gh == 12, f"Glyph height {gh} != 12px"
    x_left = (45 - gw) // 2
    print(f"Horizontal placement: x_left={x_left}..{x_left + gw - 1} (canvas w=45)")

    # 4. Stamp onto clean text-free CN 655..658 canvases
    replacements: Dict[int, Image.Image] = {}
    for idx, state_name, y_top, rgba in STATE_SPECS:
        base = cn_img.decode_frame_canvas(idx).convert("RGBA")
        assert base.size == (45, 51), f"Frame {idx} unexpected size {base.size}"
        patched = stamp_mask(base, mask, x_left, y_top, rgba)
        replacements[idx] = patched
        print(f"Prepared frame {idx} ({state_name}): y={y_top}..{y_top + gh - 1}, rgba={rgba}")

    # 5. Patch live IMG losslessly with round-trip verification
    patched_raw = codec.patch_img_frames(live_raw, replacements, verify=True)
    patched_img = codec.parse_img(patched_raw)
    assert patched_img.version == live_img.version, "IMG version changed!"
    assert len(patched_img.frames) == len(live_img.frames), "Frame count changed!"
    print(
        f"Patched IMG verified: v{patched_img.version}, frames={len(patched_img.frames)}, "
        f"bytes {len(live_raw)} -> {len(patched_raw)}"
    )

    # 6. Atomically write updated sprite_interface.NPK
    codec.write_npk_atomic(LIVE_NPK, {IMG_NAME: patched_raw}, LIVE_NPK)
    print(f"Atomically updated {LIVE_NPK}")

    # 7. Re-read from disk and build 3x NEAREST verification sheet
    after_raw = codec.read_npk_entry(LIVE_NPK, IMG_NAME)
    assert after_raw is not None
    after_img = codec.parse_img(after_raw)
    assert len(after_img.frames) == 680
    build_verify_sheet(after_img, cn_img, VERIFY_PNG)
    print(f"Saved verification sheet: {VERIFY_PNG}")

    # 8. Rebuild & verify NpkIndex.etc
    img_dir = LIVE_NPK.parent
    rebuild_stats = codec.rebuild_npk_index(img_dir)
    print(f"Rebuilt NpkIndex.etc: {rebuild_stats}")
    verify_stats = codec.verify_npk_index(img_dir)
    print(f"Verified NpkIndex.etc: {verify_stats}")
    mismatches = verify_stats.get("mismatches", [])
    assert mismatches == [], f"NpkIndex mismatches: {mismatches}"

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
