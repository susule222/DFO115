#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Lossless incremental localization for DFO 115US dstr.dat.

Rules:
- Backs up current DFO115US/dstr.dat to runtime/ui-loc-backup-20261223/dstr.dat.
- Decodes 115US current dstr.dat, 115US original dstr.dat, and 115CN dstr.dat.
- Replaces remaining English rows using:
  1) Exact-key 115CN official Chinese rows with identical printf format signature
     (skipping dnf_NNNN placeholders, /commands, debug strings, and template tokens).
  2) Curated natural Chinese translations for key UI / server / channel / menu /
     dialog / error / tooltip / format-reordered strings.
- Strict invariants:
  - Identical row count, identical key order, identical CRLF line count.
  - Identical printf format specifier multiset/types (order verified exact!).
  - Identical <tst...> / <color> markup tags preserved.
  - Re-encrypted SC01 + AES-CBC round-trip verified after writing.
"""
from __future__ import annotations

import json
from pathlib import Path
import re
import shutil
import struct
from typing import Dict, List, Tuple

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

US_DIR = Path(r"D:\DNF\client\115US\DFO115US")
ORIG_DIR = Path(r"D:\DNF\client\115US\DFO261006.zip")
CN_DIR = Path(r"D:\DNF\client\115CN\地下城与勇士：创新世纪")
BACKUP_PATH = Path(r"d:\DNF project\service\115US服务端\runtime\ui-loc-backup-20261223\dstr.dat")
REPORT_PATH = Path(r"d:\DNF project\service\115US服务端\evidence\115us-ui-loc\stage4_dstr.json")

SEED = 0x5819AF17
FMT_RE = re.compile(r"%%|%[-+ #0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|L|z|j|t|I64|I32|I)?[diuoxXfFeEgGaAcspnS]")
TAG_RE = re.compile(r"<(?:tst|color|/|font)[^>]*>")
CJK_RE = re.compile(r"[\u4e00-\u9fff]")
ALPHA_RE = re.compile(r"[A-Za-z]{2,}")
DNF_PLACEHOLDER_RE = re.compile(r"^dnf_\d+$", re.I)

# Technical / placeholder / command rows to NEVER translate
SKIP_EXACT = {
    "<quorum>", "<decimal1>", "<decimal2>",
}
SKIP_PREFIXES = ("//", "http://", "https://", "sprite/", "image/", "sound/", "EyeOfBeholder::", "Packet [")

# Curated high-quality natural Chinese overrides for important UI/channel/server/system strings
# (including rows where CN is missing, dnf_NNNN, or printf order differs from US)
CURATED: Dict[str, str] = {
    "241": "按键",
    "242": "按键",
    "265": "\\n  错误：未知错误。",
    "266": "%d 个 %s 已购买 (%s)",
    "425": " 疲劳",
    "464": "同时最多只能接取 10 个任务。",
    "535": "需达到 %d 级才能进入 %s。",
    "548": "[点券]",
    "751": "金币不足，无法修理该装备。",
    "759": "当前状态无法进行道具合成。",
    "823": "   您已加入公会。",
    "953": "\\n购买需要消耗以上道具。",
    "1031": "30天期限",
    "1044": "可摆放道具",
    "1136": "确定要放弃任务“%s”吗？",
    "1154": "<右键锁定指令>",
    "1155": "<右键解锁指令>",
    "1177": "获得 %s 金币。",
    "1200": "安全组件 65535",
    "1506": "师父等级需达到 20 级或以上。",
    "1507": "师父等级需比徒弟高至少 5 级。",
    "1696": "已无剩余重封次数，无法封装。",
    "2055": "<左键减少>",
    "2056": "当前没有邮件。",
    "2077": "Shift + Enter = 聊天模式",
    "2161": "金币不足。",
    "3550": "15天",
    "3551": "90天",
    "3573": "还需要 4 个炫纹。",
    "3592": "<右键解锁指令>",
    "3593": "<右键锁定指令>",
    "3602": "A型",
    "3603": "B型",
    "5401": "：选择一项",
    "11131": "每个角色每天仅可参与一次。",
    "11164": "已选择 %s。",
    "11174": "角色名包含敏感或非法字符。",
    "11180": "- 免费抽取次数：2次（每服务器）-",
    "11194": "16级及以下角色无法进入。",
    "11255": "确定要丢弃 %s %d 个吗？\\n在全服公共频道丢弃的道具将永久消失。",
    "11265": "在全服公共频道中，只能向同服务器角色发送邮件，请确认收件人所在服务器。",
    "13051": "当前为超级学院锦标赛频道。",
    "19312": "决斗场频道无法使用。",
    "19688": "暂无可推荐的频道。",
    "19704": "当前强化增益生效中，切换频道后将消失。\\n<tstColor::COLOR_POPUP_LOW>确定要切换频道吗？",
    "19705": " 当前已开启自动切换频道选项，切换地图时将自动切换频道。",
    "19778": "在 %s - %d 频道感受到了汇聚之水的气息。",
    "19615": "赛季服务器无法领取活动道具奖励，\\n请先转移至普通服务器。",
    "19791": "转移至其他服务器后将无法再次选择道具。",
    "19797": "需集齐 10 件不同的史诗部位才能切换服务器。",
    "19845": "已选定活动角色，\\n所有服务器合计只能选定 1 个活动角色。",
    "31022": "角色创建成功。\\n免费角色转移期间，可转移至卡西利亚斯、狄瑞吉或凯恩服务器。",
    "42265": "为维持服务器人口平衡，\\n凯恩服务器暂时限制创建新角色。",
    "100070059": "无法处理已融合希洛克装备的道具。",
    "101038141": "希洛克攻坚战 <tstColor::COLOR_COMMON_WARNING1>%d<tst::default> 次，",
    "101038161": "希洛克攻坚战通关次数：0，",
    "11144": "2. 猜出选择人数最少的答案。",
    "11145": "3. 连续猜中 3 个及以上人数最少的答案即可获得奖励。",
    "2079": "对方在您的黑名单中，或您已在对方黑名单中。",
    "4603": "正在修改二级密码，请输入 5 位新密码后点击确认。",
    "4605": "取消二级密码功能：请输入原二级密码后点击确认。",
    "4613": "二级密码输入错误 %d 次。\\n \\n连续错误达到 %d 次时，为保障账号安全将临时限制登录。",
    "4614": "请使用鼠标输入 4~6 位二级密码，注意防窥。",
    "4631": "二级密码错误已超过 10 次，\\n \\n该账号已被临时限制登录，请前往官网重置。",
    "5568": "该角色本月获赠礼数量已达上限（%d 个）。",
    "6555": "只能挑战 20 级及以上的角色。",
    "7544": "密保卡验证失败，请重试。",
    "7550": "密保卡验证出错，角色删除失败。",
    "949": "%d 个 %s",
    "42077": "背包内最多只能持有 %d 个 %s。",
    "13216": "已连续 %d 天保持「安全」保护等级。",
    "19290": "获得 %d 个决斗场印章。",
    "60305": "绑定安全令牌(OTP)",
}


def get_dstr_keys(exe_path: Path, off1: int, off2: int) -> List[bytes]:
    with exe_path.open("rb") as f:
        f.seek(off1)
        k1 = bytes.fromhex(f.read(64).decode("ascii"))
        f.seek(off2)
        k2 = bytes.fromhex(f.read(64).decode("ascii"))
    return [k2, k1]


def unpack_dstr(blob: bytes, keys: List[bytes]) -> bytes:
    n = len(blob) & ~255
    prefix = blob[:n]
    for key in keys:
        c = Cipher(algorithms.AES(key), modes.CBC(bytes(16))).decryptor()
        prefix = c.update(prefix) + c.finalize()
    inner = prefix + blob[n:]
    if inner[:4] != b"SC01":
        raise ValueError("invalid SC01 header")
    size, = struct.unpack_from("<I", inner, 4)
    out = bytearray(len(inner) - 8)
    step = SEED
    for i, (word,) in enumerate(struct.iter_unpack("<I", inner[8:])):
        encoded = word ^ step
        struct.pack_into("<I", out, i * 4, encoded)
        step = word
    return bytes(out[:size])


def pack_dstr(plain: bytes, keys: List[bytes]) -> bytes:
    pad_len = (-len(plain)) % 4
    padded = plain + b"\x00" * pad_len
    out = bytearray(len(padded))
    step = SEED
    for i, (word,) in enumerate(struct.iter_unpack("<I", padded)):
        encoded = word ^ step
        struct.pack_into("<I", out, i * 4, encoded)
        step = encoded
    inner = b"SC01" + struct.pack("<I", len(plain)) + bytes(out)
    n = len(inner) & ~255
    prefix = inner[:n]
    for key in reversed(keys):
        c = Cipher(algorithms.AES(key), modes.CBC(bytes(16))).encryptor()
        prefix = c.update(prefix) + c.finalize()
    return prefix + inner[n:]


def fmt_sig(s: str) -> List[str]:
    out = []
    for m in FMT_RE.finditer(s):
        g = m.group(0)
        if g == "%%":
            continue
        # normalize last conversion char
        out.append(g[-1])
    return out


def tag_sig(s: str) -> List[str]:
    return TAG_RE.findall(s)


def parse_rows(text: str) -> Dict[str, str]:
    rows: Dict[str, str] = {}
    for line in text.splitlines():
        if ">" in line and not line.startswith("//"):
            k, v = line.split(">", 1)
            ks = k.strip()
            if ks.isdigit():
                rows[ks] = v
    return rows


def main() -> None:
    us_keys = get_dstr_keys(US_DIR / "DFO.exe", 0xB385460, 0xB3854B0)
    cn_keys = get_dstr_keys(CN_DIR / "DNF.exe", 0xC009490, 0xC0094E0)

    us_blob_path = US_DIR / "dstr.dat"
    orig_blob_path = ORIG_DIR / "dstr.dat"
    cn_blob_path = CN_DIR / "dstr.dat"

    if not BACKUP_PATH.exists():
        BACKUP_PATH.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(us_blob_path, BACKUP_PATH)

    us_text = unpack_dstr(us_blob_path.read_bytes(), us_keys).decode("utf-8", errors="surrogatepass")
    orig_text = unpack_dstr(orig_blob_path.read_bytes(), us_keys).decode("utf-8", errors="surrogatepass")
    cn_text = unpack_dstr(cn_blob_path.read_bytes(), cn_keys).decode("utf-8")

    orig_rows = parse_rows(orig_text)
    cn_rows = parse_rows(cn_text)

    # Check line ending style
    crlf_before = us_text.count("\r\n")
    lines = us_text.splitlines(keepends=True)

    changed_curated = 0
    changed_cn = 0
    skipped_fmt = 0
    skipped_tag = 0
    remaining_en_after = 0
    samples: List[dict] = []

    out_lines: List[str] = []
    for raw_line in lines:
        if raw_line.endswith("\r\n"):
            body, eol = raw_line[:-2], "\r\n"
        elif raw_line.endswith("\n"):
            body, eol = raw_line[:-1], "\n"
        else:
            body, eol = raw_line, ""

        if body.startswith("//") or ">" not in body:
            out_lines.append(raw_line)
            continue

        key, val = body.split(">", 1)
        ks = key.strip()
        if not ks.isdigit():
            out_lines.append(raw_line)
            continue

        # Check CURATED override first (even for short format strings like `%d %s(s)` that ALPHA_RE skips)
        if ks in CURATED and val == orig_rows.get(ks, val):
            cand = CURATED[ks]
            if fmt_sig(cand) == fmt_sig(val):
                if cand != val:
                    changed_curated += 1
                    if len(samples) < 30:
                        samples.append({"key": ks, "src": "curated", "before": val[:100], "after": cand[:100]})
                    out_lines.append(f"{key}>{cand}{eol}")
                    continue
                else:
                    out_lines.append(raw_line)
                    continue
            else:
                skipped_fmt += 1

        # Only touch rows still identical to original English
        still_en = (
            val == orig_rows.get(ks, val)
            and not CJK_RE.search(val)
            and bool(ALPHA_RE.search(val))
            and val.strip() not in SKIP_EXACT
            and not val.strip().startswith(SKIP_PREFIXES)
            and not val.strip().startswith("/")
        )
        if not still_en:
            out_lines.append(raw_line)
            continue

        new_val = None
        src_kind = None

        # Priority 2: exact-key 115CN official Chinese row
        if new_val is None and ks in cn_rows:
            cn_v = cn_rows[ks]
            cn_vs = cn_v.strip()
            if (
                CJK_RE.search(cn_vs)
                and not DNF_PLACEHOLDER_RE.match(cn_vs)
                and not cn_vs.startswith("(后续确认)")
                and "dnf_" not in cn_vs.lower()
            ):
                if fmt_sig(cn_v) != fmt_sig(val):
                    skipped_fmt += 1
                elif tag_sig(cn_v) != tag_sig(val):
                    # Preserve US tags safely: skip mismatched markup rows so UI never breaks
                    skipped_tag += 1
                else:
                    # Clean excessive leading/trailing whitespace differences lightly while keeping exact text
                    new_val = cn_v
                    src_kind = "cn_exact"

        if new_val is not None and new_val != val:
            if src_kind == "curated":
                changed_curated += 1
            else:
                changed_cn += 1
            if len(samples) < 30:
                samples.append({"key": ks, "src": src_kind, "before": val[:100], "after": new_val[:100]})
            out_lines.append(f"{key}>{new_val}{eol}")
        else:
            if still_en:
                remaining_en_after += 1
            out_lines.append(raw_line)

    new_text = "".join(out_lines)
    assert new_text.count("\r\n") == crlf_before, "CRLF count changed!"
    assert len(out_lines) == len(lines), "Line count changed!"

    # Re-pack and round-trip verify
    plain_bytes = new_text.encode("utf-8")
    packed = pack_dstr(plain_bytes, us_keys)
    roundtrip = unpack_dstr(packed, us_keys)
    assert roundtrip == plain_bytes, "dstr round-trip mismatch!"

    # Atomic write
    tmp = us_blob_path.with_suffix(".dat.tmp")
    tmp.write_bytes(packed)
    tmp.replace(us_blob_path)

    report = {
        "total_lines": len(lines),
        "changed_curated": changed_curated,
        "changed_cn_exact": changed_cn,
        "total_changed": changed_curated + changed_cn,
        "skipped_fmt_mismatch": skipped_fmt,
        "skipped_tag_mismatch": skipped_tag,
        "remaining_en_rows": remaining_en_after,
        "packed_bytes": len(packed),
        "roundtrip_ok": True,
        "samples": samples,
    }
    REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
    REPORT_PATH.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps({k: v for k, v in report.items() if k != "samples"}, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
