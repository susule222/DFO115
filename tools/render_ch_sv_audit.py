#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Generate side-by-side US (current) vs CN contact sheets for channel & server select UIs."""
from pathlib import Path
import sys
from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
import localize115_img_codec as codec

US_DIR = Path(r"D:\DNF\client\115US\DFO115US\ImagePacks2")
ORIG_DIR = Path(r"D:\DNF\client\115US\DFO261006.zip\ImagePacks2")
CN_DIR = Path(r"D:\DNF\client\115CN\地下城与勇士：创新世纪\ImagePacks2")
OUT_DIR = Path(r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\scratch\ch_sv_audit")
OUT_DIR.mkdir(parents=True, exist_ok=True)


def checker_bg(w: int, h: int) -> Image.Image:
    im = Image.new("RGB", (w, h), (36, 40, 48))
    d = ImageDraw.Draw(im)
    step = 12
    for y in range(0, h, step):
        for x in range(0, w, step):
            if ((x // step) + (y // step)) % 2:
                d.rectangle([x, y, x + step - 1, y + step - 1], fill=(50, 56, 66))
    return im


def render_sheet(npk_name: str, img_name: str, out_name: str, max_frames: int = 36, start: int = 0) -> None:
    u_data = codec.read_npk_entry(US_DIR / npk_name, img_name)
    c_path = CN_DIR / npk_name
    c_data = codec.read_npk_entry(c_path, img_name) if c_path.exists() else None
    u_img = codec.parse_img(u_data)
    c_img = codec.parse_img(c_data) if c_data else None

    u_cnt = len(u_img.frames)
    c_cnt = len(c_img.frames) if c_img else 0
    end = min(max(u_cnt, c_cnt), start + max_frames)
    rows = end - start
    if rows <= 0:
        return

    # Decide cell size
    cell_w, cell_h = 340, 86
    cols = 2
    sheet = Image.new("RGB", (cols * cell_w + 16, rows * cell_h + 30), (20, 22, 26))
    draw = ImageDraw.Draw(sheet)
    draw.text((8, 6), f"{img_name} | US:v{u_img.version}({u_cnt}) | CN:{'v'+str(c_img.version)+'('+str(c_cnt)+')' if c_img else 'NONE'}", fill=(255, 220, 120))

    for r_i, fi in enumerate(range(start, end)):
        y0 = 28 + r_i * cell_h
        for col, (lbl, im_obj) in enumerate([("US", u_img), ("CN", c_img)]):
            x0 = 8 + col * cell_w
            if im_obj is None or fi >= len(im_obj.frames):
                draw.rectangle([x0, y0, x0 + cell_w - 6, y0 + cell_h - 4], outline=(70, 70, 70))
                draw.text((x0 + 6, y0 + 28), f"[{fi}] N/A", fill=(150, 150, 150))
                continue
            f = im_obj.frames[fi]
            if f.is_link:
                draw.rectangle([x0, y0, x0 + cell_w - 6, y0 + cell_h - 4], outline=(90, 90, 140))
                draw.text((x0 + 6, y0 + 28), f"[{fi}] LINK -> {f.link_to}", fill=(160, 180, 255))
                continue
            tag = f"{lbl}[{fi}] {f.w}x{f.h} / {f.max_w}x{f.max_h}" + (" ROT" if f.rotate_flag else "")
            if f.is_dds:
                tag += " DDS"
            draw.text((x0 + 4, y0 + 2), tag, fill=(210, 220, 230))
            try:
                cv = im_obj.decode_frame_canvas(fi)
                box_w, box_h = cell_w - 12, cell_h - 22
                thumb = cv.copy()
                thumb.thumbnail((box_w, box_h), Image.Resampling.NEAREST if max(cv.size) < 60 else Image.Resampling.LANCZOS)
                bg = checker_bg(thumb.width, thumb.height)
                bg.paste(thumb, (0, 0), thumb)
                sheet.paste(bg, (x0 + 4, y0 + 18))
            except Exception as e:
                draw.text((x0 + 6, y0 + 30), f"ERR: {e}", fill=(255, 80, 80))

    sheet.save(OUT_DIR / out_name)
    print(f"Saved {out_name} ({sheet.size[0]}x{sheet.size[1]})")


def main() -> None:
    targets = [
        ("sprite_interface2_channel_channelselect_channelbase.NPK", "sprite/interface2/channel/channelselect/channelbase/channelbase.img", "ch_base_1.png", 33, 0),
        ("sprite_interface2_channel_channelselect_channelbase.NPK", "sprite/interface2/channel/channelselect/channelbase/channelbase2.img", "ch_base2_1.png", 41, 0),
        ("sprite_interface2_channel_channelselect_channelinfo.NPK", "sprite/interface2/channel/channelselect/channelinfo/channelinfo.img", "ch_info.png", 25, 0),
        ("sprite_interface2_channel_channelselect_channelslot.NPK", "sprite/interface2/channel/channelselect/channelslot/channelslot.img", "ch_slot.png", 30, 0),
        ("sprite_interface2_channel_channelselect_channelslot.NPK", "sprite/interface2/channel/channelselect/channelslot/channelslot2.img", "ch_slot2.png", 36, 0),
        ("sprite_interface2_channel_channelselect_channelslot.NPK", "sprite/interface2/channel/channelselect/channelslot/channelslot_univ.img", "ch_slot_univ.png", 10, 0),
        ("sprite_interface2_channel_channelselect_channelslot.NPK", "sprite/interface2/channel/channelselect/channelslot/channelslot2_univ.img", "ch_slot2_univ.png", 10, 0),
        ("sprite_interface2_channel_serverselect.NPK", "sprite/interface2/channel/serverselect/serverselect.img", "sv_select.png", 10, 0),
        ("sprite_interface2_channel_serverselect_base.NPK", "sprite/interface2/channel/serverselect/base/server_base.img", "sv_base.png", 25, 0),
        ("sprite_interface2_channel_serverselect_serverslot.NPK", "sprite/interface2/channel/serverselect/serverslot/serverslot.img", "sv_slot_1.png", 20, 0),
        ("sprite_interface2_channel_serverselect_text_server.NPK", "sprite/interface2/channel/serverselect/text_server/text_server.img", "sv_txt_server.png", 10, 0),
        ("sprite_interface2_channel_serverselect_text_server.NPK", "sprite/interface2/channel/serverselect/text_server/text_firstserver.img", "sv_txt_first.png", 10, 0),
        ("sprite_interface2_channel_serverselect_text_server.NPK", "sprite/interface2/channel/serverselect/text_server/text_eventserver.img", "sv_txt_event.png", 10, 0),
        ("sprite_interface2_channel_serverselect_text_sort.NPK", "sprite/interface2/channel/serverselect/text_sort/text_sort.img", "sv_txt_sort.png", 10, 0),
        ("sprite_interface2_channel_channelselect_channelslot_channelslot_event.NPK", "sprite/interface2/channel/channelselect/channelslot/channelslot_event/channelslot_event.img", "ch_event.png", 10, 0),
        ("sprite_interface2_channel_channelselect_channelslot_channelslot_event.NPK", "sprite/interface2/channel/channelselect/channelslot/channelslot_event/channelslot_event2.img", "ch_event2.png", 10, 0),
        ("sprite_interface2_channel_channelselect_combatbanner.NPK", "sprite/interface2/channel/channelselect/combatbanner/combatbanner.img", "ch_combat1.png", 5, 0),
        ("sprite_interface2_channel_channelselect_combatbanner.NPK", "sprite/interface2/channel/channelselect/combatbanner/combatbanner2.img", "ch_combat2.png", 5, 0),
        ("sprite_interface2_channel_automove.NPK", "sprite/interface2/channel/automove/automove.img", "ch_automove.png", 15, 0),
    ]
    for args in targets:
        try:
            render_sheet(*args)
        except Exception as e:
            print(f"FAIL {args[2]}: {e}")


if __name__ == "__main__":
    main()
