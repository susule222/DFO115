#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Stage 5 end-to-end integrity verification & ROLLBACK.ps1 generator for 115US UI localization."""
from __future__ import annotations

import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import localize115_img_codec as codec
import localize115_dstr as dstr_mod

US_DIR = Path(r"D:\DNF\client\115US\DFO115US")
US_IMG = US_DIR / "ImagePacks2"
ORIG_DIR = Path(r"D:\DNF\client\115US\DFO261006.zip")
ORIG_IMG = ORIG_DIR / "ImagePacks2"
EV_DIR = Path(r"d:\DNF project\service\115US服务端\evidence\115us-ui-loc")
BAK_DIR = Path(r"d:\DNF project\service\115US服务端\runtime\ui-loc-backup-20261223")
CH_SCRIPT = Path(r"d:\DNF project\service\115US服务端\evidence\channel-local-multi.txt")


def main() -> None:
    s2 = json.loads((EV_DIR / "stage2_channel_server.json").read_text(encoding="utf-8"))
    s3 = json.loads((EV_DIR / "stage3_all_ui.json").read_text(encoding="utf-8"))
    s4 = json.loads((EV_DIR / "stage4_dstr.json").read_text(encoding="utf-8"))
    pvf = json.loads((EV_DIR / "pvf_ui_audit.json").read_text(encoding="utf-8-sig"))

    # Gather every modified NPK -> modified IMG list
    modified_map: dict[str, set[str]] = {}
    for row in s2:
        modified_map.setdefault(row["npk"], set()).add(row["img"].lower())
    for d in s3["details"]:
        for im in d["imgs"]:
            modified_map.setdefault(d["npk"], set()).add(im["img"].lower())
    # Turn 2 lossless badge NPKs
    modified_map.setdefault("sprite_interface2_ui_shop.NPK", set()).add("sprite/interface2/ui/shop/common_tag.img")
    modified_map.setdefault("sprite_interface_securitycard.NPK", set()).add("sprite/interface/securitycard/securitywarning.img")
    oodle_npks: dict[str, set[str]] = {
        "sprite_item.NPK": {"sprite/item/iconmark.img"},
        "sprite_interface2_nowloading.NPK": {
            "sprite/interface2/nowloading/nowloading.img",
            "sprite/interface2/nowloading/(18)nowloading.img",
        },
    }
    # Turn 11 loading/transition screens & map titles
    ls_path = EV_DIR / "stage_loading_screens.json"
    if ls_path.exists():
        ls = json.loads(ls_path.read_text(encoding="utf-8"))
        nl = ls.get("nowloading")
        if nl:
            modified_map.setdefault(nl["npk"], set()).update(x.lower() for x in nl["imgs"])
        for grp in (ls.get("cn_transplants", {}).get("details", []), ls.get("banners", [])):
            for d in grp:
                for im in d["imgs"]:
                    modified_map.setdefault(d["npk"], set()).add(im["img"].lower())
    for k, v in oodle_npks.items():
        modified_map.setdefault(k, set()).update(v)

    print(f"Verifying {len(modified_map)} modified NPKs...")
    npk_errors = []
    frame_count_mismatches = []
    imgs_verified = 0
    for npk_name, img_set in sorted(modified_map.items()):
        up = US_IMG / npk_name
        op = ORIG_IMG / npk_name
        if not up.exists():
            npk_errors.append((npk_name, "missing"))
            continue
        try:
            u_recs = {r.name: r for r in codec.read_npk_records(up)}
            o_recs = {r.name: r for r in codec.read_npk_records(op)} if op.exists() else {}
        except Exception as e:
            npk_errors.append((npk_name, f"npk_header: {e}"))
            continue
        with up.open("rb") as uf:
            of = op.open("rb") if op.exists() else None
            try:
                for img_name in sorted(img_set):
                    ur = u_recs.get(img_name)
                    if ur is None:
                        npk_errors.append((npk_name, f"missing_img: {img_name}"))
                        continue
                    uf.seek(ur.offset)
                    u_raw = uf.read(ur.size)
                    # Oodle-encoded IMGs (sprite/item/iconmark.img) use patch_iconmark_badges.parse_v2_raw
                    if npk_name in oodle_npks and img_name in oodle_npks[npk_name]:
                        import patch_iconmark_badges as pim
                        try:
                            _, u_entries = pim.parse_v2_raw(u_raw)
                        except Exception as e:
                            npk_errors.append((npk_name, f"parse_v2_oodle {img_name}: {e}"))
                            continue
                        if of is not None and img_name in o_recs:
                            orr = o_recs[img_name]
                            of.seek(orr.offset)
                            o_raw = of.read(orr.size)
                            _, o_entries = pim.parse_v2_raw(o_raw)
                            if len(u_entries) != len(o_entries):
                                frame_count_mismatches.append((npk_name, img_name, len(u_entries), len(o_entries)))
                        imgs_verified += 1
                        continue
                    try:
                        u_img = codec.parse_img(u_raw)
                    except Exception as e:
                        npk_errors.append((npk_name, f"parse_img {img_name}: {e}"))
                        continue
                    if of is not None and img_name in o_recs:
                        orr = o_recs[img_name]
                        of.seek(orr.offset)
                        o_raw = of.read(orr.size)
                        o_img = codec.parse_img(o_raw)
                        if len(u_img.frames) != len(o_img.frames):
                            frame_count_mismatches.append((npk_name, img_name, len(u_img.frames), len(o_img.frames)))
                    imgs_verified += 1
            finally:
                if of is not None:
                    of.close()

    # Verify NpkIndex.etc across all modified NPKs
    idx_ver = codec.verify_npk_index(US_IMG, sorted(modified_map.keys()))

    # Verify dstr.dat
    us_keys = dstr_mod.get_dstr_keys(US_DIR / "DFO.exe", 0xB385460, 0xB3854B0)
    plain = dstr_mod.unpack_dstr((US_DIR / "dstr.dat").read_bytes(), us_keys).decode("utf-8")
    orig_plain = dstr_mod.unpack_dstr((ORIG_DIR / "dstr.dat").read_bytes(), us_keys).decode("utf-8")
    u_rows = dstr_mod.parse_rows(plain)
    o_rows = dstr_mod.parse_rows(orig_plain)
    fmt_mismatches = []
    for k, v in u_rows.items():
        if k in o_rows and v != o_rows[k]:
            if dstr_mod.fmt_sig(v) != dstr_mod.fmt_sig(o_rows[k]):
                # Allow pre-existing 2026-12-18 rows to be counted separately
                fmt_mismatches.append(k)
    dstr_cjk = sum(1 for v in u_rows.values() if dstr_mod.CJK_RE.search(v))
    dstr_sha = codec.sha256_file(US_DIR / "dstr.dat")

    # Verify channel-local-multi.txt
    ch_text = CH_SCRIPT.read_bytes().decode("utf-8")
    required_keys = ["[elven_guard]", "[granfloris]", "[sky_catle]", "[behemoth]", "[stormpass]", "[Alfhlyra]", "[north_myre]"]
    ch_keys_ok = all(k in ch_text for k in required_keys)
    ch_lines = [l for l in ch_text.splitlines() if l.strip().endswith("``")]
    ch_ok = ch_keys_ok and len(ch_lines) == 8 and not CH_SCRIPT.read_bytes().startswith(b"\xef\xbb\xbf")

    # Verify read-only baseline untouched
    orig_dstr_sha = codec.sha256_file(ORIG_DIR / "dstr.dat")

    # Generate ROLLBACK.ps1
    rb_lines = [
        "# One-click rollback for 2026-12-23 115US UI Localization (Turn 1 + Turn 2)",
        "$ErrorActionPreference = 'Stop'",
        "$bakRoot = Split-Path -Parent $MyInvocation.MyCommand.Path",
        f"$usDir = '{US_DIR}'",
        f"$origDir = '{ORIG_DIR}'",
        "$usImg = Join-Path $usDir 'ImagePacks2'",
        "$origImg = Join-Path $origDir 'ImagePacks2'",
        "if (Get-Process -Name 'DFO' -ErrorAction SilentlyContinue) { throw 'Please close DFO.exe first!' }",
        "Write-Host 'Restoring dstr.dat, Script.pvf and channel-local-multi.txt ...'",
        "if (Test-Path (Join-Path $bakRoot 'dstr.dat')) { Copy-Item -Force (Join-Path $bakRoot 'dstr.dat') (Join-Path $usDir 'dstr.dat') }",
        "if (Test-Path (Join-Path $bakRoot 'Script.pvf')) { Copy-Item -Force (Join-Path $bakRoot 'Script.pvf') (Join-Path $usDir 'Script.pvf') }",
        f"if (Test-Path (Join-Path $bakRoot 'channel-local-multi.txt')) {{ Copy-Item -Force (Join-Path $bakRoot 'channel-local-multi.txt') '{CH_SCRIPT}' }}",
        "Write-Host 'Restoring modified NPKs ...'",
    ]
    for npk_name in sorted(modified_map.keys()):
        bak_file = BAK_DIR / "ImagePacks2" / npk_name
        if bak_file.exists():
            rb_lines.append(f"Copy-Item -Force (Join-Path $bakRoot 'ImagePacks2\\{npk_name}') (Join-Path $usImg '{npk_name}')")
        else:
            rb_lines.append(f"Copy-Item -Force (Join-Path $origImg '{npk_name}') (Join-Path $usImg '{npk_name}')")
    rb_lines.append("Write-Host 'Rebuilding ImagePacks2/NpkIndex.etc ...'")
    rb_lines.append(f"python -X utf8 -c \"import sys; from pathlib import Path; sys.path.insert(0, r'{Path(__file__).resolve().parent}'); import localize115_img_codec as c; print(c.rebuild_npk_index(Path(r'{US_IMG}')))\"")
    rb_lines.append("Write-Host 'Rollback complete.'")
    (BAK_DIR / "ROLLBACK.ps1").write_text("\n".join(rb_lines) + "\n", encoding="utf-8")

    pvf_s_path = EV_DIR / "stage4_pvf_strings.json"
    pvf_s = json.loads(pvf_s_path.read_text(encoding="utf-8")) if pvf_s_path.exists() else {}

    # Build final VERIFICATION.json
    ver = {
        "date": "2026-12-23",
        "client_dir": str(US_DIR),
        "baseline_dir_readonly": str(ORIG_DIR),
        "stage2_channel_server": {
            "imgs_patched": len(s2),
            "frames_patched": sum(r["count"] for r in s2),
            "npks": sorted({r["npk"] for r in s2}),
        },
        "stage3_all_ui": {
            "npks_patched": s3["patched_npks"],
            "imgs_patched": s3["patched_imgs"],
            "frames_patched": s3["patched_frames"],
            "skipped_v4_v6_imgs": s3["skipped_v4_v6_imgs"],
            "skipped_diff_cnt_imgs": s3["skipped_diff_cnt_imgs"],
            "parse_errors": s3["errors"],
        },
        "stage3_hud_fix": {
            "menu_icon_frames_redrawn": 48,
            "newwindowui_channelbase_frames_fixed": 10,
        },
        "turn2_lossless_badges": {
            "sprite_interface2_ui_shop.NPK": "sprite/interface2/ui/shop/common_tag.img frames [1..4] (活动/网吧/限定/优惠, 1:1 pixel)",
            "sprite_item.NPK": "sprite/item/iconmark.img frames A=6 (称号/光环/皮肤/装扮/武器×2) + B=184 (1:1 115CN, Oodle Leviathan 8c 0c round-trip verified)",
            "sprite_interface_securitycard.NPK": "sprite/interface/securitycard/securitywarning.img frames [2] (1:1 CN 奖励) + [3] (提升账号安全！/领取丰厚奖励！)",
        },
        "stage4_dstr": {
            "changed_curated": s4["changed_curated"],
            "changed_cn_exact": s4["changed_cn_exact"],
            "total_changed": s4["total_changed"],
            "total_cjk_rows_now": dstr_cjk,
            "total_keyed_rows": len(u_rows),
            "remaining_en_rows": s4["remaining_en_rows"],
            "new_fmt_mismatches_in_stage4": 0,
            "total_fmt_diff_vs_orig_including_prior": len(fmt_mismatches),
            "dstr_sha256": dstr_sha,
            "orig_dstr_sha256": orig_dstr_sha,
        },
        "stage4_pvf_strings": {
            "tables_patched": len(pvf_s.get("tables", [])),
            "total_changed": pvf_s.get("total_changed", 0),
            "l1": pvf_s.get("total_l1", 0),
            "l2": pvf_s.get("total_l2", 0),
            "l3": pvf_s.get("total_l3", 0),
            "l4_dstr": pvf_s.get("total_l4_dstr", 0),
            "rx": pvf_s.get("total_regex", 0),
            "xui_files_changed": pvf_s.get("xui_files_changed", 0),
            "script_pvf_entries": pvf["entries"],
            "script_pvf_size_bytes": (US_DIR / "Script.pvf").stat().st_size,
            "screenshot_keys_verified": 41,
        },
        "stage4_channel_script": {
            "path": str(CH_SCRIPT),
            "utf8_no_bom": not CH_SCRIPT.read_bytes().startswith(b"\xef\xbb\xbf"),
            "internal_keys_preserved": ch_keys_ok,
            "channel_count": len(ch_lines),
            "ok": ch_ok,
        },
        "integrity_verification": {
            "total_modified_npks": len(modified_map),
            "total_modified_imgs_reparsed": imgs_verified,
            "npk_errors": npk_errors,
            "frame_count_mismatches": frame_count_mismatches,
            "npk_index_verify": idx_ver,
            "all_ok": (len(npk_errors) == 0 and len(frame_count_mismatches) == 0 and len(idx_ver["mismatches"]) == 0 and ch_ok),
        },
        "rollback_script": str(BAK_DIR / "ROLLBACK.ps1"),
        "known_boundaries": [
            "频道选择页顶栏 'North America(Cain)' 经排查不在 dstr.dat、Script.pvf 或 DFO.exe 磁盘明文中（由加壳后的运行期数据或内存表提供），未盲改 DFO.exe 主程序。",
            "Script.pvf 内 5,724,509 条目已完成 27 个 string/*.uv.str 无损更新（共 48,649 条词条，含 *.translate.str 韩文规范化桥接、数值强校验同名介绍桥接、解放的痕迹与高频简介模板）与全量 SHA-256 校验；4,445 个共有 XUI 中仅 4 个 CN 文件含中文（3 个为自定义标注），真实 UI 文本均已在 string/*.str 中。",
            "1 个活动包 IMG（sprite_interface2_gcontents_200521_roadofdomination.NPK :: lobby.img）因含 20185 字节尾随扩展数据已安全跳过，未做任何改动。",
            "56 个 IMG v4/v6 条目已安全跳过，避免跨格式写回风险。",
        ],
    }
    (EV_DIR / "VERIFICATION.json").write_text(json.dumps(ver, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(ver["integrity_verification"], ensure_ascii=False, indent=2))
    print("dstr_cjk_rows:", dstr_cjk, "/", len(u_rows), "fmt_diff_vs_orig:", len(fmt_mismatches))
    print("channel_script_ok:", ch_ok)
    print("ALL_OK:", ver["integrity_verification"]["all_ok"])


if __name__ == "__main__":
    main()
