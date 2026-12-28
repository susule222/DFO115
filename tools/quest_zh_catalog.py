#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Lossless Simplified Chinese catalog & speaker-tag sanitizer for DFO 115US quests & stories.

Covers:
1. Safe speaker-entity validator/remapper (sanitize_cn_speaker_tags) so official 115CN
   translations in quest.chn.str, cinematic.chn.str, live_quest.chn.str, event.chn.str,
   and npc.chn.str are never falsely rejected for repeated/shifted <npc::ID> or <nar> tags.
2. Exact translations for remaining epicquest.uv.str (5 rows -> 0), Cursed Ruby quests
   (6 rows -> 0), and training quests 11001..11006.
3. Complete deterministic rules for mission.uv.str (all 39 rows -> 0) and high-frequency
   active quest conditions/names in quest.uv.str.

Strict invariants:
- Never embed raw LF/CR — always encode line breaks as literal two-char "\\\\n".
- Preserve every "%%" vs "%" and every "<N::key>" reference tag verbatim.
"""
from __future__ import annotations

import re
from typing import Dict, List, Optional, Set, Tuple

REF_TAG_RE = re.compile(r"<\d+::[^>]+>")
SPEAKER_TAG_RE = re.compile(r"<(npc|monster)::(\d+)>")
NPCFACE_TAG_RE = re.compile(r"<npcFace::(\d+)::([^>]+)>")

# ---------------------------------------------------------------------------
# Exact KV overrides
# ---------------------------------------------------------------------------

QUEST_EXACT_KV: Dict[Tuple[str, str], str] = {
    # epicquest.uv.str (5 remaining rows; ep_complete_4_2 recovers automatically via L1!)
    ("string/epicquest.uv.str", "ep_name_2_4"): "森林中的魔法师姐妹",
    ("string/epicquest.uv.str", "ep_name_Largus"): "支援革命军",
    ("string/epicquest.uv.str", "ep_complete_Largus"): "你支援革命军对抗帝国军队。变革之风正在阿拉德大陆上吹起。",
    ("string/epicquest.uv.str", "pvp_complete_01"): "决斗场总是挤满了渴望挑战的新面孔，但能获得风振与哈鲁认可的人寥寥无几。你正是其中之一。",
    ("string/epicquest.uv.str", "solace_of_kashpa"): "卡修派的慰藉",

    # mission.uv.str special item
    ("string/mission.uv.str", "new007_name"): "消耗 70% HP",

    # Cursed Ruby quest rows (preserve <npc::385> verbatim!)
    ("string/quest.uv.str", "name_Curse_of_BloodyFruit_02"): "[被诅咒的红宝石] 芬尼斯的红果实",
    ("string/quest.uv.str", "depend_Curse_of_BloodyFruit_02"): (
        "<npc::385>谢谢你替我师父专程来看我，我知道你比我还忙。不过师父说得没错，这里确实接连发生了只有维纳斯女神才能做到的异变，皮肤上的黑斑只是开始。\\n"
        "你听说过「芬尼斯的红果实」吗？那是暗精灵相信能够驱散诅咒的矿物。\\n"
        "自从传出维纳斯女神回归的谣言后，红果实变得前所未有地抢手。然而突然之间，红果实矿坑周围开始出现凶恶的怪物。\\n"
        "那里挖出的原矿全都变黑了，更糟的是，每天都有越来越多的人声称在矿坑里看到了前代国王的亡灵。\\n"
        "嗯？你想去矿坑里看看？我不是怀疑你的实力，可如果女神真的回归了……\\n"
        "唉，我在说什么呢！调查团的目的不正是查明矿坑内的真相并解决问题吗。我真是惭愧，竟然这么害怕女神的诅咒。\\n"
        "好吧，冒险家，我接受你的帮助。这就带你去矿坑，做好准备迎接潜伏在里面的东西吧。"
    ),
    ("string/quest.uv.str", "condition_Curse_of_BloodyFruit_02"): "通关被诅咒的红宝石地下 5 层。\\n（可通过 NPC 艾丽莎·亚顿进入）",
    ("string/quest.uv.str", "solve_Curse_of_BloodyFruit_02"): (
        "<npc::385>嗯？真的吗？快跟我说说你看到的亡灵吧——它的模样、特征，什么都行。\\n"
        "……原来如此，那就是我在文献里读到过的亡灵。\\n"
        "你这么有名果然是有道理的。谢谢你带回如此宝贵的情报，请收下这个吧。\\n"
        "这是你在矿坑里找到的，我让矿工替你留了下来。既然是你找到的，那就归你了，对吧？当作谢礼收下吧。\\n"
        "在找到终结古老诅咒的方法之前，我会和调查团的大家留在这里。虽然全世界都需要你，但你偶尔能回来看看我吗？\\n"
        "我随时都需要你的帮忙呢。呵呵。"
    ),
    ("string/quest.uv.str", "name_billing_03"): "[被诅咒的红宝石] 赛丽亚的请求 1",
    ("string/quest.uv.str", "condition_billing_03"): "堕落的古拉特拉姆的精粹可在被诅咒的红宝石第 10 层获得。",

    # Active quest training series 11001..11006
    ("string/quest.uv.str", "questname_11001"): "为了神级操控",
    ("string/quest.uv.str", "condition_message_11001"): "通关地下城并获得 SSS 评价 5 次。",
    ("string/quest.uv.str", "questname_11002"): "（新）亮出你的后背",
    ("string/quest.uv.str", "condition_message_11002"): "成功进行背击 100 次。",
    ("string/quest.uv.str", "questname_11003"): "决定性一击",
    ("string/quest.uv.str", "condition_message_11003"): "完成超额击杀（最后一击造成至少 30% 总伤害）100 次。",
    ("string/quest.uv.str", "questname_11004"): "霸体算什么",
    ("string/quest.uv.str", "condition_message_11004"): "成功破招霸体（用 Z 键反击霸体状态敌人）10 次。\\n黑暗武士与缔造者无法进行此任务。",
    ("string/quest.uv.str", "questname_11005"): "好的反击胜过神器",
    ("string/quest.uv.str", "condition_message_11005"): "成功进行反击 100 次。",
    ("string/quest.uv.str", "questname_11006"): "连击大师",
    ("string/quest.uv.str", "condition_message_11006"): "拜访 G.S.D。",
}

QUEST_EXACT_VALUES: Dict[str, str] = {
    "Use items that appear in the map 20 times.": "使用地图内出现的道具 20 次。",
    "Use items that appear in the map 40 times.": "使用地图内出现的道具 40 次。",
    "Use items that appear in the map 60 times.": "使用地图内出现的道具 60 次。",
}

# ---------------------------------------------------------------------------
# Dungeon / Class / NPC names for repetitive active quest conditions
# ---------------------------------------------------------------------------

_DUNGEON_ZH: Dict[str, str] = {
    "Mirkwood": "幽暗密林",
    "Mirkwood Hollow": "幽暗密林深处",
    "Thunderland": "雷鸣废墟",
    "Poison Thunderland": "猛毒雷鸣废墟",
    "Grakqarak": "格拉卡",
    "Blazing Grakqarak": "烈焰格拉卡",
    "the Dragonoid Nest": "龙人之塔",
    "Dragonoid Nest": "龙人之塔",
    "Puppet Museum": "人偶玄关",
    "King's Ruin": "王的遗迹",
    "King\\'s Ruin": "王的遗迹",
    "Screaming Cavern": "悲鸣洞穴",
    "Shadow Thunderland": "暗黑雷鸣废墟",
    "Golem Tower": "石巨人塔",
    "Darkness Golem Tower": "黑暗玄廊",
    "Floating Castle": "悬空城",
    "Sky Tower": "天空之城",
    "Behemoth": "天帷巨兽",
    "GBL Sanctuary": "GBL神殿",
}

_CLASS_ADV_ZH: Dict[str, str] = {
    "Launcher": "枪炮师",
    "Ranger": "漫游枪手",
    "Mechanic": "机械师",
    "Spitfire": "弹药专家",
    "Elementalist": "元素师",
    "Summoner": "召唤师",
    "Witch": "魔道学者",
    "Battle Mage": "战斗法师",
    "Blade Master": "剑魂",
    "Soul Bender": "鬼泣",
    "Berserker": "狂战士",
    "Asura": "阿修罗",
    "Nen Master": "气功师",
    "Striker": "散打",
    "Brawler": "街霸",
    "Grappler": "柔道家",
    "Crusader": "圣骑士",
    "Monk": "蓝拳圣使",
    "Exorcist": "驱魔师",
    "Avenger": "复仇者",
    "Rogue": "刺客",
    "Necromancer": "死灵术士",
}

_NPC_SHORT_ZH: Dict[str, str] = {
    "G.S.D": "G.S.D",
    "Seria": "赛丽亚",
    "Linus": "林纳斯",
    "Kiri": "凯丽",
    "Sharan": "莎兰",
    "Loton": "诺顿",
    "Canna": "卡妮娜",
    "Grandis Gracia": "歌兰蒂斯",
    "Bucken": "布坎",
    "GSD": "G.S.D",
    "Annis": "阿尼斯",
    "Habolf": "哈伯夫",
}

# ---------------------------------------------------------------------------
# Mission & Quest template patterns
# ---------------------------------------------------------------------------

_RE_MIS_USE_ITEMS = re.compile(r"^Use Items (\d+) Times$")
_RE_MIS_USE_ITEMS_C = re.compile(r"^Use items that appear in the map (\d+) times\.$")
_RE_MIS_SIG = re.compile(r"^Hit Signature Moves (\d+) Times$")
_RE_MIS_SIG_C = re.compile(r"^Hit targets with Signature Moves (\d+) times\.$")
_RE_MIS_KILLS = re.compile(r"^Achieve (\d+) Kills$")
_RE_MIS_KILLS_C = re.compile(r"^Achieve (\d+) kills\.$")
_RE_MIS_EVADE = re.compile(r"^Use Evasion Skill (\d+) Times$")
_RE_MIS_EVADE_C = re.compile(r"^Use the Evasion skill (\d+) times\.$")
_RE_MIS_DMG = re.compile(r"^([\d,]+)(%%?) Outgoing Damage$")
_RE_MIS_DMG_C = re.compile(r"^Inflict a total of ([\d,]+)(%%?) outgoing damage in the War\.$")
_RE_MIS_MATCH = re.compile(r"^(\d+) Matches$")
_RE_MIS_MATCH_C = re.compile(r"^Fight Enemy (\d+) times\.$")
_RE_MIS_FIRST = re.compile(r"^Achieve First Attack (\d+) Times$")
_RE_MIS_FIRST_C = re.compile(r"^Succeed in preemptive strikes (\d+) times\.$")

_RE_Q_CLEAR_HIT = re.compile(r"^Clear (.+?) without being hit more than (\d+) times\.$")
_RE_Q_CLEAR_MIN = re.compile(r"^Clear (.+?) within (\d+) minutes?\.$")
_RE_Q_CLASS_ADV = re.compile(r"^Class Adv:\s*([A-Za-z ]+?)\s*(\d+)$")
_RE_Q_MYSTIC_PWR = re.compile(r"^Mystical Powers (\d+)\s*\(([^)]+)\)$")
_RE_Q_MEET_NPC = re.compile(r"^(?:Meet|Talk to)\s+([A-Za-z. ]+?)\.$")
_RE_Q_BACK_COUNTER = re.compile(r"^Succeed in (Back Attack|counterattack) (\d+) times\.$")
_RE_Q_RANK_SSS = re.compile(r"^Clear dungeons and achieve Rank SSS (\d+) times\.$")
_RE_Q_ZOMBIE_ENTER = re.compile(r"^Awarded for entering a dungeon in the Zombie mode (\d+) times?\.$")
_RE_Q_ZOMBIE_INFECT = re.compile(r"^Infect Humans with Zombie virus (\d+) times?\.$")


def translate_quest_or_mission(table_base: str, val: str) -> Optional[str]:
    vs = val.strip()
    if not vs:
        return None

    if table_base == "mission":
        for pat, fmt in [
            (_RE_MIS_USE_ITEMS, lambda m: f"使用道具 {m.group(1)} 次"),
            (_RE_MIS_USE_ITEMS_C, lambda m: f"使用地图内出现的道具 {m.group(1)} 次。"),
            (_RE_MIS_SIG, lambda m: f"命中招牌技能 {m.group(1)} 次"),
            (_RE_MIS_SIG_C, lambda m: f"用招牌技能命中目标 {m.group(1)} 次。"),
            (_RE_MIS_KILLS, lambda m: f"达成 {m.group(1)} 次击杀"),
            (_RE_MIS_KILLS_C, lambda m: f"达成 {m.group(1)} 次击杀。"),
            (_RE_MIS_EVADE, lambda m: f"使用闪避技能 {m.group(1)} 次"),
            (_RE_MIS_EVADE_C, lambda m: f"使用闪避技能 {m.group(1)} 次。"),
            (_RE_MIS_DMG, lambda m: f"造成 {m.group(1)}{m.group(2)} 伤害"),
            (_RE_MIS_DMG_C, lambda m: f"在战争中累计造成 {m.group(1)}{m.group(2)} 伤害。"),
            (_RE_MIS_MATCH, lambda m: f"参与 {m.group(1)} 场比赛"),
            (_RE_MIS_MATCH_C, lambda m: f"与敌人交战 {m.group(1)} 次。"),
            (_RE_MIS_FIRST, lambda m: f"达成先手攻击 {m.group(1)} 次"),
            (_RE_MIS_FIRST_C, lambda m: f"成功发动先制攻击 {m.group(1)} 次。"),
        ]:
            m = pat.match(vs)
            if m:
                return fmt(m)
        return None

    if table_base in ("quest", "live_quest"):
        m = _RE_Q_CLEAR_HIT.match(vs)
        if m:
            dg = _DUNGEON_ZH.get(m.group(1).strip(), m.group(1).strip())
            return f"通关{dg}且被击次数不超过 {m.group(2)} 次。"
        m = _RE_Q_CLEAR_MIN.match(vs)
        if m:
            dg = _DUNGEON_ZH.get(m.group(1).strip(), m.group(1).strip())
            return f"在 {m.group(2)} 分钟内通关{dg}。"
        m = _RE_Q_CLASS_ADV.match(vs)
        if m and m.group(1).strip() in _CLASS_ADV_ZH:
            return f"转职任务：{_CLASS_ADV_ZH[m.group(1).strip()]} {m.group(2)}"
        m = _RE_Q_MYSTIC_PWR.match(vs)
        if m and m.group(2).strip() in _CLASS_ADV_ZH:
            return f"神秘力量 {m.group(1)}（{_CLASS_ADV_ZH[m.group(2).strip()]}）"
        m = _RE_Q_MEET_NPC.match(vs)
        if m and m.group(1).strip() in _NPC_SHORT_ZH:
            return f"拜访 {_NPC_SHORT_ZH[m.group(1).strip()]}。"
        m = _RE_Q_BACK_COUNTER.match(vs)
        if m:
            act = "背击" if m.group(1) == "Back Attack" else "反击"
            return f"成功进行{act} {m.group(2)} 次。"
        m = _RE_Q_RANK_SSS.match(vs)
        if m:
            return f"通关地下城并获得 SSS 评价 {m.group(1)} 次。"
        m = _RE_Q_ZOMBIE_ENTER.match(vs)
        if m:
            return f"在僵尸模式中进入地下城 {m.group(1)} 次。"
        m = _RE_Q_ZOMBIE_INFECT.match(vs)
        if m:
            return f"使用僵尸病毒感染人类 {m.group(1)} 次。"

    return None


# ---------------------------------------------------------------------------
# Safe speaker-tag validator & remapper for official 115CN dialogues
# ---------------------------------------------------------------------------

def _distinct_ordered_speakers(text: str) -> List[Tuple[str, str]]:
    seen: Set[Tuple[str, str]] = set()
    out: List[Tuple[str, str]] = []
    for m in SPEAKER_TAG_RE.finditer(text):
        key = (m.group(1), m.group(2))
        if key[1] == "0":
            continue
        if key not in seen:
            seen.add(key)
            out.append(key)
    return out


def sanitize_cn_speaker_tags(
    cn_v: str,
    us_v: str,
    valid_us_npcs: Set[str],
    valid_us_mons: Set[str],
) -> Optional[str]:
    """Validate/remap <npc::ID>, <monster::ID>, and <npcFace::ID::expr> tags safely.

    Returns sanitized cn_v, or None if speaker entities cannot be safely mapped.
    """
    if REF_TAG_RE.findall(cn_v) != REF_TAG_RE.findall(us_v):
        return None

    us_speakers = _distinct_ordered_speakers(us_v)
    us_speaker_set = set(us_speakers)

    def _is_valid(kind: str, eid: str) -> bool:
        if eid == "0" or (kind, eid) in us_speaker_set:
            return True
        if kind == "npc" and eid in valid_us_npcs:
            return True
        if kind == "monster" and eid in valid_us_mons:
            return True
        return False

    # Check if any speaker tag in CN is unknown to US
    cn_unknown: List[Tuple[str, str]] = []
    seen_unk: Set[Tuple[str, str]] = set()
    for m in SPEAKER_TAG_RE.finditer(cn_v):
        k = (m.group(1), m.group(2))
        if not _is_valid(k[0], k[1]) and k not in seen_unk:
            seen_unk.add(k)
            cn_unknown.append(k)

    # Also check npcFace tags
    for m in NPCFACE_TAG_RE.finditer(cn_v):
        eid = m.group(1)
        if not _is_valid("npc", eid):
            k = ("npc", eid)
            if k not in seen_unk:
                seen_unk.add(k)
                cn_unknown.append(k)

    if not cn_unknown:
        return cn_v

    # Case A: US has NO non-zero speaker tags -> strip unknown speaker tags (implicit quest-giver portrait)
    if not us_speakers:
        out = SPEAKER_TAG_RE.sub(
            lambda m: "" if (m.group(1), m.group(2)) in seen_unk else m.group(0),
            cn_v,
        )
        out = NPCFACE_TAG_RE.sub(
            lambda m: "" if ("npc", m.group(1)) in seen_unk else m.group(0),
            out,
        )
        return out

    # Case B: Exact same count of distinct non-zero speaker tags -> remap in first-appearance order
    cn_all_speakers = _distinct_ordered_speakers(cn_v)
    if len(cn_all_speakers) == len(us_speakers):
        remap = {src: dst for src, dst in zip(cn_all_speakers, us_speakers)}
        out = SPEAKER_TAG_RE.sub(
            lambda m: f"<{remap[(m.group(1), m.group(2))][0]}::{remap[(m.group(1), m.group(2))][1]}>"
            if (m.group(1), m.group(2)) in remap
            else m.group(0),
            cn_v,
        )
        out = NPCFACE_TAG_RE.sub(
            lambda m: f"<npcFace::{remap[('npc', m.group(1))][1]}::{m.group(2)}>"
            if ("npc", m.group(1)) in remap
            else m.group(0),
            out,
        )
        return out

    # Case C: Single unknown CN speaker tag & >= 1 US non-zero speaker -> map only unknown if unambiguous 1->1
    if len(cn_unknown) == 1 and len(us_speakers) == 1:
        dst = us_speakers[0]
        src = cn_unknown[0]
        out = SPEAKER_TAG_RE.sub(
            lambda m: f"<{dst[0]}::{dst[1]}>" if (m.group(1), m.group(2)) == src else m.group(0),
            cn_v,
        )
        return out

    return None
