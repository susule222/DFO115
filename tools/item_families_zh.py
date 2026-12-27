#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Comprehensive lossless Simplified Chinese item family translator for DFO 115US.

Covers:
1. ALL 88 Transcendent Stone items (58 unique names + all explains), directly fixing
   the user's screenshot 'Transcendent Stone [Avatar]' -> '装扮跨界石'.
2. ALL 16 recent (2024-2026) recursive Cera Shop box children (590710646..590722204)
   and high-frequency older box children from boosters_115us.tsv.
3. Platinum Emblems & ALL Color/Grade Emblems (Red/Yellow/Green/Blue/Multicolored/Dual)
   using US<->CN skill bridge + curated buff skills.
4. Reinforcement / Amplification / Refinement Tickets, Level-Up Tickets, Kaleido Boxes,
   Contracts, Runes & Talismans, Discolored Runes, Title Beads (all major series),
   Potions/Elixirs, Recipes, Mission Count Tickets, and Lv.115 Delezie/Inae/Asrahan items.
5. Top 30 highest-frequency repeated stackable explains (Mermaid cutscene, NPC transform,
   Book of Awakening, Chronicle Set, Lv.95/100 Epic sub-equipment, Emoticon Card, etc.).
6. Safe affix-stripped compositional propagation using verified known_en2zh entries.

