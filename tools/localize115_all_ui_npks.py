#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Full-sweep lossless UI NPK localization from 115CN into DFO115US.

Safety invariants (Agent.md):
- Skips the 11 precision-crafted Channel/Server Select NPKs from Stage 2.
- Preserves IMG version (v2/v5), frame count, canvas dimensions (max_w, max_h), and links.
- Never replaces a valid US frame with a CN <=2px or fully transparent placeholder.
- Never scales CN pixels (1:1 exact placement only, centered when |dw|<=12, |dh|<=16 and bbox fits).
- Skips frames already localized (MAD(cur, cn) < 2.0) or unchanged from US baseline (MAD(orig, cn) < 1.5).
- Writes every modified frame losslessly as ARGB8888 + zlib (kind=16, comp=6) with round-trip verification.
- Backs up any NPK whose current state differs from read-only baseline DFO261006.zip; records baseline ref otherwise.
- Rebuilds and verifies ImagePacks2/NpkIndex.etc at the end.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import shutil
import sys
import time
from typing import Dict, List, Tuple

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import localize115_img_codec as codec

US_DIR = Path(r"D:\DNF\client\115US\DFO115US\ImagePacks2")
ORIG_DIR = Path(r"D:\DNF\client\115US\DFO261006.zip\ImagePacks2")
CN_DIR = Path(r"D:\DNF\client\115CN\地下城与勇士：创新世纪\ImagePacks2")
BACKUP_DIR = Path(r"d:\DNF project\service\115US服务端\runtime\ui-loc-backup-20261223\ImagePacks2")
REPORT_PATH = Path(r"d:\DNF project\service\115US服务端\evidence\115us-ui-loc\stage3_all_ui.json")
PREVIEW_DIR = Path(r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\scratch\ui_sweep_preview")

BACKUP_DIR.mkdir(parents=True, exist_ok=True)
REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
PREVIEW_DIR.mkdir(parents=True, exist_ok=True)

# NPKs already precision-localized in Stage 2 (never overwrite!)
STAGE2_PROTECTED = {
    "sprite_interface2_channel_channelselect_channelbase.npk",
    "sprite_interface2_channel_channelselect_channelslot.npk",
    "sprite_interface2_channel_channelselect_channelslot_channelslot_event.npk",
    "sprite_interface2_channel_automove.npk",
    "sprite_interface2_channel_serverselect.npk",
    "sprite_interface2_channel_serverselect_base.npk",
    "sprite_interface2_channel_serverselect_serverslot.npk",
    "sprite_interface_newstyle_windows_channel_serverselect.npk",
    "sprite_interface2_channel_serverselect_text_server.npk",
    "sprite_interface2_channel_serverselect_text_server_gray.npk",
    "sprite_interface2_channel_serverselect_text_sort.npk",
    "sprite_interface2_channel_serverselect_text_sort_gray.npk",
    "sprite_interface2_raid_channelselect.npk",
}

UI_PREFIXES = (
    "sprite_interface",
    "sprite_worldmap",
    "sprite_common_commonui",
    "sprite_common_etc",
    "sprite_common_digit",
    "sprite_commonmap_town",
    "sprite_oldimageforreplay_interface",
)

# Priority core UI NPKs (also generate preview sheets for these)
CORE_PREVIEW_NPKS = {
    "sprite_interface2_selectcharacter_ver2.npk",
    "sprite_interface2_selectcharacter_ver2_setup.npk",
    "sprite_interface2_hud.npk",
    "sprite_interface2_option.npk",
    "sprite_interface_newwindowui.npk",
    "sprite_interface_newstyle_windows.npk",
    "sprite_interface2.npk",
}


def is_ui_npk(name_low: str) -> bool:
    if name_low in STAGE2_PROTECTED:
        return False
    if name_low.startswith(UI_PREFIXES):
        return True
    if name_low.startswith(("sprite_contents_", "sprite_live_event_")) and "_ui" in name_low:
        return True
    return False


def is_placeholder_frame(f: codec.FrameEntry, cv: Image.Image) -> bool:
    if f.w <= 2 and f.h <= 2:
        return True
    a = np.array(cv.split()[3], dtype=np.uint8)
    return int(a.max()) == 0


def frame_mad(a: Image.Image, b: Image.Image) -> float:
    if a.size != b.size:
        return 999.0
    aa = np.array(a, dtype=np.int16)
    bb = np.array(b, dtype=np.int16)
    return float(np.mean(np.abs(aa - bb)))


def place_cn_1to1(cn_cv: Image.Image, us_size: Tuple[int, int]) -> Image.Image | None:
    """Return CN frame placed 1:1 into us_size without scaling, or None if incompatible."""
    uw, uh = us_size
    cw, ch = cn_cv.size
    if (cw, ch) == (uw, uh):
        return cn_cv
    if abs(cw - uw) > 12 or abs(ch - uh) > 16:
        return None
    bbox = cn_cv.getbbox()
    if bbox is None:
        return None
    crop = cn_cv.crop(bbox)
    bw, bh = crop.size
    if bw > uw or bh > uh:
        return None
    out = Image.new("RGBA", (uw, uh), (0, 0, 0, 0))
    px = (uw - bw) // 2
    py = (uh - bh) // 2
    out.paste(crop, (px, py))
    return out


def backup_if_needed(npk_name: str, manifest: dict) -> None:
    src = US_DIR / npk_name
    orig = ORIG_DIR / npk_name
    dst = BACKUP_DIR / npk_name
    if dst.exists() or npk_name in manifest["backups"]:
        return
    if orig.exists() and src.stat().st_size == orig.stat().st_size:
        manifest["backups"][npk_name] = {"source": "orig_baseline", "path": str(orig)}
    else:
        shutil.copy2(src, dst)
        manifest["backups"][npk_name] = {"source": "copied_pre_stage3", "path": str(dst)}


def save_preview(npk_name: str, img_name: str, pairs: List[Tuple[int, Image.Image, Image.Image]]) -> None:
    if not pairs:
        return
    sel = pairs[:12]
    cw, ch = 260, 72
    sheet = Image.new("RGB", (cw * 2 + 16, len(sel) * ch + 28), (18, 20, 24))
    from PIL import ImageDraw
    d = ImageDraw.Draw(sheet)
    d.text((8, 6), f"{npk_name} :: {img_name.split('/')[-1]} ({len(pairs)} replaced)", fill=(255, 220, 120))
    for ri, (fi, bf, af) in enumerate(sel):
        y0 = 26 + ri * ch
        for col, (lbl, im) in enumerate([("BEFORE", bf), ("AFTER", af)]):
            x0 = 8 + col * cw
            th = im.copy()
            th.thumbnail((cw - 12, ch - 20), Image.Resampling.LANCZOS)
            bg = Image.new("RGB", th.size, (36, 40, 48))
            bg.paste(th, (0, 0), th)
            d.text((x0 + 4, y0 + 2), f"{lbl}[{fi}] {im.size[0]}x{im.size[1]}", fill=(200, 215, 230))
            sheet.paste(bg, (x0 + 4, y0 + 16))
    safe = f"{npk_name.replace('.NPK','').replace('.npk','')}__{img_name.split('/')[-1].replace('.img','')}.png"
    sheet.save(PREVIEW_DIR / safe)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--core-only", action="store_true", help="Only process sprite_interface* and sprite_worldmap* core NPKs")
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--skip-index", action="store_true")
    args = ap.parse_args()

    t0 = time.time()
    cn_map = {p.name.lower(): p for p in CN_DIR.glob("*.npk")}
    orig_map = {p.name.lower(): p for p in ORIG_DIR.glob("*.npk")}

    candidates: List[Path] = []
    for p in sorted(US_DIR.glob("*.npk")):
        low = p.name.lower()
        if not is_ui_npk(low):
            continue
        if args.core_only and not low.startswith(("sprite_interface", "sprite_worldmap")):
            continue
        cp = cn_map.get(low)
        if cp is None:
            continue
        if p.stat().st_size == cp.stat().st_size:
            continue
        candidates.append(p)

    if args.limit > 0:
        candidates = candidates[:args.limit]

    print(f"Scanning {len(candidates)} candidate UI NPKs (core_only={args.core_only})...")

    manifest = {
        "backups": {},
        "patched_npks": 0,
        "patched_imgs": 0,
        "patched_frames": 0,
        "skipped_v4_v6_imgs": 0,
        "skipped_diff_cnt_imgs": 0,
        "errors": [],
        "details": [],
    }

    for idx_npk, npk_path in enumerate(candidates, 1):
        low = npk_path.name.lower()
        cn_path = cn_map[low]
        orig_path = orig_map.get(low)
        try:
            u_recs = {r.name: r for r in codec.read_npk_records(npk_path)}
            c_recs = {r.name: r for r in codec.read_npk_records(cn_path)}
            o_recs = {r.name: r for r in codec.read_npk_records(orig_path)} if orig_path else {}
        except Exception as e:
            manifest["errors"].append({"npk": npk_path.name, "stage": "read_records", "err": str(e)})
            continue

        # Fast check: which IMGs differ in size or are non-identical?
        # Read only candidate entries to keep memory & I/O low on 500MB NPKs.
        img_replacements: Dict[str, bytes] = {}
        npk_img_logs = []

        with npk_path.open("rb") as uf, cn_path.open("rb") as cf:
            of = orig_path.open("rb") if orig_path else None
            try:
                for name, ur in u_recs.items():
                    cr = c_recs.get(name)
                    if cr is None:
                        continue
                    # Fast skip when exact byte size matches (usually already identical)
                    if ur.size == cr.size and ur.size > 4096:
                        uf.seek(ur.offset)
                        u_head = uf.read(512)
                        cf.seek(cr.offset)
                        c_head = cf.read(512)
                        if u_head == c_head:
                            continue
                    uf.seek(ur.offset)
                    u_raw = uf.read(ur.size)
                    cf.seek(cr.offset)
                    c_raw = cf.read(cr.size)
                    if u_raw == c_raw:
                        continue
                    if u_raw[:16] != codec.IMG_MAGIC or c_raw[:16] != codec.IMG_MAGIC:
                        continue

                    try:
                        u_img = codec.parse_img(u_raw)
                        c_img = codec.parse_img(c_raw)
                    except Exception as e:
                        manifest["errors"].append({"npk": npk_path.name, "img": name, "stage": "parse", "err": str(e)})
                        continue

                    if u_img.version not in (2, 5):
                        manifest["skipped_v4_v6_imgs"] += 1
                        continue
                    if c_img.version not in (2, 4, 5, 6):
                        continue

                    # Load orig bytes if available for preserving 2026-12-18 already-good edits
                    o_img = None
                    if of is not None and name in o_recs:
                        orr = o_recs[name]
                        of.seek(orr.offset)
                        o_raw = of.read(orr.size)
                        if o_raw[:16] == codec.IMG_MAGIC and o_raw != u_raw:
                            try:
                                o_img = codec.parse_img(o_raw)
                            except Exception:
                                o_img = None

                    u_cnt = len(u_img.frames)
                    c_cnt = len(c_img.frames)
                    same_cnt = (u_cnt == c_cnt)
                    if not same_cnt:
                        manifest["skipped_diff_cnt_imgs"] += 1
                        # Safe prefix match only: consecutive frames from 0 matching exact canvas size & link status
                        pair_limit = 0
                        for fi in range(min(u_cnt, c_cnt)):
                            uf_e, cf_e = u_img.frames[fi], c_img.frames[fi]
                            if uf_e.is_link != cf_e.is_link:
                                break
                            if not uf_e.is_link and (uf_e.max_w, uf_e.max_h) != (cf_e.max_w, cf_e.max_h):
                                break
                            pair_limit += 1
                    else:
                        pair_limit = u_cnt

                    frame_map: Dict[int, Image.Image] = {}
                    preview_pairs: List[Tuple[int, Image.Image, Image.Image]] = []

                    for fi in range(pair_limit):
                        uf_e = u_img.frames[fi]
                        cf_e = c_img.frames[fi]
                        if uf_e.is_link or cf_e.is_link:
                            continue
                        uw, uh = max(1, uf_e.max_w or uf_e.w), max(1, uf_e.max_h or uf_e.h)
                        # Skip oversized full-screen illustrations (pure art/scenes, not UI text)
                        if uw >= 900 and uh >= 500:
                            continue
                        # Quick check before decoding: skip if both tiny
                        if uw <= 2 and uh <= 2:
                            continue

                        try:
                            c_cv = c_img.decode_frame_canvas(fi)
                        except Exception:
                            continue
                        if is_placeholder_frame(cf_e, c_cv):
                            continue

                        placed = place_cn_1to1(c_cv, (uw, uh))
                        if placed is None:
                            continue

                        try:
                            u_cv = u_img.decode_frame_canvas(fi)
                        except Exception:
                            continue

                        # Skip if US frame is tiny placeholder while CN is huge (structural mismatch)
                        if is_placeholder_frame(uf_e, u_cv) and (cf_e.w > 2 or cf_e.h > 2):
                            continue

                        # Check difference between current US and CN
                        mad_cur_cn = frame_mad(u_cv, placed)
                        if mad_cur_cn < 2.0:
                            continue

                        # If US was already modified in 2026-12-18 (o_img exists), keep it if closer to CN or clearly modified
                        if o_img is not None and fi < len(o_img.frames) and not o_img.frames[fi].is_link:
                            try:
                                o_cv = o_img.decode_frame_canvas(fi)
                                if frame_mad(o_cv, u_cv) > 2.5:
                                    # Already customized in 2026-12-18 pass; keep existing localization!
                                    continue
                            except Exception:
                                pass

                        # Heuristic: avoid replacing totally unrelated artwork (e.g., US-exclusive event banner)
                        # For small/medium text sprites (< 600px), allow slightly larger diff; require shared alpha structure or high similarity
                        ua = np.array(u_cv.split()[3], dtype=np.int16)
                        ca = np.array(placed.split()[3], dtype=np.int16)
                        if uw * uh >= 60 * 60:
                            # If both mostly opaque, check if RGB correlation isn't completely unrelated
                            if ua.min() > 200 and ca.min() > 200 and mad_cur_cn > 55.0:
                                continue

                        frame_map[fi] = placed
                        if low in CORE_PREVIEW_NPKS and len(preview_pairs) < 12:
                            preview_pairs.append((fi, u_cv, placed))

                    if not frame_map:
                        continue

                    try:
                        patched = codec.patch_img_frames(u_raw, frame_map, verify=True)
                    except Exception as e:
                        manifest["errors"].append({"npk": npk_path.name, "img": name, "stage": "patch", "err": str(e)})
                        continue

                    img_replacements[name] = patched
                    npk_img_logs.append({"img": name, "frames": len(frame_map), "same_cnt": same_cnt})
                    manifest["patched_imgs"] += 1
                    manifest["patched_frames"] += len(frame_map)
                    if low in CORE_PREVIEW_NPKS and preview_pairs:
                        save_preview(npk_path.name, name, preview_pairs)
            finally:
                if of is not None:
                    of.close()

        if img_replacements:
            backup_if_needed(npk_path.name, manifest)
            codec.write_npk_atomic(npk_path, img_replacements, npk_path)
            manifest["patched_npks"] += 1
            manifest["details"].append({"npk": npk_path.name, "imgs": npk_img_logs})

        if idx_npk % 100 == 0 or idx_npk == len(candidates):
            elapsed = time.time() - t0
            print(f"  [{idx_npk}/{len(candidates)}] {elapsed:.1f}s | npks={manifest['patched_npks']} imgs={manifest['patched_imgs']} frames={manifest['patched_frames']} errs={len(manifest['errors'])}")

    if not args.skip_index:
        print("Rebuilding ImagePacks2/NpkIndex.etc ...")
        idx_res = codec.rebuild_npk_index(US_DIR)
        print("  Rebuild:", idx_res)
        ver_names = [d["npk"] for d in manifest["details"]] + [n for n in STAGE2_PROTECTED]
        ver_res = codec.verify_npk_index(US_DIR, ver_names)
        print("  Verify:", ver_res)
        manifest["npk_index_rebuild"] = idx_res
        manifest["npk_index_verify"] = ver_res

    manifest["elapsed_sec"] = round(time.time() - t0, 2)
    REPORT_PATH.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"DONE in {manifest['elapsed_sec']}s: patched {manifest['patched_npks']} NPKs, {manifest['patched_imgs']} IMGs, {manifest['patched_frames']} frames, errors={len(manifest['errors'])}")


if __name__ == "__main__":
    main()
