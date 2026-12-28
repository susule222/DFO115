#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Simplified Chinese catalog & deterministic templates for:
- NPC Seria's Security Seal Shop (590015723..590015752, 590016818..590016820, 50006459, 50080959)
- Security Service UI & shop name (itemshop.uv.str, ui.uv.str)
- The Awakened Ones Avatar Selection Box (Look) & Title Bead & etc.uv.str class titles
- Kaleido Box / Master Kaleido Box family (exact counts preserved)
- Gold / Silver / Bronze Danjin Coin (2025-2026 active currency)
- Primeval Accessory Conversion Scroll explains (36 distinct Primeval accessories)
- Safe generic `Contains <N> <KnownItem>.` template
"""
from __future__ import annotations

import re
from typing import Dict, Optional

MONTH_MAP = {
    "JAN": "1", "FEB": "2", "MAR": "3", "APR": "4", "MAY": "5", "JUN": "6",
    "JUL": "7", "AUG": "8", "SEP": "9", "OCT": "10", "NOV": "11", "DEC": "12",
}

CLASS_MAP: Dict[str, str] = {
    "Slayer (M)/Dark Knight": "鬼剑士(男)/黑暗武士",
    "Male Slayer/Dark Knight": "鬼剑士(男)/黑暗武士",
    "Male Slayer": "鬼剑士(男)",
    "Slayer (M)": "鬼剑士(男)",
    "Female Slayer": "鬼剑士(女)",
    "Slayer (F)": "鬼剑士(女)",
    "Male Fighter": "格斗家(男)",
    "Fighter (M)": "格斗家(男)",
    "Female Fighter": "格斗家(女)",
    "Fighter (F)": "格斗家(女)",
    "Male Gunner": "神枪手(男)",
    "Gunner (M)": "神枪手(男)",
    "Female Gunner": "神枪手(女)",
    "Gunner (F)": "神枪手(女)",
    "Male Mage": "魔法师(男)",
    "Mage (M)": "魔法师(男)",
    "Female Mage/Creator": "魔法师(女)/缔造者",
    "Mage (F)/Creator": "魔法师(女)/缔造者",
    "Female Mage": "魔法师(女)",
    "Mage (F)": "魔法师(女)",
    "Male Priest": "圣职者(男)",
    "Priest (M)": "圣职者(男)",
    "Female Priest": "圣职者(女)",
    "Priest (F)": "圣职者(女)",
    "Priest": "圣职者",
    "Thief": "暗夜使者",
    "Dark Knight": "黑暗武士",
    "Creator": "缔造者",
    "Knight": "守护者",
    "Demonic Lancer": "魔枪士",
    "Agent": "枪剑士",
    "Archer": "弓箭手",
    "Imperial Guard": "帝国卫士",
}

RARITY_MAP: Dict[str, str] = {
    "Common": "普通",
    "Uncommon": "高级",
    "Rare": "稀有",
    "Unique": "神器",
    "Chronicle": "勇者",
    "Legendary": "传说",
    "Epic": "史诗",
    "Mythic": "神话",
    "Primeval": "太初",
}

PRIMEVAL_ACC_MAP: Dict[str, str] = {
    "Cleansing Chaos Necklace": "混沌净化项链",
    "Cleansing Chaos Bracelet": "混沌净化手镯",
    "Cleansing Chaos Ring": "混沌净化戒指",
    "Dark Shadow Necklace - Blood": "暗影项链 - 鲜血",
    "Dark Shadow Bracelet - Fire": "暗影手镯 - 烈焰",
    "Dark Shadow Ring - Poison": "暗影戒指 - 剧毒",
    "Dragon's Fear Instilling Roar": "应龙的威慑咆哮",
    "Dragon's Bloody Fangs": "应龙的血牙",
    "Dragon's Disaster Warding Scales": "应龙的镇灾龙鳞",
    "Master Fox Soul Necklace": "九尾狐灵魂项链",
    "Master Fox Wisdom Bracelet": "九尾狐智慧手镯",
    "Master Fox Charm Ring": "九尾狐魅影戒指",
    "Nature - Cataclysm Necklace": "自然 - 灾变项链",
    "Nature - Cataclysm Bracelet": "自然 - 灾变手镯",
    "Nature - Cataclysm Ring": "自然 - 灾变戒指",
    "Overcharge - Limit Unlocking Necklace": "过载 - 界限解除项链",
    "Overcharge - Limit Unlocking Bracelet": "过载 - 界限解除手镯",
    "Overcharge - Limit Unlocking Ring": "过载 - 界限解除戒指",
    "Overflowing Magic Domain Necklace": "魔力领域 - 入神项链",
    "Overflowing Magic Domain Bracelet": "魔力领域 - 入神手镯",
    "Overflowing Magic Domain Ring": "魔力领域 - 入神戒指",
    "Pack Alpha Necklace": "群狼领袖项链",
    "Pack Alpha Bracers": "群狼领袖护腕",
    "Pack Alpha Ring": "群狼领袖戒指",
    "Radiant Gold Hideout's Blessing - Necklace": "玲珑的黄金乡祝福 - 项链",
    "Radiant Gold Hideout's Glory - Bracelet": "玲珑的黄金乡荣耀 - 手镯",
    "Radiant Gold Hideout's Dream - Ring": "玲珑的黄金乡之梦 - 戒指",
    "Royal Fairy Necklace": "精灵女王项链",
    "Royal Fairy Bracelet": "精灵女王手镯",
    "Royal Fairy Ring": "精灵女王戒指",
    "True Luck Necklace": "幸运真谛项链",
    "True Luck Bracelet": "幸运真谛手镯",
    "True Luck Ring": "幸运真谛戒指",
    "Valhalla Goddess Valkyrie Heavenly Necklace": "瓦尔哈拉女武神天界项链",
    "Valhalla Goddess Valkyrie Guard Bracelet": "瓦尔哈拉女武神守护手镯",
    "Valhalla Goddess Valkyrie Blessing Ring": "瓦尔哈拉女武神祝福戒指",
}

AWAKENED_ADV_MAP: Dict[str, str] = {
    "Grand Master": "剑圣", "Soul Reaper": "弑魂", "Hell Bringer": "狱血魔神", "Silent Eye": "大暗黑天", "Yaksha": "夜叉",
    "Noblesse": "剑宗", "Dark Empress": "暗帝", "Demonbane": "契魔者", "Dualist": "流浪武士", "Rebellion": "刃影",
    "Radiant Lion": "武极", "Dragon Fist": "极武皇", "Rampager": "霸皇", "Juggernaut": "千手罗汉",
    "Blazing Flower": "百花缭乱", "Champion": "武神", "Hellcat": "毒王", "Dervish": "风暴女皇",
    "Desperado": "枪神", "Wrecking Ball": "狂暴者", "Machinist": "机械战神", "General": "大将军", "Infiltrator": "合金战士",
    "Bloodia": "绯红玫瑰", "Demolitionist": "重炮掌控者", "Metalheart": "机械之心", "Valkyrie": "战场女武神", "Skipper": "领航者",
    "Warlock": "湮灭之瞳", "Hell Freezer": "刹那永恒", "Bloodseeker": "血狱君主", "Tempest": "御风者", "Divergent": "混沌行者",
    "Archmage": "元素圣灵", "Lunar Princess": "月之女皇", "Bellatrix": "贝拉特里克斯", "Trickster": "古灵精怪", "Black Maiden": "黑魔法师",
    "Paladin": "天启者", "Templar": "神思者", "Hyperion": "正义仲裁者", "Doom Guardian": "永生者",
    "Evangelist": "炽天使", "Hellkite": "异端审判者", "Oracle": "神龙天女", "Sin Sayer": "断罪者", "Persona": "蓝拳圣使(女)",
    "Silver Moon": "银月", "Defiler": "灵魂收割者", "Izunabi": "不知火", "Nightmare": "幽冥",
    "Peacemaker": "大地女神", "Demon Queen": "曜", "Archangel": "龙神", "Braveheart": "破晓骑士",
    "Revenant": "决战者", "Highlander": "征战者", "Leviathan": "狩猎者", "Abbadon": "暗枪士",
    "Big Boss": "铁血统帅", "Enforcer": "幽影夜神", "Wildcard": "巅峰狂徒", "Core Master": "未来开拓者",
    "Idol": "缪斯", "Dreamer": "旅人", "Hawk's Eye": "猎人", "Wildling": "妖护使", "Cyclops": "奇美拉",
    "Outcast": "帝国卫士",
}

SECURITY_EXACT_KV: Dict[tuple, str] = {
    ("string/itemshop.uv.str", "message_name_500000222"): "安全印章商店",
    ("string/ui.uv.str", "hc_SecurityWarningWindow_38"): "每天登录即可根据安全等级领取安全印章。",
    ("string/ui.uv.str", "hc_SecurityWarningWindow_41"): "可在NPC赛丽亚的[安全印章商店]兑换各种奖励。",
    ("string/ui.uv.str", "hc_SecurityWarningWindow_43"): (
        "安全服务福利\\n"
        "- 每天 UTC 6:00 后可领取 1 次安全印章。\\n"
        "- 可领取的安全印章数量取决于你的最高安全等级。\\n"
        " * 高安全等级（手机OTP用户）：15个\\n"
        " * 中安全等级（密保卡/PC-OTP用户）：9个\\n"
        "- 若账号被盗，将优先处理找回。\\n"
        " * 手机OTP用户可不限次数申请找回。\\n"
        " * 密保卡/PC-OTP用户每年可申请 2 次。\\n"
        "（正在使用哥布林密码锁？别忘了搭配更高等级的安全服务！）"
    ),
    ("string/ui.uv.str", "event_4218_cal_txt_01"): "每天50个安全印章。",
    ("string/ui.uv.str", "event_4218_cal_txt_02"): "收集每日安全印章",
    ("string/ui.uv.str", "event_4218_cal_txt_04"): "NPC赛丽亚的安全印章商店",
    # Force-fix mis-translated Security Seal Shop items (even if previously hit by buggy Hangul/L2 bridge)
    ("string/stackable.uv.str", "name_590015740"): "装备品级调整箱礼盒 (1~10个)",
    ("string/stackable.uv.str", "explain_590015740"): "开启后，可按一定概率获得 1~10 个装备品级调整箱。\\n获得的装备品级调整箱为永久且账号绑定。",
    ("string/stackable.uv.str", "explain_590015741"): "开启后，可获得 300 个迷雾工商协会银币。",
    ("string/stackable.uv.str", "explain_590015742"): "开启后，可获得 200 个[深渊入场 : 终末之启示礼盒 (1个)]。",
    ("string/stackable.uv.str", "name_590015743"): "德利拉的装备修理券 (全部位)",
    ("string/stackable.uv.str", "explain_590015743"): "[德利拉的服务] 免费完全修理身上全部装备。需至少有 1 件耐久度已消耗的装备方可使用。",
    ("string/stackable.uv.str", "name_590015748"): "安全守护者礼盒",
    ("string/stackable.uv.str", "explain_590015748"): (
        "开启后，可按一定概率获得以下道具中的 1 种：\\n\\n"
        "- 迷雾工商协会银币礼盒 (150个) x1\\n"
        "- 深渊入场 : 终末之启示礼盒 (100个) x1\\n"
        "- 德利拉的装备修理券 (全部位) x1\\n"
        "- 闪亮的雷米援助 x5\\n"
        "- 斗神之吼秘药 x3\\n"
        "- 神圣祝福药水 x1\\n"
        "- 属性强化药剂 x1"
    ),
}

# Populate all 69 etc.uv.str Awakened Ones keys cleanly
_ETC_AWAKENED_MAP = {
    "sm_m_dmarket_2018_1st_a": "Grand Master", "sm_m_dmarket_2018_1st_b": "Soul Reaper",
    "sm_m_dmarket_2018_1st_c": "Hell Bringer", "sm_m_dmarket_2018_1st_d": "Silent Eye", "sm_m_dmarket_2018_1st_e": "Yaksha",
    "sm_f_dmarket_2018_1st_a": "Noblesse", "sm_f_dmarket_2018_1st_b": "Dark Empress",
    "sm_f_dmarket_2018_1st_c": "Demonbane", "sm_f_dmarket_2018_1st_d": "Dualist", "sm_f_dmarket_2018_1st_e": "Rebellion",
    "ft_m_dmarket_2018_1st_a": "Radiant Lion", "ft_m_dmarket_2018_1st_b": "Dragon Fist",
    "ft_m_dmarket_2018_1st_c": "Rampager", "ft_m_dmarket_2018_1st_d": "Juggernaut",
    "ft_f_dmarket_2018_1st_a": "Blazing Flower", "ft_f_dmarket_2018_1st_b": "Champion",
    "ft_f_dmarket_2018_1st_c": "Hellcat", "ft_f_dmarket_2018_1st_d": "Dervish",
    "gn_m_dmarket_2018_1st_a": "Desperado", "gn_m_dmarket_2018_1st_b": "Wrecking Ball",
    "gn_m_dmarket_2018_1st_c": "Machinist", "gn_m_dmarket_2018_1st_d": "General", "gn_m_dmarket_2018_1st_e": "Infiltrator",
    "gn_f_dmarket_2018_1st_a": "Bloodia", "gn_f_dmarket_2018_1st_b": "Demolitionist",
    "gn_f_dmarket_2018_1st_c": "Metalheart", "gn_f_dmarket_2018_1st_d": "Valkyrie", "gn_f_dmarket_2018_1st_e": "Skipper",
    "mg_m_dmarket_2018_1st_a": "Warlock", "mg_m_dmarket_2018_1st_b": "Hell Freezer",
    "mg_m_dmarket_2018_1st_c": "Bloodseeker", "mg_m_dmarket_2018_1st_d": "Tempest", "mg_m_dmarket_2018_1st_e": "Divergent",
    "mg_f_dmarket_2018_1st_a": "Archmage", "mg_f_dmarket_2018_1st_b": "Lunar Princess",
    "mg_f_dmarket_2018_1st_c": "Bellatrix", "mg_f_dmarket_2018_1st_d": "Trickster", "mg_f_dmarket_2018_1st_e": "Black Maiden",
    "pr_m_dmarket_2018_1st_a": "Paladin", "pr_m_dmarket_2018_1st_b": "Templar",
    "pr_m_dmarket_2018_1st_c": "Hyperion", "pr_m_dmarket_2018_1st_d": "Doom Guardian",
    "pr_f_dmarket_2018_1st_a": "Evangelist", "pr_f_dmarket_2018_1st_b": "Hellkite",
    "pr_f_dmarket_2018_1st_c": "Oracle", "pr_f_dmarket_2018_1st_d": "Sin Sayer", "pr_f_dmarket_2018_1st_e": "Persona",
    "th_m_dmarket_2018_1st_a": "Silver Moon", "th_m_dmarket_2018_1st_b": "Defiler",
    "th_m_dmarket_2018_1st_c": "Izunabi", "th_m_dmarket_2018_1st_d": "Nightmare",
    "kn_m_dmarket_2018_1st_a": "Peacemaker", "kn_m_dmarket_2018_1st_b": "Demon Queen",
    "kn_m_dmarket_2018_1st_c": "Archangel", "kn_m_dmarket_2018_1st_d": "Braveheart",
    "dl_m_dmarket_2018_1st_a": "Revenant", "dl_m_dmarket_2018_1st_b": "Highlander",
    "dl_m_dmarket_2018_1st_c": "Leviathan", "dl_m_dmarket_2018_1st_d": "Abbadon",
    "gb_m_dmarket_2018_1st_a": "Big Boss", "gb_m_dmarket_2018_1st_b": "Enforcer",
    "gb_m_dmarket_2018_1st_c": "Wildcard", "gb_m_dmarket_2018_1st_d": "Core Master",
    "ac_f_dmarket_2018_1st_a": "Idol", "ac_f_dmarket_2018_1st_b": "Dreamer",
    "ac_f_dmarket_2018_1st_c": "Hawk's Eye", "ac_f_dmarket_2018_1st_d": "Wildling", "ac_f_dmarket_2018_1st_e": "Cyclops",
    "ik_dmarket_2018_1st_a": "Outcast",
}
for _ek, _e_adv in _ETC_AWAKENED_MAP.items():
    SECURITY_EXACT_KV[("string/etc.uv.str", _ek)] = f"觉醒之人 [{AWAKENED_ADV_MAP[_e_adv]}]"

SECURITY_EXACT_VALUES: Dict[str, str] = {
    "<Keep Your Account Secure!>": "<守护你的账号安全！>",
    "Security Keeper's Gift Box": "安全守护者礼盒",
    "Delilah's Repair Coupon (All Parts)": "德利拉的装备修理券 (全部位)",
    "[Delilah's Service] Fully repairs all your equipment free of charge. Requires 1 or more Equipment items with decreased durability.":
        "[德利拉的服务] 免费完全修理身上全部装备。需至少有 1 件耐久度已消耗的装备方可使用。",
    "Kaleido Box (1-10)": "装备品级调整箱礼盒 (1~10个)",
    "Contains 1 - 10 Kaleido Boxes at set rates.\\nThe Kaleido Boxes are permanent and account-bound.":
        "开启后，可按一定概率获得 1~10 个装备品级调整箱。\\n获得的装备品级调整箱为永久且账号绑定。",
    "Contains 300 Merchant Guild Silver Coins.": "开启后，可获得 300 个迷雾工商协会银币。",
    "Contains 200 Doom Oracle Box (1).": "开启后，可获得 200 个[深渊入场 : 终末之启示礼盒 (1个)]。",
    "The Awakened Ones Avatar Selection Box (Look)": "觉醒之人装扮自选礼盒（外观）",
    "The Awakened Ones Package": "觉醒之人礼包",
    "Only can be used on The Awakened Ones titles.": "仅限用于觉醒之人称号。",
    "Contains 1 The Awakened Ones Avatar Box (Look) of the desired class group for the advancement of your choice.\\n\\nThe Awakened Ones Avatar Box (Look) contains a full set of Avatars for the types and advancements of each class of your choice.\\n\\nThe obtained Avatars cannot be traded/sundered/combined, but can be dyed.":
        "开启后，可自选职业获得 1 个所选职业群的觉醒之人装扮礼盒（外观）。\\n\\n觉醒之人装扮礼盒（外观）内含自选职业、转职与款式的整套装扮。\\n\\n获得的装扮无法交易/分解/合成，但可以染色。",
    "Contains 1 of the following at set rates:\\n\\n- Merchant Guild Silver Coin Box (150) x1\\n- Doom Oracle Box (100) x1\\n- Delilah's Repair Coupon (All Parts) x1\\n- Remy's Sparkling Touch x5\\n- Warlord's Cry Potion x3\\n- Sacred Blessing x1\\n- All Elemental Damage Potion x1":
        "开启后，可按一定概率获得以下道具中的 1 种：\\n\\n- 迷雾工商协会银币礼盒 (150个) x1\\n- 深渊入场 : 终末之启示礼盒 (100个) x1\\n- 德利拉的装备修理券 (全部位) x1\\n- 闪亮的雷米援助 x5\\n- 斗神之吼秘药 x3\\n- 神圣祝福药水 x1\\n- 属性强化药剂 x1",
    "Contains one of the following items: Heavenly Potion or x1.5 Growth Potion.":
        "开启后，可随机获得天堂药剂或 1.5 倍成长胶囊中的 1 种。",
    "Contains one of the following items randomly.\\n\\n\\n<Contents>\\n- 3 Touch of the Security System\\n- Life Token Box(1)\\n- x1.5 Growth Potion\\n- Neo Premium Contract(Plus): 1 Day\\n- Master Contract Package (1 Day)\\n- Growth Contract (1 Day)\\n- Cube contract (1 Day)\\n- Conqueror's Contract (1 Day)\\n- Tactician's Contract (1 Day)\\n- Fatigue 30 Recovery Potion":
        "开启后，可随机获得以下道具中的 1 种。\\n\\n\\n<可获得道具>\\n- 3个安全系统的援助\\n- 复活币礼盒 (1个)\\n- 1.5倍成长胶囊\\n- 黑钻契约 Plus（1天）\\n- 王者契约礼包（1天）\\n- 成长之契约（1天）\\n- 晶之契约（1天）\\n- 霸王之契约（1天）\\n- 达人之契约（1天）\\n- 30点疲劳值恢复药剂",
    "Contains 9 parts of The Awakened Ones Avatars (Untradable, permanent) of the class and type of your choice.\\n\\nThe Avatars cannot be traded/sundered/combined/converted, but can be dyed (excluding the Skin Avatar).\\nThe Avatars are Special Edition Avatars with Emblem Sockets (including the Skin Avatar). 8-piece Special Edition Avatar Set options are applied to the Avatars (excluding the Skin Avatar).":
        "开启后，可自选职业与款式获得 9 件套觉醒之人装扮（无法交易、永久）。\\n\\n获得的装扮无法交易/分解/合成/转换，但可以染色（皮肤装扮除外）。\\n装扮为带徽章镶嵌栏的特别版装扮（含皮肤装扮），除皮肤外的 8 件装扮适用特别版装扮套装属性。",
    "Contains 1 of the following Look Avatar sets of your choice.\\nThe obtained Avatars cannot be traded/sundered/combined.\\n\\n<Selectable Avatar Boxes>\\n- Awakened Ones the Second Avatar Selection Box (Look)\\n- The Awakened Ones Avatar Selection Box (Look)\\n- Premium Wedding Avatar Selection Box (Look)\\n- Guardians of Harmony Avatar Selection Box (Look)\\n- Deep Sea Explorers Avatar Selection Box (Look)\\n- Gothic Lolita Avatar Selection Box (Look)\\n- Dimension's Constellation Avatar Selection Box (Look)\\n- Waterbomb Festival Avatar Selection Box (Look)\\n- Wild West Sheriff Avatar Selection Box (Look)\\n- Royal Guard Avatar Selection Box (Look)\\n- Phantom City Avatar Selection Box (Look)\\n- Lifeguard Avatar Selection Box (Look)\\n\\nAvatars for the Imperial Guard class are not included.":
        "开启后，可从以下外观装扮套装礼盒中自选获得 1 个。\\n获得的装扮无法交易/分解/合成。\\n\\n<可选装扮礼盒>\\n- 二次觉醒之人装扮自选礼盒（外观）\\n- 觉醒之人装扮自选礼盒（外观）\\n- 尊贵婚纱装扮自选礼盒（外观）\\n- 和谐守护者装扮自选礼盒（外观）\\n- 深海探险家装扮自选礼盒（外观）\\n- 哥特萝莉装扮自选礼盒（外观）\\n- 次元星辰装扮自选礼盒（外观）\\n- 水弹节装扮自选礼盒（外观）\\n- 狂野西部警长装扮自选礼盒（外观）\\n- 皇家卫队装扮自选礼盒（外观）\\n- 幻影之城装扮自选礼盒（外观）\\n- 海滩救生员装扮自选礼盒（外观）\\n\\n不包含帝国卫士职业的装扮。",
    "Gold Danjin Coin": "黄金丹青硬币",
    "Silver Danjin Coin": "白银丹青硬币",
    "Bronze Danjin Coin": "青铜丹青硬币",
    "Contains 10 Deep Sea Explorers Aura Avatar Change Tickets.\\n\\nItems are given as tradable.":
        "开启后，可获得 10 张深海探险家光环装扮变更券。\\n\\n获得的道具可以交易。",
    "Security Seal Shop": "安全印章商店",
}

_RE_AWAKENED_BOX = re.compile(
    r"^(?:(\d{4})\s+)?The Awakened Ones Avatar Selection Box \(Look\)(?:\s*\[([^\]]+)\]|\s*-\s*(.+))?$"
)
_RE_AWAKENED_BEAD = re.compile(
    r"^Enchants The Awakened Ones titles with a random \[([^\]]+)\] skill(?:\s*level)?\(below lv\.(\d+)\)(?:\s*level)?\s*\+(\d+)\s*or\s*(\d+)\.$",
    re.I,
)
_RE_MASTER_KALEIDO = re.compile(r"^Master Kaleido Box \[([A-Za-z]+)\](?:\s+(\d+)\s*Count\s*Box)?$")
_RE_MASTER_KALEIDO_EXP = re.compile(r"^Contains (\d+) Master Kaleido Box \[([A-Za-z]+)\]\.$")
_RE_KALEIDO_RANGE_BOX = re.compile(r"^(Released\s+)?Kaleido Box \((\d+)\s*-\s*(\d+)(?:\s*Count)?\)(?:\s*Box)?$")
_RE_DANJIN_COIN_EXP = re.compile(
    r"^A (gold|silver|bronze) Danjin Coin\.\\n\\nThe item, if unused, will be deleted at (\d{2}:\d{2}), ([A-Z]{3}) (\d+), (\d{4}) UTC\.\\n\\n1 (Gold|Silver|Bronze) Danjin Coin can be sold for ([\d.]+) million Gold at the shop\.$"
)
_RE_PRIMEVAL_SCROLL = re.compile(
    r"^Use to convert a (.+?) to a Primeval Accessory Selection Box\.\\n\\n"
    r"The Primeval Accessory Selection Box obtained from conversion is account-bound\.\\n\\n"
    r"\[Please Note\]\\n"
    r"- The conversion scroll can only be used on Primeval Accessories obtained from the Primeval Accessory Selection Box or equipment extracted from the Armory\.\\n"
    r"- The conversion scroll can only be used on equipment without any fusion and enchantments\.$"
)
_RE_CONTAINS_N_ITEM = re.compile(r"^Contains (\d+) ([A-Za-z0-9'’\-\[\]\(\): ]+?)\.$")


def translate_security_and_families(s: str, known_en2zh: Dict[str, str]) -> Optional[str]:
    if not s:
        return None

    # 1. Awakened Ones Avatar Selection Box (Look) family
    m = _RE_AWAKENED_BOX.match(s)
    if m:
        year, cls_b, cls_d = m.group(1), m.group(2), m.group(3)
        cls_raw = (cls_b or cls_d or "").strip()
        prefix = f"{year} " if year else ""
        if not cls_raw:
            return f"{prefix}觉醒之人装扮自选礼盒（外观）"
        cls_zh = CLASS_MAP.get(cls_raw)
        if cls_zh:
            return f"{prefix}觉醒之人装扮自选礼盒（外观）[{cls_zh}]"

    # 2. Awakened Ones Title Bead explains
    m = _RE_AWAKENED_BEAD.match(s)
    if m:
        cls_raw, lv, lo, hi = m.group(1), m.group(2), m.group(3), m.group(4)
        cls_zh = CLASS_MAP.get(cls_raw)
        if cls_zh:
            return f"为觉醒之人称号随机赋予 [{cls_zh}] Lv.{lv} 以下技能等级 +{lo}~{hi}。"

    # 3. Master Kaleido Box family
    m = _RE_MASTER_KALEIDO.match(s)
    if m:
        rar = RARITY_MAP.get(m.group(1))
        cnt = m.group(2)
        if rar:
            if cnt:
                return f"大师级装备品级调整箱 [{rar}] {cnt}个礼盒"
            return f"大师级装备品级调整箱 [{rar}]"

    m = _RE_MASTER_KALEIDO_EXP.match(s)
    if m:
        cnt, rar = m.group(1), RARITY_MAP.get(m.group(2))
        if rar:
            return f"开启后，可获得 {cnt} 个大师级装备品级调整箱 [{rar}]。"

    m = _RE_KALEIDO_RANGE_BOX.match(s)
    if m:
        rel = "解放的" if m.group(1) else ""
        return f"{rel}装备品级调整箱礼盒 ({m.group(2)}~{m.group(3)}个)"

    # 4. Gold / Silver / Bronze Danjin Coin (2025-2026)
    m = _RE_DANJIN_COIN_EXP.match(s)
    if m:
        metal = {"gold": "黄金", "silver": "白银", "bronze": "青铜"}[m.group(1)]
        hhmm, mon_en, day, year, _, gold_m = m.group(2), m.group(3), m.group(4), m.group(5), m.group(6), m.group(7)
        mon = MONTH_MAP.get(mon_en)
        if mon:
            wan = int(round(float(gold_m) * 100))
            return (
                f"{metal}丹青硬币。\\n\\n"
                f"未使用时，将于 {year}年{mon}月{day}日 {hhmm} UTC 删除。\\n\\n"
                f"1 个{metal}丹青硬币可在商店出售换取 {wan}万金币。"
            )

    # 5. Primeval Accessory Conversion Scroll explains
    m = _RE_PRIMEVAL_SCROLL.match(s)
    if m:
        item_zh = PRIMEVAL_ACC_MAP.get(m.group(1).strip())
        if item_zh:
            return (
                f"可将「{item_zh}」变换为太初首饰自选礼盒。\\n\\n"
                "变换获得的太初首饰自选礼盒为账号绑定。\\n\\n"
                "[注意事项]\\n"
                "- 变换书仅可用于通过太初首饰自选礼盒获得或从装备库提取的太初首饰。\\n"
                "- 变换书仅可用于未融合且未附魔的装备。"
            )

    # 6. Safe exact `Contains <N> <KnownItem>.` template
    m = _RE_CONTAINS_N_ITEM.match(s)
    if m:
        cnt, item_en = m.group(1), m.group(2).strip()
        # Try exact match or simple singularization
        item_zh = known_en2zh.get(item_en)
        if not item_zh and item_en.endswith("s"):
            item_zh = known_en2zh.get(item_en[:-1])
        if not item_zh and item_en.endswith("es"):
            item_zh = known_en2zh.get(item_en[:-2])
        if item_zh:
            return f"开启后，可获得 {cnt} 个{item_zh}。"

    return None
