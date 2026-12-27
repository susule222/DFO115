#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Comprehensive Simplified Chinese translator for:
1. Old Event Refund Pots (names & explains, eliminating hybrid '退换礼罐：<English>').
2. Remaining recursive Cera+Adv Shop old box children (stackable & Clone Avatar equipment).
3. Title Beads & Omni/Accessory Beads (40+ series x 120+ class/element/slot/event [TAG]s).

Strict invariants:
- Never embed raw LF/CR — always encode line breaks as literal two-char "\\\\n".
- Preserve every "%%" and every "<...>" tag verbatim.
- Skip dummy QA/Test rows ('(Test)', 'QA title bead').
"""
from __future__ import annotations

import re
from typing import Callable, Dict, Optional

CJK_RE = re.compile(r"[\u4e00-\u9fff]")

# ---------------------------------------------------------------------------
# Complete [TAG] dictionary (120+ classes, advancements, elements, slots, events)
# ---------------------------------------------------------------------------

TAG_ZH: Dict[str, str] = {
    # Base classes
    "Male Slayer": "鬼剑士（男）",
    "Female Slayer": "鬼剑士（女）",
    "Slayer/Dark Knight": "鬼剑士（男）/黑暗武士",
    "Male Slayer/Dark Knight": "鬼剑士（男）/黑暗武士",
    "Male Fighter": "格斗家（男）",
    "Female Fighter": "格斗家（女）",
    "Male Gunner": "神枪手（男）",
    "Female Gunner": "神枪手（女）",
    "Male Mage": "魔法师（男）",
    "Female Mage": "魔法师（女）",
    "Female Mage/Creator": "魔法师（女）/缔造者",
    "Male Priest": "圣职者（男）",
    "Female Priest": "圣职者（女）",
    "Priest": "圣职者（男）",
    "Thief": "暗夜使者",
    "Knight": "守护者",
    "Demonic Lancer": "魔枪士",
    "Agent": "枪剑士",
    "Archer": "弓箭手",
    "Dark Knight": "黑暗武士",
    "Creator": "缔造者",
    # Advancements
    "Blade Master": "剑魂",
    "Soul Bender": "鬼泣",
    "Berserker": "狂战士",
    "Asura": "阿修罗",
    "Ghostblade": "剑影",
    "Sword Master": "驭剑士",
    "Dark Templar": "暗殿骑士",
    "Demon Slayer": "契魔者",
    "Vagabond": "流浪武士",
    "Spectre": "刃影",
    "Male Nen Master": "气功师（男）",
    "Male Striker": "散打（男）",
    "Male Brawler": "街霸（男）",
    "Male Grappler": "柔道家（男）",
    "Female Nen Master": "气功师（女）",
    "Female Striker": "散打（女）",
    "Female Brawler": "街霸（女）",
    "Female Grappler": "柔道家（女）",
    "Male Ranger": "漫游枪手（男）",
    "Male Launcher": "枪炮师（男）",
    "Male Mechanic": "机械师（男）",
    "Male Spitfire": "弹药专家（男）",
    "Female Ranger": "漫游枪手（女）",
    "Female Launcher": "枪炮师（女）",
    "Female Mechanic": "机械师（女）",
    "Female Spitfire": "弹药专家（女）",
    "Blitz": "合金战士",
    "Elemental Bomber": "元素爆破师",
    "Glacial Master": "冰结师",
    "Blood Mage": "血法师",
    "Swift Master": "逐风者",
    "Dimension Walker": "次元行者",
    "Elementalist": "元素师",
    "Summoner": "召唤师",
    "Witch": "魔道学者",
    "Battle Mage": "战斗法师",
    "Enchantress": "小魔女",
    "Male Crusader": "圣骑士（男）",
    "Female Crusader": "圣骑士（女）",
    "Monk": "蓝拳圣使",
    "Exorcist": "驱魔师",
    "Avenger": "复仇者",
    "Inquisitor": "异端审判者",
    "Shaman": "巫女",
    "Mistress": "诱魔者",
    "Rogue": "刺客",
    "Necromancer": "死灵术士",
    "Kunoichi": "忍者",
    "Shadow Dancer": "影舞者",
    "Elven Knight": "精灵骑士",
    "Chaos": "混沌魔灵",
    "Lightbringer": "帕拉丁",
    "Dragon Knight": "龙骑士",
    "Vanguard": "征战者",
    "Skirmisher": "决战者",
    "Dragoon": "狩猎者",
    "Impaler": "暗枪士",
    "Secret Agent": "特工",
    "Troubleshooter": "战线佣兵",
    "Hitman": "暗刃",
    "Specialist": "源能专家",
    "Hunter": "猎人",
    "Vigilante": "妖护使",
    "Muse": "缪斯",
    "Traveler": "旅人",
    "Chimera": "奇美拉",
    "Paramedic": "协战师",
    # Gender / Role / Element / Slot / Stats
    "Fire": "火属性",
    "Water": "冰属性",
    "Light": "光属性",
    "Shadow": "暗属性",
    "All Elements": "全属性",
    "All": "全属性",
    "All Parts": "全部位",
    "DPS": "输出",
    "Buffer": "辅助",
    "Buff": "增益",
    "DPS/Synergy": "输出/辅助",
    "Armor": "防具",
    "Accessory": "首饰",
    "Special Equipment": "特殊装备",
    "Weapon": "武器",
    "Weapon, Top, Bottom": "武器/上衣/下装",
    "Legendary": "传说",
    "All Elemental Damage & All Stats": "全属强&四维",
    "Fire Damage & All Stats": "火强&四维",
    "Water Damage & All Stats": "冰强&四维",
    "Light Damage & All Stats": "光强&四维",
    "Shadow Damage & All Stats": "暗强&四维",
    # Events / Tags / Months
    "Event": "活动",
    "EVENT": "活动",
    "Special": "特别",
    "DANJI": "丹青",
    "Danjin's Special Shop": "丹青特别商店",
    "Jumping": "飞跃",
    "LT": "封印之锁",
    "Silver/Gold": "白银/黄金",
    "Jan": "1月", "January": "1月",
    "Feb": "2月", "February": "2月",
    "Mar": "3月", "March": "3月",
    "Apr": "4月", "April": "4月",
    "May": "5月",
    "Jun": "6月", "June": "6月",
    "Jul": "7月", "July": "7月",
    "Aug": "8月", "August": "8月",
    "Sep": "9月", "September": "9月",
    "Oct": "10月", "October": "10月",
    "Nov": "11月", "November": "11月",
    "Dec": "12月", "December": "12月",
}

EVENT_SERIES_ZH: Dict[str, str] = {
    "Inuyasha Package": "犬夜叉礼包",
    "Inuyasha": "犬夜叉",
    "Lifeguard Package": "沙滩救生员礼包",
    "Lifeguard": "沙滩救生员",
    "Phantom City Package": "幻影之城礼包",
    "Phantom City": "幻影之城",
    "Galactic Voyager Package": "星际旅人礼包",
    "Galactic Voyager": "星际旅人",
    "Guardians of Harmony Package": "和谐守护者礼包",
    "Guardians of Harmony": "和谐守护者",
    "Frost Kingdom Package": "冰霜王国礼包",
    "Frost Kingdom": "冰霜王国",
    "Tropical Vacation Package": "热带假日礼包",
    "Tropical Vacation": "热带假日",
    "Deep Sea Explorers Package": "深海探险家礼包",
    "Deep Sea Explorers": "深海探险家",
    "Royal Guard Package": "皇家护卫礼包",
    "Royal Guard": "皇家护卫",
    "DFO X SNK Package": "SNK联动礼包",
    "DFO X SNK": "SNK联动",
    "DFO x SNK Package": "SNK联动礼包",
    "DFO x SNK": "SNK联动",
    "Bunny Bunny Arad Package": "兔兔阿拉德礼包",
    "Bunny Bunny Arad": "兔兔阿拉德",
    "[DANJI] Gold Danji": "黄金丹青罐",
    "Guild": "公会",
    "Waterbomb Festival": "水枪音乐节",
    "Premium Wedding": "臻品婚礼",
    "Dimension's Constellation": "次元星辰",
    "Cutie Beauty Bunny": "甜心兔女郎",
    "The Black Suit": "黑西装",
    "Adventurer's Will": "冒险家的意志",
    "Return of the Gothic Lolita": "哥特萝莉回归",
    "Gothic Lolita": "哥特萝莉",
    "Black Ink Remanence": "水墨余韵",
    "Fateweaver": "命运秘仪",
    "The Neo: Awakened Ones": "三次觉醒之人",
    "Awakened Ones the 2nd": "二次觉醒之人",
    "The Awakened Ones": "觉醒之人",
    "Reincarnation of Apostles": "使徒轮回",
    "Divine Revelation": "神圣启示",
    "Revelation of God": "神启之光",
    "Seal Guardian": "封印守护",
    "Welcome to Hell": "地狱欢迎你",
    "Welcome to Harlem": "哈林欢迎你",
    "World's Blessing": "世界之祝福",
    "Pirate's Adventure": "海盗大冒险",
    "Valhalla": "英灵殿",
    "Knight's Oath": "骑士之誓",
    "Seria's Gift": "赛丽亚的赠礼",
    "Christmas 2018": "2018圣诞节",
    "Desert Guardian": "沙漠守护者",
    "Midsummer Arad": "盛夏阿拉德",
    "Sleeping Wonderland": "梦境奇缘",
    "Sheriff's": "荒野警长",
    "Wild West Sheriff": "荒野警长",
    "Starter Boost": "新手成长助力",
    "Ancient": "远古",
    "Siv's": "西芙的",
    "Dragon Force": "龙魂之力",
    "NINJA": "忍者",
    "Behemoth": "贝希摩斯",
    "Doppelganger": "暗影分身",
    "Chocolat": "甜蜜巧克力",
    "Passionate Samba": "热情桑巴",
    "DFO Summer Festival": "夏日祭典",
    "2015 Hot Summer": "2015盛夏海滩",
    "Hot Summer": "盛夏海滩",
    "Legend of Olympus": "奥林匹斯传说",
    "Three Kingdoms": "三国群英",
    "Arad Battle Suit": "阿拉德战斗服",
    "Victorian": "维多利亚",
    "Arthurian Knights": "亚瑟王骑士",
    "Wild Wild Safari": "狂野狩猎",
    "Safari Friends": "狩猎伙伴",
    "Monster Cosplay": "怪物cosplay",
    "Advent of Apostles": "使徒降临",
    "Elemental Heroes": "元素英雄",
    "Meow Kingdom": "喵星王国",
    "Order of the Sun": "日之教团",
    "Order of the Moon": "月之教团",
    "Aeterna Hunter": "永恒猎手",
    "Royal Arad Academy": "皇家阿拉德学院",
    "Hyperdimension Arad": "超次元阿拉德",
    "Waltz of the Butterflies": "蝶舞华尔兹",
    "Theater of Puppets": "木偶剧场",
    "Mishmash Bonanza": "奇趣大混搭",
}

PART_ZH: Dict[str, str] = {
    "Hair": "头发",
    "Hat": "帽子",
    "Face": "脸部",
    "Torso": "胸部",
    "Top": "上衣",
    "Bottom": "下装",
    "Waist": "腰部",
    "Shoes": "鞋子",
    "Skin": "皮肤",
    "Weapon": "武器",
    "Aura": "光环",
}

# Exact phrase replacements used ONLY inside structured Refund Pot inner item names
_REFUND_TOKEN_MAP = [
    ("Released Sirocco Abyssal Chest", "已解放的希洛克深渊礼盒"),
    ("Lv. 100 Epic Armor/Accessory/Special Equipment Random Pot Selection Box", "Lv.100 史诗防具/首饰/特殊装备随机罐自选礼盒"),
    ("Beast Accessory Equipment Selection Chest", "魔兽首饰装备自选礼盒"),
    ("Guild Contribution Certificate", "公会贡献证书"),
    ("Forgotten Illusion Trace Party Request Frame", "遗忘幻影痕迹组队申请框"),
    ("Consumed Chest of Immateriality", "消耗的无形礼盒"),
    ("Mythic-only Option Kaleido Box", "神话专属属性调整箱"),
    ("Liberated Terror Pot", "已解放的恐怖之罐"),
    ("Liberated Holy Fire Pot", "已解放的圣火之罐"),
    ("Liberated Despair Pot", "已解放的绝望之罐"),
    ("Liberated Ruin Pot", "已解放的毁灭之罐"),
    ("Liberated Sacrifice Pot", "已解放的牺牲之罐"),
    ("(Old) Ancient Bind Cube Box", "（旧）远古装扮合成器礼盒"),
    ("Buff Enhancement Platinum Emblem Selection Box", "增益强化白金徽章自选礼盒"),
    ("Basic Platinum Emblem Selection Box", "基础白金徽章自选礼盒"),
    ("Expert Card Combiner", "专家卡片合成器"),
    ("Premium Life Token Box", "臻品复活币礼盒"),
    ("Premium Coin Box", "臻品硬币礼盒"),
    ("Premium Coins", "臻品硬币"),
    ("SNF x SNK Package Coins", "SNK联动礼包硬币"),
    ("Safe I Upgrade Kit", "金库1升级工具"),
    ("Rift Response Stone Box", "裂缝反应石礼盒"),
    ("Master Kaleido Box", "大师级装备品级调整箱"),
    ("Liberated Ozma's Terror Chests", "已解放的奥兹玛恐怖礼盒"),
    ("Petal Crystals", "花瓣结晶"),
    ("Consumed Chests of Immateriality", "消耗的无形礼盒"),
    ("Danjin Pot Hat & Cape", "丹青罐帽子&披风"),
    ("Sacred Beast", "神兽"),
    ("Forgotten Light", "遗忘之光"),
    ("Black Edition", "黑金版"),
    ("Limited Edition", "限定版"),
    ("Winner's Prerogative", "胜者特权"),
    ("Grimoire of Resonation", "共鸣增幅书"),
    ("Fusion Stone Imprint Ticket", "融合石刻印券"),
    ("Special Background Image Ticket", "特别背景画面券"),
    ("Alhambra Palace", "阿尔罕布拉宫"),
    ("Stage:", "舞台："),
    ("Box", "礼盒"),
    ("Chest", "礼盒"),
    ("Pouch", "礼袋"),
    ("Rare", "稀有"),
    ("Unique", "神器"),
    ("Legendary", "传说"),
    ("Epic", "史诗"),
    ("Primeval", "太初"),
    ("Silver", "白银"),
    ("Old", "旧"),
    ("Full Armor", "全身防具"),
    ("Super: Tayberrs Equipment", "超界泰波尔斯装备"),
    ("Black Sky’s Master - Weapon Equipment", "苍穹幕落武器装备"),
    ("Black Sky's Master - Weapon Equipment", "苍穹幕落武器装备"),
    ("Dark Authority Accessory Recipe Box", "黑暗权能首饰设计图礼盒"),
    ("Dark Authority Special Equipment", "黑暗权能特殊装备"),
    ("Book of Neo: Awakening Avatar Full Set Selection Box", "三次觉醒之书装扮套装自选礼盒"),
    ("Book of Neo: Awakening Weapon Avatar Box", "三次觉醒之书武器装扮礼盒"),
    ("Avatar Full Set Selection Box", "装扮套装自选礼盒"),
    ("Avatar Full Set Box", "装扮套装礼盒"),
    ("Avatar Selection Box", "装扮自选礼盒"),
    ("Weapon Avatar Selection Box", "武器装扮自选礼盒"),
    ("Weapon Avatar Box", "武器装扮礼盒"),
    ("Clone Weapon Avatar Box", "透明武器装扮礼盒"),
    ("Clone Avatar Box", "克隆装扮礼盒"),
    ("Skin Avatar Box", "皮肤装扮礼盒"),
    ("Aura Avatar Selection Box", "光环装扮自选礼盒"),
    ("Aura Avatar Box", "光环装扮礼盒"),
    ("Aura Selection Box", "光环自选礼盒"),
    ("Aura Box", "光环礼盒"),
    ("Creature Selection Box", "宠物自选礼盒"),
    ("Creature Random Box", "宠物随机礼盒"),
    ("Creature Box", "宠物礼盒"),
    ("Special Title Bead Box", "特别称号宝珠礼盒"),
    ("Title Bead Box", "称号宝珠礼盒"),
    ("Title Selection Box", "称号自选礼盒"),
    ("Title Box", "称号礼盒"),
    ("Bonus Box", "额外奖励礼盒"),
    ("Gift Box", "礼包"),
    ("Treasure Chest", "宝箱"),
    ("Selection Chest", "自选礼盒"),
    ("Selection Box", "自选礼盒"),
    ("Random Box", "随机礼盒"),
    ("Random Pot", "随机罐"),
    ("Damage Font", "伤害字体"),
    ("Emoticon Box", "表情礼盒"),
    ("Cutscene Selection Box", "觉醒插图自选礼盒"),
    ("Cutscene Box", "觉醒插图礼盒"),
    ("Title Change Ticket", "称号变更券"),
    ("Creature Change Ticket", "宠物变更券"),
    ("Aura Change Ticket", "光环变更券"),
    ("Transcendent Stone", "跨界石"),
    ("Platinum Emblem", "白金徽章"),
    ("Gold Emblem", "华丽徽章"),
    ("Silver Emblem", "闪耀徽章"),
    ("Emblem Socket Generator", "徽章镶嵌栏开启装置"),
    ("Single-use Equipment Amplifier", "一次性增幅器"),
    ("Single-Use Equipment Amplifier", "一次性增幅器"),
    ("Single-use Equipment Reinforcer", "一次性强化器"),
    ("Single-Use Equipment Reinforcer", "一次性强化器"),
    ("Equipment Amplification", "装备增幅"),
    ("Equipment Reinforcement", "装备强化"),
    ("Master Contract Package", "达人契约礼包"),
    ("Neo Premium Plus Contract", "黑钻契约 Plus"),
    ("VIP Premium Contract", "VIP特权契约"),
    ("Kaleido Box", "装备品级调整箱"),
    ("Life Token", "复活币"),
    ("Skeleton Key", "魔锤"),
    ("Bind Cube", "装扮合成器"),
    ("Creature Food", "宠物饲料"),
    ("Archer Excluded", "不含弓箭手"),
    ("Count", "个"),
    ("Look", "外观"),
    ("Hunter", "猎人"),
    ("Vigilante", "妖护使"),
    ("Muse", "缪斯"),
    ("Traveler", "旅人"),
    ("Special Background", "特别背景画面"),
    ("My Info Frame", "个人信息边框"),
    ("Party Request Frame", "组队申请框"),
    ("Title", "称号"),
    ("Creature", "宠物"),
    ("Avatar", "装扮"),
    ("Aura", "光环"),
    ("Gold", "金币"),
]

# ---------------------------------------------------------------------------
# Exact high-value entries for old boxes & Bead explains
# ---------------------------------------------------------------------------

BEAD_BOX_EXACT_VALUES: Dict[str, str] = {
    # Old box children exact overrides
    "Special Gift from Santa Claus(Untradable)": "圣诞老人的特别礼物（无法交易）",
    "Daphne's Receipt": "达芙妮的收据",
    "Beach Wear Box [Thief]": "沙滩泳装礼盒 [暗夜使者]",
    "Upgrade your equipment's grade and stats to the highest. Can be used on all rarities.\\n \\nCannot change Options of Mythic-only feature.": "将装备品级与属性调整至最高，可用于所有品级装备。\\n \\n无法变更神话专属属性。",
    "Allows you to enter Hell Party. 1 ticket is used per entry. If you have both Demon Invitation and Hell Party Ticket in your inventory, Hell Party Ticket will be used first.": "用于进入深渊派对，每次消耗 1 张。同时持有邀请函与通行证时优先消耗通行证。",
    "Allows advanced characters at Level 15-84 to change to different Advanced classes. Awakened property wiil be maintained. \\nCan only be used in Town.": "Lv.15~84 已转职角色可变更至其他转职，觉醒状态保留。\\n仅限在城镇中使用。",
    "Upgrade your equipment's grade and stats to the highest. Can be used on all rarities.\\n \\nCannot change Options of Mythic-only feature.": "将装备品级与属性调整至最高，可用于所有品级装备。\\n \\n无法变更神话专属属性。",
    "Allows advanced characters at Level 15-84 to change to different Advanced classes. Awakened property wiil be maintained. \\nCan only be used while in Town.": "Lv.15~84 已转职角色可变更至其他转职，觉醒状态保留。\\n仅限在城镇中使用。",
    "Upgrade your equipment's grade and stats to the highest. Can be used on all rarities.\\n \\nCannot change Options of Mythic-only equipment.": "将装备品级与属性调整至最高，可用于所有品级装备。\\n \\n无法变更神话专属属性。",
    "The Awakened Ones Title Change Ticket": "觉醒之人称号变更券",
    "Canna's Chocolat Gift Box": "卡妮娜的巧克力礼物礼盒",
    "Visit Canna's event Shop and redeem Canna's secret items.": "前往卡妮娜的活动商店兑换秘密道具。",
    "Full Armor": "全身防具",
    "Adventurer's Will": "冒险家的意志",
    "Contains Snowman Avatar Set of your choice.": "开启后，可自选获得 1 套雪人装扮。",
    "Contains a random Welcome to Hell title.\\nThese titles are issued in sealed form.": "随机获得 1 个地狱欢迎你称号。\\n获得的称号为封装状态。",
    "Contains Behemoth Pirate Weapon Avatar Chest, 3 Behemoth Creature Change Tickets, Behemoth Creature Awakening Essence Chest, 5 Bind Cubes, and 1 Master Contract Package (7 Days).": "内含贝希摩斯海盗武器装扮礼盒、宠物变更券 x3、宠物觉醒精粹礼盒、装扮合成器 x5 及达人契约礼包（7天）。",
    # High-frequency Bead explains
    "Cannot be exchanged or used once Seria's Welcome expires, and will be deleted afterward.": "赛丽亚的欢迎到期后无法兑换或使用，并将自动删除。",
    "Can be added to accessories.": "可附魔于首饰部位。",
    "Can be added to Accessories.": "可附魔于首饰部位。",
    "Lv. 15-35 Active Skill +1 (Only can be used on Unique or higher rarity belt.)": "Lv.15~35 主动技能 +1（仅限神器及以上品级腰带使用。）",
    "Can only be used on Divine Guidance: Ra, Power of Patience: Anubis and Guardian of Truth: Mayet.": "仅限神圣指引：拉、忍耐之力：阿努比斯、真理守护：玛特称号使用。",
    "Contains 3 Special Equipment Beads for a type of your choice.\\n\\n* Content Details\\n<DPS>\\n- Sub Equipment: Physical/Magical/Independent Atk. +55\\n- Magic Stone: All Elemental Damage +15\\n- Earring: All Stats +100\\n<Buffer>\\n- Sub Equipment: Vitality/Spirit/Intelligence +55\\n- Magic Stone: Vitality/Spirit/Intelligence +55\\n- Earring: Vitality/Spirit/Intelligence +100": "开启后，可自选类型获得 3 颗特殊装备宝珠。\\n\\n<输出> 辅助装备三攻+55 / 魔法石全属强+15 / 耳环四维+100\\n<辅助> 辅助装备/魔法石四维+55 / 耳环四维+100",
    "Contains 2 Top/Bottom Beads and 3 Shoulder/Belt/Shoes Beads for a type of your choice.\\n\\n* Content Details\\n<DPS>\\n- Top/Bottom: Physical/Magical/Independent Atk. +45, STR/INT +15\\n- Shoulder/Belt/Shoes: Critical Chance +5%%\\n<Buffer>\\n- Top/Bottom: Vitality/Spirit/Intelligence +45\\n- Shoulder/Belt/Shoes: Vitality/Spirit/Intelligence +45": "开启后，可自选类型获得 2 颗上衣/下装宝珠与 3 颗头肩/腰带/鞋宝珠。\\n\\n<输出> 上下装三攻+45、力智+15 / 头肩腰鞋暴击+5%%\\n<辅助> 上下装/头肩腰鞋四维+45",
    "Randomly adds a Level 1 - 2 skill at Character Level 15 - 70 for the set character class when used on Seal Guard titles.": "用于封印守护称号时，随机为对应职业 Lv.15~70 技能等级 +1~+2。",
    "Can be used on Pirate's Adventure titles for a chance of adding a Level 15 - 70 skill for the corresponding character class at Level 1 - 2.": "用于海盗大冒险称号时，有概率为对应职业 Lv.15~70 技能等级 +1~+2。",
    "Use on Seria's Gift titles to add 1 level to a Level 15 - 70 skill of the corresponding Advanced class. (Certain skills may be excluded. Level 1 - 70 skills for Side Story characters.)": "用于赛丽亚的赠礼称号，为对应转职 Lv.15~70 技能等级 +1（外传角色为 Lv.1~70）。",
    "Generates a Valhalla Bead for the class you want.\\n\\n* Contents Info\\nThese Beads, when used on Valhalla titles, create a chance of adding a Level 15 - 70 skill for the corresponding Advanced class at Level 1 - 2.": "生成所选职业的英灵殿称号宝珠。\\n用于英灵殿称号时，有概率为对应转职 Lv.15~70 技能等级 +1~+2。",
    "Generates a Valhalla Special Title Bead for the Advanced class you want.\\n\\n* Contents Info\\nThese Beads, when used on Valhalla titles, create a chance of adding a Level 15 - 70 skill for the corresponding Advanced class at Level 1 - 2.": "生成所选转职的英灵殿特别称号宝珠。\\n用于英灵殿称号时，有概率为对应转职 Lv.15~70 技能等级 +1~+2。",
    "Choose 1 bead from all kinds of classes that can enchant a skill(below lv.70) on The Awakened Ones titles.": "可自选 1 颗适用于觉醒之人称号的 Lv.70 以下技能宝珠。",
    "Changes The Awakened Ones title to other version of The Awakened Ones title. (Rarely Prime title can be obtained.)": "将觉醒之人称号变更为其他款式（有较低概率获得至尊称号）。",
    "Contains 1 untradable Skin Avatar of your choice.\\n*Contained Skin Avatar has 2 multicolored emblem socket.": "开启后，可自选获得 1 件无法交易的皮肤装扮。\\n* 所含皮肤装扮带 2 个多彩徽章镶嵌栏。",
    "Contains 3-10 Single-Use Equipment Amplifiers.\\n\\nSingle-Use Equipment Amplifiers are given as account-bound upon opening the Pouch.": "开启后，随机获得 3~10 个一次性增幅器。\\n\\n获得的增幅器为账号绑定。",
    # Refund pot exact explains
    "A pot that exchanges Beast Accessory Equipment Selection Chests for New Species Traces and Pioneer's Tokens.\\n": "可将魔兽首饰装备自选礼盒兑换为新物种痕迹与开拓者印章。\\n",
    "A pot that exchanges Beast Accessory Equipment Selection Chests for New Species Traces and Pioneer's Tokens.": "可将魔兽首饰装备自选礼盒兑换为新物种痕迹与开拓者印章。",
    "Exchanges 10 Guild Contribution Certificates for 50 Guild Coins.": "可将 10 张公会贡献证书兑换为 50 个公会硬币。",
    "Exchanges 1 Guild Contribution Certificates for 5 Guild Coins.": "可将 1 张公会贡献证书兑换为 5 个公会硬币。",
    "Returns Rift Response Stone Boxes to (Old) Epic Souls.\\nContains 1 (Old) Epic Soul.": "可将裂缝反应石礼盒退换为 1 个（旧）史诗灵魂。",
    "Returns Safe I Upgrade Kits to 20 Spatiotemporal Energies apiece.": "可将金库1升级工具退换为 20 个时空石能量。",
}


# ---------------------------------------------------------------------------
# Compiled patterns
# ---------------------------------------------------------------------------

_RE_REFUND_PREFIX = re.compile(r"^Refund Pot:[\s\u00a0]*(.+)$")
_RE_REFUND_SUFFIX = re.compile(r"^(.+?)\s+(Gold\s+)?Refund Pot$")
_RE_REFUND_EXP_COIN = re.compile(
    r"^(?:A pot that exchanges|Exchanges|Refunds|Returns)\s+(?:(\d+)\s+|a\s+)?(.+?)[\s\u00a0]+for[\s\u00a0]+(\d+)\s+(.+?)\s+Coins?\.$"
)
_RE_REFUND_EXP_GOLD = re.compile(r"^Generates\s+([\d,]+)\s+Gold\.$")
_RE_REFUND_EXP_RETURN_TO = re.compile(
    r"^Returns\s+(?:(\d+)\s+|a\s+|an\s+)?(.+?)\s+to\s+(?:(\d+)\s+|a\s+|an\s+)?(.+?)(?:\.|\\n)"
)

_RE_CLONE_AVATAR_EXP = re.compile(
    r"^This Avatar will replicate the appearance of any equipped ([A-Za-z]+) Avatar,"
    r" while giving you the stats of an Avatar\."
)

# Bead patterns
_RE_BEAD_SERIES_FULL = re.compile(
    r"^(\[[^\]]+\]\s*)?"
    r"(The Neo: Awakened Ones|Dimension's Constellation|The Black Suit|Reincarnation of Apostles|"
    r"Divine Revelation|Revelation of God|Seal Guardian|Welcome to Hell|Welcome to Harlem|"
    r"World's Blessing|Pirate's Adventure|Valhalla|Adventurer's Will|Phantom City|"
    r"Seria's Gift|Christmas 2018|The Awakened Ones|Guardians of Harmony|Desert Guardian|"
    r"Midsummer Arad|Frost Kingdom|Sleeping Wonderland|Sheriff's|Ancient)"
    r"(\s+(?:Special|Platinum|Omni|Lv\.\s*\+1|Level\s*\+1))?"
    r"(\s+(?:Title\s+)?Bead)"
    r"(\s*\((?:Lv\.\s*\+?\d+|\+\d+\s*Lv\.|10EA|\d+)\))?"
    r"(\s*\[[^\]]+\])*$"
)
_RE_BEAD_STARTER = re.compile(
    r"^Starter Boost Special (Bracelet|Necklace|Ring) Bead \[([^\]]+)\]$"
)
_RE_BEAD_GENERIC_TAG = re.compile(
    r"^(Special Title Bead|Title Bead|Siv's Sub Equipment Bead)(?:\s*\[([^\]]+)\])?$"
)
_RE_BEAD_TITLE_ELE_ADD = re.compile(
    r"^Adds (Fire|Water|Light|Shadow|All Elemental) Damage \+(\d+) & All Stats \+(\d+) options to a Title\."
)
_RE_BEAD_FAIR_ARENA = re.compile(r"^Fair Arena Armor (.+?) Bead$")
_RE_BEAD_SIMPLE_SERIES = re.compile(
    r"^(8th Anniversary Celebration|Magic Bead Selection Box|Mystical Enchanting Bead Selection Box|"
    r"Magic Stone Special|Earrings Special|Sub Equipment Special|Honey-Dipped)(?:\s+Bead)?(?:\s*\[([^\]]+)\])?$"
)
_FAIR_ARENA_STAT_ZH: Dict[str, str] = {
    "Hit Recovery": "硬直",
    "Physical Atk.": "物理攻击力",
    "Magic Atk.": "魔法攻击力",
    "Intelligence": "智力",
    "Strength": "力量",
    "HP Recovery": "HP恢复",
    "MP Recovery": "MP恢复",
    "Attack Speed": "攻击速度",
    "Casting Speed": "施放速度",
    "Movement Speed": "移动速度",
    "Physical Def. + HP MAX": "物理防御力+HP最大值",
    "Magical Def. + HP MAX": "魔法防御力+HP最大值",
    "Base Physical + Magical Atk.": "基础物攻+魔攻",
    "Physical Critical Hit": "物理暴击",
    "Magical Critical Hit": "魔法暴击",
    "HP MAX": "HP最大值",
    "MP MAX": "MP最大值",
    "Vitality": "体力",
    "Spirit": "精神",
}

# Old box child patterns
_RE_BOX_THEME_TYPE = re.compile(
    r"^(.+?)\s+(Aura Avatar|Aura|Title|Creature|Weapon Avatar|Skin Avatar|Clone Avatar|"
    r"Avatar|Bonus|Gift|Treasure|Bead|Emoticon|Cutscene|Damage Font)"
    r"(?:\s+(Selection|Random|Full Set|Awakening Essence))?"
    r"\s+(Box|Chest|Sack|Pouch)(?:\s*\[([^\]]+)\])?$"
)
_RE_VICTORIAN = re.compile(r"^Victorian ([A-D]) \[([^\]]+)\]$")
_RE_BEACH_WEAR = re.compile(r"^Beach Wear Box \[([^\]]+)\]$")

# Old box child explains
_RE_CHILD_RAND_TITLE = re.compile(r"^(?:Contains|Generates) 1(?: random)? title(?: among)? (.+?) [Tt]itles?")
_RE_CHILD_CHOICE_GENERIC = re.compile(r"^Contains 1 (?:of (\d+) )?(.+?) (Title|Aura|aura avatar|Aura Avatar|Creature|creature) (?:of your choice|randomly)?")
_RE_CHILD_CHOOSE_CREATURE = re.compile(r"^Choose 1 creature from (\d+) kinds of (.+?) creatures\.")
_RE_CHILD_AURA_OF = re.compile(r"^Contains 1 of (?:(\d+) )?(.+?) [Aa]ura [Aa]vatar")
_RE_CHILD_CHOOSE_AURA = re.compile(r"^Enables you to choose one of the (\d+) (.+?) Auras\.")
_RE_CHILD_RAND_CREATURE = re.compile(r"^Contains 1 random creature among (.+?) creat(?:u|ue)s\.")
_RE_CHILD_WEAPON_AV = re.compile(r"^Contains a (.+?) Weapon Avatar of your character choice\.")
_RE_CHILD_CREATURE_CHOICE = re.compile(r"^Contains 1 (.+?) Creature of your choice\.")
_RE_CHILD_CONTAINS_FOLLOWING = re.compile(r"^Contains Following Items:\\n")


def _translate_tag(tag: str) -> str:
    ts = tag.strip()
    if ts in TAG_ZH:
        return TAG_ZH[ts]
    if ts in EVENT_SERIES_ZH:
        return EVENT_SERIES_ZH[ts]
    return ts


def _translate_inner_item(inner: str, known_en2zh: Dict[str, str],
                          fallback_fn: Optional[Callable[[str], Optional[str]]]) -> str:
    s = inner.strip().replace("\u00a0", " ")
    if s in known_en2zh and CJK_RE.search(known_en2zh[s]):
        return known_en2zh[s]
    if fallback_fn is not None:
        r = fallback_fn(s)
        if r and CJK_RE.search(r):
            return r
    # Translate [TAG] brackets first
    out = s
    for t in sorted(EVENT_SERIES_ZH.keys(), key=len, reverse=True):
        if t in out:
            out = out.replace(t, EVENT_SERIES_ZH[t])
    for en, zh in sorted(_REFUND_TOKEN_MAP, key=lambda x: len(x[0]), reverse=True):
        if en in out:
            out = out.replace(en, zh)
    for en, zh in sorted(TAG_ZH.items(), key=lambda x: len(x[0]), reverse=True):
        if f"[{en}]" in out:
            out = out.replace(f"[{en}]", f"[{zh}]")
        elif f"({en})" in out:
            out = out.replace(f"({en})", f"（{zh}）")
    # Clean leftover plural 's'/'es' attached directly to CJK and tighten spacing
    out = re.sub(r"([\u4e00-\u9fff])(?:es|s)\b", r"\1", out)
    out = re.sub(r"\s+\(", "（", out)
    out = re.sub(r"\)", "）", out) if "（" in out else out
    return out.strip()


def translate_refund_pot(
    val: str,
    known_en2zh: Dict[str, str],
    fallback_fn: Optional[Callable[[str], Optional[str]]] = None,
) -> Optional[str]:
    vs = val.strip()
    if not vs:
        return None

    # 1. Refund Pot: <Inner>
    m = _RE_REFUND_PREFIX.match(vs)
    if m:
        zh_inner = _translate_inner_item(m.group(1), known_en2zh, fallback_fn)
        return f"退换礼罐：{zh_inner}"

    # 2. <Inner> (Gold )?Refund Pot
    m = _RE_REFUND_SUFFIX.match(vs)
    if m:
        zh_inner = _translate_inner_item(m.group(1), known_en2zh, fallback_fn)
        gold_tag = "金币" if m.group(2) else ""
        return f"{zh_inner}{gold_tag}退换礼罐"

    # 3. Refund Pot explain: Exchanges/Refunds/Returns X <Item> for Y <Event> Coin(s).
    m = _RE_REFUND_EXP_COIN.match(vs)
    if m:
        qty_in = m.group(1) or "1"
        zh_in = _translate_inner_item(m.group(2), known_en2zh, fallback_fn)
        qty_out = m.group(3)
        ev_raw = m.group(4).strip()
        zh_ev = EVENT_SERIES_ZH.get(ev_raw) or _translate_inner_item(ev_raw, known_en2zh, fallback_fn)
        return f"可将 {qty_in} 个{zh_in}退换为 {qty_out} 个{zh_ev}硬币。"

    # 4. Generates X,XXX,XXX Gold.
    m = _RE_REFUND_EXP_GOLD.match(vs)
    if m:
        return f"开启后，获得 {m.group(1)} 金币。"

    # 5. Returns A to B.
    m = _RE_REFUND_EXP_RETURN_TO.match(vs)
    if m:
        q1 = f"{m.group(1)} 个" if m.group(1) else ""
        a_zh = _translate_inner_item(m.group(2), known_en2zh, fallback_fn)
        q2 = f"{m.group(3)} 个" if m.group(3) else ""
        b_zh = _translate_inner_item(m.group(4), known_en2zh, fallback_fn)
        return f"可将 {q1}{a_zh}退换为 {q2}{b_zh}。"

    return None


def translate_bead(val: str, skill_en2zh: Dict[str, str]) -> Optional[str]:
    vs = val.strip()
    if not vs or vs.startswith("(Test)") or vs == "QA title bead":
        return None

    # 1. Starter Boost Special Bracelet/Necklace/Ring Bead [TAG]
    m = _RE_BEAD_STARTER.match(vs)
    if m:
        slot = {"Bracelet": "手镯", "Necklace": "项链", "Ring": "戒指"}[m.group(1)]
        tag = _translate_tag(m.group(2))
        return f"新手成长特别{slot}宝珠 [{tag}]"

    # 2. Generic Title Bead / Special Title Bead / Siv's Sub Equipment Bead
    m = _RE_BEAD_GENERIC_TAG.match(vs)
    if m:
        base_zh = {
            "Special Title Bead": "特别称号宝珠",
            "Title Bead": "称号宝珠",
            "Siv's Sub Equipment Bead": "西芙的辅助装备宝珠",
        }[m.group(1)]
        if m.group(2):
            return f"{base_zh} [{_translate_tag(m.group(2))}]"
        return base_zh

    # 3. Series Title Bead [TAG] (supports stacked [Event] / [Class] tags)
    m = _RE_BEAD_SERIES_FULL.match(vs)
    if m:
        pre_raw = m.group(1) or ""
        pre_zh = ""
        if pre_raw:
            pm = re.match(r"\[([^\]]+)\]", pre_raw.strip())
            if pm:
                pre_zh = f"[{_translate_tag(pm.group(1))}] "
        series_zh = EVENT_SERIES_ZH.get(m.group(2), m.group(2))
        mid = (m.group(3) or "").strip()
        mid_zh = {
            "Special": "特别",
            "Platinum": "白金",
            "Omni": "全能",
            "Lv. +1": "（Lv.+1）",
            "Lv.+1": "（Lv.+1）",
            "Level +1": "（Lv.+1）",
        }.get(mid, "")
        kind_zh = "称号宝珠" if "Title" in (m.group(4) or "") else "宝珠"
        lv_raw = (m.group(5) or "").strip()
        lv_zh = ""
        if lv_raw:
            lv_zh = lv_raw.replace("10EA", "10个").replace("Lv. ", "Lv.").replace(" Lv.", "级").replace("(", "（").replace(")", "）")
        # Translate ALL [TAG] suffixes
        tags = re.findall(r"\[([^\]]+)\]", vs[len(pre_raw):])
        tag_str = "".join(f" [{skill_en2zh.get(t.strip()) or _translate_tag(t)}]" for t in tags)
        return f"{pre_zh}{series_zh}{mid_zh}{kind_zh}{lv_zh}{tag_str}"

    # 4. Elemental Title Bead explain
    m = _RE_BEAD_TITLE_ELE_ADD.match(vs)
    if m:
        ele_zh = {
            "Fire": "火属性强化",
            "Water": "冰属性强化",
            "Light": "光属性强化",
            "Shadow": "暗属性强化",
            "All Elemental": "所有属性强化",
        }[m.group(1)]
        return f"为称号赋予 {ele_zh} +{m.group(2)}、四维 +{m.group(3)}。\\n\\n重新附魔将覆盖原称号宝珠属性。"

    # 5. Fair Arena Armor ... Bead
    m = _RE_BEAD_FAIR_ARENA.match(vs)
    if m:
        sz = _FAIR_ARENA_STAT_ZH.get(m.group(1).strip(), m.group(1).strip())
        return f"公平决斗场防具{sz}宝珠"

    # 6. Additional repeated Bead series
    m = _RE_BEAD_SIMPLE_SERIES.match(vs)
    if m:
        bmap_zh = {
            "8th Anniversary Celebration": "8周年庆典宝珠",
            "Magic Bead Selection Box": "魔法宝珠自选礼盒",
            "Mystical Enchanting Bead Selection Box": "神秘附魔宝珠自选礼盒",
            "Magic Stone Special": "魔法石特别宝珠",
            "Earrings Special": "耳环特别宝珠",
            "Sub Equipment Special": "辅助装备特别宝珠",
            "Honey-Dipped": "蜂蜜浸润宝珠",
        }
        tzh = f" [{_translate_tag(m.group(2))}]" if m.group(2) else ""
        return f"{bmap_zh[m.group(1)]}{tzh}"

    return None


def translate_box_and_clone(val: str, known_en2zh: Dict[str, str]) -> Optional[str]:
    vs = val.strip()
    if not vs:
        return None

    # 1. Clone Avatar equipment explain (fixes ALL 16 remaining equipment children + hundreds more!)
    m = _RE_CLONE_AVATAR_EXP.match(vs)
    if m and m.group(1) in PART_ZH:
        pzh = PART_ZH[m.group(1)]
        return f"该装扮可复制已穿戴{pzh}装扮的外观，同时保留本装扮的属性。若被复制装扮不再位于物品栏中，下次登录时将恢复默认外观。"

    # 2. Victorian A/B/C/D [Class] & Beach Wear Box [Class]
    m = _RE_VICTORIAN.match(vs)
    if m:
        return f"维多利亚礼包 {m.group(1)}款 [{_translate_tag(m.group(2))}]"
    m = _RE_BEACH_WEAR.match(vs)
    if m:
        return f"沙滩泳装礼盒 [{_translate_tag(m.group(1))}]"

    # 3. <Theme> <BoxType> old box child names
    m = _RE_BOX_THEME_TYPE.match(vs)
    if m:
        theme_en = m.group(1).strip()
        theme_zh = EVENT_SERIES_ZH.get(theme_en)
        if theme_zh:
            what_zh = {
                "Aura Avatar": "光环装扮",
                "Aura": "光环",
                "Title": "称号",
                "Creature": "宠物",
                "Weapon Avatar": "武器装扮",
                "Skin Avatar": "皮肤装扮",
                "Clone Avatar": "克隆装扮",
                "Avatar": "装扮",
                "Bonus": "额外奖励",
                "Gift": "礼物",
                "Treasure": "宝箱",
                "Bead": "宝珠",
                "Emoticon": "表情",
                "Cutscene": "觉醒插图",
                "Damage Font": "伤害字体",
            }[m.group(2)]
            qual_zh = {
                "Selection": "自选",
                "Random": "随机",
                "Full Set": "套装",
                "Awakening Essence": "觉醒精粹",
            }.get(m.group(3) or "", "")
            cont_zh = "礼袋" if m.group(4) in ("Sack", "Pouch") else ("宝箱" if m.group(4) == "Chest" and what_zh != "宝箱" else "礼盒")
            if what_zh == "宝箱":
                cont_zh = ""
            tag_zh = f" [{_translate_tag(m.group(5))}]" if m.group(5) else ""
            return f"{theme_zh}{what_zh}{qual_zh}{cont_zh}{tag_zh}"

    # 4. Old box child explains
    m = _RE_CHILD_RAND_TITLE.match(vs)
    if m:
        tzh = EVENT_SERIES_ZH.get(m.group(1).strip(), m.group(1).strip())
        return f"从{tzh}称号中随机获得 1 个（有较低概率获得至尊称号）。"
    m = _RE_CHILD_CHOICE_GENERIC.match(vs)
    if m:
        tzh = EVENT_SERIES_ZH.get(m.group(2).strip(), m.group(2).strip())
        kzh = "称号" if "title" in m.group(3).lower() else ("光环" if "aura" in m.group(3).lower() else "宠物")
        return f"开启后，从{tzh}{kzh}中选择或随机获得 1 个。"
    m = _RE_CHILD_CHOOSE_CREATURE.match(vs)
    if m:
        tzh = EVENT_SERIES_ZH.get(m.group(2).strip(), m.group(2).strip())
        return f"可从 {m.group(1)} 种{tzh}宠物中自选 1 个。礼盒可交易，开启获得的宠物无法交易。"
    m = _RE_CHILD_CHOOSE_AURA.match(vs)
    if m:
        tzh = EVENT_SERIES_ZH.get(m.group(2).strip(), m.group(2).strip())
        return f"可从 {m.group(1)} 种{tzh}光环中自选 1 个。获得的光环无法交易。"
    m = _RE_CHILD_AURA_OF.match(vs)
    if m:
        qty = f" {m.group(1)} 种" if m.group(1) else ""
        tzh = EVENT_SERIES_ZH.get(m.group(2).strip(), m.group(2).strip())
        return f"开启后，从{qty}{tzh}光环装扮中获得 1 个（永久且无法交易）。"
    m = _RE_CHILD_RAND_CREATURE.match(vs)
    if m:
        tzh = EVENT_SERIES_ZH.get(m.group(1).strip(), m.group(1).strip())
        return f"从{tzh}宠物中随机获得 1 个。"
    m = _RE_CHILD_WEAPON_AV.match(vs)
    if m:
        tzh = EVENT_SERIES_ZH.get(m.group(1).strip(), m.group(1).strip())
        return f"内含本职业 1 件{tzh}武器装扮（无法交易）。"
    m = _RE_CHILD_CREATURE_CHOICE.match(vs)
    if m:
        tzh = EVENT_SERIES_ZH.get(m.group(1).strip(), m.group(1).strip())
        return f"开启后，自选获得 1 个{tzh}宠物（无法交易）。"
    if _RE_CHILD_CONTAINS_FOLLOWING.match(vs):
        return "内含以下奖励道具（详见礼盒内容列表）。"

    return None
