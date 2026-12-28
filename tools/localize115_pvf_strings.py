#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""4-tier lossless Script.pvf string/*.uv.str + ui/*.xui localizer for DFO 115US.

Tiers:
  L1: Same-table exact-key match from 115CN *.chn.str (strict format/tag check)
  L2: Korean bridge match: US key -> US *.kor.str[k] -> CN *.kor.str -> CN *.chn.str
      (bridges US/CN key renumbering cleanly with official Tencent/Neople Chinese!)
  L3: Curated high-quality natural Chinese overrides covering ALL 5 user screenshots
      (Sunkeeper Lass, Fateweaving Goddess, Black Ink Remanence Pkg., Fateweaver,
       Reinforcement Protection Ticket, Mystical Arcane Box, Radiant Rare Clone Avatar Box, etc.)
  L4: Sync accepted dstr.dat Chinese rows into string/dnf.uv.str +
      same-path/same-ID safe XUI STR: replacement from 115CN ui/*.xui.

Strict lossless invariants:
- No BOM UTF-16LE preserved; original trailing NUL bytes preserved verbatim.
- Identical line count, key order, and CRLF/LF endings.
- Identical printf format specifier list & <tst...>/<color>/<font>/<N::...> tag set.
- Skips technical/command/placeholder rows.
"""
from __future__ import annotations

from collections import Counter
import html
import json
from pathlib import Path
import re
import sys
from typing import Dict, List, Optional, Tuple

sys.path.insert(0, str(Path(__file__).resolve().parent))
import localize115_dstr as dstr_mod
from cera_shop_zh_catalog import CERA_EXACT_VALUES, translate_cera_dynamic
from item_families_zh import ITEM_EXACT_VALUES, build_skill_en2zh, translate_item_family
from beads_refund_boxes_zh import (
    BEAD_BOX_EXACT_VALUES,
    translate_bead,
    translate_box_and_clone,
    translate_refund_pot,
)
from quest_zh_catalog import (
    QUEST_EXACT_KV,
    QUEST_EXACT_VALUES,
    sanitize_cn_speaker_tags,
    translate_quest_or_mission,
)
from security_shop_zh_catalog import (
    SECURITY_EXACT_KV,
    SECURITY_EXACT_VALUES,
    translate_security_and_families,
)

HANGUL_ONLY_SAFE_TABLES = frozenset(
    {"quest", "epicquest", "mission", "live_quest", "cinematic", "storybookquest", "npc", "chronology"}
)

WORK = Path(r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\scratch\pvf_sync")
US_DIR = WORK / "us"
CN_DIR = WORK / "cn"
PATCHED_DIR = WORK / "patched"
REPORT_PATH = Path(r"d:\DNF project\service\115US服务端\evidence\115us-ui-loc\stage4_pvf_strings.json")

CJK_RE = re.compile(r"[\u4e00-\u9fff]")
ALPHA_RE = re.compile(r"[A-Za-z]{2,}")
HANGUL_RE = re.compile(r"[\uac00-\ud7af]")
FMT_RE = re.compile(r"%%|%[-+#0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|L|z|j|t|I64|I32|I)?[diuoxXfFeEgGaAcspnS]")
TAG_RE = re.compile(r"<(?:tst|color|/|font|\d+::|npc::|item::|skill::|quest::)[^>]*>")
REF_TAG_RE = re.compile(r"<\d+::[^>]+>")
HANGUL_ONLY_RE = re.compile(r"[^\uac00-\ud7af]+")
DNF_PH_RE = re.compile(r"^dnf_\d+$", re.I)

SKIP_EXACT = {"<quorum>", "<decimal1>", "<decimal2>", "null", "dummy", "test", "Test", "TEST", "none", "N/A"}
SKIP_PREFIXES = ("//", "http://", "https://", "sprite/", "image/", "sound/", "ui/", "equipment/", "stackable/", "/")
NORM_RE = re.compile(r"[\s\\n\r\t·•\-\(\)\[\]\.,:;!?'\"`~]+")
NUM_RE = re.compile(r"\d+")


def fmt_sig(s: str) -> List[str]:
    return [m.group(0)[-1] for m in FMT_RE.finditer(s) if m.group(0) != "%%"]


def tag_sig(s: str) -> List[str]:
    return TAG_RE.findall(s)


def read_u16_str(path: Path) -> Tuple[str, bytes]:
    """Return (text_without_trailing_nuls, trailing_nul_bytes)."""
    raw = path.read_bytes()
    # Preserve exact trailing zero bytes (typically 4 bytes UTF-16LE NUL terminator)
    end = len(raw)
    while end >= 2 and raw[end - 2:end] == b"\x00\x00":
        end -= 2
    nul_tail = raw[end:]
    text = raw[:end].decode("utf-16-le", errors="surrogatepass")
    return text, nul_tail


def parse_kv(text: str) -> Dict[str, str]:
    d: Dict[str, str] = {}
    for line in text.splitlines():
        if not line or line.startswith("//") or ">" not in line:
            continue
        k, v = line.split(">", 1)
        if k:
            d[k] = v
    return d


def safe_cn_value(cn_v: str, us_v: str, relax_visual_tags: bool = False) -> bool:
    cs = cn_v.strip()
    if not cs or not CJK_RE.search(cs):
        return False
    if DNF_PH_RE.match(cs) or "dnf_" in cs.lower() or "后续确认" in cs or "((不使用" in cs:
        return False
    if fmt_sig(cn_v) != fmt_sig(us_v):
        return False
    if REF_TAG_RE.findall(cn_v) != REF_TAG_RE.findall(us_v):
        return False
    if not relax_visual_tags and tag_sig(cn_v) != tag_sig(us_v):
        return False
    return True


# ---------------------------------------------------------------------------
# L3: Curated exact translations for ALL 5 user screenshots + key US exclusives
# ---------------------------------------------------------------------------

CURATED_EXACT_KV: Dict[Tuple[str, str], str] = {
    # NPC names (Fig 1, 2, 3)
    ("string/npc.uv.str", "name_100002943"): "守日少女拉斯",
    ("string/npc.uv.str", "field_name_100002943"): "水墨余韵礼包",
    ("string/npc.uv.str", "name_500000364"): "守日少女拉斯",
    ("string/npc.uv.str", "field_name_500000364"): "水墨余韵礼包",
    # Item shop tabs (Fig 1, 3)
    ("string/itemshop.uv.str", "gldf_20261006_BlackInk"): "水墨余韵礼包",
    ("string/itemshop.uv.str", "univ_event_20200707_Snorkeling2"): "兑换",
    ("string/itemshop.uv.str", "gldf_20230530_monster_1"): "兑换",
    ("string/itemshop.uv.str", "gldf_20230725_WaterBomb_1"): "兑换",
    ("string/itemshop.uv.str", "gldf_20230919_wedding_1"): "兑换",
    ("string/itemshop.uv.str", "gldf_20231107_Constellation_1"): "兑换",
    ("string/itemshop.uv.str", "gldf_20240319_Seon_1"): "兑换",
    ("string/itemshop.uv.str", "tab_name_25Oriental_03"): "守日少女拉斯\\n商店",
    ("string/itemshop.uv.str", "tab_name_23_waterbomb_02"): "材料兑换",
    ("string/itemshop.uv.str", "tab_name_24_2wu_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_24_seon_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_24_SNK_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_24_Summer_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_24_phantom_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_24_FateZero_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_25_KnightsTemplar_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_25BunnyBunnyArad_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_25_SAO_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_25Oriental_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_26Arcana_02"): "内容兑换",
    ("string/itemshop.uv.str", "tab_name_26GalacticVoyager_02"): "内容兑换",
    # UI title (Fig 1)
    ("string/ui.uv.str", "CeraShopDetailInfo_TitleName_261006"): "水墨余韵礼包",
    # Fig 1 shop items (Black Ink Remanence / Blood Moon / Evergreen)
    ("string/stackable.uv.str", "name_590723139"): "血月稀有装扮套装礼盒",
    ("string/stackable.uv.str", "name_590723166"): "退换礼罐：血月稀有装扮套装礼盒",
    ("string/stackable.uv.str", "explain_590723166"): "可将1个血月稀有装扮套装礼盒兑换为80个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "name_590723142"): "血月武器装扮礼盒",
    ("string/stackable.uv.str", "name_590723167"): "退换礼罐：血月武器装扮礼盒",
    ("string/stackable.uv.str", "explain_590723167"): "可将1个血月武器装扮礼盒兑换为10个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "name_590723145"): "常青不屈称号礼盒",
    ("string/stackable.uv.str", "name_590723168"): "退换礼罐：常青不屈称号礼盒",
    ("string/stackable.uv.str", "explain_590723168"): "可将1个常青不屈称号礼盒兑换为15个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "name_590723146"): "自然之力光环自选礼盒",
    ("string/stackable.uv.str", "name_590723169"): "退换礼罐：自然之力光环自选礼盒",
    ("string/stackable.uv.str", "explain_590723169"): "可将1个自然之力光环自选礼盒兑换为15个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "name_590723100"): "水墨余韵装扮礼盒（外观）",
    ("string/stackable.uv.str", "name_590723111"): "水墨余韵装扮礼盒（外观）（网页商城）",
    ("string/stackable.uv.str", "name_590723132"): "水墨余韵武器装扮自选礼盒",
    ("string/stackable.uv.str", "name_590723148"): "水墨余韵武器装扮自选礼盒",
    ("string/stackable.uv.str", "name_590723116"): "水墨余韵称号变更券",
    ("string/stackable.uv.str", "name_590723117"): "水墨余韵称号变更券礼盒（10个）",
    ("string/stackable.uv.str", "name_590723151"): "水墨余韵特别称号宝珠自选礼盒",
    ("string/stackable.uv.str", "name_590723152"): "水墨余韵特别称号宝珠 [火强/全属性]",
    ("string/stackable.uv.str", "name_590723153"): "水墨余韵特别称号宝珠 [冰强/全属性]",
    ("string/skin.uv.str", "85_name"): "水墨余韵伤害字体",
    ("string/skin.uv.str", "85_title"): "水墨余韵伤害字体",
    ("string/skin.uv.str", "85_explain"): "水墨余韵伤害字体",
    ("string/skin.uv.str", "500000049_name"): "水墨余韵伤害字体",
    # Fig 3 shop items (Fateweaver / Card of Fatum / Card of Cosmos)
    ("string/stackable.uv.str", "name_590724123"): "命运秘仪稀有装扮套装礼盒",
    ("string/stackable.uv.str", "name_590724166"): "退换礼罐：命运秘仪稀有装扮套装礼盒",
    ("string/stackable.uv.str", "explain_590724166"): "可将1个命运秘仪稀有装扮套装礼盒兑换为80个命运秘仪礼包硬币。",
    ("string/stackable.uv.str", "name_590724128"): "命运秘仪武器装扮自选礼盒",
    ("string/stackable.uv.str", "name_590724167"): "退换礼罐：命运秘仪武器装扮自选礼盒",
    ("string/stackable.uv.str", "explain_590724167"): "可将1个命运秘仪武器装扮自选礼盒兑换为10个命运秘仪礼包硬币。",
    ("string/stackable.uv.str", "name_590724133"): "命运之牌光环礼盒",
    ("string/stackable.uv.str", "name_590724168"): "退换礼罐：命运之牌光环礼盒",
    ("string/stackable.uv.str", "explain_590724168"): "可将1个命运之牌光环礼盒兑换为15个命运秘仪礼包硬币。",
    ("string/stackable.uv.str", "name_590724143"): "宇宙之牌个人信息边框",
    ("string/stackable.uv.str", "name_590724174"): "退换礼罐：宇宙之牌个人信息边框",
    ("string/stackable.uv.str", "explain_590724174"): "可将1个宇宙之牌个人信息边框兑换为40个命运秘仪礼包硬币。",
    # Fig 4 Mystical Arcane Box & Radiant Rare Clone Avatar Box
    ("string/stackable.uv.str", "name_590721239"): "璀璨稀有克隆装扮礼盒",
    ("string/stackable.uv.str", "name_590722350"): "璀璨稀有克隆装扮礼盒",
    ("string/stackable.uv.str", "name_590723581"): "璀璨稀有克隆装扮礼盒",
    # Fig 5 Reinforcement Protection Ticket
    ("string/stackable.uv.str", "name_50001357"): "装备强化保护券",
    ("string/stackable.uv.str", "name_50010288"): "装备强化保护券",
    ("string/stackable.uv.str", "explain_50001975"): "内含 1 张装备强化保护券。",
    # Missed Fig 1/2/3/4/5 exact keys
    ("string/stackable.uv.str", "name_590721373"): "光环装扮徽章转移器（白金/多彩）",
    ("string/stackable.uv.str", "name_590723019"): "光环装扮徽章转移器（白金/多彩）",
    ("string/stackable.uv.str", "name_590723157"): "光环装扮徽章转移器（白金/多彩）",
    ("string/stackable.uv.str", "explain_590723157"): "可将一套光环装扮上的徽章转移至另一套光环装扮上。\\n\\n（原光环装扮将被销毁。）\\n\\n（仅限同时拥有白金徽章镶嵌栏与2个多彩徽章镶嵌栏的光环装扮之间进行转移。）",
    ("string/stackable.uv.str", "name_590724157"): "光环装扮徽章转移器（白金/多彩）",
    ("string/stackable.uv.str", "explain_590724157"): "可将一套光环装扮上的徽章转移至另一套光环装扮上。\\n\\n（原光环装扮将被销毁。）\\n\\n（仅限同时拥有白金徽章镶嵌栏与2个多彩徽章镶嵌栏的光环装扮之间进行转移。）",
    ("string/stackable.uv.str", "name_590723136"): "特别背景画面券 [水墨月魔插画]",
    ("string/stackable.uv.str", "name_590723149"): "特别背景画面券 [水墨血魔插画]",
    ("string/stackable.uv.str", "explain_590723123"): "开启后，可获得以下道具：\\n- 水墨余韵武器装扮自选礼盒 x1\\n- 水墨余韵礼包硬币 x1\\n\\n获得的道具为账号绑定。",
    ("string/stackable.uv.str", "explain_590723124"): "开启后，可获得以下道具：\\n- 水墨余韵装扮礼盒（外观）[E款] x1\\n- 水墨余韵礼包硬币 x1\\n\\n获得的道具为账号绑定。",
    ("string/stackable.uv.str", "explain_590723132"): "开启后，可自选职业获得 1 件水墨余韵武器装扮。\\n\\n获得的武器装扮无法交易/合成/分解/染色。\\n\\n不包含帝国卫士职业的装扮。",
    ("string/stackable.uv.str", "explain_590723148"): "开启后，可自选职业获得 1 件水墨余韵武器装扮。\\n\\n获得的武器装扮无法交易/合成/分解/染色。\\n\\n不包含帝国卫士职业的装扮。",
    ("string/stackable.uv.str", "explain_590723116"): "可用于水墨余韵称号，按一定概率获得 1 个水墨余韵称号（53种之一）或 1 个四季美德白金称号自选礼盒。\\n\\n对封装称号使用时，获得的白金称号自选礼盒可交易1次，交易后变为账号绑定；礼盒内自选称号为永久且封装。\\n对不可交易称号使用时，获得的称号为不可交易。",
    ("string/stackable.uv.str", "explain_590723117"): "开启后，可获得 10 张水墨余韵称号变更券。\\n\\n获得的道具可以交易。",
    ("string/stackable.uv.str", "explain_590723139"): "开启后，可从以下稀有装扮套装礼盒中自选获得 1 个：\\n- 水墨血魔稀有装扮套装礼盒：鬼剑士（男）/黑暗武士\\n- 水墨月魔稀有装扮套装礼盒：格斗家（女）\\n\\n获得的道具为永久且不可交易/染色。",
    ("string/stackable.uv.str", "explain_590723142"): "开启后，可从以下礼盒中自选获得 1 个：\\n- 水墨血魔武器装扮礼盒：鬼剑士（男）/黑暗武士\\n- 墨华臂铠武器装扮礼盒：格斗家（女）\\n\\n获得的礼盒及武器装扮仅限对应职业使用。",
    ("string/stackable.uv.str", "explain_590723145"): "开启后，可获得以下道具：\\n- 常青不屈称号\\n\\n获得的道具为永久且不可交易。",
    ("string/stackable.uv.str", "explain_590723146"): "开启后，可从以下光环中自选获得 1 个：\\n- 自然之力 梅\\n- 自然之力 兰\\n- 自然之力 菊\\n- 自然之力 竹\\n\\n获得的光环装扮带有 2 个多彩徽章镶嵌栏与 1 个白金徽章镶嵌栏。",
    ("string/stackable.uv.str", "explain_590723151"): "开启后，可从以下水墨余韵特别称号宝珠中自选获得 1 个：\\n- 火属性强化 +6 / 四维 +25\\n- 冰属性强化 +6 / 四维 +25\\n- 光属性强化 +6 / 四维 +25\\n- 暗属性强化 +6 / 四维 +25\\n- 全属性强化 +4 / 四维 +25",
    ("string/stackable.uv.str", "explain_590723170"): "可将 1 个水墨余韵装扮礼盒（外观）[E款]兑换为 5 个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "explain_590723171"): "可将 1 个水墨余韵武器装扮自选礼盒兑换为 2 个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "explain_590723172"): "可将 1 个特别背景画面券 [水墨血魔插画]兑换为 60 个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "explain_590723173"): "可将 1 个水墨余韵伤害字体兑换为 2 个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "explain_590723174"): "可将 1 个水墨余韵称号变更券礼盒（10个）兑换为 1 个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "explain_590723175"): "可将 1 个水墨余韵特别称号宝珠自选礼盒兑换为 1 个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "explain_590723176"): "可将 1 个光环装扮徽章转移器（白金/多彩）兑换为 1 个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "explain_590723177"): "可将 1 个称号跨界石兑换为 1 个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "explain_590723178"): "可将 1 个宠物跨界石兑换为 1 个水墨余韵礼包硬币。",
    ("string/stackable.uv.str", "name_590723170"): "退换礼罐：水墨余韵装扮礼盒（外观）[E款]",
    ("string/stackable.uv.str", "name_590723171"): "退换礼罐：水墨余韵武器装扮自选礼盒",
    ("string/stackable.uv.str", "name_590723172"): "退换礼罐：特别背景画面券 [水墨血魔插画]",
    ("string/stackable.uv.str", "name_590723173"): "退换礼罐：水墨余韵伤害字体",
    ("string/stackable.uv.str", "name_590723174"): "退换礼罐：水墨余韵称号变更券礼盒（10个）",
    ("string/stackable.uv.str", "name_590723175"): "退换礼罐：水墨余韵特别称号宝珠自选礼盒",
    ("string/stackable.uv.str", "name_590723176"): "退换礼罐：光环装扮徽章转移器（白金/多彩）",
    ("string/stackable.uv.str", "name_590723177"): "退换礼罐：称号跨界石",
    ("string/stackable.uv.str", "name_590723178"): "退换礼罐：宠物跨界石",
    ("string/stackable.uv.str", "name_590724122"): "命运织造女神白金宠物自选礼盒",
    ("string/stackable.uv.str", "explain_590724123"): "开启后，可从以下稀有装扮套装礼盒中自选获得 1 个：\\n- 胜利之神稀有装扮套装礼盒：鬼剑士（男）/黑暗武士\\n- 宇宙女神稀有装扮套装礼盒：鬼剑士（女）\\n- 命运女神稀有装扮套装礼盒：守护者\\n- 审判之神稀有装扮套装礼盒：枪剑士",
    ("string/stackable.uv.str", "explain_590724128"): "开启后，可从以下武器装扮礼盒中自选获得 1 个：\\n- 命运秘仪：胜利巨剑礼盒：鬼剑士（男）/黑暗武士\\n- 命运秘仪：宇宙之刃礼盒：鬼剑士（女）\\n- 命运秘仪：天命机刃礼盒：守护者\\n- 命运秘仪：审判衡刃礼盒：枪剑士",
    ("string/stackable.uv.str", "explain_590724133"): "开启后，可获得以下道具：\\n- 命运之牌光环装扮\\n\\n获得的光环装扮带有 2 个多彩徽章镶嵌栏与 1 个白金徽章镶嵌栏。\\n\\n获得的光环装扮为永久，无法交易/分解/合成。",
    ("string/stackable.uv.str", "explain_590724142"): "将「宇宙之牌」特别背景画面添加至角色选择界面背景列表中。\\n可在角色选择界面 - 设置中切换背景画面。\\n应用后的背景画面永久有效。",
    ("string/stackable.uv.str", "explain_590724143"): "将此道具登记至皮肤仓库。\\n可在皮肤仓库中应用该个人信息边框。\\n（仅对使用该道具的角色生效。）\\n应用后的个人信息边框永久有效。",
    ("string/stackable.uv.str", "name_590724178"): "退换礼罐：光环装扮徽章转移器（白金/多彩）",
    ("string/stackable.uv.str", "explain_590724178"): "可将 1 个光环装扮徽章转移器（白金/多彩）兑换为 1 个命运秘仪礼包硬币。",
    ("string/stackable.uv.str", "name_590724179"): "退换礼罐：称号跨界石",
    ("string/stackable.uv.str", "explain_590724179"): "可将 1 个称号跨界石兑换为 1 个命运秘仪礼包硬币。",
    ("string/stackable.uv.str", "name_590724180"): "退换礼罐：宠物跨界石",
    ("string/stackable.uv.str", "explain_590724180"): "可将 1 个宠物跨界石兑换为 1 个命运秘仪礼包硬币。",
    ("string/stackable.uv.str", "explain_590717431"): "蕴含各种道具的神秘盒子。\\n放入魔锤开启装置中即可打开此奥秘袖珍罐。\\n每次使用消耗1个强化神秘奥秘袖珍罐，可随机获得多种道具。\\n\\n* 注意事项\\n强化神秘奥秘袖珍罐与神秘奥秘袖珍罐不共享额外奖励次数或特殊次数。\\n开启获得的强化奥秘碎片可在2025年5月13日 09:00 UTC前，前往西海岸NPC丹青处兑换特殊奖励。",
    ("string/stackable.uv.str", "explain_590719043"): "蕴含各种道具的神秘盒子。\\n放入魔锤开启装置中即可打开此奥秘袖珍罐。\\n每次使用消耗1个强化神秘奥秘袖珍罐，可随机获得多种道具。\\n\\n* 注意事项\\n强化神秘奥秘袖珍罐与神秘奥秘袖珍罐不共享额外奖励次数或特殊次数。\\n开启获得的强化奥秘碎片可在2025年9月16日 09:00 UTC前，前往西海岸NPC丹青处兑换特殊奖励。",
    # Latest screenshot targets: 解放的痕迹 & background guide bubble
    ("string/stackable.uv.str", "explain_10357411"): "开启封印之锁时，由神秘力量产生的痕迹。\\n\\n可在西海岸NPC丹青的特别商店中购买商品。\\n\\n（右键点击该道具可打开丹青的特别商店。）\\n该功能仅限在城镇中使用。",
    ("string/ui.uv.str", "Webguide_button_desc"): "冒险家，感到迷茫了吗？\\n来看看这些攻略指南吧！",
    # Latest screenshot targets: 1 服务器喇叭(s) & Security Warning UI
    ("string/dnf.uv.str", "949"): "%d 个 %s",
    ("string/dnf.uv.str", "42077"): "背包内最多只能持有 %d 个 %s。",
    ("string/dnf.uv.str", "13216"): "已连续 %d 天保持「安全」保护等级。",
    ("string/dnf.uv.str", "19290"): "获得 %d 个决斗场印章。",
    ("string/dnf.uv.str", "60305"): "绑定安全令牌(OTP)",
    ("string/ui.uv.str", "hc_SecurityWarningWindow_39"): "可兑换安全印章",
    ("string/ui.uv.str", "SecurityWarringWindow_00"): "安全提示",
    ("string/ui.uv.str", "SecurityWarringWindow_02"): "为保障账号安全，请绑定哥布林密码锁。\\n角色达到 20 级后需启用安全保护。",
    ("string/ui.uv.str", "SecurityWarringWindow_03"): "哥布林密码锁\\n通过哥布林小游戏\\n保护游戏内交易安全。",
    ("string/ui.uv.str", "SecurityWarringWindow_07"): "3. OTP\\n   使用动态口令的安全保护服务。",
    ("string/ui.uv.str", "SecurityWarringWindow_08"): "绑定安全令牌(OTP)",
}

# Exact value-level translations (applied across tables whenever value matches verbatim!)
CURATED_EXACT_VALUES: Dict[str, str] = {
    "Fateweaving Goddess": "命运织造女神",
    "Sunkeeper Lass": "守日少女拉斯",
    "Exchange": "兑换",
    "Black Ink Remanence Pkg.": "水墨余韵礼包",
    "Black Ink Remanence Package": "水墨余韵礼包",
    "Black Ink Remanence": "水墨余韵",
    "Black Ink Remanence Damage Font": "水墨余韵伤害字体",
    "Black Ink Remanence Title Change Ticket": "水墨余韵称号变更券",
    "Black Ink Remanence Special Title Bead": "水墨余韵特别称号宝珠",
    "Black Ink Remanence Avatar Box": "水墨余韵装扮礼盒",
    "Black Ink Remanence Weapon Avatar Selection Box": "水墨余韵武器装扮自选礼盒",
    "Blood Moon Rare Avatar Full Set Box": "血月稀有装扮套装礼盒",
    "Blood Moon Weapon Avatar Box": "血月武器装扮礼盒",
    "Evergreen Fortitude Title Box": "常青不屈称号礼盒",
    "Nature Energy Aura Selection Box": "自然之力光环自选礼盒",
    "Aura Avatar Emblem Transporter": "光环装扮徽章转移器",
    "Aura Avatar Emblem Transporter (Platinum/Multicolor)": "光环装扮徽章转移器（白金/多彩）",
    "Aura Avatar Emblem Transporter (Platinum/Multicolored)": "光环装扮徽章转移器（白金/多彩）",
    "Transcendent Stone [Title]": "称号跨界石",
    "Transcendent Stone [Creature]": "宠物跨界石",
    "Fateweaver Rare Avatar Full Set Box": "命运秘仪稀有装扮套装礼盒",
    "Fateweaver Weapon Avatar Selection Box": "命运秘仪武器装扮自选礼盒",
    "Card of Fatum Aura Box": "命运之牌光环礼盒",
    "Card of Cosmos My Info Frame": "宇宙之牌个人信息边框",
    "Radiant Rare Clone Avatar Box": "璀璨稀有克隆装扮礼盒",
    "Reinforcement Protection Ticket": "装备强化保护券",
    "Amplification Protection Ticket": "装备增幅保护券",
    "[Event] Amplification Protection Ticket": "[活动] 装备增幅保护券",
    "[Sweet Deal] Amplification Protection Ticket": "[特惠] 装备增幅保护券",
    "[Special Deal] Amplification Protection Ticket": "[特别优惠] 装备增幅保护券",
    "Amplification Protection Ticket Box": "装备增幅保护券礼盒",
    "Amplification Protection Ticket [Webstore]": "装备增幅保护券 [网页商城]",
    "[Event] Reinforcement Protection Ticket": "[活动] 装备强化保护券",
    "Kaleido Box": "装备品级调整箱",
    "Master Kaleido Box": "大师级装备品级调整箱",
    "Advanced Kaleido Box": "高级装备品级调整箱",
    "Skeleton Key": "魔锤",
    "Life Token": "复活币",
    "Remy's Touch": "雷米的援助",
    "Remy's Sparkling Touch": "闪亮的雷米援助",
    "Master Contract Package": "达人/霸王/成长/晶之契约礼包",
    "Silver Safe Upgrade Kit": "白银金库升级工具",
    "Gold Safe Upgrade Kit": "黄金金库升级工具",
    "Creature Food": "宠物饲料",
    "Contains 8 pieces of untradable look avatars.\\n\\nContained Avatars cannot be traded/sundered/combined, but can be dyed.":
        "开启后，可获得 8 件不可交易的外观装扮。\\n\\n获得的装扮无法交易/分解/合成，但可以染色。",
    "Can only be used on Lv. 110 or above equipment.":
        "仅可用于 Lv. 110 及以上的装备。",
    "Shares cooldown with Remy's Touch and Remy's Sparkling Touch.":
        "与雷米的援助、闪亮的雷米援助共享冷却时间。",
    "Shares cooldown with Remy's Touch, and Remy's Sparkling Touch.":
        "与雷米的援助、闪亮的雷米援助共享冷却时间。",
    "Has a chance to Reinforce equipment.\\nDoes not consume Clear Cube Fragments or Gold.":
        "使用后，有一定几率强化装备。\\n不消耗无色小晶块与金币。",
    "Contains 1 Kaleido Box. (unlimited)":
        "开启后，可获得 1 个装备品级调整箱（永久）。",
    "Contains a Kaleido Box. Kaleido Box is given as untradable and permanent.":
        "开启后，可获得 1 个装备品级调整箱。获得的装备品级调整箱为不可交易且永久。",
    "Contains a Skeleton Key(Untradable).":
        "开启后，可获得 1 个魔锤（不可交易）。",
    "Contains Master Contract Package 3-days.":
        "开启后，可获得 3 天达人/霸王/成长/晶之契约礼包。",
    "Use Skeleton Keys to unseal Lost Treasures.\\nYou need 3 Skeleton Keys to unseal 1 Lost Treasure.":
        "使用魔锤开启神秘奥秘袖珍罐。\\n每开启 1 个需消耗 3 个魔锤。",
    "Upgrades your Safe I to Silver when opened.\\n(Cannot be used on Silver or higher safes.)":
        "使用后，可将基础金库升级为白银金库。\\n（白银及更高等级的金库无法使用。）",
    "A mystical box containing various items.\\nThis arcane box can be opened only by placing it within a magic device.\\n1 Mystical Arcane Box is consumed upon use, allowing for various items to be obtained randomly.":
        "蕴含各种道具的神秘盒子。\\n放入魔锤开启装置中即可打开此奥秘袖珍罐。\\n每次使用消耗1个神秘奥秘袖珍罐，可随机获得多种道具。",
    "This item is automatically consumed to protect an equipment from being destroyed when attempting to Reinforce to +11 (+13 for weapons) or higher via Kiri's Reinforcement menu or Single-use Equipment Reinforcer. This item can only be used if it is in your inventory at the time of Reinforcement.\\nItems that are protected by this item will have their Reinforcement level reset to +0 upon Reinforcement failure instead of being destroyed.":
        "在凯丽处或使用一次性装备强化器将装备强化至+11（武器为+13）及以上失败时，会自动消耗此道具以保护装备不被销毁。\\n仅在背包内持有时生效。\\n受到保护的装备在强化失败后不会被销毁，而是重置为+0。",
    "This item is automatically consumed to protect an equipment from being destroyed when attempting to reinforce to +11 (+13 for weapons) or higher via Kiri's reinforcement menu or Single-use Equipment Reinforcer. This item can only be used if it is in your inventory at the time of reinforcement.\\nItems that are protected by this item will have their reinforcement level reset to +0.\\n(Not applicable to Amplification)":
        "在凯丽处或使用一次性装备强化器将装备强化至+11（武器为+13）及以上失败时，会自动消耗此道具以保护装备不被销毁。\\n仅在背包内持有时生效。\\n受到保护的装备在强化失败后不会被销毁，而是重置为+0。\\n（不适用于增幅装备）",
    "This item is automatically consumed to protect an equipment from being destroyed when attempting to reinforce to +11 (+13 for weapons) or higher via Kiri's reinforcement menu or Single-use Equipment Reinforcer.\\nThis item can only be used if it is in your inventory at the time of reinforcement.\\nItems that are protected by this item will have their reinforcement level reset to +0.":
        "在凯丽处或使用一次性装备强化器将装备强化至+11（武器为+13）及以上失败时，会自动消耗此道具以保护装备不被销毁。\\n仅在背包内持有时生效。\\n受到保护的装备在强化失败后不会被销毁，而是重置为+0。",
    "This item is automatically consumed to protect an equipment from being destroyed when attempting to Amplify to +11 or higher via Klonter's Amplification menu or Single-use Equipment Amplifier. This item can only be used if it is in your inventory at the time of Amplification.\\n\\nItems that are protected by this item will have their Amplification level reset to +0 upon Amplification failure instead of being destroyed.":
        "在克伦特处或使用一次性装备增幅器将装备增幅至+11及以上失败时，会自动消耗此道具以保护装备不被销毁。\\n仅在背包内持有时生效。\\n\\n受到保护的装备在增幅失败后不会被销毁，而是重置为+0。",
    # Danjin's Special Shop / Sealed Padlock / Liberation Traces
    "Traces of a mysterious force caused by opening a Sealed Padlock.\\n\\nCan be used to shop at West Coast NPC Danjin's Special Shop.\\n\\n(Right-click the item to open Danjin's Special Shop.)\\nThis feature is only available in town.":
        "开启封印之锁时，由神秘力量产生的痕迹。\\n\\n可在西海岸NPC丹青的特别商店中购买商品。\\n\\n（右键点击该道具可打开丹青的特别商店。）\\n该功能仅限在城镇中使用。",
    "A fragment from a Mystical Arcane Box.\\nCan be exchanged for special items through NPC Danjin's Special Shop located in West Coast.":
        "从神秘奥秘袖珍罐中获得的碎片。\\n可在西海岸NPC丹青的特别商店中兑换特殊道具。",
    "A fragment from a Mystical Arcane Box.\\nCan be exchanged for special items through NPC Danjin's Special Shop located in Hendon Myre.":
        "从神秘奥秘袖珍罐中获得的碎片。\\n可在赫顿玛尔NPC丹青的特别商店中兑换特殊道具。",
    "A coin engraved with an image of Danji.\\n\\nThese coins can be used to purchase items in NPC Danjin's Special Shop located in West Coast.":
        "刻有土罐图案的硬币。\\n\\n可在西海岸NPC丹青的特别商店中购买道具。",
    "Contains 20 [DANJI] Gold Danji Coins.\\n\\n<[DANJI] Gold Danji Coin>\\nThese coins can be used to purchase items in NPC Danjin's Special Shop located in West Coast.":
        "开启后，可获得 20 个 [土罐] 黄金土罐硬币。\\n\\n<[土罐] 黄金土罐硬币>\\n可在西海岸NPC丹青的特别商店中购买道具。",
    "Contains 3 Beads from a type of [Danjin's Special Shop] Accessory Bead of your choice.\\n\\n(Obtained Beads have expiry dates and are given as account-bound.)\\n\\n* Content Details\\n- [Danjin's Special Shop] Accessory Bead (Light/Shadow Elemental Damage): Light/Shadow Elemental Damage +35\\n- [Danjin's Special Shop] Accessory Bead (Fire/Water Elemental Damage): Fire/Water Elemental Damage +35\\n- [Danjin's Special Shop] Accessory Bead (Light/Fire Elemental Damage): Light/Fire Elemental Damage +35\\n- [Danjin's Special Shop] Accessory Bead (Shadow/Water Elemental Damage): Shadow/Water Elemental Damage +35\\n- [Danjin's Special Shop] Accessory Bead (All Elemental Damage): All Elemental Damage +33":
        "开启后，可自选获得 3 个 [丹青特别商店] 首饰宝珠。\\n\\n（获得的宝珠有使用期限，为账号绑定。）\\n\\n* 道具详情\\n- [丹青特别商店] 首饰宝珠（光/暗属性强化）：光/暗属性强化 +35\\n- [丹青特别商店] 首饰宝珠（火/冰属性强化）：火/冰属性强化 +35\\n- [丹青特别商店] 首饰宝珠（光/火属性强化）：光/火属性强化 +35\\n- [丹青特别商店] 首饰宝珠（暗/冰属性强化）：暗/冰属性强化 +35\\n- [丹青特别商店] 首饰宝珠（全属性强化）：所有属性强化 +33",
    "Contains 3 [Danjin's Special Shop] Accessory Beads (STR, INT, VIT, SPR).\\n\\n(Obtained Beads have expiry dates and are given as account-bound.)\\n\\n* Content Details\\n- [Danjin's Special Shop] Accessory Bead (STR, INT, VIT, SPR): STR +90, INT +90, +VIT +90, SPR +90":
        "开启后，可获得 3 个 [丹青特别商店] 首饰宝珠（力/智/体/精）。\\n\\n（获得的宝珠有使用期限，为账号绑定。）\\n\\n* 道具详情\\n- [丹青特别商店] 首饰宝珠（力/智/体/精）：力量 +90，智力 +90，体力 +90，精神 +90",
    "Refunds [Danjin's Special Shop] Single-Use Equipment Amplifier for 1 [DANJI] Gold Danji Coin.":
        "可将 [丹青特别商店] 一次性装备增幅器退换为 1 个 [土罐] 黄金土罐硬币。",
    "Refunds [Danjin's Special Shop] Single-Use Equipment Reinforcer for 1 [DANJI] Gold Danji Coin.":
        "可将 [丹青特别商店] 一次性装备强化器退换为 1 个 [土罐] 黄金土罐硬币。",
    "Refunds [Danjin's Special Shop] Kaleido Box (2) for 1 [DANJI] Gold Danji Coin.":
        "可将 [丹青特别商店] 装备品级调整箱 (2个) 退换为 1 个 [土罐] 黄金土罐硬币。",
    "Refunds [Danjin's Special Shop] Flashy Golden Pot Hat Avatar Box for 5 [DANJI] Gold Danji Coins.":
        "可将 [丹青特别商店] 闪耀黄金土罐帽子装扮礼盒退换为 5 个 [土罐] 黄金土罐硬币。",
    "Refunds [Danjin's Special Shop] Golden/Silver Danjin Cape Avatar Box for 15 [DANJI] Gold Danji Coins.":
        "可将 [丹青特别商店] 金/银土罐披风装扮礼盒退换为 15 个 [土罐] 黄金土罐硬币。",
    "Imbues an item with a Dimensional ability of your choice, and increases its Amplification level from +3 to +12, according to each of their rates.\\n<tst::COLOR_POPUP_WARNING1>Overwrites the item's current Reinforcement level.\\n<tst::default>Can't be used on Otherversal Energy equipment. The same Dimensional ability can't be added more than once.\\nCan only be used on Lv. 55 Rare or better equipment.\\nCan't be used on items that can't be amplified.\\n\\n[Danjin's Special Shop] Golden Amplification Grimoire\\n- Shop Selling Price: 30 million Gold":
        "为装备赋予自选异次元属性，并按概率增幅至 +3~+12。\\n<tst::COLOR_POPUP_WARNING1>会覆盖装备当前的强化等级。\\n<tst::default>无法用于带有异界气息的装备，且无法重复赋予相同的异次元属性。\\n仅可用于 Lv. 55 及以上稀有品级装备。\\n无法用于不可增幅的装备。\\n\\n[丹青特别商店] 黄金增幅书\\n- 商店出售价格：3000万金币",
    "Imbues an item with a Dimensional ability of your choice, and increases its Amplification level to +3 - 6, according to each of their Amplification rates.\\nOverwrites the item's current Amplification level.\\nCan't be used on Otherversal Energy equipment. The same Dimensional ability can't be added more than once.\\nCan only be used on Level 55 Rare or better equipment.\\nCan't be used on items that can't be amplified.\\n\\n[Danjin's Special Shop] Silver Amplification Grimoire\\n- Shop Selling Price: 20 million Gold":
        "为装备赋予自选异次元属性，并按概率增幅至 +3~+6。\\n会覆盖装备当前的增幅等级。\\n无法用于带有异界气息的装备，且无法重复赋予相同的异次元属性。\\n仅可用于 Lv. 55 及以上稀有品级装备。\\n无法用于不可增幅的装备。\\n\\n[丹青特别商店] 白银增幅书\\n- 商店出售价格：2000万金币",
    "Contains 40 Danjin's Special Gold Coins.\\n\\n* Danjin's Special Gold Coin\\nUsed to shop at NPC Danjin's Special Shop in West Coast.\\nSold for 1 million Gold to shops apiece.\\nThese coins bind to your account and last permanently.":
        "开启后，可获得 40 个丹青特别金币。\\n\\n* 丹青特别金币\\n可在西海岸NPC丹青的特别商店中购买道具。\\n每个可向商店出售换取 100万金币。\\n该硬币为账号绑定且永久有效。",
    "Returns a [Danjin's Special Shop] (Old) Ancient Bind Cube Box to 5 Danjin's Special Gold Coins.":
        "可将 [丹青特别商店]（旧）远古装扮合成器礼盒退换为 5 个丹青特别金币。",
    "Returns a [Danjin's Special Shop] Buff Enhancement Platinum Emblem Selection Box (Archer Excluded) to 3 Danjin's Special Gold Coins.":
        "可将 [丹青特别商店] 增益强化白金徽章自选礼盒（不含弓箭手）退换为 3 个丹青特别金币。",
    "Contains 2 Warped Dimension Cubes [Account-Bound].\\n\\n[Danjin's Special Shop] Warped Dimension Cube [Account-Bound] Box (2)\\n- Shop Selling Price: 1 million Gold":
        "开启后，可获得 2 个扭曲的次元晶体（账号绑定）。\\n\\n[丹青特别商店] 扭曲的次元晶体（账号绑定）礼盒 (2个)\\n- 商店出售价格：100万金币",
    "Contains 300 Condensed Mist Cores.\\n\\n[Danjin's Special Shop] Condensed Mist Core (300) Box\\n- Shop Selling Price: 4 million Gold":
        "开启后，可获得 300 个浓缩的迷雾核心。\\n\\n[丹青特别商店] 浓缩的迷雾核心 (300个) 礼盒\\n- 商店出售价格：400万金币",
    "A token with Behi etched upon it.\\n\\nCan be obtained by rolling the dice or completing event missions of Arad Friends Monopoly.\\n\\nCan be exchanged for various gifts in the NPC Danjin's Special Shop located in Seria's Room and Hendon Myre.":
        "刻有贝希图案的代币。\\n\\n可通过阿拉德好友大富翁掷骰子或完成活动任务获得。\\n\\n可在赛丽亚房间与赫顿玛尔的NPC丹青特别商店中兑换各种礼物。",
    "Contains 100 Freedom Keys and 34 Sealed Padlocks.\\n\\nThe Freedom Keys are untradable and permanent.":
        "开启后，可获得 100 个解放之钥和 34 个封印之锁。\\n\\n获得的解放之钥为不可交易且永久。",
    # Top 45 high-frequency untranslated explain_* on CJK-named stackable items
    "Contains weapons and armors for adventures":
        "内含冒险所需的武器与防具。",
    "Contains 1 DPS Platinum Emblems of a type of your choice.\\nObtained Emblem can be traded once, and will become account-bound after being traded.":
        "开启后，可自选获得 1 个输出类白金徽章。\\n获得的徽章可交易 1 次，交易后变为账号绑定。",
    "Contains 1 Buff Enhancement Platinum Emblems of a type of your choice.\\nObtained Emblem can be traded once, and will become account-bound after being traded.":
        "开启后，可自选获得 1 个增益强化类白金徽章。\\n获得的徽章可交易 1 次，交易后变为账号绑定。",
    "Sets Equipment items and their options to the highest grade and the max amounts.\\nUnlike the normal Kaleido Box, this item cannot be used on titles or to regrade the suffixes of unsealed Magic-sealed items.\\nCan be used on items of all rarities excluding Mythic items.":
        "将装备及属性调整为最高品级与最大值。\\n与普通装备品级调整箱不同，无法用于称号或调整魔法封印装备的后缀。\\n可用于除神话外的所有品级装备。",
    "Sets Equipment items and their options to the highest grade and the max amounts.\\nUnlike the normal Kaleido Box, this item cannot be used on titles or to regrade the suffixes of unsealed Magic-sealed items.":
        "将装备及属性调整为最高品级与最大值。\\n与普通装备品级调整箱不同，无法用于称号或调整魔法封印装备的后缀。",
    "Can be used to retexturize Legendary/Epic/Mythic Armor items that are at a certain level or above. Does not consume Legendary Souls, texture-specific special materials, or Gold.\\n\\n- Legendary: Lv. 100\\n- Epic: Lv. 85, 95, 100, 105\\n- Mythic: Lv. 105":
        "可用于变更指定等级及以上传说/史诗/神话防具的材质，不消耗传说灵魂、材质专属材料及金币。\\n\\n- 传说：Lv. 100\\n- 史诗：Lv. 85、95、100、105\\n- 神话：Lv. 105",
    "Right click to open the Dye window. You can dye the rare avatar by drag and dropping it into the window.\\nCannot be used on Skin Avatars, Clone Avatars, Aura Avatars, Event Avatars and equipped avatars.\\nCan only be used in town.":
        "右键点击打开染色窗口，将稀有装扮拖入窗口即可染色。\\n无法用于皮肤装扮、克隆装扮、光环装扮、活动装扮及已穿戴的装扮。\\n仅限在城镇中使用。",
    "Randomly contains 100%% +12 Reinforcement Ticket - 10%% +12 Reinforcement Ticket.\\nReinforcement Ticket is obtained as tradable.\\n\\nObtainable Items\\n- 100%% +12 Reinforcement Ticket\\n- 90%% +12 Reinforcement Ticket\\n- 70%% +12 Reinforcement Ticket\\n- 50%% +12 Reinforcement Ticket\\n- 30%% +12 Reinforcement Ticket\\n- 10%% +12 Reinforcement Ticket":
        "随机获得 1 张 +12 装备强化券（100%%~10%%）。\\n获得的强化券可以交易。\\n\\n可获得道具\\n- +12 装备强化券（100%%）\\n- +12 装备强化券（90%%）\\n- +12 装备强化券（70%%）\\n- +12 装备强化券（50%%）\\n- +12 装备强化券（30%%）\\n- +12 装备强化券（10%%）",
    "Randomly contains 100%% +12 Reinforcement Ticket - 10%% +12 Reinforcement Ticket.\\nObtained Item can be traded once, and will become account-bound after being traded.\\n\\nObtainable Items\\n- 100%% +12 Reinforcement Ticket\\n- 90%% +12 Reinforcement Ticket\\n- 70%% +12 Reinforcement Ticket\\n- 50%% +12 Reinforcement Ticket\\n- 30%% +12 Reinforcement Ticket\\n- 10%% +12 Reinforcement Ticket":
        "随机获得 1 张 +12 装备强化券（100%%~10%%）。\\n获得的强化券可交易 1 次，交易后变为账号绑定。\\n\\n可获得道具\\n- +12 装备强化券（100%%）\\n- +12 装备强化券（90%%）\\n- +12 装备强化券（70%%）\\n- +12 装备强化券（50%%）\\n- +12 装备强化券（30%%）\\n- +12 装备强化券（10%%）",
    "Adds a Dimensional ability of your choice and Amplifies items from +3 to + 6. Overwrites the target item's current Amplification level.\\nCan't be used on Otherversal Energy equipment, and the same Dimensional ability can't be added more than once.\\nCan only be used on Rare or higher-grade equipment at Lv. 55 or above.":
        "为装备赋予自选异次元属性，并随机增幅至 +3~+6。会覆盖目标装备当前的增幅等级。\\n无法用于带有异界气息的装备，且无法重复赋予相同的异次元属性。\\n仅可用于 Lv. 55 及以上稀有品级装备。",
    "Contains 2 Gold Emblems of a type of your choice.\\n\\n(Obtained Gold Emblems have a deletion date and are given as account-bound.)\\n\\n(Obtained Gold Emblems cannot be synthesized and can only be equipped onto untradable Avatars.)":
        "开启后，可自选获得 2 个华丽（灿烂）徽章。\\n\\n（获得的徽章有删除期限，为账号绑定。）\\n\\n（获得的徽章无法合成，仅可镶嵌至不可交易的装扮上。）",
    "Adds a Dimensional ability of your choice and amplifies an item to +8 - +13, according to set rates.\\nRemoves the target item's current Reinforcement/Amplification level.\\nCannot be used on Otherversal Energy equipment.\\nIf a Dimensional ability already exists, the same one cannot be chosen. Can only be used on Lv. 55 Rare equipment or above.":
        "为装备赋予自选异次元属性，并按概率增幅至 +8~+13。\\n会清除目标装备当前的强化/增幅等级。\\n无法用于带有异界气息的装备。\\n若已存在异次元属性，无法选择相同属性。仅可用于 Lv. 55 及以上稀有品级装备。",
    "Can be used on Valhalla titles for a chance of adding a Level 15 - 70 skill for the corresponding character class at Level 1 - 2.\\n(Certain skills may be excluded. Level 1 - 70 skills for the Side Story characters.)":
        "可用于瓦尔哈拉称号，有一定几率为其赋予对应职业 Lv. 15~70 技能 +1~+2。\\n（部分技能除外；外传角色同样适用 Lv. 15~70 技能。）",
    "Enables you to select a Fragmented Abyss Set accessory. These Accessory items cannot be traded or disassembled.":
        "开启后，可自选获得 1 件深渊之鳞套装首饰。获得的装备无法交易或分解。",
    "Enables you to select a Fragmented Abyss Set Armor item. These Armor items cannot be traded or disassembled.":
        "开启后，可自选获得 1 件深渊之鳞套装防具。获得的装备无法交易或分解。",
    "Enables you to select a Encroached Abyss Set Special Equipment item. These Special Equipment items cannot be traded or disassembled.":
        "开启后，可自选获得 1 件侵蚀之渊套装特殊装备。获得的装备无法交易或分解。",
    "Enables you to select a Distorted Abyss Set Special Equipment item. These Special Equipment items cannot be traded or disassembled.":
        "开启后，可自选获得 1 件扭曲之渊套装特殊装备。获得的装备无法交易或分解。",
    "Enables you to select a Warped Abyss Set Special Equipment item. These Special Equipment items cannot be traded or disassembled.":
        "开启后，可自选获得 1 件时空之渊套装特殊装备。获得的装备无法交易或分解。",
    "Adds a Dimensional ability of your choice and Amplifies items from +8 to +13.\\nOverwrites the target item's current Amplification level.\\n\\nCan't be used on Otherversal Energy equipment, and the same Dimensional ability can't be added more than once.\\n\\nCan only be used on Rare or higher-grade equipment at Lv. 55 or above.":
        "为装备赋予自选异次元属性，并随机增幅至 +8~+13。\\n会覆盖目标装备当前的增幅等级。\\n\\n无法用于带有异界气息的装备，且无法重复赋予相同的异次元属性。\\n\\n仅可用于 Lv. 55 及以上稀有品级装备。",
    "Enables you to transfer Emblems from one Aura Avatar to another.\\n\\n(The original Avatar will be destroyed.)\\n\\n(Only Aura Avatars that both have a Platinum Emblem Socket and 2 Multicolor Emblem Sockets can transfer Emblems with each other.)":
        "可将一套光环装扮上的徽章转移至另一套光环装扮上。\\n\\n（原光环装扮将被销毁。）\\n\\n（仅限同时拥有白金徽章镶嵌栏与 2 个多彩徽章镶嵌栏的光环装扮之间进行转移。）",
    "Additionally increases Dungeon Clear EXP by 100%% for 30 minutes. This effect persists even if you die in dungeons, move to the town, or re-login, and stacks with those of EXP events.\\nFast Leveling characters can't use this item.":
        "在 30 分钟内额外增加 100%% 地下城通关经验值。在地下城中死亡、返回城镇或重新登录时效果依然保留，可与经验值活动效果叠加。\\n高速升级角色无法使用此道具。",
    "Enables you to send untradable or untradable (sealed) Titles to your Account Vault. \\n\\n(Can only be used in Seria's Room.)\\n\\nCannot be used on certain items due to transcendability status.":
        "可将不可交易或不可交易（封装）的称号转移至账号金库。\\n\\n（仅限在赛丽亚房间内使用。）\\n\\n部分道具因跨界属性限制无法使用。",
    "Enables you to send a hatched Creature to other characters within the same server and account via mail. Mail will be stored for 15 days.\\n\\n(Can only be used in Seria's Room.)\\n\\nCannot be used on certain items due to transcendability status.":
        "可通过邮件将已孵化的宠物发送至同大区同账号下的其他角色。邮件保留期限为 15 天。\\n\\n（仅限在赛丽亚房间内使用。）\\n\\n部分道具因跨界属性限制无法使用。",
    "Increases your current character's Safe I to the next grade. If it's already at the highest grade, it can't be upgraded further, even if this item is used.":
        "将当前角色的个人金库升级至下一阶段。若已达到最高等级，则使用后无法继续升级。",
    "Increases your account vault to the next grade. If you have the highest grade safe, it can't be upgraded further, even if this item is used.":
        "将账号金库升级至下一阶段。若已达到最高等级，则使用后无法继续升级。",
    "Contains 2 DPS Platinum Emblem Boxes or 2 Buff Enhancement Platinum Emblem Boxes of your choice.\\n\\nEach Platinum Emblem Box contains 1 Platinum Emblem of your choice.\\n\\nThe obtained Emblems can be traded once and will become account-bound upon trading.":
        "开启后，可自选获得 2 个输出类白金徽章礼盒或 2 个增益强化类白金徽章礼盒。\\n\\n每个白金徽章礼盒内含 1 个自选白金徽章。\\n\\n获得的徽章可交易 1 次，交易后变为账号绑定。",
    "Select between a DPS Platinum Emblem Box or Buff Enhancement Platinum Emblem Box to receive 2 of the selected boxes.\\nEach Platinum Emblem Box contains 1 Platinum Emblem of your choice.\\nObtained Emblems can be traded once and will become account-bound upon being traded.":
        "在输出类白金徽章礼盒与增益强化类白金徽章礼盒中任选一种，获得 2 个对应礼盒。\\n每个白金徽章礼盒内含 1 个自选白金徽章。\\n获得的徽章可交易 1 次，交易后变为账号绑定。",
    "A powerless Oath Crystal Fragment\\nCollect fragments and materials to imbue it with power once more.":
        "失去力量的誓约水晶碎片。\\n收集碎片与材料即可重新为其注入力量。",
    "Increases Gabriel and Bannibou's appearance rate as well as the number and variety of sale items during the contract period (excluding Epic Fragment Gabriel).":
        "契约期间，提升加百利与巴尼波的登场几率，并增加其出售道具的数量与种类（史诗碎片加百利除外）。",
    "A fuel in the form of a golden crystal with energy from the dimensional storm trapped inside.\\nThe energy within it resembles mist, hence the name, Mist Core.\\nThe source of the energy it contains is unknown.\\n\\n- [Event] Mist Cores can be used in conjunction with other Mediator of Balance Entry materials, and are consumed before the others when you enter the Mediator of Balance.":
        "内部蕴含次元风暴能量的金色结晶燃料。\\n因内部能量形似迷雾而被称为迷雾核心，其能量来源尚不明确。\\n\\n- [活动] 迷雾核心可与其他均衡仲裁者入场材料叠加使用，进入均衡仲裁者时将优先消耗此材料。",
    "<Adventurer Maker>\\n<Useful Card for Card upgrades>":
        "<培养女儿>\\n<用于卡片升级的材料卡片>",
    "<Adventurer Maker>\\n<Useful for upgrading cards>":
        "<培养女儿>\\n<用于升级卡片>",
    "Can be used on Otherversal Energy equipment to make them equippable.\\nA Dimensional ability (Dimensional Strength, Intelligence, Vitality, or Spirit.) is applied randomly when Otherversal Energy is purged.\\nOnce Dimensional stats are applied, this equipment can only be Amplified.\\nCan only be used on Rare or higher-grade Otherversal Energy equipment at Lv. 55 or above.":
        "用于净化带有异界气息的装备，使其可正常穿戴。\\n净化时随机赋予异次元力量、智力、体力或精神中的一种属性。\\n赋予异次元属性后，该装备仅可进行增幅。\\n仅可用于 Lv. 55 及以上稀有品级的异界气息装备。",
    "Contains 1 untradable Skin Avatar of your choice.\\n\\nContained Skin Avatar has 2 Multicolor Emblem Sockets.":
        "开启后，可自选获得 1 件不可交易的皮肤装扮。\\n\\n获得的皮肤装扮带有 2 个多彩徽章镶嵌栏。",
    "Contains 8 pieces of untradable Clone Avatars.\\n\\nContained Clone Avatars have 2 Emblem Sockets, and cannot be traded/dyed.":
        "开启后，可获得 8 件不可交易的克隆装扮。\\n\\n获得的克隆装扮带有 2 个徽章镶嵌栏，无法交易或染色。",
    "Adds 1 character slot. Up to 77 of this item can be used.":
        "增加 1 个角色栏位。最多可使用 77 个。",
    "Enables you to transfer Untradable (sealed or unsealed) equipment to your Account Vault. Transferring equipment does not affect its remaining Sealing count. \\nCan't be used on Mist Gear, Essence-added Epic weapons or sealed Products of Wisdom. \\nCan only be used inside Seria's Room.":
        "可将不可交易（封装或未封装）的装备转移至账号金库，转移不影响剩余封装次数。\\n无法用于迷雾齿轮、融合精粹的史诗武器或封装的智慧产物。\\n仅限在赛丽亚房间内使用。",
    "A boxed reward from Monster Coliseum - Tower of Trials. Contains Summon Tickets that can be used in the Monster Coliseum.":
        "怪物角斗场 - 试炼之塔的礼盒奖励，内含可在怪物角斗场中使用的召唤券。",
    # Super Megaphone & Security Seal series
    "Super Megaphone": "超级服务器喇叭",
    "Super Megaphone (Account-Bound)": "超级服务器喇叭（账号绑定）",
    "Super Megaphone Box": "超级服务器喇叭礼盒",
    "Super Megaphone Box (3)": "超级服务器喇叭礼盒 (3个)",
    "Super Megaphone Box (1 - 3)": "超级服务器喇叭礼盒 (1~3个)",
    "Super Megaphone (1 - 5 Count) Box": "超级服务器喇叭礼盒 (1~5个)",
    "[February] Super Megaphone Box (15)": "[2月] 超级服务器喇叭礼盒 (15个)",
    "[July] Super Megaphone Box (15)": "[7月] 超级服务器喇叭礼盒 (15个)",
    "Use a Super Megaphone to send a message to all channels on all servers. (Used once.)\\nCan't be used in Village Idiot mode.\\nMessages can't be sent to those who blocked you.":
        "使用超级服务器喇叭后，可向全大区所有频道发送喊话消息。（消耗品）\\n无法在受惩罚状态下使用。\\n无法向已屏蔽你的玩家发送消息。",
    "Contains 3 Super Megaphones.\\n\\nThe Super Megaphones are account-bound.":
        "开启后，可获得 3 个超级服务器喇叭。\\n\\n获得的超级服务器喇叭为账号绑定。",
    "Generates 1 - 5 Super Megaphones.\\nSuper Megaphones are tradeable.":
        "开启后，随机获得 1~5 个超级服务器喇叭。\\n获得的超级服务器喇叭可以交易。",
    "Contains 1 - 3 Super Megaphones, according to each of their rates.\\nThe resulting Super Megaphones are tradable.":
        "开启后，按概率获得 1~3 个超级服务器喇叭。\\n获得的超级服务器喇叭可以交易。",
    "Generates 1 Super Megaphone. This Super Megaphone is permanent and binds to your account.":
        "开启后，可获得 1 个超级服务器喇叭。获得的超级服务器喇叭为永久且账号绑定。",
    "Contains 15 Super Megaphones. \\n* Super Megaphone: Sends a message to all channels on all servers once. The message, however, cannot be sent to the General channels in the other servers.\\nCannot be used in the Village Idiot and General channels.":
        "开启后，可获得 15 个超级服务器喇叭。\\n* 超级服务器喇叭：可向全大区所有频道发送一次喊话消息（无法发送至其他服务器的普通频道）。\\n无法在受惩罚状态及普通频道中使用。",
    "Contains 15 Super Megaphones.\\n* Super Megaphone: Use a Super Megaphone to send a message to all channels on all servers. (Used once.)\\nCan't be used in Village Idiot mode.\\nMessages can't be sent to those who blocked you.\\n\\nThe generated Super Megaphones can be traded and used for an unlimited time.":
        "开启后，可获得 15 个超级服务器喇叭。\\n* 超级服务器喇叭：可向全大区所有频道发送喊话消息。（消耗品）\\n无法在受惩罚状态下使用，且无法向已屏蔽你的玩家发送消息。\\n\\n获得的超级服务器喇叭可交易且永久有效。",
    "Security Seal": "安全印章",
    "Security Seal Box": "安全印章礼盒",
    "Security Warning": "安全提示",
    "Register OTP": "绑定安全令牌(OTP)",
    "A seal given to the adventurers who use OTP or a Security Card.\\n\\nCan be exchanged for various products at NPC Seria's Security Seal Shop.":
        "授予使用安全令牌(OTP)或密保卡的冒险家的印章。\\n\\n可在NPC赛丽亚的安全印章商店兑换各种道具。",
    "A seal issued to Adventurers using OTP or security card.\\n\\nCan be exchanged for various items at NPC Seria's Security Seal Shop.":
        "授予使用安全令牌(OTP)或密保卡的冒险家的印章。\\n\\n可在NPC赛丽亚的安全印章商店兑换各种道具。",
    "A box given to the adventurers who use the OTP (Mobile) service. Contains 15 Security Seals.\\n\\nSecurity Seals can be exchanged for various products at NPC Seria's Security Seal Shop.":
        "授予使用手机安全令牌(OTP)服务的冒险家的礼盒，内含 15 个安全印章。\\n\\n安全印章可在NPC赛丽亚的安全印章商店兑换各种道具。",
    "A box given to the adventurers who use a Security Card or the PC-OTP service. Contains 9 Security Seals.\\n\\nSecurity Seals can be exchanged for various products at NPC Seria's Security Seal Shop.":
        "授予使用密保卡或PC安全令牌服务的冒险家的礼盒，内含 9 个安全印章。\\n\\n安全印章可在NPC赛丽亚的安全印章商店兑换各种道具。",
    "Contains 50 Security Seals.\\n\\nA box that is issued to Adventurers that are using the OTP service. The obtained Seals can be exchanged for various items at NPC Seria's Security Seal Shop.":
        "开启后，可获得 50 个安全印章。\\n\\n授予使用安全令牌(OTP)服务的冒险家，可在NPC赛丽亚的安全印章商店兑换各种道具。",
}

# Prefix/substring exact phrase rules for Fig 1/2/3/4/5 series names
REGEX_RULES: List[Tuple[re.Pattern, str]] = [
    (re.compile(r"^Sunkeeper Lass \[Lv\. (\d+)\]$"), r"守日少女拉斯 [Lv. \1]"),
    (re.compile(r"^Fateweaving Goddess \[Lv\. (\d+)\]$"), r"命运织造女神 [Lv. \1]"),
    (re.compile(r"^Contains (\d+) Reinforcement Protection Tickets?\.$"), r"开启后，可获得 \1 张装备强化保护券。"),
    (re.compile(r"^Contains (\d+) Kaleido Box(?:es)?\.$"), r"开启后，可获得 \1 个装备品级调整箱。"),
    (re.compile(r"^Generates (\d+)-(\d+) Kaleido Boxes\.$"), r"开启后，随机获得 \1~\2 个装备品级调整箱。"),
    (re.compile(r"^Contains (\d+) Creature Food\(s\)\.$"), r"开启后，可获得 \1 个宠物饲料。"),
    (re.compile(r"^Contains (\d+)x Remy's Sparkling Touch\(Bind to Account\)\.$"), r"开启后，可获得 \1 个闪亮的雷米援助（账号绑定）。"),
    (re.compile(r"^Contains (\d+) Refined Mist\.$"), r"开启后，可获得 \1 个精炼迷雾。"),
    (re.compile(r"^Contains (\d+) Starry Residue\.$"), r"开启后，可获得 \1 个星辰残余。"),
    (re.compile(r"^Creates a 100%% chance of amplifying selected equipment to \+(\d+), regardless of its current level\.\\nCan only be used on Otherversal equipment\.$"), "无论装备当前等级如何，100%% 将所选异界装备增幅至 +\\1。\\n仅可用于异界装备。"),
    (re.compile(r"^An item used to unlock the Sealed Padlock, which contains various consumables, equipment, Reinforcement Tickets, Amplification Tickets, CERA items, the Item of the Month, and more\.\\n(\d+) Freedom Keys are required to unlock 1 Sealed Padlock\.\\n\\nComes with (\d+) Sealed Padlocks?\.$"),
     "用于开启封印之锁的道具，封印之锁内含各种消耗品、装备、强化券、增幅券、商城道具及本月道具等。\\n开启 1 个封印之锁需消耗 \\1 个解放之钥。\\n\\n附赠 \\2 个封印之锁。"),
    (re.compile(r"^Automatically protects a piece of equipment from being destroyed when attempting to Amplify to \+11 or above via .*?(?:Single-Use|Single-use) Equipment Amplifier\.(?:\\n|\s)*Can only be used if it is in your inventory at the time of amplification and 1 ticket will be consumed(?: automatically)? to protect equipment from being destroyed if amplification fails\.(?:\\n|\s)*Equipment protected by this ticket will have their Amplification value reset to \+0\.(?:\\n|\s)*\(?Not applicable to reinforcement\.?\)?\s*$", re.IGNORECASE),
     "在克伦特/凯丽/小铁柱/甜蜜特希蒂处或使用一次性装备增幅器将装备增幅至+11及以上失败时，会自动保护装备不被销毁。\\n仅在背包内持有时生效，增幅失败时将消耗1张保护券以防止装备销毁。\\n受到保护的装备在增幅失败后不会被销毁，而是重置为+0。\\n（不适用于强化）"),
    (re.compile(r"^Automatically consumed to protect your equipment against destruction when you fail to Amplify it to \+11 or above through NPC Klonter/Kiri/(?:Jun/)?Sweetie Tehiti or with a (?:Single-Use|Single-use) Equipment Amplifier\.(?:\\n|\s)*The protected equipment will have its Amplification level reset to \+?0\.(?:\\n|\s)*(?:Can't be used for Reinforcements\.|\(?Not applicable to reinforcement\.?\)?)\s*$", re.IGNORECASE),
     "在NPC克伦特/凯丽/甜蜜特希蒂处或使用一次性装备增幅器将装备增幅至+11及以上失败时，会自动消耗此道具以保护装备不被销毁。\\n受到保护的装备在增幅失败后不会被销毁，而是重置为+0。\\n（不适用于强化）"),
    (re.compile(r"^<Sweetie Tehiti's Sweet Amplification Support>$"), "<甜蜜特希蒂的甜蜜增幅支援>"),
    (re.compile(r"^<Delilah's Service> Fully repairs all your equipment free of charge\. Requires 1 or more Equipment items with decreased durability\.?.*$"),
     "<德利拉的修理服务> 免费修理所有装备的耐久度。需至少有 1 件耐久度降低的装备。"),
    (re.compile(r"^Black Ink Remanence Special Title Bead \[Fire Damage & All Stats\]$"), "水墨余韵特别称号宝珠 [火属性强化/全属性]"),
    (re.compile(r"^Black Ink Remanence Special Title Bead \[Water Damage & All Stats\]$"), "水墨余韵特别称号宝珠 [冰属性强化/全属性]"),
    (re.compile(r"^Black Ink Remanence Special Title Bead \[Light Damage & All Stats\]$"), "水墨余韵特别称号宝珠 [光属性强化/全属性]"),
    (re.compile(r"^Black Ink Remanence Special Title Bead \[Shadow Damage & All Stats\]$"), "水墨余韵特别称号宝珠 [暗属性强化/全属性]"),
    (re.compile(r"^Black Ink Remanence Avatar Box \(Look\)\[Type ([A-F])\]$"), r"水墨余韵装扮礼盒（外观）[\1款]"),
    (re.compile(r"^Black Ink Remanence Avatar Box \(Look\)$"), "水墨余韵装扮礼盒（外观）"),
    (re.compile(r"^Black Ink Remanence Title Change Ticket Box \((\d+)\)$"), r"水墨余韵称号变更券礼盒（\1个）"),
    (re.compile(r"^Special Background Selection Ticket(.+)$"), r"特别背景画面自选券\1"),
    (re.compile(r"^Special Background(.+)$"), r"特别背景画面\1"),
    (re.compile(r"^Canna's Transcendent Stone \[Title\]$"), "卡娜的称号跨界石"),
    (re.compile(r"^Honey Bear's Transcendent Stone \[Title\]$"), "蜜糖熊的称号跨界石"),
    (re.compile(r"^Contains 1 (.+) of the class of your choice\.$"), r"开启后，可自选职业获得 1 个 \1。"),
    (re.compile(r"^Slayer \(M\) Black Ink Remanence$"), "鬼剑士（男）水墨余韵"),
    (re.compile(r"^Slayer \(F\) Black Ink Remanence$"), "鬼剑士（女）水墨余韵"),
    (re.compile(r"^Fighter \(M\) Black Ink Remanence$"), "格斗家（男）水墨余韵"),
    (re.compile(r"^Fighter \(F\) Black Ink Remanence$"), "格斗家（女）水墨余韵"),
    (re.compile(r"^Gunner \(M\) Black Ink Remanence$"), "神枪手（男）水墨余韵"),
    (re.compile(r"^Gunner \(F\) Black Ink Remanence$"), "神枪手（女）水墨余韵"),
    (re.compile(r"^Mage \(F\) Black Ink Remanence$"), "魔法师（女）水墨余韵"),
    (re.compile(r"^Mage \(M\) Black Ink Remanence$"), "魔法师（男）水墨余韵"),
    (re.compile(r"^Priest \(M\) Black Ink Remanence$"), "圣职者（男）水墨余韵"),
    (re.compile(r"^Priest \(F\) Black Ink Remanence$"), "圣职者（女）水墨余韵"),
    (re.compile(r"^Thief \(F\) Black Ink Remanence$"), "暗夜使者（女）水墨余韵"),
    (re.compile(r"^Knight \(F\) Black Ink Remanence$"), "守护者（女）水墨余韵"),
    (re.compile(r"^Demonic Lancer \(M\) Black Ink Remanence$"), "魔枪士（男）水墨余韵"),
    (re.compile(r"^Agent \(M\) Black Ink Remanence$"), "枪剑士（男）水墨余韵"),
    (re.compile(r"^Archer \(F\) Black Ink Remanence$"), "弓箭手（女）水墨余韵"),
]


def load_dstr_cn() -> Dict[str, str]:
    keys = dstr_mod.get_dstr_keys(Path(r"D:\DNF\client\115US\DFO115US\DFO.exe"), 0xB385460, 0xB3854B0)
    txt = dstr_mod.unpack_dstr(Path(r"D:\DNF\client\115US\DFO115US\dstr.dat").read_bytes(), keys).decode("utf-8")
    return dstr_mod.parse_rows(txt)


def build_kor_bridge_for_table(cn_kor_path: Path, cn_translate_path: Path, cn_chn_path: Path) -> Tuple[Dict[str, str], Dict[str, str]]:
    """Map exact and normalized Hangul source text -> CN official Chinese string via majority vote."""
    if not cn_chn_path.exists():
        return {}, {}
    cc = parse_kv(read_u16_str(cn_chn_path)[0])
    exact_counts: Dict[str, Counter] = {}
    norm_counts: Dict[str, Counter] = {}
    for src_path in (cn_kor_path, cn_translate_path):
        if not src_path.exists():
            continue
        ck = parse_kv(read_u16_str(src_path)[0])
        for k, kr_val in ck.items():
            k2 = k[3:] if k.startswith("uv_") else k
            cn_val = cc.get(k) or cc.get(k2)
            if not cn_val or not CJK_RE.search(cn_val):
                continue
            cs = cn_val.strip()
            if DNF_PH_RE.match(cs) or "dnf_" in cs.lower() or "后续确认" in cs or "((不使用" in cs or cs == k or cs == k2:
                continue
            kr_s = kr_val.strip()
            if not kr_s or not HANGUL_RE.search(kr_s):
                continue
            exact_counts.setdefault(kr_s, Counter())[cn_val] += 1
            kr_n = NORM_RE.sub("", kr_s)
            if kr_n:
                norm_counts.setdefault(kr_n, Counter())[cn_val] += 1
    bridge_exact = {k: c.most_common(1)[0][0] for k, c in exact_counts.items()}
    bridge_norm = {k: c.most_common(1)[0][0] for k, c in norm_counts.items()}
    return bridge_exact, bridge_norm


def translate_xui_files() -> Tuple[int, int]:
    """Safely translate STR: display attributes in ui/**/*.xui using exact 115CN same-path same-ID matches."""
    ATTR_RE = re.compile(
        r'((?:string|titlestring|buttonname|tooltipstring|tooltiptext|text|defaulttext|message|titletext|title)\s*=\s*"STR:)([^"]+)(")',
        re.IGNORECASE,
    )
    CTRL_RE = re.compile(r'<[^>]*\bID="STR:([^"]+)"[^>]*>', re.IGNORECASE)
    us_xui_files = [p for p in (US_DIR / "ui").rglob("*.xui") if p.is_file()]
    files_changed = 0
    attrs_changed = 0

    for up in us_xui_files:
        rel = up.relative_to(US_DIR).as_posix()
        cp = CN_DIR / rel
        if not cp.exists():
            continue
        u_txt, u_nul = read_u16_str(up)
        c_txt, _ = read_u16_str(cp)
        # Build ID -> {attr_prefix_low: value} from CN XUI
        cn_map: Dict[str, str] = {}
        for cm in CTRL_RE.finditer(c_txt):
            tag = cm.group(0)
            cid = cm.group(1)
            for am in ATTR_RE.finditer(tag):
                val = html.unescape(am.group(2))
                if CJK_RE.search(val) and not val.startswith("<") and "::" not in val:
                    cn_map[(cid, am.group(1).split("=")[0].strip().lower())] = am.group(2)
        if not cn_map:
            continue

        file_repl = 0

        def repl_tag(m: re.Match) -> str:
            nonlocal file_repl
            tag = m.group(0)
            cid = m.group(1)

            def repl_attr(am: re.Match) -> str:
                nonlocal file_repl
                pre, old_val, suf = am.group(1), am.group(2), am.group(3)
                aname = pre.split("=")[0].strip().lower()
                unesc = html.unescape(old_val)
                if CJK_RE.search(unesc) or not ALPHA_RE.search(unesc):
                    return am.group(0)
                if "::" in unesc or unesc.strip() in SKIP_EXACT or unesc.startswith("&lt;"):
                    return am.group(0)
                cn_raw = cn_map.get((cid, aname))
                if not cn_raw:
                    return am.group(0)
                if fmt_sig(html.unescape(cn_raw)) != fmt_sig(unesc):
                    return am.group(0)
                file_repl += 1
                return f"{pre}{cn_raw}{suf}"

            return ATTR_RE.sub(repl_attr, tag)

        new_txt = CTRL_RE.sub(repl_tag, u_txt)
        if file_repl > 0:
            out_path = PATCHED_DIR / rel
            out_path.parent.mkdir(parents=True, exist_ok=True)
            out_path.write_bytes(new_txt.encode("utf-16-le") + u_nul)
            files_changed += 1
            attrs_changed += file_repl

    return files_changed, attrs_changed


def main() -> None:
    for _ck, _cv in CERA_EXACT_VALUES.items():
        CURATED_EXACT_VALUES.setdefault(_ck, _cv)
    for _ik, _iv in ITEM_EXACT_VALUES.items():
        CURATED_EXACT_VALUES.setdefault(_ik, _iv)
    for _bk, _bv in BEAD_BOX_EXACT_VALUES.items():
        CURATED_EXACT_VALUES.setdefault(_bk, _bv)
    for _qk, _qv in QUEST_EXACT_KV.items():
        CURATED_EXACT_KV.setdefault(_qk, _qv)
    for _qvk, _qvv in QUEST_EXACT_VALUES.items():
        CURATED_EXACT_VALUES.setdefault(_qvk, _qvv)
    # Security Seal Shop & exact collision fixes take explicit precedence
    for _sk, _sv in SECURITY_EXACT_KV.items():
        CURATED_EXACT_KV[_sk] = _sv
    for _svk, _svv in SECURITY_EXACT_VALUES.items():
        CURATED_EXACT_VALUES[_svk] = _svv
    dstr_cn = load_dstr_cn()
    stats = {"tables": [], "total_l1": 0, "total_l2": 0, "total_l2_5": 0, "total_l2_6": 0, "total_l3": 0, "total_l4_dstr": 0, "total_regex": 0, "total_changed": 0}
    screenshot_hits: List[dict] = []

    us_str_dir = US_DIR / "string"
    cn_str_dir = CN_DIR / "string"

    # Build global cross-table CN Korean bridge once (majority vote across all CN tables)
    global_kor_norm_counts: Dict[str, Counter] = {}
    for _cf in sorted(cn_str_dir.glob("*.chn.str")):
        _bn = _cf.name[:-len(".chn.str")]
        _ge, _gn = build_kor_bridge_for_table(cn_str_dir / f"{_bn}.kor.str", cn_str_dir / f"{_bn}.translate.str", _cf)
        for _kn, _cv in _gn.items():
            global_kor_norm_counts.setdefault(_kn, Counter())[_cv] += 1
    global_kor_norm: Dict[str, str] = {k: c.most_common(1)[0][0] for k, c in global_kor_norm_counts.items()}

    # Collect valid US NPC & Monster IDs once (for safe speaker-tag remapping/stripping)
    valid_us_npcs = {"0"}
    valid_us_mons: set = set()
    for _k in (parse_kv(read_u16_str(us_str_dir / "npc.uv.str")[0]) if (us_str_dir / "npc.uv.str").exists() else {}):
        if _k.startswith("name_") and "_" in _k:
            valid_us_npcs.add(_k.split("_", 1)[1])
    for _k in (parse_kv(read_u16_str(us_str_dir / "monster.uv.str")[0]) if (us_str_dir / "monster.uv.str").exists() else {}):
        if _k.startswith("name_") and "_" in _k:
            valid_us_mons.add(_k.split("_", 1)[1])
    _ent_scan_re = re.compile(r"<(npc|monster)::(\d+)>")
    for _up in sorted(us_str_dir.glob("*.uv.str")):
        for _ek, _ev in _ent_scan_re.findall(read_u16_str(_up)[0]):
            if _ek == "npc":
                valid_us_npcs.add(_ev)
            else:
                valid_us_mons.add(_ev)

    # Pre-build skill EN->ZH dictionary for Platinum Emblems
    _us_st_raw = parse_kv(read_u16_str(us_str_dir / "stackable.uv.str")[0]) if (us_str_dir / "stackable.uv.str").exists() else {}
    _pat_st_prev = parse_kv(read_u16_str(PATCHED_DIR / "string" / "stackable.uv.str")[0]) if (PATCHED_DIR / "string" / "stackable.uv.str").exists() else {}
    skill_en2zh = build_skill_en2zh(us_str_dir, cn_str_dir, _us_st_raw, _pat_st_prev)
    print(f"Loaded global_kor_norm={len(global_kor_norm)}, skill_en2zh={len(skill_en2zh)}, valid_npcs={len(valid_us_npcs)}, valid_mons={len(valid_us_mons)}")

    for up in sorted(us_str_dir.glob("*.uv.str")):
        rel = f"string/{up.name}"
        base_name = up.name[:-len(".uv.str")]
        u_txt, u_nul = read_u16_str(up)
        # Preserve exact physical line endings
        lines = u_txt.splitlines(keepends=True)

        cn_chn_path = cn_str_dir / f"{base_name}.chn.str"
        cn_kor_path = cn_str_dir / f"{base_name}.kor.str"
        cn_tr_path = cn_str_dir / f"{base_name}.translate.str"
        us_kor_path = us_str_dir / f"{base_name}.kor.str"
        us_tr_path = us_str_dir / f"{base_name}.translate.str"

        cn_kv = parse_kv(read_u16_str(cn_chn_path)[0]) if cn_chn_path.exists() else {}
        us_kor_kv = parse_kv(read_u16_str(us_kor_path)[0]) if us_kor_path.exists() else {}
        us_tr_kv = parse_kv(read_u16_str(us_tr_path)[0]) if us_tr_path.exists() else {}
        kor_exact, kor_norm = build_kor_bridge_for_table(cn_kor_path, cn_tr_path, cn_chn_path)
        kor_hangul: Dict[str, str] = {}
        if base_name in HANGUL_ONLY_SAFE_TABLES and cn_kv and cn_kor_path.exists():
            _hk_counts: Dict[str, Counter] = {}
            for _kk, _kv in parse_kv(read_u16_str(cn_kor_path)[0]).items():
                _cv = cn_kv.get(_kk)
                if _cv and CJK_RE.search(_cv) and "dnf_" not in _cv.lower() and "后续确认" not in _cv and "((不使用" not in _cv:
                    _hk = HANGUL_ONLY_RE.sub("", _kv)
                    if len(_hk) >= 5:
                        _hk_counts.setdefault(_hk, Counter())[_cv] += 1
            kor_hangul = {k: c.most_common(1)[0][0] for k, c in _hk_counts.items()}

        l1 = l2 = l2_5 = l2_6 = l3 = l4 = rx = rem_en = 0
        out_records: List[Tuple[str, Optional[str], Optional[str], str, Optional[str]]] = []
        # tuple: (raw_line, key, val, eol, src_tag) -> or resolved (line_idx, new_val, src_tag)
        resolved_names: Dict[str, str] = {}

        # Pass 1: L3 KV / L3 exact / L4 dstr / L1 exact key / L2 kor+translate (exact & norm) / RX
        for raw_line in lines:
            if raw_line.endswith("\r\n"):
                body, eol = raw_line[:-2], "\r\n"
            elif raw_line.endswith("\n"):
                body, eol = raw_line[:-1], "\n"
            else:
                body, eol = raw_line, ""

            if not body or body.startswith("//") or ">" not in body:
                out_records.append((raw_line, None, None, eol, None))
                continue

            key, val = body.split(">", 1)
            vs = val.strip()

            # Check explicit L3 KV override first (even if partial or existing English)
            new_val: Optional[str] = None
            src_tag = None
            if (rel, key) in CURATED_EXACT_KV:
                cand = CURATED_EXACT_KV[(rel, key)]
                if fmt_sig(cand) == fmt_sig(val):
                    new_val = cand
                    src_tag = "l3"

            # Only localize remaining English-only rows for general tiers
            if new_val is None:
                is_en = (
                    not CJK_RE.search(val)
                    and bool(ALPHA_RE.search(val))
                    and vs not in SKIP_EXACT
                    and not vs.startswith(SKIP_PREFIXES)
                )
                if not is_en:
                    if key.startswith("name_") and CJK_RE.search(val):
                        resolved_names[key[5:]] = val.strip()
                    out_records.append((raw_line, key, val, eol, None))
                    continue

                # L3 exact value
                if vs in CURATED_EXACT_VALUES:
                    cand = CURATED_EXACT_VALUES[vs]
                    if fmt_sig(cand) == fmt_sig(val):
                        new_val = cand
                        src_tag = "l3"

                # Curated regex phrase rules run BEFORE L1/L2 so US-accurate rules (e.g. +11 protection tickets) never get overridden by stale CN +12 text
                if new_val is None:
                    for pat, rep in REGEX_RULES:
                        if pat.match(vs):
                            # Use literal replacement when there are no backreferences so \\n is never unescaped to LF
                            if re.search(r"\\[1-9]", rep):
                                cand = pat.sub(rep.replace("\\n", "\\\\n"), vs)
                            else:
                                cand = rep
                            if CJK_RE.search(cand) and fmt_sig(cand) == fmt_sig(val):
                                new_val = cand
                                src_tag = "rx"
                                break

                # Cera Shop & Adventure Shop deterministic template translator
                if new_val is None:
                    cand = translate_cera_dynamic(vs)
                    if (
                        cand
                        and CJK_RE.search(cand)
                        and fmt_sig(cand) == fmt_sig(val)
                        and tag_sig(cand) == tag_sig(val)
                        and "\n" not in cand
                        and "\r" not in cand
                    ):
                        new_val = cand
                        src_tag = "rx"

                # L4 dstr.dat sync for dnf.uv.str
                if new_val is None and base_name == "dnf" and key in dstr_cn:
                    cand = dstr_cn[key]
                    if safe_cn_value(cand, val):
                        new_val = cand
                        src_tag = "l4"

                # L1 exact same-table key match in 115CN *.chn.str (strict first, then relaxed visual/speaker tags)
                if new_val is None and key in cn_kv:
                    cand = cn_kv[key]
                    if safe_cn_value(cand, val):
                        new_val = cand
                        src_tag = "l1"
                    elif safe_cn_value(cand, val, relax_visual_tags=True):
                        san = sanitize_cn_speaker_tags(cand, val, valid_us_npcs, valid_us_mons)
                        if san is not None and fmt_sig(san) == fmt_sig(val):
                            new_val = san
                            src_tag = "l1"

                # L2 Korean bridge (US *.kor.str / *.translate.str -> CN *.kor.str / *.translate.str -> CN *.chn.str)
                if new_val is None:
                    kr_raw = us_tr_kv.get(key) or us_tr_kv.get("uv_" + key) or us_kor_kv.get(key)
                    if kr_raw:
                        kr_s = kr_raw.strip()
                        cand = kor_exact.get(kr_s)
                        if cand is None:
                            kr_n = NORM_RE.sub("", kr_s)
                            if kr_n:
                                cand = kor_norm.get(kr_n)
                        if cand is not None and safe_cn_value(cand, val):
                            new_val = cand
                            src_tag = "l2"
                        else:
                            # Hangul-only normalized bridge: ONLY on narrative/dialogue tables AND with strict digit guard!
                            hk = HANGUL_ONLY_RE.sub("", kr_s)
                            if base_name in HANGUL_ONLY_SAFE_TABLES and len(hk) >= 5 and hk in kor_hangul:
                                cand2 = kor_hangul[hk]
                                u_digs = NUM_RE.findall(val)
                                c_digs = NUM_RE.findall(cand2)
                                if (not u_digs or u_digs == c_digs) and safe_cn_value(cand2, val, relax_visual_tags=True):
                                    san = sanitize_cn_speaker_tags(cand2, val, valid_us_npcs, valid_us_mons)
                                    if san is not None and fmt_sig(san) == fmt_sig(val):
                                        new_val = san
                                        src_tag = "l2"

                # Global cross-table CN Korean bridge fallback
                if new_val is None:
                    kr_raw = us_tr_kv.get(key) or us_tr_kv.get("uv_" + key) or us_kor_kv.get(key)
                    if kr_raw:
                        kr_n = NORM_RE.sub("", kr_raw.strip())
                        if kr_n and kr_n in global_kor_norm:
                            cand = global_kor_norm[kr_n]
                            if safe_cn_value(cand, val):
                                new_val = cand
                                src_tag = "l2"

                # Quest & Mission deterministic template rules
                if new_val is None and base_name in ("quest", "epicquest", "mission", "live_quest", "cinematic"):
                    cand = translate_quest_or_mission(base_name, vs)
                    if (
                        cand
                        and cand != val
                        and CJK_RE.search(cand)
                        and fmt_sig(cand) == fmt_sig(val)
                        and REF_TAG_RE.findall(cand) == REF_TAG_RE.findall(val)
                        and "\n" not in cand
                        and "\r" not in cand
                    ):
                        new_val = cand
                        src_tag = "rx"

            if new_val is not None and new_val != val:
                if key.startswith("name_") and CJK_RE.search(new_val):
                    resolved_names[key[5:]] = new_val.strip()
                out_records.append((raw_line, key, new_val, eol, src_tag))
            else:
                out_records.append((raw_line, key, val, eol, None))

        # Pass 1.5: Tier L2.6 — exact intra-table EN -> ZH propagation
        en_to_zh_counts: Dict[str, Counter] = {}
        for raw_line, key, val, eol, src_tag in out_records:
            if src_tag is None or key is None or val is None or not CJK_RE.search(val):
                continue
            orig_body = raw_line.rstrip("\r\n")
            if ">" not in orig_body:
                continue
            orig_val = orig_body.split(">", 1)[1].strip()
            if len(orig_val) >= 3 and orig_val not in SKIP_EXACT and not CJK_RE.search(orig_val) and ALPHA_RE.search(orig_val):
                en_to_zh_counts.setdefault(orig_val, Counter())[val] += 1
        en_to_zh_table = {k: cnt.most_common(1)[0][0] for k, cnt in en_to_zh_counts.items()}

        if en_to_zh_table:
            for idx_rec, (raw_line, key, val, eol, src_tag) in enumerate(out_records):
                if src_tag is not None or key is None or val is None:
                    continue
                vs = val.strip()
                if not vs or CJK_RE.search(val) or not ALPHA_RE.search(val) or vs in SKIP_EXACT or vs.startswith(SKIP_PREFIXES):
                    continue
                cand = en_to_zh_table.get(vs)
                if cand and cand != val and safe_cn_value(cand, val) and "\n" not in cand and "\r" not in cand:
                    if key.startswith("name_") and CJK_RE.search(cand):
                        resolved_names[key[5:]] = cand.strip()
                    out_records[idx_rec] = (raw_line, key, cand, eol, "l2_6")

        # Pass 1.6: Refund Pots, Title Beads, Old Boxes/Clone Avatars, and Item Families
        if base_name in ("stackable", "equipment", "creature"):
            known_en2zh = dict(CURATED_EXACT_VALUES)
            for ek, ev in en_to_zh_table.items():
                known_en2zh.setdefault(ek, ev)

            def _inner_fallback(s: str) -> Optional[str]:
                return (
                    translate_bead(s, skill_en2zh)
                    or translate_box_and_clone(s, known_en2zh)
                    or translate_item_family(s, skill_en2zh, known_en2zh)
                    or translate_cera_dynamic(s)
                )

            for idx_rec, (raw_line, key, val, eol, src_tag) in enumerate(out_records):
                if src_tag is not None or key is None or val is None:
                    continue
                vs = val.strip()
                if not vs or CJK_RE.search(val) or not ALPHA_RE.search(val) or vs in SKIP_EXACT or vs.startswith(SKIP_PREFIXES):
                    continue
                cand = (
                    translate_security_and_families(vs, known_en2zh)
                    or translate_refund_pot(vs, known_en2zh, _inner_fallback)
                    or translate_bead(vs, skill_en2zh)
                    or translate_box_and_clone(vs, known_en2zh)
                    or translate_item_family(vs, skill_en2zh, known_en2zh)
                )
                if (
                    cand
                    and cand != val
                    and CJK_RE.search(cand)
                    and fmt_sig(cand) == fmt_sig(val)
                    and tag_sig(cand) == tag_sig(val)
                    and "\n" not in cand
                    and "\r" not in cand
                ):
                    if key.startswith("name_") and CJK_RE.search(cand):
                        resolved_names[key[5:]] = cand.strip()
                    out_records[idx_rec] = (raw_line, key, cand, eol, "rx")

        # Pass 2: Tier L2.5 — numeric-guarded CN exact item name -> explain bridge
        if base_name in ("stackable", "equipment", "creature") and cn_kv:
            cn_name_exps: Dict[str, List[str]] = {}
            for ck_key, ck_val in cn_kv.items():
                if ck_key.startswith("name_") and CJK_RE.search(ck_val):
                    ev = cn_kv.get("explain_" + ck_key[5:], "")
                    if ev and CJK_RE.search(ev) and "dnf_" not in ev.lower() and "后续确认" not in ev:
                        cn_name_exps.setdefault(ck_val.strip(), []).append(ev)
            if cn_name_exps:
                for idx_rec, (raw_line, key, val, eol, src_tag) in enumerate(out_records):
                    if src_tag is not None or key is None or not key.startswith("explain_"):
                        continue
                    vs = val.strip() if val is not None else ""
                    if not val or CJK_RE.search(val) or not ALPHA_RE.search(val) or vs in SKIP_EXACT or vs.startswith(SKIP_PREFIXES) or len(vs) < 12:
                        continue
                    cn_name = resolved_names.get(key[8:])
                    if not cn_name or len(CJK_RE.findall(cn_name)) < 3:
                        continue
                    cands = cn_name_exps.get(cn_name)
                    if not cands:
                        continue
                    u_nums = set(NUM_RE.findall(val))
                    matching = [c for c in cands if set(NUM_RE.findall(c)) == u_nums and safe_cn_value(c, val)]
                    if matching:
                        best_ev = Counter(matching).most_common(1)[0][0]
                        if best_ev != val:
                            out_records[idx_rec] = (raw_line, key, best_ev, eol, "l2_5")

        # Finalize lines & stats
        out_lines: List[str] = []
        for raw_line, key, val, eol, src_tag in out_records:
            if src_tag is not None and key is not None and val is not None:
                assert "\n" not in val and "\r" not in val, f"Embedded newline in {rel} :: {key}: {val!r}"
                if src_tag == "l1":
                    l1 += 1
                elif src_tag == "l2":
                    l2 += 1
                elif src_tag == "l2_5":
                    l2_5 += 1
                elif src_tag == "l2_6":
                    l2_6 += 1
                elif src_tag == "l3":
                    l3 += 1
                elif src_tag == "l4":
                    l4 += 1
                elif src_tag == "rx":
                    rx += 1
                if src_tag in ("l3", "rx") and len(screenshot_hits) < 80:
                    orig_val = raw_line.rstrip("\r\n").split(">", 1)[1]
                    screenshot_hits.append({"table": rel, "key": key, "src": src_tag, "before": orig_val[:70], "after": val[:70]})
                out_lines.append(f"{key}>{val}{eol}")
            else:
                if key is not None and val is not None:
                    vs = val.strip()
                    if not CJK_RE.search(val) and ALPHA_RE.search(val) and vs not in SKIP_EXACT and not vs.startswith(SKIP_PREFIXES):
                        rem_en += 1
                out_lines.append(raw_line)

        changed = l1 + l2 + l2_5 + l2_6 + l3 + l4 + rx
        if changed > 0:
            new_txt = "".join(out_lines)
            assert len(out_lines) == len(lines), f"line count changed in {rel}"
            assert len(new_txt.splitlines()) == len(u_txt.splitlines()), f"physical line count mismatch in {rel}: {len(new_txt.splitlines())} != {len(u_txt.splitlines())}"
            out_path = PATCHED_DIR / rel
            out_path.parent.mkdir(parents=True, exist_ok=True)
            out_path.write_bytes(new_txt.encode("utf-16-le") + u_nul)
            stats["total_l1"] += l1
            stats["total_l2"] += l2
            stats["total_l2_5"] += l2_5
            stats["total_l2_6"] += l2_6
            stats["total_l3"] += l3
            stats["total_l4_dstr"] += l4
            stats["total_regex"] += rx
            stats["total_changed"] += changed
            stats["tables"].append({"table": rel, "l1": l1, "l2": l2, "l2_5": l2_5, "l2_6": l2_6, "l3": l3, "l4": l4, "rx": rx, "changed": changed, "rem_en": rem_en})
            print(f"  {rel:38s} +L1={l1:5d} +L2={l2:5d} +L2.5={l2_5:4d} +L2.6={l2_6:5d} +L3={l3:4d} +L4={l4:4d} +RX={rx:4d} | total={changed:6d} | rem_en={rem_en:6d}")

    print("\nTranslating ui/**/*.xui via exact 115CN same-path/ID matches...")
    xui_files, xui_attrs = translate_xui_files()
    print(f"  XUI patched: {xui_files} files, {xui_attrs} STR attributes")

    stats["xui_files_changed"] = xui_files
    stats["xui_attrs_changed"] = xui_attrs
    stats["screenshot_samples"] = screenshot_hits
    REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
    REPORT_PATH.write_text(json.dumps(stats, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"\nSUMMARY: total_changed={stats['total_changed']} (L1={stats['total_l1']} L2={stats['total_l2']} L2.5={stats['total_l2_5']} L2.6={stats['total_l2_6']} L3={stats['total_l3']} L4={stats['total_l4_dstr']} RX={stats['total_regex']}) + XUI {xui_files} files ({xui_attrs} attrs)")


if __name__ == "__main__":
    main()
