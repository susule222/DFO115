#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Fix Korean-regression frames discovered during visual review of Stage 3:
1. sprite_interface2_hud.NPK :: menu_icon.img (48 frames that CN left in Korean -> redraw crisp Chinese from clean ORIG icons!)
2. sprite_interface_newwindowui.NPK :: channelbase.img (Korean Refresh/banner/tags -> exact Stage 2 Chinese!)
3. sprite_interface2_hud.NPK :: menu_iconver2.img (restore any Korean regression frames from ORIG? First inspect!)
4. Rebuild and verify ImagePacks2/NpkIndex.etc.
"""
from pathlib import Path
import sys
from typing import Dict
import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import localize115_img_codec as codec
import localize115_channel_server_ui as chsv

US_DIR = Path(r"D:\DNF\client\115US\DFO115US\ImagePacks2")
ORIG_DIR = Path(r"D:\DNF\client\115US\DFO261006.zip\ImagePacks2")
CN_DIR = Path(r"D:\DNF\client\115CN\地下城与勇士：创新世纪\ImagePacks2")
OUT = Path(r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\scratch\hud_fix")
OUT.mkdir(parents=True, exist_ok=True)


def redraw_menu_icon_label(base_cv: Image.Image, label: str, is_gray: bool, is_gold: bool) -> Image.Image:
    """Clear bottom text bar (x=2..53, y=34..53) completely solid dark (preserving 2px frame border) with zero residue."""
    arr = np.array(base_cv.convert("RGBA"), dtype=np.uint8).copy()
    h, w, _ = arr.shape
    y0, y1 = 35, 53
    x0, x1 = 2, w - 2
    if is_gray:
        fill_rgb = np.array([22.0, 22.0, 22.0], dtype=np.float32)
    elif is_gold:
        fill_rgb = np.array([28.0, 22.0, 8.0], dtype=np.float32)
    else:
        fill_rgb = np.array([14.0, 24.0, 28.0], dtype=np.float32)
    # Fully opaque replacement on y=37..52 (zero old letter ghosting!), gentle feather on y=35..36
    alpha_blend = np.ones((y1 - y0, 1, 1), dtype=np.float32)
    alpha_blend[0] = 0.65
    alpha_blend[1] = 0.90
    region = arr[y0:y1, x0:x1, :3].astype(np.float32)
    arr[y0:y1, x0:x1, :3] = np.clip(region * (1.0 - alpha_blend) + fill_rgb[None, None, :] * alpha_blend, 0, 255).astype(np.uint8)
    out = Image.fromarray(arr, mode="RGBA")
    if is_gray:
        c1, c2, sc = (186, 186, 186, 255), (124, 124, 124, 255), (10, 10, 10, 255)
    elif is_gold:
        c1, c2, sc = (255, 240, 168, 255), (226, 174, 62, 255), (24, 16, 4, 255)
    else:
        c1, c2, sc = (210, 255, 255, 255), (118, 224, 232, 255), (6, 20, 26, 255)
    fsize = 11 if len(label) <= 4 else 10
    txt = chsv.render_text_layer((x1 - x0, y1 - y0), label, fsize, c1, c2, sc, 0.9, y_offset=0)
    out.alpha_composite(txt, (x0, y0))
    return out


def main() -> None:
    # 1. Fix menu_icon.img (55x55) — map all 48 Korean-replaced indices using clean ORIG icons!
    npk_hud = "sprite_interface2_hud.NPK"
    img_mi = "sprite/interface2/hud/menu_icon.img"
    orig_mi_raw = codec.read_npk_entry(ORIG_DIR / npk_hud, img_mi)
    us_mi_raw = codec.read_npk_entry(US_DIR / npk_hud, img_mi)
    o_mi = codec.parse_img(orig_mi_raw)

    # (label, is_gray, is_gold)
    mi_labels = {
        7: ("背包", False, False), 8: ("背包", False, False),
        11: ("任务", False, False), 12: ("任务", False, False), 13: ("任务", True, False),
        14: ("技能", False, False), 15: ("技能", False, False), 16: ("技能", False, False), 17: ("技能", True, False),
        22: ("冒险团", False, False), 25: ("冒险团", True, False),
        28: ("表情", False, False),
        39: ("社区", False, False), 40: ("社区", False, False),
        43: ("邮箱", False, False), 44: ("邮箱", False, False),
        48: ("决斗场", False, False),
        51: ("战争区域", False, False), 53: ("战争区域", True, False),
        71: ("录像", False, False), 72: ("录像", False, False),
        75: ("安全锁", False, False),
        79: ("设置", False, False), 80: ("设置", False, False),
        83: ("快捷键", False, False), 84: ("快捷键", False, False),
        92: ("选择频道", False, True),
        105: ("活动", True, False),
        106: ("网吧特权", False, False), 107: ("网吧特权", False, False), 108: ("网吧特权", False, False), 109: ("网吧特权", True, False),
        111: ("跨服频道", False, True), 112: ("跨服频道", False, True),
        114: ("攻坚队", False, False), 116: ("攻坚队", False, False), 117: ("攻坚队", True, False),
        119: ("团队频道", False, False), 120: ("团队频道", False, False),
        123: ("退出队伍", False, True), 124: ("退出队伍", False, True), 125: ("退出队伍", True, False),
        126: ("荣誉", False, False), 127: ("荣誉", False, False), 129: ("荣誉", True, False),
        142: ("史诗图鉴", False, False), 145: ("史诗图鉴", True, False),
    }
    pmi: Dict[int, Image.Image] = {}
    for fi, (lbl, ig, igold) in mi_labels.items():
        pmi[fi] = redraw_menu_icon_label(o_mi.decode_frame_canvas(fi), lbl, ig, igold)
    # Restore frame 0 from ORIG cleanly
    pmi[0] = o_mi.decode_frame_canvas(0)

    patched_mi = codec.patch_img_frames(us_mi_raw, pmi, verify=True)
    codec.write_npk_atomic(US_DIR / npk_hud, {img_mi: patched_mi}, US_DIR / npk_hud)
    print(f"FIXED {npk_hud} :: menu_icon.img ({len(pmi)} frames)")

    # Save visual check grid
    cols = 8
    keys = sorted(mi_labels.keys())
    rows = (len(keys) + cols - 1) // cols
    g = Image.new("RGB", (cols * 70, rows * 74), (24, 26, 32))
    from PIL import ImageDraw
    gd = ImageDraw.Draw(g)
    after_mi = codec.parse_img(patched_mi)
    for k, fi in enumerate(keys):
        r, c = divmod(k, cols)
        cv = after_mi.decode_frame_canvas(fi)
        g.paste(cv, (c * 70 + 6, r * 74 + 16), cv)
        gd.text((c * 70 + 6, r * 74 + 2), f"[{fi}]", fill=(255, 220, 120))
    g.save(OUT / "menu_icon_fixed.png")

    # 2. Fix newwindowui.NPK :: channelbase.img (copy exact Stage 2 Chinese Refresh / tags / banners!)
    npk_nw = "sprite_interface_newwindowui.NPK"
    img_nwc = "sprite/interface/newwindowui/channelbase.img"
    nw_raw = codec.read_npk_entry(US_DIR / npk_nw, img_nwc)
    stage2_cb = codec.parse_img(codec.read_npk_entry(US_DIR / "sprite_interface2_channel_channelselect_channelbase.NPK",
                                                     "sprite/interface2/channel/channelselect/channelbase/channelbase.img"))
    pnw = {
        3: stage2_cb.decode_frame_canvas(3),
        4: stage2_cb.decode_frame_canvas(4),
        5: stage2_cb.decode_frame_canvas(5),
        6: stage2_cb.decode_frame_canvas(6),
        10: stage2_cb.decode_frame_canvas(10),
        11: stage2_cb.decode_frame_canvas(11),
        12: stage2_cb.decode_frame_canvas(12),
        13: stage2_cb.decode_frame_canvas(13),
    }
    pnw[14], pnw[15] = chsv.render_glow_pair(
        (560, 30), "进入对应推荐地下城可获得额外频道经验加成", 13,
        (255, 224, 148, 255), (226, 168, 72, 255), (235, 160, 48, 255),
    )
    patched_nw = codec.patch_img_frames(nw_raw, pnw, verify=True)
    codec.write_npk_atomic(US_DIR / npk_nw, {img_nwc: patched_nw}, US_DIR / npk_nw)
    print(f"FIXED {npk_nw} :: channelbase.img ({len(pnw)} frames)")

    # 3. Rebuild & verify NpkIndex.etc
    print("Rebuilding NpkIndex.etc ...")
    print("  Rebuild:", codec.rebuild_npk_index(US_DIR))
    print("  Verify:", codec.verify_npk_index(US_DIR, [npk_hud, npk_nw]))


if __name__ == "__main__":
    main()
