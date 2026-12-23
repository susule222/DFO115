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

WORK = Path(r"C:\Users\Li_P\.gemini\antigravity\brain\4559503f-450a-47a2-b180-6374ecd5dafa\scratch\pvf_sync")
US_DIR = WORK / "us"
CN_DIR = WORK / "cn"
PATCHED_DIR = WORK / "patched"
REPORT_PATH = Path(r"d:\DNF project\service\115US服务端\evidence\115us-ui-loc\stage4_pvf_strings.json")

CJK_RE = re.compile(r"[\u4e00-\u9fff]")
ALPHA_RE = re.compile(r"[A-Za-z]{2,}")
HANGUL_RE = re.compile(r"[\uac00-\ud7af]")
FMT_RE = re.compile(r"%%|%[-+ #0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|L|z|j|t|I64|I32|I)?[diuoxXfFeEgGaAcspnS]")
TAG_RE = re.compile(r"<(?:tst|color|/|font|\d+::|npc::|item::|skill::|quest::)[^>]*>")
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


def safe_cn_value(cn_v: str, us_v: str) -> bool:
    cs = cn_v.strip()
    if not cs or not CJK_RE.search(cs):
        return False
    if DNF_PH_RE.match(cs) or "dnf_" in cs.lower() or "后续确认" in cs:
        return False
    if fmt_sig(cn_v) != fmt_sig(us_v):
        return False
    if tag_sig(cn_v) != tag_sig(us_v):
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
}

# Prefix/substring exact phrase rules for Fig 1/2/3/4/5 series names
REGEX_RULES: List[Tuple[re.Pattern, str]] = [
    (re.compile(r"^Sunkeeper Lass \[Lv\. (\d+)\]$"), r"守日少女拉斯 [Lv. \1]"),
    (re.compile(r"^Fateweaving Goddess \[Lv\. (\d+)\]$"), r"命运织造女神 [Lv. \1]"),
    (re.compile(r"^Refund Pot: (.+)$"), r"退换礼罐：\1"),
    (re.compile(r"^Contains (\d+) Reinforcement Protection Tickets?\.$"), r"开启后，可获得 \1 张装备强化保护券。"),
    (re.compile(r"^Contains (\d+) Kaleido Box(?:es)?\.$"), r"开启后，可获得 \1 个装备品级调整箱。"),
    (re.compile(r"^Generates (\d+)-(\d+) Kaleido Boxes\.$"), r"开启后，随机获得 \1~\2 个装备品级调整箱。"),
    (re.compile(r"^Contains (\d+) Creature Food\(s\)\.$"), r"开启后，可获得 \1 个宠物饲料。"),
    (re.compile(r"^Contains (\d+)x Remy's Sparkling Touch\(Bind to Account\)\.$"), r"开启后，可获得 \1 个闪亮的雷米援助（账号绑定）。"),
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
    """Map exact and normalized Hangul source text -> CN official Chinese string."""
    if not cn_chn_path.exists():
        return {}, {}
    cc = parse_kv(read_u16_str(cn_chn_path)[0])
    bridge_exact: Dict[str, str] = {}
    bridge_norm: Dict[str, str] = {}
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
            if DNF_PH_RE.match(cs) or "dnf_" in cs.lower() or "后续确认" in cs:
                continue
            kr_s = kr_val.strip()
            if not kr_s or not HANGUL_RE.search(kr_s):
                continue
            if kr_s not in bridge_exact:
                bridge_exact[kr_s] = cn_val
            kr_n = NORM_RE.sub("", kr_s)
            if kr_n and kr_n not in bridge_norm:
                bridge_norm[kr_n] = cn_val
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
    dstr_cn = load_dstr_cn()
    stats = {"tables": [], "total_l1": 0, "total_l2": 0, "total_l2_5": 0, "total_l3": 0, "total_l4_dstr": 0, "total_regex": 0, "total_changed": 0}
    screenshot_hits: List[dict] = []

    us_str_dir = US_DIR / "string"
    cn_str_dir = CN_DIR / "string"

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

        l1 = l2 = l2_5 = l3 = l4 = rx = rem_en = 0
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
                                cand = pat.sub(rep, vs)
                            else:
                                cand = rep
                            if CJK_RE.search(cand) and fmt_sig(cand) == fmt_sig(val):
                                new_val = cand
                                src_tag = "rx"
                                break

                # L4 dstr.dat sync for dnf.uv.str
                if new_val is None and base_name == "dnf" and key in dstr_cn:
                    cand = dstr_cn[key]
                    if safe_cn_value(cand, val):
                        new_val = cand
                        src_tag = "l4"

                # L1 exact same-table key match in 115CN *.chn.str
                if new_val is None and key in cn_kv:
                    cand = cn_kv[key]
                    if safe_cn_value(cand, val):
                        new_val = cand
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

            if new_val is not None and new_val != val:
                if key.startswith("name_") and CJK_RE.search(new_val):
                    resolved_names[key[5:]] = new_val.strip()
                out_records.append((raw_line, key, new_val, eol, src_tag))
            else:
                out_records.append((raw_line, key, val, eol, None))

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

        changed = l1 + l2 + l2_5 + l3 + l4 + rx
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
            stats["total_l3"] += l3
            stats["total_l4_dstr"] += l4
            stats["total_regex"] += rx
            stats["total_changed"] += changed
            stats["tables"].append({"table": rel, "l1": l1, "l2": l2, "l2_5": l2_5, "l3": l3, "l4": l4, "rx": rx, "changed": changed, "rem_en": rem_en})
            print(f"  {rel:38s} +L1={l1:5d} +L2={l2:5d} +L2.5={l2_5:4d} +L3={l3:3d} +L4={l4:4d} +RX={rx:3d} | total={changed:6d} | rem_en={rem_en:6d}")

    print("\nTranslating ui/**/*.xui via exact 115CN same-path/ID matches...")
    xui_files, xui_attrs = translate_xui_files()
    print(f"  XUI patched: {xui_files} files, {xui_attrs} STR attributes")

    stats["xui_files_changed"] = xui_files
    stats["xui_attrs_changed"] = xui_attrs
    stats["screenshot_samples"] = screenshot_hits
    REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
    REPORT_PATH.write_text(json.dumps(stats, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"\nSUMMARY: total_changed={stats['total_changed']} (L1={stats['total_l1']} L2={stats['total_l2']} L2.5={stats['total_l2_5']} L3={stats['total_l3']} L4={stats['total_l4_dstr']} RX={stats['total_regex']}) + XUI {xui_files} files ({xui_attrs} attrs)")


if __name__ == "__main__":
    main()
