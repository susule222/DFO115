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

SKIP_EXACT = {"<quorum>", "<decimal1>", "<decimal2>", "null", "dummy", "test", "none", "N/A"}
SKIP_PREFIXES = ("//", "http://", "https://", "sprite/", "image/", "sound/", "ui/", "equipment/", "stackable/", "/")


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
    if DNF_PH_RE.match(cs) or "dnf_" in cs.lower() or cs.startswith("(后续确认)"):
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


def build_kor_bridge_for_table(us_kor_path: Path, cn_kor_path: Path, cn_chn_path: Path) -> Dict[str, str]:
    """Map Hangul source text -> CN official Chinese string (unique/first valid non-placeholder)."""
    if not us_kor_path.exists() or not cn_kor_path.exists() or not cn_chn_path.exists():
        return {}
    ck_txt, _ = read_u16_str(cn_kor_path)
    cc_txt, _ = read_u16_str(cn_chn_path)
    ck = parse_kv(ck_txt)
    cc = parse_kv(cc_txt)
    bridge: Dict[str, str] = {}
    for k, kr_val in ck.items():
        if k not in cc:
            continue
        cn_val = cc[k]
        if not CJK_RE.search(cn_val) or DNF_PH_RE.match(cn_val.strip()) or "dnf_" in cn_val.lower():
            continue
        kr_norm = kr_val.strip()
        if not kr_norm or not HANGUL_RE.search(kr_norm):
            continue
        if kr_norm not in bridge:
            bridge[kr_norm] = cn_val
    return bridge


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
    stats = {"tables": [], "total_l1": 0, "total_l2": 0, "total_l3": 0, "total_l4_dstr": 0, "total_regex": 0, "total_changed": 0}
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
        us_kor_path = us_str_dir / f"{base_name}.kor.str"

        cn_kv = parse_kv(read_u16_str(cn_chn_path)[0]) if cn_chn_path.exists() else {}
        us_kor_kv = parse_kv(read_u16_str(us_kor_path)[0]) if us_kor_path.exists() else {}
        kor_bridge = build_kor_bridge_for_table(us_kor_path, cn_kor_path, cn_chn_path)

        l1 = l2 = l3 = l4 = rx = rem_en = 0
        out_lines: List[str] = []

        for raw_line in lines:
            if raw_line.endswith("\r\n"):
                body, eol = raw_line[:-2], "\r\n"
            elif raw_line.endswith("\n"):
                body, eol = raw_line[:-1], "\n"
            else:
                body, eol = raw_line, ""

            if not body or body.startswith("//") or ">" not in body:
                out_lines.append(raw_line)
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
                    out_lines.append(raw_line)
                    continue

                # L3 exact value
                if vs in CURATED_EXACT_VALUES:
                    cand = CURATED_EXACT_VALUES[vs]
                    if fmt_sig(cand) == fmt_sig(val):
                        new_val = cand
                        src_tag = "l3"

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

                # L2 Korean bridge (US key -> US kor text -> CN kor text -> CN chn text)
                if new_val is None and key in us_kor_kv:
                    kr_text = us_kor_kv[key].strip()
                    cand = kor_bridge.get(kr_text)
                    if cand is not None and safe_cn_value(cand, val):
                        new_val = cand
                        src_tag = "l2"

                # Regex phrase rules (screenshot series)
                if new_val is None:
                    for pat, rep in REGEX_RULES:
                        if pat.match(vs):
                            cand = pat.sub(rep, vs)
                            if CJK_RE.search(cand) and fmt_sig(cand) == fmt_sig(val):
                                new_val = cand
                                src_tag = "rx"
                                break

            if new_val is not None and new_val != val:
                if src_tag == "l1":
                    l1 += 1
                elif src_tag == "l2":
                    l2 += 1
                elif src_tag == "l3":
                    l3 += 1
                elif src_tag == "l4":
                    l4 += 1
                elif src_tag == "rx":
                    rx += 1
                if src_tag in ("l3", "rx") and len(screenshot_hits) < 60:
                    screenshot_hits.append({"table": rel, "key": key, "src": src_tag, "before": val[:70], "after": new_val[:70]})
                out_lines.append(f"{key}>{new_val}{eol}")
            else:
                if not CJK_RE.search(val) and ALPHA_RE.search(val) and vs not in SKIP_EXACT and not vs.startswith(SKIP_PREFIXES):
                    rem_en += 1
                out_lines.append(raw_line)

        changed = l1 + l2 + l3 + l4 + rx
        if changed > 0:
            new_txt = "".join(out_lines)
            assert len(out_lines) == len(lines), f"line count changed in {rel}"
            out_path = PATCHED_DIR / rel
            out_path.parent.mkdir(parents=True, exist_ok=True)
            out_path.write_bytes(new_txt.encode("utf-16-le") + u_nul)
            stats["total_l1"] += l1
            stats["total_l2"] += l2
            stats["total_l3"] += l3
            stats["total_l4_dstr"] += l4
            stats["total_regex"] += rx
            stats["total_changed"] += changed
            stats["tables"].append({"table": rel, "l1": l1, "l2": l2, "l3": l3, "l4": l4, "rx": rx, "changed": changed, "rem_en": rem_en})
            print(f"  {rel:38s} +L1={l1:5d} +L2={l2:5d} +L3={l3:3d} +L4={l4:4d} +RX={rx:3d} | total={changed:6d} | rem_en={rem_en:6d}")

    print("\nTranslating ui/**/*.xui via exact 115CN same-path/ID matches...")
    xui_files, xui_attrs = translate_xui_files()
    print(f"  XUI patched: {xui_files} files, {xui_attrs} STR attributes")

    stats["xui_files_changed"] = xui_files
    stats["xui_attrs_changed"] = xui_attrs
    stats["screenshot_samples"] = screenshot_hits
    REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
    REPORT_PATH.write_text(json.dumps(stats, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"\nSUMMARY: total_changed={stats['total_changed']} (L1={stats['total_l1']} L2={stats['total_l2']} L3={stats['total_l3']} L4={stats['total_l4_dstr']} RX={stats['total_regex']}) + XUI {xui_files} files ({xui_attrs} attrs)")


if __name__ == "__main__":
    main()