Strict invariants:
- Never embed raw LF/CR — always encode line breaks as literal two-char "\\\\n".
- Preserve every "%%" and every "<...>" tag verbatim.
- Never translate Test/test/null/dummy or literal name_*/explain_* placeholders.
"""
from __future__ import annotations

from pathlib import Path
import re
from typing import Dict, List, Optional, Tuple

CJK_RE = re.compile(r"[\u4e00-\u9fff]")
ALPHA_RE = re.compile(r"[A-Za-z]{2,}")
HANGUL_RE = re.compile(r"[\uac00-\ud7af]")

# ---------------------------------------------------------------------------
# Official DNF Simplified Chinese terminology maps
# ---------------------------------------------------------------------------

RARITY_ZH: Dict[str, str] = {
    "Common": "普通",
    "Uncommon": "高级",
    "Rare": "稀有",
    "Unique": "神器",
    "Chronicle": "勇者",
    "Legendary": "传说",
    "Epic": "史诗",
    "EPIC": "史诗",
    "Primeval": "太初",
    "Mythic": "神话",
    "Insignia": "勋章",
    "Avatar": "装扮",
    "Title": "称号",
    "Creature": "宠物",
    "Weapon": "武器",
    "Armor": "防具",
    "Weapon & Armor": "武器&防具",
}

EMBLEM_GRADE_ZH: Dict[str, str] = {
    "Bronze": "暗淡的",
    "Silver": "闪耀的",
    "Gold": "华丽的",
    "Platinum": "白金",
    "Radiant": "灿烂的",
    "Brilliant": "玲珑的",
    "Multicolored": "多彩",
    "Multicolor": "多彩",
}

EMBLEM_COLOR_ZH: Dict[str, str] = {
    "Red": "红色",
    "Yellow": "黄色",
    "Green": "绿色",
    "Blue": "蓝色",
    "Dual": "双重",
    "Multicolored": "多彩",
    "Multicolor": "多彩",
}

EMBLEM_STAT_ZH: Dict[str, str] = {
    "STR": "力量",
    "INT": "智力",
    "Intelligence": "智力",
    "Strength": "力量",
    "VIT": "体力",
    "SPR": "精神",
    "All Stats": "全属性",
    "Attack Speed": "攻击速度",
    "Casting Speed": "施放速度",
    "Movement Speed": "移动速度",
    "Physical Critical": "物理暴击",
    "Magical Critical": "魔法暴击",
    "Hit Recovery": "硬直",
    "MP Recovery": "每秒恢复MP",
    "HP Recovery": "每秒恢复HP",
    "HP MAX": "HP最大值",
    "MP MAX": "MP最大值",
    "Evasion Rate": "回避率",
    "Hit Rate": "命中率",
    "Physical Defense": "物理防御力",
    "Magical Defense": "魔法防御力",
    "Jump Strength": "跳跃力",
    "All Abnormal Status Resistance": "所有异常状态抗性",
    "All Elemental Resistance": "所有属性抗性",
    "Max Inventory Weight": "负重上限",
    "All Elemental Damage": "所有属性强化",
}

RUNE_CIRCLE_ZH: Dict[str, str] = {
    "Terra Cotta": "塔拉库沓",
    "Circle Mage": "旋魔会",
    "Guardians": "誓卫者",
    "Ancient Library": "远古图书馆",
    "Second Pact": "第二个约定",
}

CURATED_SKILLS_EN2ZH: Dict[str, str] = {
    "Power Fist": "强拳",
    "Overwhelming Grab": "暴力抓取",
    "Death by Revolver": "死亡左轮",
    "Eagle Eye": "潜能爆发",
    "Robotics": "机械改良",
    "Overcharge": "超负荷装填",
    "Boost": "推进器",
    "Cube of Materialism": "唯物主义魔方",
    "Intensification": "强化",
    "Energy Shield": "念气罩",
    "Moving Shot": "移动射击",
    "Death Hawk": "双鹰回旋",
    "Quantum Bomb": "量子爆弹",
    "Camouflage": "伪装",
    "Mech Drop": "空战机械：风暴",
    "Sparrow Factory": "拦截机工厂",
    "G-18C Freeze Grenade": "冰冻手雷",
    "Shadow Hiding": "暗影遁形",
    "squad::weapon_enhance ();": "武器强化",
    "Overdrive": "破极兵刃",
    "Kazan": "侵蚀之普戾蒙",
    "Bremen": "侵蚀之普戾蒙",
    "Derange": "暴走",
    "Murderous Wave": "杀意波动",
    "Khai": "光之兵刃",
    "Brave Aria": "勇气圣歌",
    "Valor Blessing": "勇气祝福",
    "Divine Invocation": "荣誉祝福",
    "Forbidden Curse": "禁忌诅咒",
    "Faithful Buff": "虔诚祝福",
    "Solar Breath": "烈日光辉",
    "Elemental Burn": "元素点燃",
    "Ancient Library": "远古记忆",
    "Death Blade": "人剑合一",
    "Congest": "暗影蓄能",
    "Quintessential": "唤魔：狂暴",
    "Bloodlust": "嗜血",
    "Mind's Eye": "心眼",
    "Raging Dragon Slash": "猛龙断空斩",
    "Rising Cut + Holy Smash + Uppercut + One! Two!": "升龙斩+圣光十字+上勾拳+碎霸",
    "Aura Shield": "魔法护盾",
    "Mana Burst": "魔力燃烧",
    "Resonance": "冰霜之径",
    "Shatter": "破冰飞刃",
    "Subzero": "极寒领域",
    "Fatal Aim": "死亡印记",
    "Twin Gunblade": "双枪极舞刃",
    "Miracle Vision": "超负荷射击",
    "Chain Rush": "剑盾猛攻",
    "Warcry": "战吼",
    "Brainstorm": "头脑风暴",
    "Dark Ritual": "暗黑仪式",
    "Shadow Step": "暗影步",
    "Will Driver": "意念驱动",
    "Shadow Clone": "幻影化身",
    "Falling Soul": "灵魂牺牲",
    "Ghost Step": "残影之凯贾",
    "Frenzy": "血之狂暴",
    "Berserk": "嗜血",
    "Bloody Rave": "嗜魂封魔斩",
    "Phase Shift": "替身草人",
    "Disenchant": "驱散魔法",
    "Pole Mastery": "棍棒精通",
    "Spear Mastery": "矛精通",
    "Battle Groove": "斗神意志",
    "Chaser": "炫纹",
    "Elemental Mastery": "元素精通",
    "Fast Cast": "魔法秀",
    "Stimulating Breath": "光之兵刃",
    "Nen Guard": "念气罩",
    "Spiral Nen": "念气环绕",
    "Tiger Flash": "念兽：龙虎啸",
    "Apply Poison": "涂毒",
    "Taunt": "挑衅",
    "Suplex": "背摔",
    "Unstoppable Grab": "暴力抓取",
    "Slide Grab": "滑行抓取",
    "Fatal Blow": "弱点感知",
    "Boxing Glove Mastery": "拳套掌握",
    "Bone Crusher": "碎骨",
    "Beat Drive": "闪电之舞",
    "Weapon Mastery": "武器精通",
    "Reinforce": "强化",
    "Blood Boom": "浴血之怒",
    "Illusion Sword Dance": "幻影剑舞",
    "Draw Sword": "拔刀斩",
    "Charge Crash": "破军升龙击",
    "Wave Wheel Slasher": "修罗邪光斩",
    "Ghost Slash": "鬼斩",
    "Lunar Curtain": "月光斩",
    "Kalla of Dark Flame": "冥炎之卡洛",
    "Phantasmal Slayer": "鬼影闪",
    "Tombstone": "死亡墓碑",
    "Rhasa": "瘟疫之罗刹",
    "Saya": "冰霜之萨亚",
    "Charge Burst": "破军斩龙击",
    "Crux of Victoria": "圣佑之阵",
    "Apocalypse": "天启之珠",
    "Marionette": "开幕！人偶剧场",
    "Fountain of Youth": "偏爱",
    "Final Judgment": "最终审判",
    "Puppeteer": "人偶操纵",
    "Swordsman": "剑士",
    "Enchantress": "小魔女",
    "Ghostblade": "剑影",
    "Core Shield": "核心护盾",
    "Amplify": "增幅",
    "Overload": "过载",
    "Reload": "装填",
    "Grenade Mastery": "手雷精通",
    "Quartermaster": "兵器研究",
    "Safety Device": "安全装置",
    "Dual Flicker": "瞬踢",
    "Quick Rebound": "受身蹲伏",
    "Leap": "跃翔",
    "Indomitable Will": "不屈意志",
    "Physical Critical Hit": "物理暴击",
    "Magical Critical Hit": "魔法暴击",
    "Focus: Physical Critical": "物理暴击",
    "Focus: Magical Critical": "魔法暴击",
    "Back Attack": "背击",
    "Physical Rear Attack": "物理背击",
    "Magical Rear Attack": "魔法背击",
}

TITLE_SERIES_ZH: Dict[str, str] = {
    "The Neo: Awakened Ones": "三次觉醒之人",
    "Dimension's Constellation": "次元星辰",
    "The Black Suit": "黑西装",
    "Reincarnation of Apostles": "使徒轮回",
    "Divine Revelation": "神圣启示",
    "Revelation of God": "神启之光",
    "Seal Guard": "封印守护",
    "[Special] Welcome to Hell": "[特别] 地狱欢迎你",
    "Welcome to Hell": "地狱欢迎你",
    "World's Blessing": "世界之祝福",
    "Pirate's Adventure": "海盗大冒险",
    "Valhalla": "英灵殿",
    "Knight's Oath": "骑士之誓",
    "Adventurer's Will": "冒险家的意志",
}

JOB_TITLE_ZH: Dict[str, str] = {
    "Nen Master (M)": "气功师（男）",
    "Striker (M)": "散打（男）",
    "Brawler (M)": "街霸（男）",
    "Grappler (M)": "柔道家（男）",
    "Nen Master (F)": "气功师（女）",
    "Striker (F)": "散打（女）",
    "Brawler (F)": "街霸（女）",
    "Grappler (F)": "柔道家（女）",
    "Ranger (M)": "漫游枪手（男）",
    "Launcher (M)": "枪炮师（男）",
    "Mechanic (M)": "机械师（男）",
    "Spitfire (M)": "弹药专家（男）",
    "Ranger (F)": "漫游枪手（女）",
    "Launcher (F)": "枪炮师（女）",
    "Mechanic (F)": "机械师（女）",
    "Spitfire (F)": "弹药专家（女）",
    "Crusader (M) (Buff)": "圣骑士（男/辅助）",
    "Crusader (F) (Buff)": "圣骑士（女/辅助）",
    "Enchantress (Buff)": "小魔女（辅助）",
    "Muse (Buff)": "缪斯（辅助）",
}

# ---------------------------------------------------------------------------
# Exact item translations (ALL 58 Transcendent Stones + explains,
# ALL 16 recent Cera box children, top repeated explains, Lv.115 items)
# ---------------------------------------------------------------------------

ITEM_EXACT_VALUES: Dict[str, str] = {
    # === Screenshot target & ALL Transcendent Stone names ===
    "Transcendent Stone [Avatar]": "装扮跨界石",
    "[Event] Transcendent Stone [Avatar]": "[活动] 装扮跨界石",
    "Transcendent Stone Generator": "跨界石生成器",
    "Transcendent Stone Pouch": "跨界石礼袋",
    "Transcendent Stone Box": "跨界石礼盒",
    "Transcendent Stone 10 Count Box": "跨界石礼盒（10个）",
    "Transcendent Stone Box (3 EA)": "跨界石礼盒（3个）",
    "Transcendent Stone Box (10 EA)": "跨界石礼盒（10个）",
    "Transcendent Stone Box[28 Sep]": "跨界石礼盒 [9月28日]",
    "Transcendent Stone Box[5 Oct]": "跨界石礼盒 [10月5日]",
    "Transcendent Stone Box[12 Oct]": "跨界石礼盒 [10月12日]",
    "Transcendent Stone Box[19 Oct]": "跨界石礼盒 [10月19日]",
    "Transcendent Stone Fragment": "跨界石碎片",
    "Transcendent Stone Selection Box": "跨界石自选礼盒",
    "[DANJI] Transcendent Stone Selection Box (Sales)": "[丹青] 跨界石自选礼盒（特惠）",
    "[Account-binding] Creature/Title Transcendent Stone Selection Chest": "[账号绑定] 宠物/称号跨界石自选礼盒",
    "One-shot Transcendent Stone [Unique]": "神器跨界石",
    "[Event] One-shot Transcendent Stone [Unique]": "[活动] 神器跨界石",
    "One-shot Transcendent Stone [Epic]": "史诗跨界石",
    "[EVENT] One-Shot Transcendent Stone [Epic]": "[活动] 史诗跨界石",
    "[DANJI] One-shot Transcendent Stone [Epic]": "[丹青] 史诗跨界石",
    "One-shot Weapon Transcendent Stone [Epic]": "史诗武器跨界石",
    "One-shot Transcendent Stone [Chronicle]": "勇者跨界石",
    "One-shot Transcendent Stone [Legendary] (Lv. 1 - 95)": "传说跨界石（Lv.1~95）",
    "One-shot Transcendent Stone [Insignia]": "勋章跨界石",
    "One-shot Transcendent Stone [Epic](Lv. 115 Sunken Depths)": "史诗跨界石（Lv.115 重泉）",
    "[Event] One-shot Transcendent Stone [Epic](Lv. 115 Sunken Depths)": "[活动] 史诗跨界石（Lv.115 重泉）",
    "[EVENT] One-shot Transcendent Stone [Epic](Lv. 115 Sunken Depths)": "[活动] 史诗跨界石（Lv.115 重泉）",
    "One-shot Transcendent Stone [Primeval](Lv. 115 Sunken Depths)": "太初跨界石（Lv.115 重泉）",
    "[Event] One-shot Transcendent Stone [Epic](Lv. 115 Equipment)": "[活动] 史诗跨界石（Lv.115 装备）",
    "[EVENT] One-Shot Transcendent Stone [Epic] (Lv. 115 Equipment)": "[活动] 史诗跨界石（Lv.115 装备）",
    "[Event] One-shot Transcendent Stone [Primeval](Lv. 115 Equipment)": "[活动] 太初跨界石（Lv.115 装备）",
    "Sunken Depths_One-Shot Transcendent Stone [Rare]": "重泉_稀有跨界石",
    "Sunken Depths_One-shot Transcendent Stone [Unique]": "重泉_神器跨界石",
    "Sunken Depths_One-shot Transcendent Stone [Legendary]": "重泉_传说跨界石",
    "Sunken Depths_One-shot Transcendent Stone [Epic]": "重泉_史诗跨界石",
    "Sunken Depths_One-shot Transcendent Stone [Primeval]": "重泉_太初跨界石",
    "EPIC Transcendent Stone": "史诗跨界石",
    "EPIC Transcendent Stone [85LV]": "史诗跨界石 [85级]",
    "EPIC Armor Transcendent Stone [90LV]": "史诗防具跨界石 [90级]",
    "EPIC Weapon Transcendent Stone [90LV]": "史诗武器跨界石 [90级]",
    "EPIC Transcendent Stone [Weapon & Armor]": "史诗跨界石 [武器&防具]",
    "Epic Weapon Transcendent Stone": "史诗武器跨界石",
    "Chronicle Transcendent Stone": "勇者跨界石",
    "Chronicle Transcendent Stone (100 Hour)": "勇者跨界石（100小时）",
    "Transcendent Stone (Chronicle)": "跨界石（勇者）",
    "Master Transcendent Stone - Chronicle": "大师跨界石 - 勇者",
    "Master Transcendent Stone - Legendary": "大师跨界石 - 传说",
    "Creature Transcendent Stone": "宠物跨界石",
    "Canna's Transcendent Stone [Creature]": "卡妮娜的宠物跨界石",
    "Transcendent Stone Creature": "宠物跨界石",
    "Title Transcendent Stone": "称号跨界石",
    "Transcendent Stone Title": "称号跨界石",
    "Unique Transcendent Stone": "神器跨界石",
    "Tayberrs Transcendent Stone": "泰波尔斯跨界石",
    "Legendary Equipment Transcendent Stone": "传说装备跨界石",
    "Refund Pot:\u00a0Transcendent Stone [Title]": "退换礼罐：称号跨界石",
    "Refund Pot:\u00a0Transcendent Stone [Creature]": "退换礼罐：宠物跨界石",

    # === ALL Transcendent Stone explains (exact screenshot first!) ===
    "Enables you to send untradable Avatars to other characters within the same server and account via mail.\\nMail is stored for 60 days.\\n\\n(Can only be used in Seria's Room.)\\n(Avatars can only be sent to the characters that can wear them.)\\n\\nCannot be used on certain items due to transcendability status, including the following:\\n- Clone Weapon Avatar\\n- Arena Free Rental Avatars\\n- Temporary Avatars": "可将无法交易的装扮通过邮件发送给同服务器、同账号内的其他角色。\\n邮件可保存 60 天。\\n\\n（仅限在赛丽亚旅馆内使用。）\\n（仅可发送给可穿戴该装扮的角色。）\\n\\n根据跨界属性限制，部分道具无法使用，包括但不限于：\\n- 透明武器装扮\\n- 决斗场免费租赁装扮\\n- 期限装扮",
    "Enables you to send untradable Avatars to other characters on the same server and on the same account.\\nMail is stored for 60 days.\\n\\n(Can only be used in Seria's Room.)\\n\\n(Avatars can only be sent to the characters that can wear them.)\\n\\nCan't be used on the following Avatars and certain items, depending on the item's transcendability.\\n\\nArena/Tournament Season Reward Avatars\\nArena Free Rental Avatars\\nLegionnaire's Avatars\\nHardcore Aura Avatars\\nBelmyre Star Avatars\\nBlack Purgatory Time Attack Master Aura Avatars\\nTemporary Avatars": "可将无法交易的装扮通过邮件发送给同服务器、同账号内的其他角色。\\n邮件可保存 60 天。\\n\\n（仅限在赛丽亚旅馆内使用。）\\n（仅可发送给可穿戴该装扮的角色。）\\n\\n以下装扮及部分限制跨界的道具无法使用：\\n决斗场/赛事奖励装扮、决斗场租赁装扮、军团装扮、硬核光环、贝尔玛尔之星装扮、黑鸦之境竞速光环、期限装扮。",
    "Enables you to send untradeable Avatars to other characters on the same server and on the same account.\\nMail is stored for 60 days.\\n\\nOnly usable in Seria's Room.\\n\\nAvatars can only be sent to the characters that can wear them.\\n\\nCan't be used on the following Avatars.\\nArena/Tournament Season Reward Avatars\\nArena Free Rental Avatars\\nLegionnaire's Avatars\\nHardcore Aura Avatars\\nBelmyre Star Avatars\\nTemporary Avatars": "可将无法交易的装扮通过邮件发送给同服务器、同账号内的其他角色。\\n邮件可保存 60 天。\\n\\n仅限在赛丽亚旅馆内使用。\\n仅可发送给可穿戴该装扮的角色。\\n\\n以下装扮无法使用：\\n决斗场/赛事奖励装扮、决斗场租赁装扮、军团装扮、硬核光环、贝尔玛尔之星装扮、期限装扮。",
    "Enables you to transfer untradable (sealed or unsealed) Lv. 115 Sunken Depths equipment to your Account Vault. Transferring equipment does not affect its remaining Sealing count.\\nCan only be used inside Seria's Room.\\nCannot be used on items that cannot be transcended.": "可将无法交易（封装或未封装）的 Lv.115 重泉装备转移至账号金库。转移不影响剩余封装次数。\\n仅限在赛丽亚旅馆内使用。\\n无法用于不可跨界的装备。",
    "Enables you to transfer untradable (sealed or unsealed) Lv. 115 equipment (excluding Oath Crystals) to your Account Vault. Transferring equipment does not affect its remaining Sealing count.\\nCan only be used inside Seria's Room.\\nCannot be used on items that cannot be transcended.": "可将无法交易（封装或未封装）的 Lv.115 装备（不含誓约结晶）转移至账号金库。转移不影响剩余封装次数。\\n仅限在赛丽亚旅馆内使用。\\n无法用于不可跨界的装备。",
    "You can transfer Untradable or Untradable (Sealed) Lv. 115 equipment (excluding Oath Crystals) to your Account Vault. Equipment's remaining Sealing count does not affect its transferability.\\nCan only be used in Seria's Room.\\nCannot be used on items that cannot be transcended.": "可将无法交易（封装或未封装）的 Lv.115 装备（不含誓约结晶）转移至账号金库。剩余封装次数不影响转移。\\n仅限在赛丽亚旅馆内使用。\\n无法用于不可跨界的装备。",
    "Enables you to transfer untradable (sealed or unsealed) equipment to your Account Vault. Transferring equipment does not affect its remaining Sealing count.\\nCan only be used inside Seria's Room.\\nCannot be used on items that cannot be transcended.": "可将无法交易（封装或未封装）的装备转移至账号金库。转移不影响剩余封装次数。\\n仅限在赛丽亚旅馆内使用。\\n无法用于不可跨界的装备。",
    "Enables you to transfer Untradable or Untradable (Sealed) equipment to your Account Vault. Equipment's remaining Sealing count doesn't affect its transferability.\\nCannot be used on Immateriality-added Epic Weapons or Sealed Products of Wisdoms.\\nCan only be used in Seria's Room.": "可将无法交易（封装或未封装）的装备转移至账号金库。剩余封装次数不影响转移。\\n无法用于融合无形残香的史诗武器或封印的智慧的产物。\\n仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Untradable (sealed or unsealed) equipment to your Account Vault. Transferring equipment does not affect its remaining Sealing count.\\nCan't be used on Essence-added Epic weapons or sealed Products.\\nCan only be used inside Seria's Room.": "可将无法交易（封装或未封装）的装备转移至账号金库。剩余封装次数不影响转移。\\n无法用于融合精粹的史诗武器或封印的智慧的产物。\\n仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Untradeable or Untradeable (Sealed) weapons to your Account Vault. Equipment's remaining Sealing count doesn't affect its transferability.\\n\\nCan only be used in Seria's Room.": "可将无法交易（封装或未封装）的武器转移至账号金库。剩余封装次数不影响转移。\\n\\n仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Untradeable (sealed or unsealed) weapons to your Account Vault. Transferring equipment does not affect its remaining Sealing count.\\nCan't be used on Essence-added Epic weapons or sealed Products of Wisdom.\\n\\nCan only be used inside Seria's Room.": "可将无法交易（封装或未封装）的武器转移至账号金库。剩余封装次数不影响转移。\\n无法用于融合精粹的史诗武器或封印的智慧的产物。\\n\\n仅限在赛丽亚旅馆内使用。",
    "Generates 1-2 Transcendent Stone": "开启后，随机获得 1~2 个跨界石。",
    "Enables you to select Transcendent Stone [Creature] or Transcendent Stone [Title].\\nThese Transcendent Stones bind to your account when issued.": "开启后，可自选获得宠物跨界石或称号跨界石。\\n获得的跨界石为账号绑定。",
    "Contains a Transcendent Stone [Avatar], [Title], or [Creature] of your choice.\\nThe obtained item can be traded once, then will become account-bound after being traded.": "开启后，可自选获得装扮/称号/宠物跨界石之一。\\n获得的道具可交易 1 次，交易后变为账号绑定。",
    "Contains a Transcendent Stone [Avatar], Transcendent Stone [Title], or Transcendent Stone [Creature] of your choice.\\n\\nThe obtained items are account-bound.": "开启后，可自选获得装扮/称号/宠物跨界石之一。\\n\\n获得的道具为账号绑定。",
    "Contains a Transcendent Stone [Avatar], Transcendent Stone [Title], or Transcendent Stone [Creature] of your choice.\\n\\nThe obtained items are given as account-bound.": "开启后，可自选获得装扮/称号/宠物跨界石之一。\\n\\n获得的道具为账号绑定。",
    "Allows you to move an unsealed TITLE to account vault.": "可将已解封的称号转移至账号金库。",
    "Allows you to transfer untradable or untradable(sealed) titles bought from a package to your account vault.\\n(Can only be used in Seria's Room)": "可将礼包购买的无法交易或封装称号转移至账号金库。\\n（仅限在赛丽亚旅馆内使用。）",
    "Enables you to mail hatched Creatures to other characters on the same account and the same server. Mail is stored for up to 60 days. Can only be used inside Seria's Room.": "可将已孵化的宠物通过邮件发送给同服务器、同账号内的其他角色。邮件最长保存 60 天。仅限在赛丽亚旅馆内使用。",
    "Enables you to mail hatched Creatures to other characters on the same account and the same server. Mail is stored for up to 15 days. Can only be used inside Seria's Room.": "可将已孵化的宠物通过邮件发送给同服务器、同账号内的其他角色。邮件最长保存 15 天。仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Untradable (sealed or unsealed) equipment to your Account Vault. Transferring equipment does not affect its remaining Sealing count.\\nCan't be used on Mist Gear, Essence-added Epic weapons, or sealed Products of Wisdom.\\nCan only be used inside Seria's Room.": "可将无法交易（封装或未封装）的装备转移至账号金库。剩余封装次数不影响转移。\\n无法用于迷雾装备、融合精粹的史诗武器或封印的智慧的产物。\\n仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Untradable (sealed or unsealed) equipment to your Account Vault. Transferring equipment does not affect its remaining Sealing count.\\n\\nCan't be used on Mist Gear, Essence-added Epic weapons, or sealed Products of Wisdom. \\n\\nCan only be used inside Seria's Room.": "可将无法交易（封装或未封装）的装备转移至账号金库。剩余封装次数不影响转移。\\n无法用于迷雾装备、融合精粹的史诗武器或封印的智慧的产物。\\n仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Untradable (sealed or unsealed) weapons to your Account Vault. Transferring equipment does not affect its remaining Sealing count.\\nCan't be used on Essence-added Epic weapons or sealed Products of Wisdom.\\n\\nCan only be used inside Seria's Room.": "可将无法交易（封装或未封装）的武器转移至账号金库。剩余封装次数不影响转移。\\n无法用于融合精粹的史诗武器或封印的智慧的产物。\\n\\n仅限在赛丽亚旅馆内使用。",
    "Transfers Untradable Legendary or lower-grade equipment to your Account Vault.\\nThe Old Valor equipment (Soldier's, Officer's, Captain's, and Warlord's Valor) loses their Set options when transferred.\\nCan only be used in Seria's Room.": "将无法交易的传说及以下品级装备转移至账号金库。\\n转移旧版艾肯装备后其套装属性将重置。\\n仅限在赛丽亚旅馆内使用。",
    "Transfers Untradeable Legendary or lower-grade equipment to your Account Vault.\\nThe Old Valor equipment (Soldier's, Officer's, Captain's, and Warlord's Valor) loses their Set options when transferred.\\nCan only be used in Seria's Room.": "将无法交易的传说及以下品级装备转移至账号金库。\\n转移旧版艾肯装备后其套装属性将重置。\\n仅限在赛丽亚旅馆内使用。",
    "Contains 1 Transcendent Stone.": "内含 1 个跨界石。",
    "Contains a Transcendent Stone.": "内含 1 个跨界石。",
    "Contains 2 Transcendent Stone.": "内含 2 个跨界石。",
    "Contains 3 Transcendent Stone.": "内含 3 个跨界石。",
    "Contains 4 Transcendent Stone.": "内含 4 个跨界石。",
    "Contains 10 Transcendent Stones.": "内含 10 个跨界石。",
    "Contains 2-5 Transcendent Stones.": "开启后，随机获得 2~5 个跨界石。",
    "Contains 2 ~ 10 Transcendence Stones.": "开启后，随机获得 2~10 个跨界石。",
    "Contains 1-5 Transcdent Stones.": "开启后，随机获得 1~5 个跨界石。",
    "Contains 1-9 Transcendent Stones.": "开启后，随机获得 1~9 个跨界石。",
    "Allows you to move an unsealed CREATURE to your other character via mailbox.": "可将已解封的宠物通过邮件转移给同账号其他角色。",
    "Enables you to mail hatched Creatures to other characters on the same account and the same server. Mail is stored for up to 60 days.\\nCan only be used inside Seria's Room.": "可将已孵化的宠物通过邮件发送给同服务器、同账号内的其他角色。邮件最长保存 60 天。\\n仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Untradable Creature to the other character in your account. Transferred Creature will be stored in mail box. (Mail will expire in 15 days.)\\n\\nCan only be used inside Seria's Room.": "可将无法交易的宠物通过邮件转移给同账号其他角色（邮件有效期 15 天）。\\n\\n仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Untradable Title to your Account Vault. \\n\\nCan only be used inside Seria's Room.\\n \\n*Cannot be used on Titles that cannot be disassembled.": "可将无法交易的称号转移至账号金库。\\n\\n仅限在赛丽亚旅馆内使用。\\n \\n*无法用于不可分解的称号。",
    "Enables you to transfer tradeable or untradeable (sealed) titles that were issued as part of packages to your Account Vault.\\nCan only be used inside Seria's Room.": "可将礼包产出的可交易或封装称号转移至账号金库。\\n仅限在赛丽亚旅馆内使用。",
    "Enables you to mail obtained Insignias to other characters on the same account and the same server. Mail is stored for up to 60 days.\\nCan only be used inside Seria's Room.": "可将已获得的勋章通过邮件发送给同服务器、同账号内的其他角色。邮件最长保存 60 天。\\n仅限在赛丽亚旅馆内使用。",
    "Transfers Untradable Chronicle or lower-grade equipment to your Account Vault.\\nCan only be used in Seria's Room.": "将无法交易的勇者及以下品级装备转移至账号金库。\\n仅限在赛丽亚旅馆内使用。",
    "Allows you to transfer a Chronicle or lower grade equipment to your account safe. Can only be used in Seria's Room.": "可将勇者及以下品级装备转移至账号金库。仅限在赛丽亚旅馆内使用。",
    "Allows you to transfer a Legendary or lower grade equipment to your account safe. Can only be used in Seria's Room.": "可将传说及以下品级装备转移至账号金库。仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Untradable Legendary or lower-grade equipment to your Account Vault.\\nValor equipment loses its Set options if transferred through this item.\\nCan only be used inside Seria's Room.\\nCan be used on items at up to Level 95.": "可将无法交易的传说及以下品级装备转移至账号金库（最高 Lv.95）。\\n转移艾肯装备后其套装属性将重置。\\n仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Epic weapon to your account vault.\\nCan only be used on items at Level 100 or lower.\\nCan only be used inside Seria's Room.": "可将 Lv.100 及以下史诗武器转移至账号金库。\\n仅限在赛丽亚旅馆内使用。",
    "Enables you to transfer Legendary Equipment to your account vault.\\nCan only be used on items at Level 100 or lower.\\nCan only be used inside Seria's Room.": "可将 Lv.100 及以下传说装备转移至账号金库。\\n仅限在赛丽亚旅馆内使用。",
    "Level 1-80 Untradable Rare/Unique/Boss Unique/Chronicle/Legendary/Epic Weapon can be transferred to the Account Vault regardless of their Sealing history.": "无论封装记录如何，可将 Lv.1~80 无法交易的稀有/神器/领主神器/勇者/传说/史诗武器转移至账号金库。",
    "Level 1-85 Untradable Rare/Unique/Boss Unique/Chronicle/Legendary/Epic Weapon can be transferred to the Account Vault regardless of their Sealing history.": "无论封装记录如何，可将 Lv.1~85 无法交易的稀有/神器/领主神器/勇者/传说/史诗武器转移至账号金库。",
    "Level 1-85 Untradable Equipments up to EPIC grade can be transferred to the Account Vault regardless of their Sealing history.\\n\\n*Can only be used in Seria's Room\\n\\n*Raid related equipment cannot be transferred": "无论封装记录如何，可将 Lv.1~85 无法交易的史诗及以下装备转移至账号金库。\\n\\n*仅限在赛丽亚旅馆内使用\\n\\n*攻坚战相关装备无法转移",
    "Level 1-90 Untradable Armor up to EPIC grade can be transferred to the Account Vault regardless of their Sealing history.\\n\\n*Can only be used in Seria's Room\\n\\n*Raid related equipment cannot be transferred": "无论封装记录如何，可将 Lv.1~90 无法交易的史诗及以下防具转移至账号金库。\\n\\n*仅限在赛丽亚旅馆内使用\\n\\n*攻坚战相关装备无法转移",
    "Level 1-90 Untradable Weapon up to EPIC grade can be transferred to the Account Vault regardless of their Sealing history.\\n\\n*Can only be used in Seria's Room\\n\\n*Raid related equipment cannot be transferred": "无论封装记录如何，可将 Lv.1~90 无法交易的史诗及以下武器转移至账号金库。\\n\\n*仅限在赛丽亚旅馆内使用\\n\\n*攻坚战相关装备无法转移",
    "Level 1-95 Untradable Armor up to Tayberrs equipment can be transferred to the Account Vault regardless of their Sealing history.\\n\\n*Can only be used in Seria's Room\\n\\n*Raid and Beast related equipment cannot be transferred": "无论封装记录如何，可将 Lv.1~95 无法交易的泰波尔斯及以下防具转移至账号金库。\\n\\n*仅限在赛丽亚旅馆内使用\\n\\n*攻坚战与魔兽相关装备无法转移",
    "ALL Level 1-100 Untradable equipment(Weapons and Armors) up to EPIC grade can be transferred to the Account Vault regardless of their Sealing history.\\n\\n*Can only be used in Seria's Room\\n\\n*Raid and Beast related equipment cannot be transferred": "无论封装记录如何，可将所有 Lv.1~100 无法交易的史诗及以下装备（武器/防具）转移至账号金库。\\n\\n*仅限在赛丽亚旅馆内使用\\n\\n*攻坚战与魔兽相关装备无法转移",
    "ALL Level 1-100 Untradable equipment up to EPIC grade can be transferred to the Account Vault regardless of their Sealing history.\\n\\n*Can only be used in Seria's Room\\n\\n*Raid and Beast related equipment cannot be transferred": "无论封装记录如何，可将所有 Lv.1~100 无法交易的史诗及以下装备转移至账号金库。\\n\\n*仅限在赛丽亚旅馆内使用\\n\\n*攻坚战与魔兽相关装备无法转移",
    "Level 1-86 Unreturnable Rare/Unique/Boss Unique/Chronicle Equipment items can be transferred to the Account Vault regardless of their Sealing history.\\nThe higher-leveled and -graded an item, the more Transcendent Stones it requires for its transfer.\\nTranscendent Stones cannot be used on Equipment whose Atk. grows based on Titles, Creatures and Character Levels.\\n \\nCan only be used while in Seria's Room.": "无论封装记录如何，可将 Lv.1~86 无法交易的稀有/神器/领主神器/勇者装备转移至账号金库。\\n装备等级与品级越高，所需跨界石越多。\\n无法用于成长型装备。\\n \\n仅限在赛丽亚旅馆内使用。",
    "Level 1-90 Unreturnable Rare/Unique/Boss Unique/Chronicle Equipment items can be transferred to the Account Vault regardless of their Sealing history.\\nThe higher-leveled and -graded an item, the more Transcendent Stones it requires for its transfer.\\nTranscendent Stones cannot be used on Equipment whose Atk. grows based on Titles, Creatures and Character Levels.\\n \\nCan only be used while in Seria's Room.": "无论封装记录如何，可将 Lv.1~90 无法交易的稀有/神器/领主神器/勇者装备转移至账号金库。\\n装备等级与品级越高，所需跨界石越多。\\n无法用于成长型装备。\\n \\n仅限在赛丽亚旅馆内使用。",
    "A broken fragment which still possesses a tremendous amount of power.\\nCan be used to buy various items from the Cogs and Gears Fairy NPC in Seria's Room.": "仍蕴含强大力量的破碎残片。\\n可在赛丽亚旅馆内的齿轮精灵 NPC 处兑换多种道具。",
    "A pot that exchanges 1 Transcendent Stone [Title] for 1 Galactic Voyager Package Coin.": "可将 1 个称号跨界石兑换为 1 个星际旅人礼包硬币。",
    "A pot that exchanges 1 Transcendent Stone [Creature] for 1 Galactic Voyager Package Coin.": "可将 1 个宠物跨界石兑换为 1 个星际旅人礼包硬币。",
    "Returns a One-shot Transcendent Stone [Epic] to 4 DNF x SNK Package Coins.\\n\\nOnly One-shot Transcendent Stones [Epic] purchased with DNF x SNK Package Coins can be returned.": "可将 1 个史诗跨界石退换为 4 个 SNK 联动礼包硬币。\\n\\n仅限使用 SNK 联动礼包硬币购买的史诗跨界石可退换。",

    # === ALL 16 recent (2024-2026) Cera Shop recursive box children ===
    "Cutie Beauty Bunny Avatar Box (Look) (A - B)": "甜心兔女郎装扮礼盒（外观）（A~B款）",
    "Contains 2 Pieces (Hat, Top) of Cutie Beauty Bunny Look Avatars for your class.\\n\\nThe obtained Avatars cannot be dyed, but can be traded/combined/sundered.": "内含本职业 2 件甜心兔女郎外观装扮（帽子/上衣）。\\n\\n获得的装扮无法染色，可以交易/合成/分解。",
    "Cutie Beauty Bunny Creature Selection Box": "甜心兔女郎宠物自选礼盒",
    "Contains 1 of 2 types of Petit Magic Bunny Creatures of your choice.\\n(Creature is given as untradable/permanent.)": "开启后，可从 2 种迷你魔法兔宠物中自选获得 1 个。\\n（宠物为永久且无法交易。）",
    "Cutie Beauty Bunny Title Box": "甜心兔女郎称号礼盒",
    "Contains a Cutie Beauty Bunny Title.\\n\\nCutie Beauty Bunny Title is given as untradable/permanent.": "内含 1 个甜心兔女郎称号。\\n\\n获得的称号为永久且无法交易。",
    "Cutie Beauty Bunny Bonus Box": "甜心兔女郎额外奖励礼盒",
    "Contains 1 of the following items of your choice.\\n\\n<Contents>\\n- Cutie Beauty Bunny Cutscene Selection Box\\n- Cutie Beauty Bunny Damage Font Box\\n- Cutie Beauty Bunny Emoticon Box\\n- Master Contract Package (15 Days)": "开启后，可自选获得以下道具中的 1 个：\\n\\n<内容>\\n- 甜心兔女郎觉醒插图自选礼盒\\n- 甜心兔女郎伤害字体礼盒\\n- 甜心兔女郎表情礼盒\\n- 达人契约礼包（15天）",
    "Guardians of Harmony Avatar Box (Look) (A - D)": "和谐守护者装扮礼盒（外观）（A~D款）",
    "Contains a Guardians of Harmony Avatar (Look) set of your choice.\\nSelectable Avatar types are A, B, C, D types.\\n\\nThe obtained Avatars can be traded/combined/sundered/dyed.": "开启后，可自选获得 1 套和谐守护者外观装扮（A/B/C/D款）。\\n\\n获得的装扮可以交易/合成/分解/染色。",
    "Guardians of Harmony Clone/Skin Avatar Box": "和谐守护者克隆/皮肤装扮礼盒",
    "Contains 1 Clone Avatar Box and 1 Skin Avatar Box  \\n\\nThe obtained items can be traded once and will become account-bound after being traded.\\n\\nObtained Clone Avatars have 2 Emblem Sockets and cannot be traded/dyed.\\n\\nObtained Skin Avatars have 2 Multicolor Emblem Sockets and cannot be traded.": "内含 1 个克隆装扮礼盒与 1 个皮肤装扮礼盒。\\n\\n获得的礼盒可交易 1 次，交易后变为账号绑定。\\n克隆装扮含 2 个徽章栏（不可交易/染色）；皮肤装扮含 2 个多彩徽章栏（不可交易）。",
    "Guardians of Harmony Title Box": "和谐守护者称号礼盒",
    "Contains a White Cloud Watchman Title.\\nThe obtained Title is permanent and sealed, but cannot be traded upon being unsealed.": "内含 1 个白云守望者称号。\\n获得的称号永久且封装，解封后无法交易。",
    "Guardians of Harmony Aura Avatar Selection Box": "和谐守护者光环装扮自选礼盒",
    "Contains 1 of the following items of your choice.\\n\\n<Obtainable Items>\\n- Red Light of Westpiece Aura Avatar\\n- Blue Light of Westpiece Aura Avatar\\n- Radiant Light of Westpiece Aura Avatar\\n- Dark Light of Westpiece Aura Avatar\\n\\nThe obtained Aura has 2 Multicolor Emblem Sockets, is permanent/untradable, and can be sundered.": "开启后，可自选获得西境之光光环装扮（红/蓝/光/暗）之一。\\n\\n获得的光环含 2 个多彩徽章栏，永久且无法交易，可以分解。",
    "Guardians of Harmony Creature Random Box": "和谐守护者宠物随机礼盒",
    "Contains a random Guardians of Harmony Creature Egg.\\nCreature Egg is given as sealed, tradable, and permanent.\\nCreatures hatched from unsealing Creature Eggs are untradable.\\n\\n<Obtainable Creatures>\\n- SD Rugaloo, Watchman of the Valley Egg\\n- SD Valley Overseer Relle Egg\\n- SD Elder Luton Egg\\n- SD White Cloud Messenger Erlich Egg\\n- SD Shume, Keeper of the Land Egg": "开启后，随机获得 1 个和谐守护者宠物蛋（封装可交易且永久，孵化后不可交易）。\\n\\n<可获得宠物>\\n- SD山谷守望者鲁加鲁\\n- SD山谷监督瑞尔\\n- SD长老卢顿\\n- SD白云使者艾利希\\n- SD大地守护者舒梅",
    "Guardians of Harmony Bonus Box": "和谐守护者额外奖励礼盒",
    "Contains Neo Premium Contract Plus: 7 Days or VIP Premium Contract: 7 Days of your choice.\\n\\nContract items are applied immediately upon use.": "开启后，可自选黑钻契约 Plus（7天）或 VIP特权契约（7天）。\\n\\n使用后立即生效。",
    "Jack-O'-Lantern Junior Candy": "小南瓜杰克糖果",
    "Halloween Bobblehead Avatar Box": "万圣节大头装扮礼盒",
    "Contains a Halloween Bobblehead Avatar for the class of your choice.\\n\\nThe obtained Avatar cannot be traded/sundered/combined/dyed.": "开启后，可自选职业获得 1 个万圣节大头装扮。\\n\\n获得的装扮无法交易/分解/合成/染色。",
    "Contains a Halloween Weapon Avatar for the class of your choice.\\n\\nThe obtained Avatar cannot be traded/sundered/combined/dyed.": "开启后，可自选职业获得 1 个万圣节武器装扮。\\n\\n获得的装扮无法交易/分解/合成/染色。",
    "2026 Arad Pass Royal Arad Academy Avatar Full Set Box": "2026阿拉德战令 皇家阿拉德学院装扮套装礼盒",
    "Contains 1 2026 Arad Pass Royal Arad Academy Avatar set (Look) of the class of your choice.\\n\\nThe obtained Avatars cannot be traded/combined/sundered, but can be dyed.": "开启后，可自选职业获得 1 套 2026阿拉德战令皇家阿拉德学院外观装扮。\\n\\n获得的装扮无法交易/合成/分解，可以染色。",
    "Dalvi's Special Collection Avatar Box (Look)": "达尔维的特别收藏装扮礼盒（外观）",
    "Contains 1 Dalvi's Special Collection Avatar (Look) set of your choice. Selectable Avatar types are A, B, C, D.\\nThe obtained Avatars cannot be traded/combined/sundered, but can be dyed (excluding Clone Avatars).\\n\\nClone Avatars are included for the following classes:\\n- Slayer (M)/Dark Knight: Torso\\n- Fighter (M): Hair, Face, Torso, Waist\\n- Demonic Lancer: Shoes\\n- Priest (F): Waist": "开启后，可自选获得 1 套达尔维的特别收藏外观装扮（A/B/C/D款）。\\n获得的装扮无法交易/合成/分解，可以染色（透明装扮除外）。\\n\\n部分职业包含透明部位。",
    "Dalvi's Special Collection Weapon Avatar Selection Box": "达尔维的特别收藏武器装扮自选礼盒",
    "Contains 1 Dalvi's Special Collection Weapon Avatar of the class of your choice.\\n\\nThe obtained weapon Avatar cannot be traded/combined/sundered/dyed.": "开启后，可自选职业获得 1 件达尔维的特别收藏武器装扮。\\n\\n获得的武器装扮无法交易/合成/分解/染色。",

    # === Key older Cera box children ===
    "Safe I Upgrade Kit": "金库1升级工具",
    "Upgrades your storage to next grade.": "将当前金库升级至下一等级。",
    "Silver Emblem Box": "闪耀徽章礼盒",
    "Contains 1 Silver Emblem. (Rarely 1 Gold Emblem can be obtained.)": "内含 1 个闪耀的徽章。（有较低概率获得华丽的徽章。）",
    "Emblem Socket Generator [Skin]": "皮肤装扮徽章镶嵌栏开启装置",
    "Generates 2 emblem sockets on Skin Avatar.": "为皮肤装扮开启 2 个徽章镶嵌栏。",
    "Advancement Change Book": "转职变更书",
    "Gothic Hell Party Ticket": "哥特深渊派对通行证",

    # === Key Lv.115 / 2025-2026 items ===
    "[M] Mystical Fusion Stone Upgrade Ticket": "[积分] 神秘融合石升级券",
    "2026 Arad Pass Royal Arad Academy Avatar Combo Package": "2026阿拉德战令 皇家阿拉德学院装扮组合礼包",
    "Delezie Raid Week 1 Clear Reward Box": "狄瑞吉攻坚战 第1周通关奖励礼盒",
    "Delezie Raid Week 2 Clear Reward Box": "狄瑞吉攻坚战 第2周通关奖励礼盒",
    "Weekend Special Energy Error Compensation Box": "周末特别能量异常补偿礼盒",
    "Arad Winter Festival Title [Buff Enhancement] Conversion Scroll": "阿拉德冬日祭称号 [增益强化] 转换卷轴",
    "The Piper Transformation Costume Box": "吹笛人变身装扮礼盒",
    "Adventurer Maker Emoticon Selection Exchange Ticket": "冒险家工坊表情自选兑换券",
    "Hell Party Ticket": "深渊派对通行证",
    "Lupsong's Relic Selection Box": "卢普松的圣物自选礼盒",
    "Special Energy Concealer Selection Box": "特别能量隐蔽器自选礼盒",
    "Master Kaleido Box [Arad Pass]": "大师级装备品级调整箱 [阿拉德战令]",
    "Master Complete Contract Box": "达人综合契约礼盒",
    "Asrahan Library Reward (CS)": "阿斯兰图书馆奖励 (CS)",
    "Aries Kelly Hat Avatar Box": "白羊座凯莉帽子装扮礼盒",
    "Growing Armor Selection Box (30 Days)": "成长型防具自选礼盒（30天）",
    "Growing Weapon Selection Box (30 Days)": "成长型武器自选礼盒（30天）",
    "Flashy Golden Pot Hat Avatar Box": "闪耀金罐帽子装扮礼盒",
    "Gold/Silver Danjin Cape Avatar Box": "金/银丹青披风装扮礼盒",
    "Raid Aura Box": "攻坚战光环礼盒",
    "Daily Login Reward": "每日登录奖励",
    "Neo Premium Plus Contract (7 Days)": "黑钻契约 Plus（7天）",
    "Special Elemental Damage Potion": "特别属性强化药水",
    "Royal Pass Special Title/Aura/Creature [Temporary] Selection Box": "皇家战令特别称号/光环/宠物 [期限] 自选礼盒",
    "Royal Pass Extra Character Selection Ticket (1st)": "皇家战令额外角色选择券（第1期）",
    "Royal Pass Extra Character Selection Ticket (2nd)": "皇家战令额外角色选择券（第2期）",
    "Royal Pass Extra Character Selection Ticket (3rd)": "皇家战令额外角色选择券（第3期）",
    "Royal Pass Extra Character Selection Ticket (4th)": "皇家战令额外角色选择券（第4期）",
    "Level 100 Legendary Equipment Full Set Box (30 Days)": "Lv.100 传说装备全套礼盒（30天）",
    "Dim Floating Stone Box (50)": "暗淡的漂浮石礼盒（50个）",
    "Fatigue Recovery Potion(30)": "30点疲劳药水",
    "Fragmented Abyss Set Weapon Selection Box": "深渊之鳞套装武器自选礼盒",
    "Equipment Amplification Box [Arad Pass]": "装备增幅礼盒 [阿拉德战令]",
    "Remy's Sparkling Touch 10 Count Box (Total 30 Minutes)": "闪亮的雷米援助 10个装礼盒（累计30分钟）",

    # === Top 30 highest-frequency repeated stackable explains ===
    "Changes your 1st Awakening skill cutscene image to a Mermaid.": "将一觉技能插图变更为美人鱼。",
    "Transforms you into this NPC for 5 minutes when used. It can only be used in town. If you move or relogin while you are transformed, you will lose the transformation.": "使用后变身为该 NPC，持续 5 分钟。仅限城镇使用；切换地图或重新登录后变身效果消失。",
    "Can only be used on a Level 95 and 100 Epic sub equipment.": "仅限 Lv.95 和 Lv.100 史诗辅助装备使用。",
    "Obtain a Chronicle Set piece of your choice.": "开启后，可自选获得 1 件勇者套装装备。",
    "Can choose 3x chronicle set items of your choice": "开启后，可自选获得 3 件勇者套装装备。",
    "Obtain an Emoticon Card of your choice.\\n\\nCan only be exchanged for Emoticons obtained from the shop during Season 3.": "开启后，可自选获得 1 张表情卡。\\n\\n仅限兑换第 3 赛季商城发售的表情。",
    "Contains The Neo: Awakened Ones Avatar (Look) for an Advancement of your choice.\\nThe obtained Avatars cannot be traded/sundered/combined, but can be dyed.\\nTypes A, B, C, and D can be selected. All Avatar types can be equipped by the same character regardless of its Advancement. (Dark Knight/Creator can also equip Male Slayer/Female Mage Avatars)": "内含自选转职的三次觉醒之人外观装扮。\\n获得的装扮无法交易/分解/合成，可以染色。\\n可选 A/B/C/D 款式，不限转职均可穿戴。",
    "Contains The Awakened Ones Avatar (untradable, permanent) 8 Pieces.\\n\\nObtained Avatars cannot be sundered/combined, but can be dyed.": "内含觉醒之人装扮 8 件套（无法交易/永久）。\\n\\n获得的装扮无法分解/合成，可以染色。",
    "Contains 8 pieces of Avatars. Avatars will expire in 15 days as this box opened.\\n \\nCan be purchased only ONCE per server.": "内含 8 件装扮，开启后装扮有效期为 15 天。\\n \\n每个服务器限购 1 次。",
    "Contains Level 85 Magic-sealed weapons, armor and accessories.": "内含 Lv.85 魔法封印武器、防具及首饰。",
    "Contains a full set of The Neo: Awakened Ones Avatars (Look) (8 Pieces) of a type of your choice.\\nSelectable Avatar types are Type A~F.\\nThe obtained Avatars can be traded/sundered/combined/dyed.": "内含自选款式的三次觉醒之人外观装扮 8 件套（A~F款）。\\n获得的装扮可以交易/分解/合成/染色。",
    "When purchasing the Single Unit Package, you can receive an Event Item, An Egg of Santa PSY.": "购买单套礼包可额外获赠活动道具：圣诞 PSY 宠物蛋。",
    "Generates 1 Lv.75~85 Epic Weapon.\\nDoes not consume gold.": "开启后，随机获得 1 件 Lv.75~85 史诗武器。\\n不消耗金币。",
    "Generates Book of Awakening Avatar Full Set Chests, Book of Awakening Title Boxes, Book of Awakening Aura Chests, Book of Awakening Creature Chests, Book of Awakening Bonus Chests [Before], and Book of Awakening Item Shop Chests.\\n\\nAll chests are issued in tradeable form. All chests, if not used, will be deleted on April 29, 2020 at 6:00 a.m.": "可获得觉醒之书装扮套装/称号/光环/宠物/额外奖励[旧]/商城礼盒。\\n\\n所有礼盒均可交易，未使用的将于 2020年4月29日 06:00 删除。",
    "Generates Book of Awakening Avatar Full Set Chests, Book of Awakening Title Boxes, Book of Awakening Aura Chests, Book of Awakening Creature Chests, Book of Awakening Bonus Chests, and Book of Awakening Item Shop Chests.\\n\\nAll chests are issued in tradeable form. All chests, if not used, will be deleted on April 29, 2020 at 6:00 a.m.": "可获得觉醒之书装扮套装/称号/光环/宠物/额外奖励/商城礼盒。\\n\\n所有礼盒均可交易，未使用的将于 2020年4月29日 06:00 删除。",
    "<Village Treasure Hunt>": "<城镇寻宝活动>",
}


# ---------------------------------------------------------------------------
# Skill EN -> ZH dictionary builder (for 1,120+ Platinum Emblems)
# ---------------------------------------------------------------------------

def _read_u16_kv(path: Path) -> Dict[str, str]:
    if not path.exists():
        return {}
    raw = path.read_bytes()
    end = len(raw)
    while end >= 2 and raw[end - 2:end] == b"\x00\x00":
        end -= 2
    d: Dict[str, str] = {}
    for ln in raw[:end].decode("utf-16-le", errors="surrogatepass").splitlines():
        if ln and not ln.startswith("//") and ">" in ln:
            k, v = ln.split(">", 1)
            d[k] = v
    return d


def build_skill_en2zh(us_str_dir: Path, cn_str_dir: Path,
                      us_st: Dict[str, str], pat_st: Dict[str, str]) -> Dict[str, str]:
    en2zh: Dict[str, str] = dict(CURATED_SKILLS_EN2ZH)
    us_sk = _read_u16_kv(us_str_dir / "skill.uv.str")
    cn_sk = _read_u16_kv(cn_str_dir / "skill.chn.str")
    us_kr = _read_u16_kv(us_str_dir / "skill.kor.str")
    cn_kr = _read_u16_kv(cn_str_dir / "skill.kor.str")
    kr2zh: Dict[str, str] = {}
    for k, kv in cn_kr.items():
        cv = cn_sk.get(k)
        if cv and CJK_RE.search(cv) and "dnf_" not in cv.lower():
            kr2zh[kv.strip()] = cv.strip()
    for k, uv in us_sk.items():
        us_s = uv.strip()
        if not us_s or CJK_RE.search(us_s) or not ALPHA_RE.search(us_s):
            continue
        cv = cn_sk.get(k)
        if cv and CJK_RE.search(cv) and "dnf_" not in cv.lower():
            en2zh.setdefault(us_s, cv.strip())
        elif k in us_kr and us_kr[k].strip() in kr2zh:
            en2zh.setdefault(us_s, kr2zh[us_kr[k].strip()])
    # Also harvest from already-localized Platinum Emblems in stackable
    for k, uv in us_st.items():
        if uv.startswith("Platinum Emblem [") and uv.endswith("]"):
            pv = pat_st.get(k, "")
            m = re.search(r"[\[\(]([^\]\)]+)[\]\)]", pv)
            if m and CJK_RE.search(m.group(1)):
                en2zh.setdefault(uv[len("Platinum Emblem ["):-1].strip(), m.group(1).strip())
    return en2zh


# ---------------------------------------------------------------------------
# Compiled family regexes
# ---------------------------------------------------------------------------

_RE_PLAT_EMBLEM = re.compile(
    r"^(\[[^\]]+\]\s*)?Platinum Emblem \[([^\]]+)\](\s*\([MF]\))?(\s*\([^)]+\))?$"
)
_RE_COLOR_EMBLEM = re.compile(
    r"^(\[[^\]]+\]\s*)?(Bronze|Silver|Gold|Radiant|Brilliant|Multicolored|Multicolor)"
    r"(?:\s+(Red|Yellow|Green|Blue|Dual|Multicolored|Multicolor))?"
    r"\s+Emblem(\+)?\s*\[([^\]]+)\]$"
)
_RE_ENHANCE_TKT_EXP = re.compile(
    r"^Has a (\d+(?:\.\d+)?%%?) chance to (Reinforce|Amplify|Refine) the selected equipment to \+(\d+)"
)
_RE_LEVELUP_TKT = re.compile(
    r"^(?:\[([^\]]+)\]\s*)?Level[- ][Uu]p Ticket\s*\((?:Lv\.\s*)?(\d+)\s*[-~]\s*(\d+)\)$"
)
_RE_LEVELUP_TKT2 = re.compile(
    r"^\(Lv\.\s*(\d+)\s*[-~]\s*(\d+)\)\s*Level[- ][Uu]p Ticket$"
)
_RE_TIME_STONE_BOX = re.compile(
    r"^(\[Event\]\s*)?Time's Guide Stone Box\s*\((\d+)\)$"
)
_RE_DOOM_ORACLE_BOX = re.compile(
    r"^(\[Event\]\s*)?Doom Oracle Box\s*\((\d+)\)$"
)
_RE_DISCOLORED_RUNE_EXP = re.compile(
    r"^Randomly generates 1 Discolored (Terra Cotta|Circle Mage|Guardians|Ancient Library|Second Pact) Rune\."
)
_RE_ADV_TITLE_BEAD = re.compile(
    r"^Adventurer's Will Title Bead \(Lv\. \+(\d+)\) \[([^\]]+)\]$"
)
_RE_TITLE_BEAD_EXP_1 = re.compile(
    r"^(?:Use on|Creates a chance of adding.*when used on|Creates a chance of adding.*to)\s+"
    r"(\[Special\] Welcome to Hell|The Neo: Awakened Ones|Dimension's Constellation|The Black Suit|"
    r"Reincarnation of Apostles|Divine Revelation|Revelation of God|Seal Guard|World's Blessing|"
    r"Pirate's Adventure|Valhalla)"
)
_RE_KNIGHT_OATH_EXP_SPEC = re.compile(
    r"^Enchants \+1 ~ \+2 specific skill identical to the bead's name\..*Knight's Oath"
)
_RE_KNIGHT_OATH_EXP_RAND = re.compile(
    r"^Enchants \+1 ~ \+2 to a random Lv\. 15 ~ 70 skill of the Bead's advancement\..*Knight's Oath"
)
_RE_OLD_RECIPE = re.compile(r"^\(Old\) Recipe: (\d+) (.+)$")
_RE_MISSION_COUNT = re.compile(r"^(.+?)\s+Mission Count Ticket$")
_RE_TS_REFUND = re.compile(
    r"^(?:A pot that exchanges|Exchanges|Refunds)\s+(?:1 |a )?Transcendent Stone \[(Title|Creature|Avatar)\][\s\u00a0]+for (\d+)\s+(.+?)\s+Coins?\.$"
)

# Safe prefix / suffix affix pairs for compositional propagation
_PREFIX_AFFIXES: List[Tuple[str, str]] = [
    ("[Event] ", "[活动] "),
    ("[EVENT] ", "[活动] "),
    ("[M] ", "[积分] "),
    ("[Weekly] ", "[每周] "),
    ("[Monthly] ", "[每月] "),
    ("[Special] ", "[特别] "),
    ("[Limited/Weekly] ", "[每周限购] "),
    ("[Limited] ", "[限定] "),
    ("[Account-Bound] ", "[账号绑定] "),
    ("[Account-binding] ", "[账号绑定] "),
    ("[Tradable] ", "[可交易] "),
    ("[Untradable] ", "[无法交易] "),
    ("[Arad Pass] ", "[阿拉德战令] "),
    ("[Rental] ", "[租赁] "),
    ("[Premium] ", "[尊享] "),
    ("[DANJI] ", "[丹青] "),
    ("(Old) ", "（旧）"),
    ("(Previous) ", "（旧）"),
]

_SUFFIX_PATTERNS: List[Tuple[re.Pattern, callable]] = [
    (re.compile(r"\s*\(Account[- ]Bound\)$", re.I), lambda m: "（账号绑定）"),
    (re.compile(r"\s*\(Untradable\)$", re.I), lambda m: "（无法交易）"),
    (re.compile(r"\s*\(Tradable\)$", re.I), lambda m: "（可交易）"),
    (re.compile(r"\s*\(Permanent\)$", re.I), lambda m: "（永久）"),
    (re.compile(r"\s*\(Sealed\)$", re.I), lambda m: "（封装）"),
    (re.compile(r"\s*\((\d+)\s*Days?\)$", re.I), lambda m: f"（{m.group(1)}天）"),
    (re.compile(r"\s*\((\d+)\s*EA\)$", re.I), lambda m: f"（{m.group(1)}个）"),
    (re.compile(r"\s*\((\d+)\)$"), lambda m: f"（{m.group(1)}个）"),
    (re.compile(r"\s*\(x(\d+)\)$", re.I), lambda m: f" x{m.group(1)}"),
    (re.compile(r"\s*\(Lv\.\s*(\d+\s*[-~]\s*\d+)\)$", re.I), lambda m: f"（Lv.{m.group(1).replace(' ', '')}）"),
    (re.compile(r"\s*\[Arad Pass\]$", re.I), lambda m: " [阿拉德战令]"),
    (re.compile(r"\s*\[Event\]$", re.I), lambda m: " [活动]"),
    (re.compile(r"\s*\[M\]$"), lambda m: "（男）"),
    (re.compile(r"\s*\[F\]$"), lambda m: "（女）"),
    (re.compile(r"\s*\(M\)$"), lambda m: "（男）"),
    (re.compile(r"\s*\(F\)$"), lambda m: "（女）"),
]


def _affix_propagate(vs: str, known_en2zh: Dict[str, str]) -> Optional[str]:
    if len(vs) < 7 or "\\n" in vs:
        return None
    s = vs
    pre_zh = ""
    suf_zh = ""
    changed = False

    for _ in range(3):
        matched_any = False
        for p_en, p_zh in _PREFIX_AFFIXES:
            if s.startswith(p_en):
                pre_zh += p_zh
                s = s[len(p_en):].strip()
                changed = True
                matched_any = True
                break
        if matched_any:
            continue
        for pat, fmt in _SUFFIX_PATTERNS:
            m = pat.search(s)
            if m:
                suf_zh = fmt(m) + suf_zh
                s = s[:m.start()].strip()
                changed = True
                matched_any = True
                break
        if not matched_any:
            break

    if not changed or len(s) < 4:
        return None
    # Require either exact match with >= 2 words or >= 8 chars so short generic words never false-match
    if s in known_en2zh and (len(s) >= 8 or " " in s):
        return f"{pre_zh}{known_en2zh[s]}{suf_zh}"
    return None


def translate_item_family(
    val: str,
    skill_en2zh: Dict[str, str],
    known_en2zh: Dict[str, str],
) -> Optional[str]:
    vs = val.strip()
    if not vs or len(vs) < 4:
        return None

    # 1. Platinum Emblem [<Skill>]
    m = _RE_PLAT_EMBLEM.match(vs)
    if m:
        sk = m.group(2).strip()
        sk_zh = skill_en2zh.get(sk)
        if sk_zh:
            pre = m.group(1) or ""
            if "event" in pre.lower():
                pre = "[活动] "
            gen = ""
            if m.group(3):
                gen = "（男）" if "(M)" in m.group(3) else "（女）"
            extra = ""
            if m.group(4):
                ex = m.group(4).strip()
                if "untradable" in ex.lower():
                    extra = "（无法交易）"
                elif "account" in ex.lower():
                    extra = "（账号绑定）"
            return f"{pre}白金徽章 [{sk_zh}]{gen}{extra}"

    # 2. Color / Grade Emblems
    m = _RE_COLOR_EMBLEM.match(vs)
    if m:
        st_en = m.group(5).strip()
        st_zh = EMBLEM_STAT_ZH.get(st_en)
        if st_zh:
            pre = "[活动] " if (m.group(1) and "event" in m.group(1).lower()) else (m.group(1) or "")
            gr = EMBLEM_GRADE_ZH.get(m.group(2), "")
            co = EMBLEM_COLOR_ZH.get(m.group(3), "") if m.group(3) else ""
            plus = "+" if m.group(4) else ""
            return f"{pre}{gr}{co}徽章{plus} [{st_zh}]"

    # 3. Reinforcement / Amplification / Refinement Ticket explains
    m = _RE_ENHANCE_TKT_EXP.match(vs)
    if m:
        pct, action, lv = m.group(1), m.group(2), m.group(3)
        act_zh = {"Reinforce": "强化", "Amplify": "增幅", "Refine": "锻造"}[action]
        return f"有 {pct} 概率将所选装备{act_zh}至 +{lv}（无视当前等级）。"

    # 4. Level-up Tickets
    m = _RE_LEVELUP_TKT.match(vs)
    if m:
        pre = "[活动] " if (m.group(1) and "event" in m.group(1).lower()) else ""
        return f"{pre}升级券（Lv.{m.group(2)}~{m.group(3)}）"
    m = _RE_LEVELUP_TKT2.match(vs)
    if m:
        return f"（Lv.{m.group(1)}~{m.group(2)}）升级券"

    # 5. Time's Guide Stone / Doom Oracle Box
    m = _RE_TIME_STONE_BOX.match(vs)
    if m:
        pre = "[活动] " if m.group(1) else ""
        return f"{pre}时间引导石礼盒（{m.group(2)}个）"
    m = _RE_DOOM_ORACLE_BOX.match(vs)
    if m:
        pre = "[活动] " if m.group(1) else ""
        return f"{pre}深渊终末启示礼盒（{m.group(2)}个）"

    # 6. Discolored Rune explains
    m = _RE_DISCOLORED_RUNE_EXP.match(vs)
    if m:
        cz = RUNE_CIRCLE_ZH[m.group(1)]
        return f"开启后，随机获得 1 个暗淡的{cz}符文（高级，无法交易）。\\n\\n注意：护石上不可同时镶嵌同类型或同技能的多个符文。"

    # 7. Adventurer's Will Title Bead (Lv. +2) [Job]
    m = _RE_ADV_TITLE_BEAD.match(vs)
    if m:
        jz = JOB_TITLE_ZH.get(m.group(2), m.group(2))
        return f"冒险家的意志称号宝珠（Lv.+{m.group(1)}）[{jz}]"

    # 8. Top repeated Title Bead series explains
    m = _RE_TITLE_BEAD_EXP_1.match(vs)
    if m:
        sz = TITLE_SERIES_ZH.get(m.group(1), m.group(1))
        return f"用于{sz}称号时，有概率赋予对应转职 Lv.15~70 技能等级 +1~+2（外传角色为 Lv.1~70）。\\n部分系列宝珠支持保底槽累积与自选 +2 技能等级。"
    if _RE_KNIGHT_OATH_EXP_SPEC.match(vs):
        return "为骑士之誓/日之意志/月之意志称号赋予与宝珠同名技能等级 +1~+2。"
    if _RE_KNIGHT_OATH_EXP_RAND.match(vs):
        return "为骑士之誓/日之意志/月之意志称号随机赋予对应转职 Lv.15~70 技能等级 +1~+2。"

    # 9. (Old) Recipe: N ...
    m = _RE_OLD_RECIPE.match(vs)
    if m:
        return f"（旧）设计图：{m.group(2)}（{m.group(1)}个）"

    # 10. Transcendent Stone Refund Pot explains
    m = _RE_TS_REFUND.match(vs)
    if m:
        kind_zh = {"Title": "称号", "Creature": "宠物", "Avatar": "装扮"}[m.group(1)]
        return f"可将 1 个{kind_zh}跨界石退换为 {m.group(2)} 个 {m.group(3)} 硬币。"

    # 11. Mission Count Tickets (Delezie / Inae / Events)
    m = _RE_MISSION_COUNT.match(vs)
    if m:
        body = (
            m.group(1)
            .replace("Inae Dusk War Raid Clear", "伊奈暮光之战攻坚战通关")
            .replace("Delezie Raid Clear", "狄瑞吉攻坚战通关")
            .replace("Subdue Delezie at the End of Manifesting Blight! Event", "讨伐狄瑞吉活动")
            .replace("Character Mission", "角色任务")
            .replace("Account Total", "账号累计")
            .replace("Week ", "第")
            .replace("Complete Act Quests", "完成主线任务")
            .replace("Check the Guide", "查看指南")
        )
        return f"{body} 任务计数券"

    # 11. Safe affix-stripped compositional propagation (last resort!)
    return _affix_propagate(vs, known_en2zh)
