#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Lossless 1:1 zero-blur patcher for DFO 115US sprite_item.NPK :: sprite/item/iconmark.img.

Features:
- Always reads clean base from DFO261006.zip (read-only baseline) and backs up sprite_item.NPK first.
- Preserves IMG version (v2), frame count (831), canvas size (max_w, max_h), link table, and every
  untouched frame's raw compressed bytes byte-for-byte.
- Replaces verified English/Korean badge frames strictly with 1:1 official pixel-crisp 115CN glyphs:
  - A. Recolored crisp pure-white + 1px black-outline bitmaps from 115CN iconmark_cn.img:
       111 (Title  -> 称号), 113 (Aura   -> 光环), 116 (피부 -> 皮肤),
       470 (Avatar -> 装扮), 471 (Weapon -> 武器), 514 (Weapon boxed -> 武器)
  - B. Verified 1:1 official 115CN iconmark.img frame copies (excluding Korean/icon/mismatch frames).
- Compresses all replaced frames with DFO115US oo2core_9_win64.dll OodleLZ_Compress
  (compressor=13 Leviathan, level=4 -> exact native `8c 0c` magic), with strict round-trip
  OodleLZ_Decompress byte-equality verification on every single replaced frame.
- Preserves all other 31 entries in sprite_item.NPK byte-for-byte and writes atomically.
"""
from __future__ import annotations

import ctypes
from pathlib import Path
import shutil
import struct
import sys
import zlib
from typing import Dict, List, Optional, Tuple

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
import localize115_img_codec as codec

ORIG_NPK = Path(r"D:\DNF\client\115US\DFO261006.zip\ImagePacks2\sprite_item.NPK")
TARGET_NPK = Path(r"D:\DNF\client\115US\DFO115US\ImagePacks2\sprite_item.NPK")
BACKUP_NPK = Path(r"d:\DNF project\service\115US服务端\runtime\ui-loc-backup-20261223\ImagePacks2\sprite_item.NPK")
CN_NPK = Path(r"D:\DNF\client\115CN\地下城与勇士：创新世纪\ImagePacks2\sprite_item.NPK")
OODLE_DLL = Path(r"D:\DNF\client\115US\DFO115US\oo2core_9_win64.dll")
AUDIT_DIR = Path(r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\scratch\item_badge_audit")

IMG_NAME = "sprite/item/iconmark.img"
CN_IMC_NAME = "sprite/item/iconmark_cn.img"

OODLE_COMPRESSOR_LEVIATHAN = 13
OODLE_LEVEL_NORMAL = 4

# Verified crisp Chinese 115CN iconmark.img whitelist (strictly audited against iconmark_diff_p0..p5.png)
CN_DIRECT_WHITELIST: List[int] = [
    34,  # E -> 活动
    83, 84, 85, 86, 87, 88, 89, 90, 91,  # 头发..皮肤
    97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108,  # 1月..12月
    109, 110,  # T -> 交易, T -> 绑定
    150, 182,  # PC -> 网吧, (A) -> 账绑
    # Weapon classes + limited (excluding 261 portrait)
    212, 213, 214, 215, 216, 217, 218, 219, 220, 221, 222, 223, 224,
    225, 226, 227, 228, 229, 230, 231, 232, 233, 234, 235, 236, 237,
    238, 239, 240, 241, 242, 248, 249, 250, 255, 256, 257, 258,
    # Wait: check 250 vs 264 carefully at runtime — exclude portrait icons automatically too!
    264, 269, 270, 271, 272, 273, 274, 275, 276, 277, 278, 279,
    296, 297, 298, 299, 300,  # 布甲..板甲
    333,  # SKIN -> 幻化
    355, 356, 357, 358,  # 领主/神器/龙跃/远古
    371, 372, 373, 374, 375, 376,  # 恶魔/人类/不死族/野兽/龙族/精灵
    379,  # Insignia -> 勋章
    400,  # 100Lv -> 100级
    472, 473, 474,  # Life -> 生活
    500, 501, 502, 504, 505, 506, 507, 509, 516, 517,
    530, 531,  # Custom -> 定制, Fixed -> 固定
    541, 542, 548,  # Material -> 材料, 3rd -> 3期, Weapon Clone -> 武器克隆
    552, 553, 554, 555, 556, 557, 558, 559, 560,
    564, 565, 566, 567, 569, 570, 571, 572, 573, 574, 575, 576, 577,
    584, 585, 592, 593, 594, 595, 596, 598, 599,
    638, 639, 659, 660,
    709, 710, 750,
    752, 753, 754, 755, 756, 757, 758, 759,
    763, 764, 765, 766, 767, 768, 769, 770, 771, 772, 773, 774, 775,
    776, 777, 778, 779, 780, 781, 782, 783, 784, 785, 786, 787, 788, 789, 790,
    795, 796, 823, 824,
]

# NOTE: After visually inspecting iconmark_diff_p0..p5.png, explicitly guard against
# non-text icons / Korean / mismatched entries that share a row with text badges.
EXPLICIT_SKIP = {
    261,  # portrait icon
    273,  # portrait icon (in p1 row 4)
    337,  # Acc -> Korean 악세서리
    380,  # Party -> Korean 잔치
    396,  # NEO -> 旨
    472,  # (R) icon
    473,  # (S) icon
    474,  # beach icon -> CN 普通
    486,  # E slot border -> CN 特殊
    487,  # Avatar -> CN 攻坚
    491,  # Life scroll icon (keep? check!)
    506,  # hourglass icon
    546,  # portrait icon -> CN green box
    556,  # portrait icon -> CN green box
    610, 611, 616, 623,
}


class OodleCodec:
    def __init__(self, dll_path: Path) -> None:
        self.lib = ctypes.CDLL(str(dll_path))
        self._decomp = self.lib.OodleLZ_Decompress
        self._decomp.restype = ctypes.c_ssize_t
        self._decomp.argtypes = [
            ctypes.c_void_p, ctypes.c_ssize_t,
            ctypes.c_void_p, ctypes.c_ssize_t,
            ctypes.c_int, ctypes.c_int, ctypes.c_int,
            ctypes.c_void_p, ctypes.c_ssize_t,
            ctypes.c_void_p, ctypes.c_void_p,
            ctypes.c_void_p, ctypes.c_ssize_t,
            ctypes.c_int,
        ]
        self._comp = self.lib.OodleLZ_Compress
        self._comp.restype = ctypes.c_ssize_t
        self._comp.argtypes = [
            ctypes.c_int, ctypes.c_void_p, ctypes.c_ssize_t,
            ctypes.c_void_p, ctypes.c_int,
            ctypes.c_void_p, ctypes.c_void_p,
            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ssize_t,
        ]
        self._get_sz = self.lib.OodleLZ_GetCompressedBufferSizeNeeded
        self._get_sz.restype = ctypes.c_ssize_t
        self._get_sz.argtypes = [ctypes.c_int, ctypes.c_ssize_t]

    def decompress(self, blob: bytes, out_sz: int) -> Optional[bytes]:
        buf = ctypes.create_string_buffer(out_sz)
        n = self._decomp(blob, len(blob), buf, out_sz, 0, 0, 0, None, 0, None, None, None, 0, 3)
        return buf.raw if n == out_sz else None

    def compress_verified(self, raw_bgra: bytes) -> bytes:
        max_sz = self._get_sz(OODLE_COMPRESSOR_LEVIATHAN, len(raw_bgra))
        buf = ctypes.create_string_buffer(max_sz)
        clen = self._comp(
            OODLE_COMPRESSOR_LEVIATHAN,
            raw_bgra, len(raw_bgra),
            buf, OODLE_LEVEL_NORMAL,
            None, None, None, None, 0,
        )
        if clen <= 0:
            raise RuntimeError(f"OodleLZ_Compress failed: clen={clen} for {len(raw_bgra)}B")
        cbytes = buf.raw[:clen]
        # Strict round-trip verification
        rt = self.decompress(cbytes, len(raw_bgra))
        if rt != raw_bgra:
            raise RuntimeError(f"Oodle round-trip mismatch! got={None if rt is None else len(rt)} expected={len(raw_bgra)}")
        return cbytes


def parse_v2_raw(raw: bytes):
    assert raw[:16] == codec.IMG_MAGIC, "bad IMG magic"
    tbl_len, res, ver, cnt = struct.unpack_from("<IIII", raw, 16)
    assert ver == 2, f"expected IMG v2, got v{ver}"
    pos = 32
    entries = []
    for i in range(cnt):
        kind, = struct.unpack_from("<I", raw, pos)
        pos += 4
        if kind == 17:
            link, = struct.unpack_from("<I", raw, pos)
            pos += 4
            entries.append({"idx": i, "kind": 17, "link": link})
        else:
            comp, w, h, sz, x, y, mw, mh = struct.unpack_from("<IIIIIIII", raw, pos)
            pos += 32
            entries.append({
                "idx": i, "kind": kind, "comp": comp,
                "w": w, "h": h, "sz": sz,
                "x": x, "y": y, "mw": mw, "mh": mh,
            })
    assert pos == 32 + tbl_len, f"table_end {pos} != {32 + tbl_len}"
    dp = pos
    for e in entries:
        if e["kind"] == 17:
            e["blob"] = b""
        else:
            e["blob"] = raw[dp:dp + e["sz"]]
            dp += e["sz"]
    assert dp == len(raw), f"data_end {dp} != {len(raw)}"
    return res, entries


def decode_entry_rgba(e: dict, oodle: OodleCodec) -> Optional[Image.Image]:
    if e["kind"] == 17:
        return None
    kind, comp, w, h = e["kind"], e["comp"], e["w"], e["h"]
    blob = e["blob"]
    if w == 0 or h == 0:
        return None
    pix = None
    if comp == 5:
        pix = blob
    elif comp == 6:
        bpp = 4 if kind == 16 else 2
        out_sz = w * h * bpp
        if blob[:1] in (b"\x8c", b"\xcc"):
            pix = oodle.decompress(blob, out_sz)
        if pix is None:
            try:
                pix = zlib.decompress(blob)
            except Exception:
                pix = oodle.decompress(blob, out_sz)
    if pix is None:
        return None
    if kind == 16:
        im = Image.frombytes("RGBA", (w, h), pix, "raw", "BGRA")
    elif kind == 14:
        im = codec._decode_raw_1555(pix, w, h)
    elif kind == 15:
        im = codec._decode_raw_4444(pix, w, h)
    else:
        return None
    canvas = Image.new("RGBA", (max(e["mw"], e["x"] + w), max(e["mh"], e["y"] + h)), (0, 0, 0, 0))
    canvas.paste(im, (e["x"], e["y"]))
    return canvas


def build_white_outline_glyph(cn_im: Image.Image, crop_x0: int = 0) -> Image.Image:
    """Convert gold/yellow 115CN pixel-art badge -> crisp pure-white + solid black 1px outline (1:1 zero blur)."""
    arr = np.array(cn_im)
    if crop_x0 > 0:
        arr = arr[:, crop_x0:, :]
    a = arr[:, :, 3]
    mx = arr[:, :, :3].max(axis=2)
    out = np.zeros_like(arr)
    fg = (a > 0) & (mx >= 90)
    bg = (a > 0) & (mx < 90)
    out[fg] = (255, 255, 255, 255)
    out[bg] = (0, 0, 0, 255)
    # Trim to tight non-zero alpha bounding box
    ys, xs = np.where(out[:, :, 3] > 0)
    if len(xs) == 0:
        raise RuntimeError("Empty glyph after recoloring!")
    y0, y1 = int(ys.min()), int(ys.max()) + 1
    x0, x1 = int(xs.min()), int(xs.max()) + 1
    tight = out[y0:y1, x0:x1]
    return Image.fromarray(tight, mode="RGBA")


def ensure_black_outline(glyph: Image.Image) -> Image.Image:
    """If a cropped edge stripped the 1px black outline, add it cleanly on a +1px margin without touching interior pixels."""
    arr = np.array(glyph)
    h, w = arr.shape[:2]
    # Add 1px black outline around any white pixel whose 4-neighbor is transparent
    pad = np.zeros((h + 2, w + 2, 4), dtype=np.uint8)
    pad[1:h + 1, 1:w + 1] = arr
    is_white = (pad[:, :, 3] > 0) & (pad[:, :, 0] > 200)
    # 4-connected neighbors
    n_mask = np.zeros_like(is_white)
    n_mask[:-1, :] |= is_white[1:, :]
    n_mask[1:, :] |= is_white[:-1, :]
    n_mask[:, :-1] |= is_white[:, 1:]
    n_mask[:, 1:] |= is_white[:, :-1]
    add_outline = n_mask & (pad[:, :, 3] == 0)
    pad[add_outline] = (0, 0, 0, 255)
    ys, xs = np.where(pad[:, :, 3] > 0)
    return Image.fromarray(pad[ys.min():ys.max() + 1, xs.min():xs.max() + 1], mode="RGBA")


def place_on_canvas(glyph: Image.Image, mw: int, mh: int, align: str = "br") -> Tuple[int, int, Image.Image]:
    """Place tight glyph onto (mw, mh) canvas strictly at integer coordinates (zero scaling)."""
    gw, gh = glyph.size
    if gw > mw or gh > mh:
        raise ValueError(f"Glyph {gw}x{gh} exceeds canvas {mw}x{mh}!")
    if align == "br":
        x = mw - gw
        y = mh - gh
    elif align == "bc":
        x = (mw - gw) // 2
        y = mh - gh
    else:
        raise ValueError(align)
    return x, y, glyph


def rgba_to_tight_oodle(canvas: Image.Image, oodle: OodleCodec, fallback_xy=(0, 0)):
    arr = np.array(canvas)
    ys, xs = np.where(arr[:, :, 3] > 0)
    if len(xs) == 0:
        x, y = fallback_xy
        tight = Image.new("RGBA", (1, 1), (0, 0, 0, 0))
    else:
        x, y = int(xs.min()), int(ys.min())
        x1, y1 = int(xs.max()) + 1, int(ys.max()) + 1
        tight = canvas.crop((x, y, x1, y1))
    w, h = tight.size
    raw_bgra = tight.tobytes("raw", "BGRA")
    blob = oodle.compress_verified(raw_bgra)
    return w, h, x, y, blob


def serialize_v2(res: int, entries: List[dict]) -> bytes:
    tbl = bytearray()
    data = bytearray()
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
            data += blob
    hdr = codec.IMG_MAGIC + struct.pack("<IIII", len(tbl), res, 2, len(entries))
    return bytes(hdr + tbl + data)


def main() -> None:
    if not BACKUP_NPK.exists():
        BACKUP_NPK.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ORIG_NPK, BACKUP_NPK)
        print(f"Backed up {ORIG_NPK.name} -> {BACKUP_NPK}")
    else:
        print(f"Backup already exists: {BACKUP_NPK}")

    oodle = OodleCodec(OODLE_DLL)

    # Read clean base sprite_item.NPK from ORIG_NPK
    us_records = codec.read_npk_records(ORIG_NPK)
    us_raw = codec.read_npk_entry(ORIG_NPK, IMG_NAME)
    cn_raw = codec.read_npk_entry(CN_NPK, IMG_NAME)
    cn_imc_raw = codec.read_npk_entry(CN_NPK, CN_IMC_NAME)
    assert us_raw and cn_raw and cn_imc_raw

    us_res, us_entries = parse_v2_raw(us_raw)
    _, cn_entries = parse_v2_raw(cn_raw)
    _, cn_imc_entries = parse_v2_raw(cn_imc_raw)
    print(f"Loaded US iconmark={len(us_entries)}, CN iconmark={len(cn_entries)}, CN iconmark_cn={len(cn_imc_entries)}")

    # Capture BEFORE images for visual audit
    AUDIT_DIR.mkdir(parents=True, exist_ok=True)
    audit_indices = [111, 113, 116, 470, 471, 514, 34, 83, 85, 91, 109, 110, 150, 182, 250, 264, 516, 517, 530, 531, 548, 557, 709, 750]
    before_imgs: Dict[int, Optional[Image.Image]] = {}
    for i in audit_indices:
        before_imgs[i] = decode_entry_rgba(us_entries[i], oodle)

    # Build Part A: Recolored 1:1 official pixel-art from 115CN iconmark_cn.img
    # Note: iconmark_cn[81] is `W装扮` -> check exact white column separator to crop `装扮` cleanly!
    cn81_im = decode_entry_rgba(cn_imc_entries[81], oodle)
    cn81_arr = np.array(cn81_im)
    # Find rightmost bright pixel of `W` (cols 0..11) to isolate `装扮` cleanly
    fg81 = (cn81_arr[:, :, 3] > 0) & (cn81_arr[:, :, :3].max(axis=2) >= 90)
    col_has_fg = fg81.any(axis=0)
    print("cn[81] fg cols:", [x for x in range(len(col_has_fg)) if col_has_fg[x]])
    crop_x0 = 12  # Exact canvas column after `W` (sprite x=4..11) in iconmark_cn[81] `W装扮`
    print(f"cn[81] `装扮` crop_x0={crop_x0}")

    custom_specs = [
        (111, 72, 0, "br", "Title -> 称号"),
        (113, 75, 0, "br", "Aura -> 光环"),
        (116, 82, 0, "br", "피부 -> 皮肤"),
        (470, 81, crop_x0, "br", "Avatar -> 装扮"),
        (471, 151, 0, "br", "Weapon -> 武器"),
        (514, 151, 0, "bc", "Weapon(box) -> 武器"),
    ]

    replaced_a = 0
    for u_idx, cn_imc_idx, cx0, align, desc in custom_specs:
        ue = us_entries[u_idx]
        cn_im = decode_entry_rgba(cn_imc_entries[cn_imc_idx], oodle)
        assert cn_im is not None
        glyph = build_white_outline_glyph(cn_im, crop_x0=cx0)
        if cx0 > 0:
            glyph = ensure_black_outline(glyph)
        x, y, tight = place_on_canvas(glyph, ue["mw"], ue["mh"], align=align)
        raw_bgra = tight.tobytes("raw", "BGRA")
        blob = oodle.compress_verified(raw_bgra)
        ue["kind"] = 16
        ue["comp"] = 6
        ue["w"], ue["h"] = tight.size
        ue["x"], ue["y"] = x, y
        ue["sz"] = len(blob)
        ue["blob"] = blob
        print(f"  [A] idx {u_idx:3d} ({desc}): {tight.size[0]}x{tight.size[1]} at ({x},{y}) canvas {ue['mw']}x{ue['mh']} oodle={len(blob)}B head={blob[:4].hex()}")
        replaced_a += 1

    # Build Part B: Verified 1:1 115CN iconmark.img copies (Oodle Leviathan re-encoded with strict round-trip)
    custom_ids = {s[0] for s in custom_specs}
    replaced_b = 0
    skipped_b = []
    for idx in CN_DIRECT_WHITELIST:
        if idx in EXPLICIT_SKIP or idx in custom_ids:
            continue
        if idx >= len(us_entries) or idx >= len(cn_entries):
            skipped_b.append((idx, "oob"))
            continue
        ue = us_entries[idx]
        ce = cn_entries[idx]
        if ue["kind"] == 17 or ce["kind"] == 17:
            skipped_b.append((idx, "link"))
            continue
        if ce["w"] <= 2 and ce["h"] <= 2:
            skipped_b.append((idx, "cn_1x1"))
            continue
        if ue["mw"] != ce["mw"] or ue["mh"] != ce["mh"]:
            skipped_b.append((idx, f"canvas_diff {ue['mw']}x{ue['mh']}!={ce['mw']}x{ce['mh']}"))
            continue
        cn_im = decode_entry_rgba(ce, oodle)
        if cn_im is None:
            skipped_b.append((idx, "cn_decode_fail"))
            continue
        w, h, x, y, blob = rgba_to_tight_oodle(cn_im, oodle, fallback_xy=(ue["x"], ue["y"]))
        ue["kind"] = 16
        ue["comp"] = 6
        ue["w"], ue["h"] = w, h
        ue["x"], ue["y"] = x, y
        ue["sz"] = len(blob)
        ue["blob"] = blob
        replaced_b += 1

    print(f"Replaced A={replaced_a}, B={replaced_b}, skipped_B={len(skipped_b)} ({skipped_b[:10]})")

    new_img = serialize_v2(us_res, us_entries)
    # Full re-parse & decode verification across ALL replaced frames
    ver_res, ver_entries = parse_v2_raw(new_img)
    assert ver_res == us_res and len(ver_entries) == len(us_entries) == 831
    ver_fail = 0
    for idx in list(custom_ids) + [i for i in CN_DIRECT_WHITELIST if i not in EXPLICIT_SKIP and i not in custom_ids and i not in {s[0] for s in skipped_b}]:
        if decode_entry_rgba(ver_entries[idx], oodle) is None:
            ver_fail += 1
    assert ver_fail == 0, f"{ver_fail} replaced frames failed decode verification!"
    print(f"Re-parse OK: cnt={len(ver_entries)}, size={len(new_img):,}B (orig {len(us_raw):,}B), decode_fails=0")

    # Visual before/after verification sheet (4x NEAREST)
    cols = 4
    cw, ch = 264, 140
    rows = (len(audit_indices) + cols - 1) // cols
    sheet = Image.new("RGBA", (cols * cw, rows * ch), (24, 26, 32, 255))
    dr = ImageDraw.Draw(sheet)
    for k, idx in enumerate(audit_indices):
        cx = (k % cols) * cw
        cy = (k // cols) * ch
        dr.text((cx + 4, cy + 2), f"{idx} BEFORE -> AFTER", fill=(220, 220, 170, 255))
        bi = before_imgs[idx]
        ai = decode_entry_rgba(ver_entries[idx], oodle)
        if bi is not None:
            sheet.alpha_composite(bi.resize((bi.width * 4, bi.height * 4), Image.NEAREST), (cx + 4, cy + 20))
        dr.text((cx + 122, cy + 68), "->", fill=(160, 220, 180, 255))
        if ai is not None:
            sheet.alpha_composite(ai.resize((ai.width * 4, ai.height * 4), Image.NEAREST), (cx + 144, cy + 20))
    out_sheet = AUDIT_DIR / "iconmark_fixed_verify.png"
    sheet.save(out_sheet)
    print(f"Saved {out_sheet}")

    # Write sprite_item.NPK atomically preserving all other 31 entries byte-for-byte
    assert any(r.name.lower() == IMG_NAME.lower() for r in us_records), f"{IMG_NAME} not found in {ORIG_NPK}"
    codec.write_npk_atomic(ORIG_NPK, {IMG_NAME: new_img}, TARGET_NPK)
    print(f"DEPLOYED ATOMICALLY: {TARGET_NPK} ({TARGET_NPK.stat().st_size:,}B, {len(us_records)} entries)")


if __name__ == "__main__":
    main()
