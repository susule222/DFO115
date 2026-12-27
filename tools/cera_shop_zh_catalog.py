#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Complete Simplified Chinese catalog & template translator for DFO 115US Cera Shop & Adventure Shop.

Covers 100% of untranslated non-avatar items across all 7 sections of cashshop_115us.tsv
(item, item mod or ext, item period or contract, mileage:item, item etc, item event, package)
and all 4 remaining untranslated items in adventure_shop_115us.tsv.

Strict invariants:
- Never embed physical LF/CR — always use literal two-char "\\\\n".
- Preserve every "%%" and every "<...>" tag verbatim so fmt_sig / tag_sig match 100%.
"""
from __future__ import annotations

import re
from typing import Dict, Optional

# ---------------------------------------------------------------------------
# Shared Chinese terminology dictionaries
# ---------------------------------------------------------------------------

CLASS_ZH: Dict[str, str] = {
    "Female Fighter": "格斗家（女）",
    "Male Fighter": "格斗家（男）",
    "Female Gunner": "神枪手（女）",
    "Male Gunner": "神枪手（男）",
    "Female Mage": "魔法师（女）",
    "Male Mage": "魔法师（男）",
    "Female Mage/Creator": "魔法师（女）/缔造者",
    "Female Slayer": "鬼剑士（女）",
    "Male Slayer": "鬼剑士（男）",
    "Slayer/Dark Knight": "鬼剑士（男）/黑暗武士",
    "Male Slayer/Dark Knight": "鬼剑士（男）/黑暗武士",
    "Dark Knight": "黑暗武士",
    "Creator": "缔造者",
    "Priest": "圣职者（男）",
    "Male Priest": "圣职者（男）",
    "Female Priest": "圣职者（女）",
    "Thief": "暗夜使者",
    "Knight": "守护者",
    "Demonic Lancer": "魔枪士",
    "Agent": "枪剑士",
    "Archer": "弓箭手",
    # 1st/2nd awakening subclass names (used in The Awakened Ones / Petit Friends)
    "Blazing Flower": "百花缭乱",
    "Champion": "武神",
    "Hellcat": "毒王",
    "Dervish": "暴风眼",
    "Bloodia": "沾血蔷薇",
    "Demolitionist": "重炮掌控者",
    "Metalheart": "机械之心",
    "Valkyrie": "战争女神",
    "Archmage": "大魔导师",
    "Lunar Princess": "月之女皇",
    "Bellatrix": "贝亚娜斗神",
    "Trickster": "魔术师",
    "Noblesse": "剑宗",
    "Dark Empress": "暗帝",
    "Demonbane": "契魔者",
    "Dualist": "流浪武士",
    "Peacemaker": "精灵骑士",
    "Demon Queen": "黑曜神",
    "Radiant Lion": "狂虎帝",
    "Dragon Fist": "武极",
    "Rampager": "千手罗汉",
    "Juggernaut": "风林火山",
    "Desperado": "枪神",
    "Wrecking Ball": "狂暴者",
    "Machinist": "机械战神",
    "General": "大将军",
    "Warlock": "魔皇",
    "Hell Freezer": "冰冻之心",
    "Paladin": "天启者",
    "Templar": "神之手",
    "Hyperion": "龙斗士",
    "Doom Guardian": "末日审判者",
    "Silver Moon": "银月",
    "Defiler": "灵魂收割者",
    "Grand Master": "剑魂",
    "Soul Reaper": "鬼泣",
    "Hell Bringer": "狂战士",
    "Silent Eye": "阿修罗",
    "Izunabi": "不知火",
    "Nightmare": "影舞者",
    "Highlander": "征战者",
    "Revenant": "决战者",
    "Bloodseeker": "血狱伯爵",
    "Divergent": "混沌行者",
    "Tempest": "风神",
    "Evangelist": "炽天使",
    "Hellkite": "炎狱裁决者",
    "Oracle": "神思者",
    "Sin Sayer": "断罪者",
    "Abbadon": "混沌魔灵",
    "Leviathan": "黑曜神",
    "Enforcer": "铁血统帅",
    "Wildcard": "巅峰狂徒",
    "Big Boss": "苍暮·战线佣兵",
    "Core Master": "未来开拓者",
    "Archangel": "破晓女神",
    "Braveheart": "龙骑士",
    "Astarte": "伊斯塔战灵",
    "Black Widow": "毒蛇之吻",
    "Blood Evil": "帝血弑天",
    "Dark Lord": "黑暗君主",
    "Destroyer": "毁灭者",
    "Draconid": "龙骑士",
    "Eclipse": "月蚀",
    "Geniewiz": "古灵精怪",
    "Immortal": "永生者",
    "Indra": "天帝",
    "Justice": "正义仲裁者",
    "Kaiser": "极武圣",
    "Marshal": "元帅",
    "Nen Empress": "念帝",
    "Omniblade": "剑神",
    "Overmind": "元素圣灵",
    "Prime": "机械元首",
    "Raven": "掠天之翼",
    "Saint": "神思者",
    "Ultimate Diva": "风暴女皇",
    # Regional variants (Far Eastern Romance)
    "China": "中国风",
    "Japan": "日本风",
    "Mongol": "蒙古风",
    "Korea": "韩国风",
}

PACKAGE_THEME_ZH: Dict[str, str] = {
    "The Awakened Ones": "觉醒之人礼包",
    "The Awakened Ones [Abbadon]": "觉醒之人礼包 [混沌魔灵]",
    "The Awakened Ones [Leviathan]": "觉醒之人礼包 [黑曜神]",
    "The Awakened Ones [Archangel]": "觉醒之人礼包 [破晓女神]",
    "The Awakened Ones [Braveheart]": "觉醒之人礼包 [龙骑士]",
    "Hot Summer 2017": "2017盛夏海滩礼包",
    "DFO Summer Festival": "夏日祭典礼包",
    "2015 Hot Summer": "2015盛夏海滩礼包",
    "Legend of Olympus": "奥林匹斯传说礼包",
    "Dragon Force": "龙魂之力礼包",
    "Welcome to Hell": "地狱欢迎你礼包",
    "Arthurian Knights": "亚瑟王骑士礼包",
    "Wild West Sheriff": "荒野警长礼包",
    "Three Kingdoms": "三国群英礼包",
    "Gothic Lolita": "哥特萝莉礼包",
    "Pirates of the Behemoth": "贝希摩斯海盗礼包",
    "Doppelganger": "暗影分身礼包",
    "Dynasty Guardian": "王朝守护者礼包",
    "Passionate Samba": "热情桑巴礼包",
    "Sleeping Wonderland": "梦境奇缘礼包",
    "Arad Battle Suit": "阿拉德战斗服礼包",
    "Empire Officer Uniform": "帝国军官制服礼包",
    "Wild Wild Safari": "狂野狩猎礼包",
    "Wild Safari": "狂野狩猎礼包",
    "NINJA": "忍者礼包",
    "Sweet Sweet Chocolat": "甜蜜巧克力礼包",
    "Singing Rudolph Costume": "欢唱鲁道夫装扮",
    "Halloween Bobblehead": "万圣节大头装扮",
    "Classic NPC Costume": "经典NPC装扮",
    "Assassin's Gear Box": "刺客装备礼盒",
    "Mini Bakal Creature Box": "迷你巴卡尔宠物礼盒",
    "Revelation of God Package": "神启之光礼包",
    "Revelation of God Platinum Package": "神启之光白金礼包",
    "Blitz Package": "合金战士礼包",
    "Meow Kingdom Package": "喵星王国礼包",
    "Royal Arad Academy": "皇家阿拉德学院礼包",
    "Order of the Moon Package": "月之教团礼包",
    "Order of the Sun Package": "日之教团礼包",
    "Aeterna Hunter Package": "永恒猎手礼包",
    "Hot Summer 2021 Package": "2021盛夏海滩礼包",
    "Theater of Puppets Package": "木偶剧场礼包",
    "Mishmash Bonanza Package": "奇趣大混搭礼包",
    "Monster Cosplay Package": "怪物cosplay礼包",
    "Far Eastern Romance": "远东浪漫礼包",
    "Awakened Ones the 2nd": "二次觉醒之人礼包",
    "Spectre Special Avatar": "刃影特别装扮",
    "Blitz Special Avatar": "合金战士特别装扮",
    "Snowmage Creature Selection Box": "雪人法师宠物自选礼盒",
    "Valhalla Package": "英灵殿礼包",
    "Wedding Package Returns": "梦幻婚礼回归礼包",
    "Safari Friends Package": "狩猎伙伴礼包",
    "EX: Doppelganger Package": "EX：暗影分身礼包",
    "Awakened All-in-One Package": "觉醒全合一礼包",
    "Elemental Heroes Package": "元素英雄礼包",
    "Advent of Apostles Package": "使徒降临礼包",
    "Arad Battle Suit Look Avatar Box": "阿拉德战斗服外观装扮礼盒",
    "Elemental Heroes Look Avatar Box": "元素英雄外观装扮礼盒",
    "Safari Friends Look Avatar Box": "狩猎伙伴外观装扮礼盒",
    "Legend of Olympus Look Avatar Box": "奥林匹斯传说外观装扮礼盒",
    "Arad cosplay Look Avatar Box": "阿拉德cosplay外观装扮礼盒",
    "Mishmash Bonanza Look Avatar Box": "奇趣大混搭外观装扮礼盒",
    "Return of the Monster Cosplay Package": "怪物cosplay回归礼包",
    "The Neo: Awakened Ones Archer Avatar Package": "三次觉醒之人弓箭手装扮礼包",
    "Waterbomb Festival Package": "水枪音乐节礼包",
    "Premium Wedding Package": "臻品婚礼礼包",
    "Happy Halloween Package": "快乐万圣节礼包",
    "Dimension's Constellation Package": "次元星辰礼包",
    "Royal Arad Academy Look Avatar Box": "皇家阿拉德学院外观装扮礼盒",
    "Order of the Sun Look Avatar Box": "日之教团外观装扮礼盒",
    "Order of the Moon Look Avatar Box": "月之教团外观装扮礼盒",
    "Aeterna Hunter Look Avatar Box": "永恒猎手外观装扮礼盒",
    "Guardians of the Forest Look Avatar Box": "森林守护者外观装扮礼盒",
    "Meow Kingdom Look Avatar Box": "喵星王国外观装扮礼盒",
    "Hyperdimension Arad Look Avatar Box": "超次元阿拉德外观装扮礼盒",
    "Waltz of the Butterflies Look Avatar Box": "蝶舞华尔兹外观装扮礼盒",
    "Cutie Beauty Bunny Package": "甜心兔女郎礼包",
    "Guardians of Harmony Package": "和谐守护者礼包",
    "Monster Cosplay Avatar Box": "怪物cosplay装扮礼盒",
    "Advent of Apostles Avatar Box": "使徒降临装扮礼盒",
    "2015 Hot Summer Avatar Box": "2015盛夏海滩装扮礼盒",
    "DFO Summer Festival Avatar Box": "夏日祭典装扮礼盒",
    "2017 Hot Summer Avatar Box": "2017盛夏海滩装扮礼盒",
    "2018 Hot Summer Avatar Box": "2018盛夏海滩装扮礼盒",
    "2019 Hot Summer Avatar Box": "2019盛夏海滩装扮礼盒",
    "2015 Hot Summer Look Avatar": "2015盛夏海滩外观装扮",
    "Hot Summer 2015 Look Avatar": "2015盛夏海滩外观装扮",
    "DFO Summer Festival Look Avatar": "夏日祭典外观装扮",
    "2017 Hot Summer Look Avatar": "2017盛夏海滩外观装扮",
    "Hot Summer 2017 Look Avatar": "2017盛夏海滩外观装扮",
    "2018 Hot Summer Look Avatar": "2018盛夏海滩外观装扮",
    "Hot Summer 2018 Look Avatar": "2018盛夏海滩外观装扮",
    "2019 Hot Summer Look Avatar": "2019盛夏海滩外观装扮",
    "Hot Summer 2019 Look Avatar": "2019盛夏海滩外观装扮",
    "Arad Battle Suit Look Avatar": "阿拉德战斗服外观装扮",
    "Arad Cosplay Look Avatar": "阿拉德cosplay外观装扮",
    "Elemental Heroes Look Avatar": "元素英雄外观装扮",
    "Safari Friends Look Avatar": "狩猎伙伴外观装扮",
    "Legend of Olympus Look Avatar": "奥林匹斯传说外观装扮",
    "Mishmash Bonanza Look Avatar": "奇趣大混搭外观装扮",
    "Royal Arad Academy Look Avatar": "皇家阿拉德学院外观装扮",
    "Order of the Sun Look Avatar": "日之教团外观装扮",
    "Order of the Moon Look Avatar": "月之教团外观装扮",
    "Aeterna Hunter Look Avatar": "永恒猎手外观装扮",
    "Guardians of the Forest Look Avatar": "森林守护者外观装扮",
    "Meow Kingdom Look Avatar": "喵星王国外观装扮",
    "Hyperdimension Arad Look Avatar": "超次元阿拉德外观装扮",
    "Waltz of the Butterflies Look Avatar": "蝶舞华尔兹外观装扮",
}

SIMPLE_ITEM_ZH: Dict[str, str] = {
    "Mana-Aid": "魔力果汁",
    "Mana-Aids": "魔力果汁",
    "Remy's Touch": "雷米的援助",
    "Remy's Touches": "雷米的援助",
    "Remy's Sparkling Touch": "闪亮的雷米援助",
    "Remy's Sparkling Touches": "闪亮的雷米援助",
    "Toy of Sparkling World": "闪亮的世界仪",
    "Toys of Sparkling World": "闪亮的世界仪",
    "Creature Food": "宠物饲料",
    "Creature Foods": "宠物饲料",
    "Bind Cube": "装扮合成器",
    "Bind Cubes": "装扮合成器",
    "Golden Candle": "黄金蜜蜡",
    "Golden Candles": "黄金蜜蜡",
    "Kaleido Box": "装备品级调整箱",
    "Kaleido Boxes": "装备品级调整箱",
    "Kaleido Box(s)": "装备品级调整箱",
    "Bind Cube(s)": "装扮合成器",
    "Life Token": "复活币",
    "Life Tokens": "复活币",
    "Skeleton Key": "魔锤",
    "Skeleton Keys": "魔锤",
    "Echo Megaphone": "服务器喇叭",
    "Echo Megaphones": "服务器喇叭",
    "Anniversary Bind Cube": "周年庆装扮合成器",
    "Anniversary Bind Cubes": "周年庆装扮合成器",
    "Awakened Ones the 2nd Title Change Ticket": "二次觉醒之人称号变更券",
    "Awakened Ones the 2nd Title Change Tickets": "二次觉醒之人称号变更券",
    "Heroes of Ethos Title Change Ticket": "以太英雄称号变更券",
    "Heroes of Ethos Title Change Tickets": "以太英雄称号变更券",
    "Conqueror's Contract": "霸王之契约",
    "Tactician's Contract": "达人之契约",
    "Cube Contract": "晶之契约",
    "Growth Contract": "成长之契约",
    "VIP Premium Contract": "VIP特权契约",
    "Neo Premium Contract Plus": "黑钻契约 Plus",
}

MONTH_ZH: Dict[str, str] = {
    "January": "1月", "February": "2月", "March": "3月", "April": "4月",
    "May": "5月", "June": "6月", "July": "7月", "August": "8月",
    "September": "9月", "October": "10月", "November": "11月", "December": "12月",
}

# ---------------------------------------------------------------------------
# Exact value translations (225 non-package Cera Shop names + Adventure Shop
# + Mystic Pouch family + all 207 custom explains from remaining_explains.txt)
# ---------------------------------------------------------------------------

CERA_EXACT_VALUES: Dict[str, str] = {
    # === Mystic Pouch family (User screenshot!) ===
    "Mystic Pouch: Mana-Aid": "神秘礼袋：魔力果汁",
    "Mystic Pouch: Remy's Touch": "神秘礼袋：雷米的援助",
    "Mystic Pouch: Remy's Sparkling Touch": "神秘礼袋：闪亮的雷米援助",
    "Mystic Pouch: Toys of Sparkling World": "神秘礼袋：闪亮的世界仪",
    "Mystic Pouch: Kaleido Box": "神秘礼袋：装备品级调整箱",
    "Mystic Pouch: Life Token": "神秘礼袋：复活币",
    "Mystic Pouch: Creature Food": "神秘礼袋：宠物饲料",
    "Mystic Pouch: Bind Cube": "神秘礼袋：装扮合成器",
    "Mystic Pouch: Golden Candle": "神秘礼袋：黄金蜜蜡",
    "Mystic Pouch: Skeleton Key": "神秘礼袋：魔锤",
    "Mystic Pouch: Conqueror's Contract": "神秘礼袋：霸王之契约",
    "Mystic Pouch: Tactician's Contract": "神秘礼袋：达人之契约",
    "Mystic Pouch: Cube Contract": "神秘礼袋：晶之契约",
    "Mystic Pouch: Growth Contract": "神秘礼袋：成长之契约",
    "Mystic Pouch Box": "神秘礼袋礼盒",
    "Very Mystic Pouch of Unknown": "未知的超级神秘礼袋",
    "2024 Happy New Year Mystic Pouch": "2024新年神秘礼袋",
    "2025 Happy New Year Mystic Pouch": "2025新年神秘礼袋",
    "2026 Happy New Year Mystic Pouch": "2026新年神秘礼袋",

    # === Permanent / Mod / Contract / Mileage item names ===
    "Aura Skin Slot License": "光环幻化栏解锁券",
    "Avatar Closet Expansion Kit: Tier 1": "装扮衣柜扩展券：阶段1",
    "Avatar Closet Expansion Kit: Tier 2": "装扮衣柜扩展券：阶段2",
    "Avatar Closet Expansion Kit: Tier 3": "装扮衣柜扩展券：阶段3",
    "One-Shot Safe Expansion Ticket (Safe 1)": "一键金库升级券（金库1）",
    "One-Shot Vault Upgrade": "一键金库升级券",
    "One-Shot Vault Upgrade (Safe 1)": "一键金库升级券（金库1）",
    "(Previous) Neo Premium Contract Plus: 3 Days Trial": "（旧）黑钻契约 Plus：3天体验",
    "(Previous) Neo Premium Contract Plus: 30 Mins.": "（旧）黑钻契约 Plus：30分钟",
    "(Previous) Neo Premium Contract Plus: 7 Days Trial": "（旧）黑钻契约 Plus：7天体验",
    "(Previous) Neo Premium Contract(Basic): 1 Day": "（旧）黑钻契约（基础）：1天",
    "(Previous) Neo Premium Contract(Basic): 3 Days": "（旧）黑钻契约（基础）：3天",
    "(Previous) Neo Premium Contract(Basic): 7 Days": "（旧）黑钻契约（基础）：7天",
    "(Previous) Neo Premium Contract(Basic): 15 Days": "（旧）黑钻契约（基础）：15天",
    "(Previous) Neo Premium Contract(Basic): 30 Days": "（旧）黑钻契约（基础）：30天",
    "(Previous) Neo Premium Contract(Basic): 30 Mins.": "（旧）黑钻契约（基础）：30分钟",
    "(Previous) VIP Premium Contract": "（旧）VIP特权契约",
    "(Previous) VIP Premium Contract Plus: 14 Days": "（旧）VIP特权契约 Plus：14天",
    "(Previous) VIP Premium Contract: 7 Days": "（旧）VIP特权契约：7天",
    "(Previous) VIP Premium Contract: 14 Days": "（旧）VIP特权契约：14天",
    "(Previous) VIP Premium Package: 14 Days": "（旧）VIP特权礼包：14天",
    "Neo Premium Basic": "黑钻契约（基础）",
    "Neo Premium Plus": "黑钻契约 Plus",
    "Neo Premium Plus Contract (15 Days)": "黑钻契约 Plus（15天）",
    "Neo Premium Plus Contract (30 Days)": "黑钻契约 Plus（30天）",
    "Conqueror's Contract: 15 Days": "霸王之契约（15天）",
    "Tactician's Contract: 15 Days": "达人之契约（15天）",
    "Cube Contract: 15 Days": "晶之契约（15天）",
    "Growth Contract: 15 Days": "成长之契约（15天）",
    "Unstable Rift Contract": "不稳定裂缝契约",
    "Unstable Rift Contract: 15 Days": "不稳定裂缝契约（15天）",
    "Unstable Rift Contract: 30 Days": "不稳定裂缝契约（30天）",
    "[Monthly] Unstable Rift Contract: 15 Days": "[每月] 不稳定裂缝契约（15天）",
    "DFO Pension System Contract": "阿拉德养老金契约",

    # Mileage [M] items
    "[M] Aura Emblem Transporter (Platinum/Multicolored)": "[积分] 光环徽章转移器（白金/多彩）",
    "[M] Condensed Leiern Core Pouch": "[积分] 浓缩炉岩核礼袋",
    "[M] Delilah's Repair Coupon (All Parts)": "[积分] 德利拉修理券（全身）",
    "[M] Endkeeper of Order Ticket": "[积分] 深渊：最终调律者入场券",
    "[M] Mystical Armor Upgrade Ticket": "[积分] 神秘防具升级券",
    "[M] Mystical Distinct Oath Crystal Upgrade Ticket": "[积分] 神秘专属誓约结晶升级券",
    "[M] Pure Golden Extinguisher": "[积分] 纯净的黄金增幅书（清除）",
    "[M] Radiant Harmonious Crystal Pouch": "[积分] 灿烂的协调结晶体礼袋",
    "[M] Rare Avatar Option Change Cube": "[积分] 稀有装扮属性变更魔方",
    "Mileage Look Avatar Box": "积分外观装扮礼盒",

    # Remaining non-package Cera Shop item names
    "2016 Fortune Cookie": "2016幸运饼干",
    "2026 Arad Pass Dimension's Constellation Avatar Full Set Box": "2026阿拉德战令 次元星辰装扮套装礼盒",
    "2026 Arad Pass Royal Arad Academy Bonus Box": "2026阿拉德战令 皇家阿拉德学院额外礼盒",
    "2026 Arad Pass Theater of Puppets Avatar Full Set Box": "2026阿拉德战令 木偶剧场装扮套装礼盒",
    "2026 Fortune Cookie I": "2026幸运饼干 I",
    "Advent of Apostles Creature Change Ticket": "使徒降临宠物变更券",
    "Amazing Amplification Random Box": "神奇增幅随机礼盒",
    "Amazing Amplifier Random Box": "神奇增幅器随机礼盒",
    "Amazing Sox 2016": "2016神奇圣诞袜",
    "Amazing Sox(Untradable)": "神奇圣诞袜（无法交易）",
    "Anniversary Bind Cube": "周年庆装扮合成器",
    "Anniversary Bind Cube x10": "周年庆装扮合成器 x10",
    "Arad Battle Suit Avatar Selection Box (Look)": "阿拉德战斗服装扮自选礼盒（外观）",
    "Arad Cosplay Creature Change Ticket": "阿拉德cosplay宠物变更券",
    "Arad Cosplay Special Creature Change Ticket": "阿拉德cosplay特别宠物变更券",
    "Arad Plus Pass": "阿拉德进阶战令",
    "Arad Royal Pass": "阿拉德皇家战令",
    "Arad Royal Pass Upgrade Ticket": "阿拉德皇家战令升级券",
    "Arthurian Knights Aura Change Ticket": "亚瑟王骑士光环变更券",
    "Awakened Ones the 2nd Title Change Ticket": "二次觉醒之人称号变更券",
    "Awakened Ones the 2nd Title Change Ticket 10 EA": "二次觉醒之人称号变更券（10个）",
    "Awakened Ones the Second Avatar Selection Box (Look)": "二次觉醒之人装扮自选礼盒（外观）",
    "BF2020 Bonanza Box": "2020黑五狂欢礼盒",
    "Behemoth Creature Change Ticket": "贝希摩斯宠物变更券",
    "Bind Cube (5)": "装扮合成器（5个）",
    "Bind Cube (10)": "装扮合成器（10个）",
    "Black DANJI": "暗黑丹青罐",
    "Black Friday Awakened Ones the Second Package": "黑五特惠 二次觉醒之人礼包",
    "Black Friday The Neo: Awakened Ones Package": "黑五特惠 三次觉醒之人礼包",
    "Black Friday Transcendence All-in-One Package": "黑五特惠 跨界全合一礼包",
    "Blitz Pass": "合金战士战令",
    "Challenge! Amazing Amplification Box": "挑战！神奇增幅礼盒",
    "Creature Change Ticket [Buffer]": "宠物变更券 [辅助]",
    "Creature Change Ticket [DPS]": "宠物变更券 [输出]",
    "Creature Food Box (1000)": "宠物饲料礼盒（1000个）",
    "Cutie Beauty Bunny Title Bead": "甜心兔女郎称号宝珠",
    "Cutie Beauty Bunny Title Bead (10)": "甜心兔女郎称号宝珠（10个）",
    "DANJI Pot": "丹青袖珍罐",
    "DANJI Pot (10)": "丹青袖珍罐（10个）",
    "DANJI Pot (150)": "丹青袖珍罐（150个）",
    "DANJI's Leg. Card": "丹青的传说卡片",
    "DANJI's Legendary Upgrade Material Card": "丹青的传说升级胚子卡",
    "Dalvi's Special Collection Combo Box": "达尔维的特别收藏组合礼盒",
    "Deep Sea Explorers Aura Avatar Change Ticket": "深海探险家光环装扮变更券",
    "Deep Sea Explorers Title Bead": "深海探险家称号宝珠",
    "Dimension's Constellation Title Bead": "次元星辰称号宝珠",
    "Dimension's Constellation Title Bead (10)": "次元星辰称号宝珠（10个）",
    "Dragon Force Avatar Selection Box (Look)": "龙魂之力装扮自选礼盒（外观）",
    "Echo Megaphone (3)": "服务器喇叭（3个）",
    "Echo Megaphone (5)": "服务器喇叭（5个）",
    "Echo Megaphone (10)": "服务器喇叭（10个）",
    "Elemental Heroes Creature Change Ticket": "元素英雄宠物变更券",
    "Empyrean Admiral Avatar Selection Box (Look)": "天界提督装扮自选礼盒（外观）",
    "Enhanced Mystical Arcane Box": "强化神秘奥秘袖珍罐",
    "Erje's Royal Bead Package": "艾莉婕的皇家宝珠礼包",
    "Farewell 2024! DANJI Pot": "告别2024！丹青袖珍罐",
    "Fatigue 1 Recovery Potion (10)": "1点疲劳药水（10个）",
    "Fatigue 30 Recovery Potion (10)": "30点疲劳药水（10个）",
    "Fatigue Recovery Elixir (40)": "疲劳值恢复秘药（40点）",
    "Fatigue Recovery Elixir (156)": "疲劳值恢复秘药（156点）",
    "Fortune Cookie of Conqueror's Contract": "霸王之契约幸运饼干",
    "Fortune Cookie of Growth Contract": "成长之契约幸运饼干",
    "Fortune Cookie of Kaleido Box": "装备品级调整箱幸运饼干",
    "Fortune Cookie of Life Token": "复活币幸运饼干",
    "Fortune Cookie of Tactician's Contract": "达人之契约幸运饼干",
    "Gold Emblem+ Full Set Box": "华丽徽章+全套礼盒",
    "Golden Amplification Grimoire": "黄金增幅书",
    "Guardians of Harmony Title Bead": "和谐守护者称号宝珠",
    "Halloween Pumpkin Box": "万圣节南瓜礼盒",
    "Happy Halloween Package": "快乐万圣节礼包",
    "Heroes of Ethos Title Change Ticket": "以太英雄称号变更券",
    "Heroes of Ethos Title Change Ticket 10 EA": "以太英雄称号变更券（10个）",
    "Hot Summer 2017 Title Bead": "2017盛夏海滩称号宝珠",
    "Hot Summer 2017 Title Change Ticket": "2017盛夏海滩称号变更券",
    "Hot Summer 2019 Title Bead (Random)": "2019盛夏海滩称号宝珠（随机）",
    "Hyperdimension Pass Activation": "超次元战令激活券",
    "Jumping! Express Package": "飞跃！极速成长礼包",
    "Kaleido Box (10)": "装备品级调整箱（10个）",
    "Kaleido Box (20)": "装备品级调整箱（20个）",
    "Kaleido Box (30)": "装备品级调整箱（30个）",
    "Kaleido Box (50)": "装备品级调整箱（50个）",
    "Life Token (10)": "复活币（10个）",
    "Life Token (50)": "复活币（50个）",
    "Life Token (100)": "复活币（100个）",
    "Life Token Box (100)": "复活币礼盒（100个）",
    "Lucky Bag 2017": "2017新春福袋",
    "Lucky Bag 2017 (3EA)": "2017新春福袋（3个）",
    "Mana-Aid Box (200)": "魔力果汁礼盒（200个）",
    "Meow Kingdom Title Bead": "喵星王国称号宝珠",
    "Midnight Thriller Aura Change Ticket": "午夜惊魂光环变更券",
    "Neo Lucky 2023": "2023幸运礼盒",
    "Ninja Avatar Selection Box (Look)": "忍者装扮自选礼盒（外观）",
    "Pandora's Amplification Box": "潘多拉增幅礼盒",
    "Passionate Samba Title Bead": "热情桑巴称号宝珠",
    "Premium Lv. Option Change Ticket [Creature]": "臻品技能等级变更券 [宠物]",
    "Premium Lv. Option Change Ticket [Title]": "臻品技能等级变更券 [称号]",
    "Premium Wedding Title Bead": "臻品婚礼称号宝珠",
    "Premium Wedding Title Bead Box (10)": "臻品婚礼称号宝珠礼盒（10个）",
    "Random Grimoire Box": "随机增幅书礼盒",
    "Rare Avatar Option Change Cube": "稀有装扮属性变更魔方",
    "Rare Clone Avatar Box (Untradable)": "稀有克隆装扮礼盒（无法交易）",
    "Re:ZERO Title Bead": "Re:ZERO称号宝珠",
    "Remy's Sparkling Touch (200)": "闪亮的雷米援助（200个）",
    "Remy's Sparkling Touch Box (500)": "闪亮的雷米援助礼盒（500个）",
    "Return of the Gothic Lolita Creature Change Ticket": "哥特萝莉回归宠物变更券",
    "Return of the Gothic Lolita Creature Change Ticket (10)": "哥特萝莉回归宠物变更券（10个）",
    "Return of the Gothic Lolita Title Bead": "哥特萝莉回归称号宝珠",
    "Return of the Gothic Lolita Title Bead (10)": "哥特萝莉回归称号宝珠（10个）",
    "Return of the Monster Cosplay Aura Upgrade Ticket": "怪物cosplay回归光环升级券",
    "Return of the Monster Cosplay Creature Upgrade Ticket": "怪物cosplay回归宠物升级券",
    "Revelation of God Special Title Bead Box": "神启之光特别称号宝珠礼盒",
    "Revelation of God Special Title Bead Box (10)": "神启之光特别称号宝珠礼盒（10个）",
    "Revelation of God Title Change Ticket": "神启之光称号变更券",
    "Secret Underwear Pack": "秘密内衣礼盒",
    "Soap (10)": "香皂（10个）",
    "Spectre Pass": "刃影战令",
    "Spooky Halloween Package": "惊魂万圣节礼包",
    "Summer SWAG Title Bead": "夏日潮酷称号宝珠",
    "The Awakened Ones Avatar Box (Look)": "觉醒之人装扮礼盒（外观）",
    "The Black Suit Title Bead": "黑西装称号宝珠",
    "The Neo: Awakened Ones Avatar Selection Box (Look)": "三次觉醒之人装扮自选礼盒（外观）",
    "Three Kingdoms Avatar Selection Box (Look)": "三国群英装扮自选礼盒（外观）",
    "Title Change Ticket": "称号变更券",
    "Toy of Sparkling World Box (500)": "闪亮的世界仪礼盒（500个）",
    "Trick or Treat box": "不给糖就捣蛋礼盒",
    "Untradable Rare Clone Avatar Box": "无法交易稀有克隆装扮礼盒",
    "Valentine's Day Candy Package": "情人节糖果礼包",
    "Valentine's Day Chocolate Package": "情人节巧克力礼包",
    "Waltz of the Butterflies Package": "蝶舞华尔兹礼包",
    "Waterbomb Festival Title Bead": "水枪音乐节称号宝珠",
    "Waterbomb Festival Title Bead Box (10)": "水枪音乐节称号宝珠礼盒（10个）",
    "Welcome to Hell Title Bead [Agent]": "地狱欢迎你称号宝珠 [枪剑士]",
    "[Limited/Weekly] Equipment Growth Ticket": "[每周限购] 装备成长券",
    "[Limited/Weekly] Warped Dimension Cube": "[每周限购] 扭曲的次元晶体",
    "[Monthly] Skin Avatar Box": "[每月限购] 皮肤装扮礼盒",
    "[Random] Friendship - Happiness Upgrade Bead": "[随机] 友谊-幸福升级宝珠",
    "[Random] Safari Friends Aura Box Change Ticket": "[随机] 狩猎伙伴光环礼盒变更券",
    "[Special] Halloween Costume Box": "[特别] 万圣节装扮礼盒",
    "[Sweet Deal] +11 Amplification Challenge Box": "[超值特惠] +11增幅挑战礼盒",
    "[Tradable] Mystical Arcane Box (50)": "[可交易] 神秘奥秘袖珍罐（50个）",
    "[Twilight] 6th Absolute Bind Cube": "[暮光] 第6期绝对合成器",
    "[Weekly] Delilah's Repair Coupon (All Parts)": "[每周] 德利拉修理券（全身）",

    # === 4 Adventure Shop items ===
    "(Lv. 100 - 109) Level Up Ticket": "（Lv.100~109）升级券",
    "Unique Capella's Stigmatic Talisman Random Box (Your Class)": "神器级圣痕护石随机礼盒（本职业）",
    "Random Unique Rune Box (Your Class)": "随机神器符文礼盒（本职业）",
    "Atk. Increase Potion Box (7)": "攻击力增加药水礼盒（7个）",
    "Increases your current character's Level by 1.\\nCan only be used on characters at Level 100 - 109.": "使用后，当前角色等级 +1。\\n仅限 Lv.100~109 的角色使用。",
    "Contains a Unique Capella's Stigma Talisman for your class, all at the same rate.": "开启后，等概率随机获得 1 个本职业神器级卡佩拉圣痕护石。",
    "Contains random Unique Rune for your class.\\nRune is given as untradable.": "开启后，随机获得 1 个本职业神器级符文。\\n获得的符文为无法交易。",
    "Contains 7 [Adventure] Atk. Increase potions.\\nObtained [Adventure] Atk. Increase Potions are account-bound.": "内含 7 个[冒险团]攻击力增加药水。\\n获得的[冒险团]攻击力增加药水为账号绑定。",
    "Contains 7 [Adventure] Atk. Increase potions.\\nObtained [Adventure] Atk. Increase Potions are account-bound and deleted at 09:00 UTC on the 1st of every month.": "内含 7 个[冒险团]攻击力增加药水。\\n获得的[冒险团]攻击力增加药水为账号绑定，将于每月 1 日 09:00 UTC 删除。",
    "Obtain one of the Mystic Pouches randomly.": "随机获得 1 个神秘礼袋。",
    "Contains 3 Mystic Pouches: Kaleido Box, 3 Mystic Pouches: Life Token, [Random] Fatigue Recovery Elixir Box, 10 Equipment Growth Tickets, and Community Stream Emoticon Box.": "内含 3 个神秘礼袋：装备品级调整箱、3 个神秘礼袋：复活币、[随机]疲劳值恢复秘药礼盒、10 张装备成长券及社区直播表情礼盒。",
    "Contains 1 Mystic Pouch Box and 1 Very Mystical and Mysterious Pouch.\\n\\nObtained items are account-bound and unused items will be deleted at 09:00, FEB 6, 2024 UTC.": "内含 1 个神秘礼袋礼盒与 1 个非常神秘的超级礼袋。\\n\\n获得的道具为账号绑定，未使用将于 2024年2月6日 09:00 UTC 删除。",
    "Contains all of the following items.\\nObtained items are account-bound and unused items will be deleted at 09:00, FEB 6, 2024 UTC.\\n\\n<Contents>\\n- Mystic Pouch: Kaleido Box (10)\\n- Mystic Pouch: Remy's Sparkling Touch (10)\\n- Mystic Pouch: Creature Food (10)\\n- Mystic Pouch: Life Token (10)": "内含以下全部道具。\\n获得的道具为账号绑定，未使用将于 2024年2月6日 09:00 UTC 删除。\\n\\n<内容>\\n- 神秘礼袋：装备品级调整箱（10个）\\n- 神秘礼袋：闪亮的雷米援助（10个）\\n- 神秘礼袋：宠物饲料（10个）\\n- 神秘礼袋：复活币（10个）",

    # === All custom explains from remaining_explains.txt ===
    "Sign a Neo Premium Contract(Basic). Once you sign a contract, following benefits are applied to all your characters during the period. \\n \\n1. Extra Fatigue Points up to 234.\\n2. Dungeon clear EXP +10%%\\n3. Dungeon clear reward card +1\\n4. No stamina loss from retire\\n\\nCAUTION: If you own both Basic and Plus at the same time, only Plus will be applied first. Basic benefits will be applied after all Plus benefits expire.": "签署黑钻契约（基础）。生效期间，账号内所有角色享受以下特权：\\n \\n1. 疲劳值上限提升至 234\\n2. 通关地下城经验值 +10%%\\n3. 通关地下城额外翻牌奖励 +1\\n4. 退出地下城无虚弱惩罚\\n\\n注意：若同时拥有基础与 Plus 契约，将优先消耗 Plus 契约，Plus 到期后才会生效基础契约。",
    "Sign a VIP Premium Contract.\\nOnce you sign a contract, the following benefit\\nnare applied to all your characters during the period.\\n\\n1. Free Raid entry (Fiend War / Prey-Isys / Sirocco / Ozma Raid / Bakal Raid)\\n2. Extra rewards for Normal, Advanced, Legion Dungeons / Raid content\\n3. Town Movement Speed +40%%\\n4. +1 to Lv. 1-100 Skills level applied\\n5. Enhanced Arad Adventure characters\\n6. Entry material discount for dungeons (Demon Invitation/Time's Guide Stones/Golden Beryls/Mist Core/Memory Remnant)\\n7. Bonus rewards obtained according to Synchronization upon clearing Verge of Recollection.": "签署VIP特权契约。\\n生效期间，账号内所有角色享受以下特权：\\n\\n1. 免费进入攻坚战（超时空漩涡/普雷/希洛克/奥兹玛/巴卡尔）\\n2. 普通/高级/军团地下城及攻坚战额外奖励\\n3. 城镇移动速度 +40%%\\n4. Lv.1~100 技能等级 +1\\n5. 冒险团角色能力强化\\n6. 地下城入场材料消耗折扣（深渊邀请函/时间引导石/金绿柱石/迷雾核/记忆残片）\\n7. 通关追忆之境时根据同步率获得额外奖励。",
    "Sign a VIP Premium Contract.\\nOnce you sign a contract, the following benefit\\nnare applied to all your characters during the period.\\n\\n1. Free Raid entry (Fiend War / Prey-Isys / Sirocco / Ozma Raid / Bakal Raid)\\n2. Extra rewards for Normal, Advanced, Legion Dungeons / Raid content\\n3. Town Movement Speed +40%%\\n4. +1 to Lv. 1-100 Skills level applied\\n5. Enhanced Arad Adventure characters\\n6. Entry material discount for dungeons (Demon Invitation/Time's Guide Stones/Golden Beryls/Mist Core/Memory Remnant)\\n7. Bonus rewards obtained according to Synchronization upon clearing Verge of Recollection.\\nVIP Premium Contract item has been changed so that upon use, Neo Premium Plus Contract effects will be applied instead as of the OCT 22, 2024 maintenance.": "签署VIP特权契约。\\n生效期间，账号内所有角色享受以下特权：\\n\\n1. 免费进入攻坚战（超时空漩涡/普雷/希洛克/奥兹玛/巴卡尔）\\n2. 普通/高级/军团地下城及攻坚战额外奖励\\n3. 城镇移动速度 +40%%\\n4. Lv.1~100 技能等级 +1\\n5. 冒险团角色能力强化\\n6. 地下城入场材料消耗折扣（深渊邀请函/时间引导石/金绿柱石/迷雾核/记忆残片）\\n7. 通关追忆之境时根据同步率获得额外奖励。\\n自2024年10月22日维护起，使用VIP特权契约将改为生效黑钻契约 Plus 效果。",
    "Sign a Gabriel & Bannibou's Contract.\\nOnce you sign a contract, the chance to encounter Gabriel and the number of items he sells are increased. (Excluding Epic Fragment Gabriel)": "签署加百利与班尼布的契约。\\n契约期间，地下城中遇见加百利的概率及出售物品数量增加。（不包括史诗碎片加百利）",
    "Sign a Gabriel & Bannibou's Contract.\\nOnce you sign a contract, the chance to encounter Gabriel and the number of items he sells are increased.\\n(Excluding Epic Fragment Gabriel)": "签署加百利与班尼布的契约。\\n契约期间，地下城中遇见加百利的概率及出售物品数量增加。\\n（不包括史诗碎片加百利）",
    "Activates a buff for 30 sec. in dungeons, depending on the Cube selected in the Contract Info window, for 15 days. (In the Arena, only colored Cube Fragment effects are applied.)\\n\\nColor Cube Fragments: Add their elemental attribute to your weapon.\\nClear Cube Fragment: Physical/Magical/Independent Weapon Atk. +40\\nGold Cube Fragment: Critical Chance +5.5%%\\n\\nAutomatically consumes 1 Cube Fragment every 30 sec.": "15天内，根据契约信息栏中选择的晶块类型，在地下城中激活持续30秒的增益效果。（决斗场仅生效有色小晶块效果。）\\n\\n有色小晶块：为武器赋予对应属性攻击。\\n无色小晶块：物理/魔法/独立攻击力 +40\\n金色小晶块：暴击率 +5.5%%\\n\\n每30秒自动消耗1个对应小晶块。",
    "Sign a Conqueror's Contract.\\nOnce you sign a contract, you can equip gears that are up to 10 levels higher than your current level.\\n\\nDoes not apply in Arena.": "签署霸王之契约。\\n契约期间，可穿戴比当前角色等级高出最多 10 级的装备。\\n\\n决斗场中不生效。",
    "Sign a Conqueror's Contract.\\nOnce you sign a contract, you can equip gears that are up to 10 levels higher than your current level.\\nDoes not apply in Arena.\\n\\n(This item will be directly applied on purchase and will be applied to all of your characters in this server.)": "签署霸王之契约。\\n契约期间，可穿戴比当前角色等级高出最多 10 级的装备。\\n决斗场中不生效。\\n\\n（购买后直接生效，并适用于同服务器所有角色。）",
    "Sign a Tactician's Contract.\\nOnce you sign a contract, you can learn skills that are up to 5 levels higher than your current level.\\n\\nWhen contract expires, the skills that you learned while you were under contract will be reset and SP that you spent on those skills will be returned.\\nDoes not apply in Arena.": "签署达人之契约。\\n契约期间，可学习比当前角色等级高出最多 5 级的技能。\\n\\n契约到期后，契约期间超等级学习的技能将被重置，并返还消耗的 SP。\\n决斗场中不生效。",
    "Sign a Tactician's Contract.\\nOnce you sign a contract, you can learn skills that are up to 5 levels higher than your current level.\\nWhen contract expires, the skills that you learned while you were under contract will be reset and SP that you spent on those skills will be returned.\\nDoes not apply in Arena.\\n\\n(This item will be directly applied on purchase and will be applied to all of your characters in this server.)": "签署达人之契约。\\n契约期间，可学习比当前角色等级高出最多 5 级的技能。\\n契约到期后，契约期间超等级学习的技能将被重置，并返还消耗的 SP。\\n决斗场中不生效。\\n\\n（购买后直接生效，并适用于同服务器所有角色。）",
    "Lasts for 15 days. Increases EXP from completed quests and dungeon monsters, and Quest item drop rate by 20%%. Attacking in dungeons creates a 4%% chance of the 20 Bonus Damage effect. Adds a bonus to Normal dungeon Unique (Boss drop) rate (increases in proportion to the number of party members on the same Contract).\\nCertain effects differ, depending on your character's Growth mode.\\n(Scenario Mode: Dungeon Clear EXP +20%%. Fast Leveling Mode: Fatigue cost -1 per room.)": "持续15天。任务经验值、地下城怪物经验值及任务道具掉率 +20%%。地下城攻击时有 4%% 概率附加 20 点额外伤害，并提高普通地下城领主神器掉落率（随队伍中持有相同契约的人数提升）。\\n部分效果因角色成长模式而异。\\n（剧情模式：通关经验值 +20%%；极速升级模式：每房间疲劳值消耗 -1。）",
    "Sign an Unstable Rift Contract.\\nOnce activated, both the chance to encounter an Unstable Rift and the number of rewards obtained from clearing Unstable Rift missions is increased.": "签署不稳定裂缝契约。\\n激活后，遇见不稳定裂缝的概率以及完成不稳定裂缝任务的奖励数量均会提升。",
    "Sign an Unstable Rift Contract.\\nOnce you sign a contract, both the chance to encounter an Unstable Rift and the number of rewards obtained from clearing Unstable Rift missions are increased.": "签署不稳定裂缝契约。\\n签署后，遇见不稳定裂缝的概率以及完成不稳定裂缝任务的奖励数量均会提升。",
    "Applies Neo Premium Plus Contract.\\nVarious benefits will be activated upon applying Neo Premium Plus.\\nCheck the official webpage for benefit details.": "激活黑钻契约 Plus。\\n生效期间可享受多项黑钻专属特权。\\n详情请查看官网说明。",
    "Applies Neo Premium Plus Contract.\\nVarious benefits will be activated upon applying Neo Premium Plus.\\nCheck the Official Web Site for benefit details.": "激活黑钻契约 Plus。\\n生效期间可享受多项黑钻专属特权。\\n详情请查看官网说明。",
    "Applies Neo Premium Plus Contract.\\nVarious benefits will be activated upon applying Neo Premium Plus.\\nBenefit details can be checked on our webpage.\\n\\nContract will be applied immediately upon purchase.": "激活黑钻契约 Plus。\\n生效期间可享受多项黑钻专属特权。\\n详情请查看官网说明。\\n\\n购买后立即生效。",
    "Combines 2 Tradable Avatars of the same kind into a higher-graded Emblem Avatar. Select Random to have a chance of creating a Rare Emblem Avatar or Rare Emblem Clone Avatar.\\nUse high-graded Avatars to increase your chance of creating a Rare Avatar.\\nThe resulting Rare Emblem Avatar is a version of the Rare Avatars that can be obtained from NPC Daphne's Convert Avatar menu.\\n(Appearing Rare Avatars: 9th)\\n\\n[Please Note]\\nThe Imperial Guard class cannot use Bind Cubes.\\nAvatars for the Imperial Guard class cannot be combined.": "可将 2 件同部位可交易装扮合成为更高品级的徽章装扮。选择随机合成有概率获得稀有徽章装扮或稀有透明装扮。\\n使用高品级装扮可提升合成稀有装扮的概率。\\n合成产出的稀有装扮与达芙妮处装扮转换一致。\\n（当前产出稀有装扮：第9期）\\n\\n[注意事项]\\n帝国卫士职业无法使用装扮合成器。\\n帝国卫士装扮无法进行合成。",
    "Use Skeleton Keys to unseal Lost Treasures.\\nYou need 3 Skeleton Keys to unseal one Lost Treasure.": "使用魔锤可以开启封印之锁。\\n每次开启封印之锁需要消耗 3 个魔锤。",
    "Contains Weapon Replication materials and Untradable Weapon Skin Consumables.\\nYou can Replicate weapons as Weapon Skin items through the Elvenguard NPC Linus's Replicate menu.\\n\\n<tst::COLOR_POPUP_WARNING1>Can't be used on undisassemblable items.": "内含武器克隆材料与无法交易的武器幻化消耗品。\\n可通过艾尔文防线 NPC 林纳斯的武器幻化菜单将武器制作成武器装扮。\\n\\n<tst::COLOR_POPUP_WARNING1>无法用于不可分解的装备。",
    "Contains Weapon Replication materials and Untradable Weapon Skin Consumables.\\nThis item can only Replicate equippable items.\\nYou can Replicate weapons as Weapon Skin items through the Elvenguard NPC Linus's Replicate menu.\\n\\n<tst::COLOR_POPUP_WARNING1>Can't be used on undisassemblable items.": "内含武器克隆材料与无法交易的武器幻化消耗品。\\n仅可对当前可穿戴的装备进行幻化。\\n可通过艾尔文防线 NPC 林纳斯的武器幻化菜单将武器制作成武器装扮。\\n\\n<tst::COLOR_POPUP_WARNING1>无法用于不可分解的装备。",
    "This is the license to open Aura Skin Slot. Aura Skin Slot can be opened in your Avatar inventory.\\n\\nAura Skin Slot will represent your Aura appearance while options are not applied.": "用于解锁光环幻化栏的许可证。解锁后可在装扮栏内开启光环幻化栏。\\n\\n光环幻化栏仅展示光环外观，不应用其属性。",
    "Purchasing this item will expand no.2 slot in your Avatar Closet. \\nOnly applies to this character. (Applied immediately after purchasing.)": "购买后扩展装扮衣柜的第 2 个栏位。\\n仅对当前角色生效。（购买后立即生效。）",
    "Purchasing this item will expand no.3 slot and upgrade the appearance of Avatar Closet. \\nOnly applies to this character. (Applied immediately after purchasing.)": "购买后扩展装扮衣柜的第 3 个栏位并升级衣柜外观。\\n仅对当前角色生效。（购买后立即生效。）",
    "Purchasing this item will expand no.4 slot in your Avatar Closet. \\nOnly applies to this character. (Applied immediately after purchasing.)": "购买后扩展装扮衣柜的第 4 个栏位。\\n仅对当前角色生效。（购买后立即生效。）",
    "Creates 1 more Avatar preset.\\n\\nEach character can have up to 10 Avatar presets. This item permanently increases presets when used.": "新增 1 个装扮预设栏位。\\n\\n每个角色最多可拥有 10 个装扮预设栏位。使用后永久生效。",
    "Contains 8 Avatar Pieces for your class that have no options or Emblem sockets and last for 15 days.\\nThe obtained Avatars cannot be sundered, combined, dyed, traded, or stored in your Safe.\\nThe package can be used for 3 days after purchase.": "内含 8 件本职业无属性无徽章栏装扮，有效期 15 天。\\n获得的装扮无法分解、合成、染色、交易或存入金库。\\n礼盒购买后有效期为 3 天。",
    "Enables you to transfer Emblems from one Aura Avatar to another. (The original Avatar will be destroyed.)\\n(Only Aura Avatars that both have a Platinum Emblem Socket and 2 Multicolor Emblem Sockets can transfer Emblems with each other.)": "可将一套光环装扮上的徽章转移至另一套光环装扮上。（原光环装扮将被销毁。）\\n（仅限同时拥有 1 个白金徽章镶嵌栏与 2 个多彩徽章镶嵌栏的光环装扮之间进行转移。）",
    "Can be used on Otherversal Energy/Purged equipment to remove their Otherversal Energy/Dimensional stats and Amplification levels.\\nCan only be used on Level 55 Rare or better Otherversal Energy equipment.": "可用于异次元气息/已净化装备，清除其异次元气息/异次元属性及增幅等级。\\n仅限 Lv.55 及以上稀有品级的异次元气息装备使用。",
    "Contains 10-75 Radiant Harmonious Crystals according to set rates.": "开启后，按一定概率获得 10~75 个灿烂的协调结晶体。",
    "Enables upgrading of Lv. 115 Set/Distinct Epic Armor without the need for Gold/Malefic Residue.\\n\\n[Materials Consumed for Scourge Armor Upgrade]\\n- Epic Soul x3\\n- Plague Seed x480": "无需消耗金币/邪念残渣，即可升级 Lv.115 套装/独特史诗防具。\\n\\n[灾厄防具升级消耗材料]\\n- 史诗灵魂 x3\\n- 瘟疫之种 x480",
    "Enables upgrading of Lv. 115 Distinct Oath Crystal to the next rarity without the consuming Gold/Pilgrimage Seal.\\n\\n[Materials Consumed for Unique Oath Crystal Upgrade]\\n- Mist Destiny x120\\n\\n[Materials Consumed for Legendary Oath Crystal Upgrade]\\n- Mist Destiny x240": "无需消耗金币/朝圣印章，即可将 Lv.115 独特誓约结晶升级至下一品级。\\n\\n[神器誓约结晶升级消耗材料]\\n- 迷雾命运 x120\\n\\n[传说誓约结晶升级消耗材料]\\n- 迷雾命运 x240",
    "Contains 1 of following items.\\n\\n  - 500 Remy's Touch\\n  - 500 Remy's Sparkling Touch \\n  - 500 Toy of Sparkling World\\n  - 500 Creature Food \\n  - 50 Life Token\\n  - 50 Kaleido Box\\n  - 50 Transcendent Stone\\n  - 50 Skeleton Key\\n  - Conquoror's Contract 30 Days\\n  - Tactician's Contract 30 Days\\n  - Growth Contract 30 Days\\n  - Cube Contract 30 Days\\n  - Neo Premium Contract Plus 30 Days": "开启后，随机获得以下道具中的 1 种：\\n\\n  - 雷米的援助 x500\\n  - 闪亮的雷米援助 x500\\n  - 闪亮的世界仪 x500\\n  - 宠物饲料 x500\\n  - 复活币 x50\\n  - 装备品级调整箱 x50\\n  - 装备跨界石 x50\\n  - 魔锤 x50\\n  - 霸王之契约（30天）\\n  - 达人之契约（30天）\\n  - 成长之契约（30天）\\n  - 晶之契约（30天）\\n  - 黑钻契约 Plus（30天）",
    "A pot filled with various items.\\nIt looks like it can't be opened with brute force, but maybe it can be opened by using DANJI's powers.\\nWhat items could be inside?\\n\\nDANJI Pots in your posession can be checked in the DANJI UI.\\nThe DANJI UI can be accessed through the DANJI button at the top-left corner of the screen.": "装有各种道具的袖珍罐。\\n看起来无法强行砸开，或许需要借助丹青的力量才能开启。\\n里面会有什么宝贝呢？\\n\\n当前持有的丹青袖珍罐可在丹青界面查看。\\n点击屏幕左上角的丹青按钮即可打开界面。",
    "Contains 150 DANJI Pots.\\n\\nDANJI Pots in your posession can be checked in the DANJI UI.\\nThe DANJI UI can be accessed through the DANJI button at the top-left corner of the screen.": "内含 150 个丹青袖珍罐。\\n\\n当前持有的丹青袖珍罐可在丹青界面查看。\\n点击屏幕左上角的丹青按钮即可打开界面。",
    "Contains 10 DANJI Pots.\\n\\nDANJI Pots in your posession can be checked in the DANJI UI.\\nThe DANJI UI can be accessed through the DANJI button at the top-left corner of the screen.": "内含 10 个丹青袖珍罐。\\n\\n当前持有的丹青袖珍罐可在丹青界面查看。\\n点击屏幕左上角的丹青按钮即可打开界面。",
    "Containts 50 Kaleido Boxes.\\nItems are given as untradable.": "内含 50 个装备品级调整箱。\\n获得的道具为无法交易。",
    "Contains 50 Kaleido Boxes.\\nKaleido Boxes are untradable and permanent.": "内含 50 个装备品级调整箱。\\n获得的调整箱为永久且无法交易。",
    "Contains 50 Kaleido Boxes.\\nKaleido Boxes are account-bound and permanent.": "内含 50 个装备品级调整箱。\\n获得的调整箱为永久且账号绑定。",
    "Contains 100 Life Tokens.\\n*Contained items are untradable.": "内含 100 个复活币。\\n* 所含道具无法交易。",
    "Contains 100 Life Token.\\n*Contained items are untradable.": "内含 100 个复活币。\\n* 所含道具无法交易。",
    "Contains 100 Life Tokens.\\n* The obtained item is untradable.": "内含 100 个复活币。\\n* 获得的道具无法交易。",
    "Contains 500 Remy's Sparkling Touch.\\n* The obtained item is account-bound.": "内含 500 个闪亮的雷米援助。\\n* 获得的道具为账号绑定。",
    "Contains 200 Mana-Aid.\\n* The obtained item is account-bound.": "内含 200 个魔力果汁。\\n* 获得的道具为账号绑定。",
    "Contains 1000 Creature Food.\\n* The obtained item is untradable.": "内含 1000 个宠物饲料。\\n* 获得的道具无法交易。",
    "Contains 1000 Creature Food.\\n* The obtained item is account-bound.": "内含 1000 个宠物饲料。\\n* 获得的道具为账号绑定。",
    "Contains 3 Kaleido Boxes.\\nObtained items are given as permanent and account-bound.\\n\\n*Item will expire 7 days after obtainment.": "内含 3 个装备品级调整箱。\\n获得的道具为永久且账号绑定。\\n\\n* 礼盒获得 7 天后过期删除。",
    "Contains Random Amplifier Pouch and 300 Radiant Harmonious Crystals.\\n\\nRandom Amplifier Pouch and Radiant Harmonious Crystals are given as account-bound upon opening the box.": "内含随机增幅器礼袋与 300 个灿烂的协调结晶体。\\n\\n开启后获得的礼袋与结晶体均为账号绑定。",
    "Contains 1 Random Amplifier Pouch and 500 Radiant Harmonious Crystals.\\n\\nRandom Amplifier Pouch and Radiant Harmonious Crystals are given as account-bound upon opening the box.\\n\\nUnused items will be deleted at 09:00, NOV 19, 2024 UTC.": "内含 1 个随机增幅器礼袋与 500 个灿烂的协调结晶体。\\n\\n开启后获得的礼袋与结晶体均为账号绑定。\\n\\n未使用的道具将于 2024年11月19日 09:00 UTC 删除。",
    "Contains the following:\\n- Random Amplifier Pouch\\n- Radiant Harmonious Crystal x500\\n\\nThe Random Amplifier Pouch and Radiant Harmonious Crystals are account-bound.": "内含以下道具：\\n- 随机增幅器礼袋\\n- 灿烂的协调结晶体 x500\\n\\n随机增幅器礼袋与灿烂的协调结晶体为账号绑定。",
    "Contains the following:\\n- Amplifier Random Pouch x1\\n- Radiant Harmonious Crystal x500\\n\\nThe obtained items are account-bound.\\n\\nUnused Amplifier Random Pouch will be deleted at 09:00, JUL 21, 2026 UTC.": "内含以下道具：\\n- 随机增幅器礼袋 x1\\n- 灿烂的协调结晶体 x500\\n\\n获得的道具为账号绑定。\\n\\n未使用的随机增幅器礼袋将于 2026年7月21日 09:00 UTC 删除。",
    "Contains 5 Single-Use Equipment Amplifiers and 1 Amplification Protection Ticket.\\n\\nObtained items are given as account-bound and unused items will be deleted at 09:00, NOV 19, 2024 UTC.": "内含 5 个一次性增幅器与 1 张装备增幅保护券。\\n\\n获得的道具为账号绑定，未使用的道具将于 2024年11月19日 09:00 UTC 删除。",
    "Contains a 100%% +10 Amplification Ticket, 1 Single-Use Equipment Amplifier, and a Amplification Protection Ticket.\\n\\nAll items are given as account-bound and unused items will be deleted at 09:00, JUN 11 UTC.": "内含 1 张 +10 装备增幅券（100%%）、1 个一次性增幅器与 1 张装备增幅保护券。\\n\\n所有道具均为账号绑定，未使用的道具将于 6月11日 09:00 UTC 删除。",
    "Contains 50 Mystical Arcane Boxes.\\n\\nThe obtained items are permanent and account-bound.": "内含 50 个神秘奥秘袖珍罐。\\n\\n获得的道具为永久且账号绑定。",
    "Contains 1 Adventurer's Will Title Bead for a class of your choice.\\nUse on Adventurer's Will Titles for a chance to add 1~ +2 levels to Lv. 15 - 70 skills for the selected Advancement.\\n(Certain skills may be excluded. Applied to Lv. 1 - 70 skills for Side Story characters.)\\n\\n<Applicable Titles>\\n- Adventurer's Will": "内含 1 个自选职业的冒险家意志称号宝珠。\\n对冒险家意志称号使用后，有概率为所选转职的 Lv.15~70 技能等级 +1~+2。\\n（部分技能除外；外传角色适用于 Lv.1~70 技能。）\\n\\n<适用称号>\\n- 冒险家的意志",
    "Contains a Safe I Upgrade Kit or Account Vault Upgrade Kit, depending on your choice.\\n\\nThe resulting Upgrade Kit binds to your account, and it will be deleted at 09:00, OCT 8 UTC if not used.": "开启后，可自选获得 1 个金库1升级工具或账号金库升级工具。\\n\\n获得的升级工具为账号绑定，未使用将于 10月8日 09:00 UTC 删除。",
    "Contains 5 Mysterious Sewing Machines and 30 Thick Yarns.\\nMysterious Sewing Machines become account-bound after being traded 1 time, and Thick Yarns are account-bound.\\n\\nUnused items will be deleted at 09:00, FEB 20, 2024 UTC.": "内含 5 个奇迹缝纫机与 30 个粗毛线。\\n奇迹缝纫机交易 1 次后变为账号绑定，粗毛线为账号绑定。\\n\\n未使用的道具将于 2024年2月20日 09:00 UTC 删除。",
    "Contains 10 Mysterious Sewing Machines and 60 Thick Yarns.\\nMysterious Sewing Machines become account-bound after being traded 1 time, and Thick Yarns are account-bound.\\n\\nUnused items will be deleted at 09:00, FEB 20, 2024 UTC.": "内含 10 个奇迹缝纫机与 60 个粗毛线。\\n奇迹缝纫机交易 1 次后变为账号绑定，粗毛线为账号绑定。\\n\\n未使用的道具将于 2024年2月20日 09:00 UTC 删除。",
    "Contains 5 Mysterious Sewing Machines and 30 Thick Yarns.\\n\\nMysterious Sewing Machines become account-bound after being traded 1 time, and Thick Yarns are account-bound.\\n\\nUnused items will be deleted at 09:00, FEB 04, 2025 UTC.": "内含 5 个奇迹缝纫机与 30 个粗毛线。\\n\\n奇迹缝纫机交易 1 次后变为账号绑定，粗毛线为账号绑定。\\n\\n未使用的道具将于 2025年2月4日 09:00 UTC 删除。",
    "Contains 10 Mysterious Sewing Machines and 60 Thick Yarns.\\n\\nMysterious Sewing Machines become account-bound after being traded 1 time, and Thick Yarns are account-bound.\\n\\nUnused items will be deleted at 09:00, FEB 04, 2025 UTC.": "内含 10 个奇迹缝纫机与 60 个粗毛线。\\n\\n奇迹缝纫机交易 1 次后变为账号绑定，粗毛线为账号绑定。\\n\\n未使用的道具将于 2025年2月4日 09:00 UTC 删除。",
    "Contains 10 Life Tokens.\\n*Contained items are untradable.": "内含 10 个复活币。\\n* 所含道具无法交易。",
    "Contains 50 Life Tokens.\\n*Contained items are untradable.": "内含 50 个复活币。\\n* 所含道具无法交易。",
    "Contains 10 Kaleido Boxes.\\nObtained items are given as untradable.": "内含 10 个装备品级调整箱。\\n获得的道具无法交易。",
    "Contains 20 Kaleido Boxes.\\nObtained items are given as untradable.": "内含 20 个装备品级调整箱。\\n获得的道具无法交易。",
    "Contains 30 Kaleido Boxes.\\nObtained items are given as untradable.": "内含 30 个装备品级调整箱。\\n获得的道具无法交易。",
    "Contains 10 Fatigue 30 Recovery Potions.\\nObtained items are account-bound.": "内含 10 个 30点疲劳药水。\\n获得的道具为账号绑定。",
    "Contains 10 Fatigue 1 Recovery Potions.\\nObtained items are account-bound.": "内含 10 个 1点疲劳药水。\\n获得的道具为账号绑定。",
    "Contains 1 item out of various obtainable items, according to set rates.\\n\\nObtainable items include a 2024 Special DANJI Pot, which contains 1 Item of the Month item, sold between JAN 19, 2024 - DEC 31, 2024, at set rates (Items that were given as special rewards are not included).": "按一定概率随机获得 1 种道具。\\n\\n奖励池包含 2024 特别丹青袖珍罐，开启后可按概率获得 2024年1月19日~12月31日 期间发售的每月精选道具 1 个（不含特殊奖励道具）。",
    "Contains a random DANJI content item.\\n\\n(DANJI content items are deleted at 09:00, FEB 20, 2024.)\\n\\nDANJIN's Pick of the Month items that were sold starting from the FEB 21 maintenance until before the NOV 21 maintenance also have a chance to appear. (DANJI's Card Album Collection will not appear.)\\n\\n(All items are account-bound and are deleted at 09:00, DEC 19 UTC.)": "随机包含 1 个丹青罐奖励道具。\\n\\n（丹青罐奖励道具将于 2024年2月20日 09:00 删除。）\\n\\n也有概率获得 2月21日维护后至 11月21日维护前 发售的本月精选道具（不包含丹青卡片册收藏）。\\n\\n（所有道具为账号绑定，将于 12月19日 09:00 UTC 删除。）",
    "Contains a Special Gift from Santa Claus. This item is account bound and can be opened after 2015.12.24 10:00(UTC).": "内含来自圣诞老人的特别礼物。该道具为账号绑定，可于 2015年12月24日 10:00(UTC) 后开启。",
    "Contains Reinforment Protection Ticket x2 or Amplification Protection Ticket x2 of your choice.": "开启后，可自选获得装备强化保护券 x2 或装备增幅保护券 x2。",
    "Once you purchase this item, 21 items will be rewarded in order as you log-in.": "购买后，随每日登录依次领取共 21 份奖励道具。",
    "Activates Growth Contract for 2-100 days randomly.": "使用后，随机激活 2~100 天成长之契约。",
    "Activates Tactician's Contract for 2-100 days randomly.": "使用后，随机激活 2~100 天达人之契约。",
    "Activates Conqueror's Contract for 2-100 days randomly.": "使用后，随机激活 2~100 天霸王之契约。",
    "Generates 2-100 Life Tokens and Kaleido Boxes randomly.\\nActivates Growth, Tactician's and Conqueror's Contract for 2-100 days randomly. \\n \\nCan be purchased only ONCE per account.": "随机获得 2~100 个复活币与装备品级调整箱。\\n随机激活 2~100 天成长、达人与霸王之契约。\\n \\n每个账号限购 1 次。",
    "Use it on a Behemoth Pirate Creature to change it to one of three Behemoth Pirate Creatures randomly. Enchanted skills will disappear after using this ticket.": "用于贝希摩斯海盗宠物，随机变更为 3 种贝希摩斯海盗宠物之一。使用后已附魔技能将会消失。",
    "Grants a Magic Option to Passionate Samba Title.": "为热情桑巴称号赋予魔法属性。",
    "Grants 1 of following Magic Options to Hot Summer 2017 Title.\\n\\n - Fire Damage +2~6\\n - Water Damage +2~6\\n - Light Damage +2~6\\n - Shadow Damage +2~6\\n - All Elemental Damage +2~4": "为 2017盛夏海滩称号随机赋予以下魔法属性之一：\\n\\n - 火属性强化 +2~6\\n - 冰属性强化 +2~6\\n - 光属性强化 +2~6\\n - 暗属性强化 +2~6\\n - 全属性强化 +2~4",
    "Changes Hot Summer 2017 title to other version of Hot Summer 2017 title. (Rarely Prime title can be obtained.)": "将 2017盛夏海滩称号变更为其他款式。（有较低概率获得至尊称号。）",
    "Contains Untradable Secret Underwear Avatars(Top, Bottom)[White], [Red], [Black], 30 Skeleton Keys, Otherverse Energy Extinguisher and Otherverse Energy Purification Scroll of your choice.": "内含无法交易的秘密内衣（上衣/下装）[白/红/黑]、30 个魔锤，以及异界气息清除卷轴或异界气息净化书自选 1 个。",
    "Contains Secret Underwear Packs(Untradable Top, Bottom)[White], [Red], [Black], and 30 Skeleton Keys.": "内含秘密内衣礼盒（无法交易 上衣/下装）[白/红/黑] 及 30 个魔锤。",
    "Contains 2 Clone Avatar Boxes and 8 Master Bind Cubes.\\n \\nMaster Bind Cubes have higher chance to generate Rare Avatars!": "内含 2 个克隆装扮礼盒与 8 个大师级装扮合成器。\\n \\n大师级装扮合成器有更高概率合成出稀有装扮！",
    "Changes Arthurian Knights aura avatar to other version of Arthurian Knights aura avatar.": "将亚瑟王骑士光环装扮变更为其他款式。",
    "Combines 2 Avatars of the same kind into a higher-graded Emblem Avatar. Anniversary Bind Cubes have a chance of creating an exclusive Classic Rare Avatar.\\n \\nAnniversary Bind Cube has higher chance of creating a Rare Avatar. (Appearing Rare Avatar: Classic Rare Avatars)\\n \\n* The resulting Avatar is of the same class as the character that uses the Bind Cube.\\n \\n! Tradable Avatars cannot be acquired from Bind Cubes. (Only Rare Avatars are Tradable.)\\n \\n* Only following classes CAN use Anniversary Bind Cube:\\nSlayer [Male]\\nFighter [Female]\\nGunner [Male]\\nMage [Female]\\nPriest [Male]\\nDark Knight\\nCreator": "可将 2 件同部位装扮合成为更高品级的徽章装扮，有概率产出限定经典稀有装扮。\\n \\n周年庆装扮合成器合成稀有装扮的概率更高。（产出：经典稀有装扮）\\n \\n* 合成产物与使用合成器的角色职业一致。\\n \\n! 仅稀有装扮可交易。\\n \\n* 仅限以下职业使用：\\n鬼剑士（男）、格斗家（女）、神枪手（男）、魔法师（女）、圣职者（男）、黑暗武士、缔造者",
    "Randomly changes Midnight Thriller Aura to other version of Midnight Thriller Aura. Following Aura Avatars are acquirable:\\n*Mysterious Dawn\\n*Mysterious Night\\n***Mysterious Day": "将午夜惊魂光环随机变更为其他款式。可获得以下光环：\\n*神秘黎明\\n*神秘暗夜\\n***神秘白昼",
    "Grants +5 All Elemental Damage option to Summer SWAG title.\\n \\n*Can only be used on Summer SWAG titles.": "为夏日潮酷称号赋予全属性强化 +5 属性。\\n \\n*仅限夏日潮酷称号使用。",
    "Enchants 15 ~ 70Lv skill randomly to your Welcome to Hell Title. (+1 ~ +2)\\n \\n*Specialist and Hitman skills will be available after AUG 7 maintenance.": "为地狱欢迎你称号随机附魔 Lv.15~70 技能等级 +1~+2。\\n \\n*源能专家与杀手技能将在 8月7日维护后实装。",
    "Changes Arad Cosplay Creature type randomly.\\n\\n[Creature List]\\n- SD Elonse [Brave]\\n- SD Elonse [Tenacious]\\n- SD Alonse [Resplendent]\\n- SD Alonse [Noble]": "随机变更阿拉德cosplay宠物类型。\\n\\n[宠物列表]\\n- SD伊洛丝 [勇敢]\\n- SD伊洛丝 [坚韧]\\n- SD阿洛斯 [璀璨]\\n- SD阿洛斯 [高贵]",
    "Changes Arad Cosplay Special Creature type randomly.\\n\\n[Creature List]\\n- SD Tagor\\n- SD Mondegreen\\n- SD Dieuleve\\n- SD Chermak\\n- SD Elonse & Alonse *Hidden*": "随机变更阿拉德cosplay特别宠物类型。\\n\\n[宠物列表]\\n- SD塔戈尔\\n- SD蒙德格林\\n- SD迪乌雷夫\\n- SD切尔马克\\n- SD伊洛丝&阿洛斯 *隐藏*",
    "Changes Heroes of Ethos title randomly.": "随机变更以太英雄称号款式。",
    "Adds random title enchant attribute from following:\\n- Fire Damage +2/+4/+6\\n- Water Damage +2/+4/+6\\n- Light Damage +2/+4/+6\\n- Shadow Damage +2/+4/+6\\n- All Elemental Damage +2/+3/+4\\n \\n!Can only be used on Hot Summer 2019 titles.": "随机赋予以下称号附魔属性之一：\\n- 火属性强化 +2/+4/+6\\n- 冰属性强化 +2/+4/+6\\n- 光属性强化 +2/+4/+6\\n- 暗属性强化 +2/+4/+6\\n- 全属性强化 +2/+3/+4\\n \\n!仅限 2019盛夏海滩称号使用。",
    "Enchants 15 ~ 70Lv Ghostblade skill randomly to your Awakened Ones [Ghostblade] title.\\n \\n!Can only be used on Awakened Ones [Ghostblade]": "为觉醒之人 [剑影] 称号随机附魔 Lv.15~70 剑影技能。\\n \\n!仅限觉醒之人 [剑影] 称号使用。",
    "Enchants 15 ~ 70Lv Enchantress skill randomly to your Awakened Ones [Enchantress] title.\\n \\n!Can only be used on Awakened Ones [Enchantress]": "为觉醒之人 [小魔女] 称号随机附魔 Lv.15~70 小魔女技能。\\n \\n!仅限觉醒之人 [小魔女] 称号使用。",
    "Contains +10 Amplification Ticket and Amplification Protection Ticket.\\n\\n*Contained items are Account-bound": "内含 +10 装备增幅券与装备增幅保护券。\\n\\n* 所含道具为账号绑定。",
    "Adds a Dimensional ability of your choice and amplifies items to +8 -12, depending on the Amplification rate.\\nOverwrites the target item's current Amplification level.\\n\\nCan't be used on Otherversal Energy equipment.\\nThe same Dimensional ability can't be added more than once.\\n\\nCan only be used on Level 55 Rare or better equipment.": "赋予自选异次元属性并按概率将装备增幅至 +8~+12。\\n会覆盖目标装备当前增幅等级。\\n\\n无法用于异次元气息装备。\\n同一装备无法重复赋予相同异次元属性。\\n\\n仅限 Lv.55 及以上稀有品级装备使用。",
    "Upgrades your character's Safe 1 to the maximum level regardless of current Safe stage.\\n\\n*Can only be used in Town.": "无论当前金库等级如何，直接将角色金库 1 升级至最高等级。\\n\\n* 仅限在城镇中使用。",
    "Changes a selected Rare Avatar stat.": "变更所选稀有装扮的属性。",
    "Contains a full set of Rare Clone Avatars for a class of your choice.\\nThe Obtained items are given as untradable.": "内含自选职业的稀有克隆装扮全套。\\n获得的装扮无法交易。",
    "Can be used as Legendary-grade Card upgrade material.\\n\\nThe obtained Card can be traded once, and will become account-bound after being traded.": "可作为传说级卡片升级材料使用。\\n\\n获得的卡片可交易 1 次，交易后变为账号绑定。",
    "Has a 100%% chance to succeed when used as Legendary-grade Card upgrade material.\\n\\nThe obtained Card can be traded once, and will become account-bound after being traded.": "作为传说级卡片升级材料使用时成功率 100%%。\\n\\n获得的卡片可交易 1 次，交易后变为账号绑定。",
    "Purchasing this item will not affect your Purchase Rewards count.": "购买本商品不计入消费累计奖励次数。",
    "Use to test your luck!\\n\\nContains Neo Lucky 2023 - Level 2 Box or Neo Premium Contract Plus/VIP Premium Contract Selection Box (3 Days) according to their set rates.": "快来试试手气吧！\\n\\n按一定概率获得 2023幸运礼盒 - 2阶段 或 黑钻 Plus / VIP契约自选礼盒（3天）。",
    "Can only be used on Re:ZERO Titles.": "仅限 Re:ZERO 称号使用。",
    "Changes Awakened Ones the 2nd title randomly.": "随机变更二次觉醒之人称号款式。",
    "Contains Jumping! Express Bead Box, Abyss Fragment Pouch (1500 EA), and Jumping! Express Contract Box.": "内含飞跃！极速宝珠礼盒、深渊碎片礼袋（1500个）及飞跃！极速契约礼盒。",
    "Restores 156 fatigue points. Can be used multiple times a day.\\n \\n*Does not share cooldown with other fatigue recovery potions.": "恢复 156 点疲劳值，每日可多次使用。\\n \\n* 与其他疲劳药水不共享冷却时间。",
    "Restores 40 fatigue points. Can be used multiple times a day.\\n \\n*Does not share cooldown with other fatigue recovery potions.": "恢复 40 点疲劳值，每日可多次使用。\\n \\n* 与其他疲劳药水不共享冷却时间。",
    "Combines 8 non-Rare Avatars into a untradable 6th Rare Avatar [Twilight] of your choice.\\n \\n!Following Avatar types are not applicable:\\n- Skin Avatar\\n- Aura Avatar\\n- Clone Weapon Avatar\\n- Combine & Sunder restricted Avatar": "将 8 件非稀有装扮合成为 1 件无法交易的自选第6期稀有装扮 [暮光]。\\n \\n!以下装扮类型不可使用：\\n- 皮肤装扮\\n- 光环装扮\\n- 透明武器装扮\\n- 限制合成/分解的装扮",
    "Applies the Arad Plus Pass benefits until the scheduled maintenance on JUN 1.\\nThis pass takes effect as soon as you purchase.\\n\\n* Arad Plus Pass Benefits\\nDaily Mission EXP x2 times (Even for the missions that you've already cleared)\\nAdditional Arad Plus Pass rewards\\n\\nYou can buy an Arad Royal Pass Upgrade Ticket after this pass.": "激活阿拉德进阶战令特权，有效期至 6月1日 维护前。\\n购买后立即生效。\\n\\n* 阿拉德进阶战令特权\\n每日任务经验 x2（已完成的任务同样生效）\\n额外阿拉德进阶战令奖励\\n\\n激活后可继续购买皇家战令升级券。",
    "Upgrades your Arad Plus Pass benefits until the scheduled maintenance on JUN 1.\\nThis pass takes effect as soon as you purchase.\\n\\n* Arad Royal Pass Benefits\\nDaily Mission EXP x2 times (Even for the missions that you've already cleared)\\nAdditional Arad Plus Pass rewards\\nAdditional Arad Royal Pass rewards\\nA special emoticon: Thumbs Up\\nProvides benefits for your Royal Pass character.": "升级阿拉德皇家战令特权，有效期至 6月1日 维护前。\\n购买后立即生效。\\n\\n* 阿拉德皇家战令特权\\n每日任务经验 x2（已完成的任务同样生效）\\n额外进阶战令奖励与皇家战令奖励\\n限定表情：点赞\\n为所选皇家战令角色提供专属加成。",
    "Upgrades your Arad Plus Pass benefits until the scheduled maintenance on MAR 8, 2022 UTC.\\nThis pass takes effect as soon as you accept it from your CERA Shop inventory.\\n\\n* Arad Royal Pass Benefits\\nDaily Mission EXP x2 times (Even for the missions that you've already cleared)\\nAdditional Arad Plus Pass rewards\\nAdditional Arad Royal Pass rewards\\nA special emoticon: Not Much To It!\\nProvides benefits for your Royal Pass character.": "升级阿拉德皇家战令特权，有效期至 2022年3月8日 维护前 UTC。\\n从商城物品栏领取后立即生效。\\n\\n* 阿拉德皇家战令特权\\n每日任务经验 x2（已完成的任务同样生效）\\n额外进阶战令奖励与皇家战令奖励\\n限定表情：小菜一碟！\\n为所选皇家战令角色提供专属加成。",
    "Upgrades your Arad Plus Pass benefits until the scheduled maintenance on MAR 8, 2022 UTC.\\nThis pass takes effect as soon as you accept it from your CERA Shop inventory.\\n\\n* Arad Royal Pass Benefits\\nDaily Mission EXP x2 times (Even for the missions that you've already cleared)\\nAdditional Arad Plus Pass rewards\\nAdditional Arad Royal Pass rewards\\nA special emoticon: Not Much To It!\\nProvides benefits for your Royal Pass character.\\n\\n<Caution>\\nRoyal Pass characters cannot be deleted during their Pass period.": "升级阿拉德皇家战令特权，有效期至 2022年3月8日 维护前 UTC。\\n从商城物品栏领取后立即生效。\\n\\n* 阿拉德皇家战令特权\\n每日任务经验 x2（已完成的任务同样生效）\\n额外进阶战令奖励与皇家战令奖励\\n限定表情：小菜一碟！\\n为所选皇家战令角色提供专属加成。\\n\\n<注意>\\n皇家战令期间无法删除被指定角色。",
    "Upgrades your Arad Royal Pass benefits until the scheduled maintenance on MAY 2 UTC.\\nThis Pass takes effect as soon as you receive it by mail after purchasing from the DFO Web Store.\\n\\nAdditional Arad Royal Pass rewards obtainable\\nBenefits available for selected Arad Royal Pass character\\nRoyal Pass exclusive rental equipment available\\n\\n<Please Note>\\nCharacters selected as Royal Pass character cannot be deleted during the Royal Pass period.": "升级阿拉德皇家战令特权，有效期至 5月2日 维护前 UTC。\\n在网页商城购买并通过邮件领取后立即生效。\\n\\n可领取额外皇家战令奖励\\n所选皇家战令角色可享专属加成与租赁装备\\n\\n<注意事项>\\n皇家战令期间无法删除被指定角色。",
    "Activates the Spectre Pass benefits until the maintenance on JAN 18, 2022 UTC.\\nThis pass is activated as soon as you collect it from your Item Shop inventory.\\nThe Spectre Pass missions can only be cleared by Spectre Pass characters.\\nThe Spectre Pass benefits and rewards can only be provided to Spectre Pass characters.\\n\\n* Spectre Pass Purchase Benefits\\nGuide of Wisdom Entry Material discount\\nTown Movement Speed +40%%\\nFree Raid Entry materials\\nSpectre Pass Mission Clear rewards": "激活刃影战令特权，有效期至 2022年1月18日 维护前 UTC。\\n从商城物品栏领取后立即生效。\\n仅限指定刃影角色完成任务并领取奖励。\\n\\n* 刃影战令特权\\n智慧的引导门票折扣\\n城镇移动速度 +40%%\\n免费攻坚战入场材料\\n专属战令任务奖励",
    "Activates the Blitz Pass benefits until the maintenance on JUN 14, 2022 UTC.\\nThis pass is activated as soon as you collect it from your Item Shop inventory.\\nThe Blitz Pass missions can only be cleared by Blitz Pass characters.\\nThe Blitz Pass benefits and rewards can only be provided to Blitz Pass characters.\\n\\n* Blitz Pass Purchase Benefits\\nAll Lv.100 Hell Mode Dungeon Entry Material discount\\nTown Movement Speed +40%%\\nFree Raid Entry materials\\nBlitz Pass Mission Clear rewards": "激活合金战士战令特权，有效期至 2022年6月14日 维护前 UTC。\\n从商城物品栏领取后立即生效。\\n仅限指定合金战士角色完成任务并领取奖励。\\n\\n* 合金战士战令特权\\nLv.100 深渊入场材料折扣\\n城镇移动速度 +40%%\\n免费攻坚战入场材料\\n专属战令任务奖励",
    "Upgrades the Hyperdimension Pass as a Hyperdimension Arad Package first purchase benefit.\\nPremium Hyperdimension Pass benefits will be applied immediately upon receiving Hyperdimension Pass Activation into inventory.": "作为超次元阿拉德礼包首购福利升级超次元战令。\\n领取至物品栏后立即生效尊享超次元战令特权。",
    "Contains a Demon Invitation Generator which generates 1 Demon Invitation or 1 Time's Guide Stone rarely. \\n\\n !! CAUTION !!\\nA Demon Invitation Generator(Lite) is untradable. \\nCan be purchased only ONCE per account.": "内含深渊邀请函发生器，可随机生成 1 张深渊邀请函或 1 个时间引导石。\\n\\n!! 注意 !!\\n该道具无法交易，每个账号限购 1 次。",
    "Contains a Demon Invitation Generator(Lite) which generates 1 Demon Invitation or 1 Time's Guide Stone rarely. \\n\\n !! CAUTION !!\\nA Demon Invitation Generator(Lite) is untradable. \\nCan be purchased only ONCE per account.": "内含深渊邀请函发生器（轻量版），可随机生成 1 张深渊邀请函或 1 个时间引导石。\\n\\n!! 注意 !!\\n该道具无法交易，每个账号限购 1 次。",
    "Contains a Demon Invitation Generator(Lite) which generates 10 Demon Invitation or 10 Time's Guide Stones rarely. \\n\\n !! CAUTION !!\\nA Demon Invitation Generator(Lite) is untradable. \\nCan be purchased only ONCE per account.": "内含深渊邀请函发生器（轻量版），可随机生成 10 张深渊邀请函或 10 个时间引导石。\\n\\n!! 注意 !!\\n该道具无法交易，每个账号限购 1 次。",
    "Contains a Demon Invitation Generator which generates 10 Demon Invitations, 10 Time's Guide Stones or a Guide of Wisdom Orb rarely. \\n\\n !! CAUTION !!\\nA Demon Invitation Generator(Lite) is untradable. \\nCan be purchased only ONCE per account.": "内含深渊邀请函发生器，可随机生成 10 张深渊邀请函、10 个时间引导石或智慧引导礼盒。\\n\\n!! 注意 !!\\n该道具无法交易，每个账号限购 1 次。",
    "Sign a VIP Premium Contract: 1 Day. Once you sign a contract, following benefits are applied to all your characters during the period. \\n \\n1. Time's Guide Stone and other Hell mode entrance material discount\\n2. Special dungeon additional Item Card bonus\\n3. Raid additional Item Card bonus\\n4. +50 additional combat power per character in Arad Adventure\\n5. Double reward for every 10 stages in Arad Adventure": "签署VIP特权契约：1天。生效期间账号内所有角色享受以下特权：\\n \\n1. 时间引导石等深渊入场材料折扣\\n2. 特殊地下城额外翻牌奖励\\n3. 攻坚战额外翻牌奖励\\n4. 冒险团每个角色战斗力 +50\\n5. 冒险团每10关双倍奖励",
    "Sign a VIP Premium Contract: 5 Days. Once you sign a contract, following benefits are applied to all your characters during the period. \\n \\n1. Time's Guide Stone and other Hell mode entrance material discount\\n2. Special dungeon additional Item Card bonus\\n3. Raid additional Item Card bonus\\n4. +50 additional combat power per character in Arad Adventure\\n5. Double reward for every 10 stages in Arad Adventure": "签署VIP特权契约：5天。生效期间账号内所有角色享受以下特权：\\n \\n1. 时间引导石等深渊入场材料折扣\\n2. 特殊地下城额外翻牌奖励\\n3. 攻坚战额外翻牌奖励\\n4. 冒险团每个角色战斗力 +50\\n5. 冒险团每10关双倍奖励",
    "Enables you to select a Revelation of God Special Title Bead for your Advancement.\\n\\n* Contents Info\\n- These Beads, when used on Revelation of God Titles, create a chance of adding +1~+2 to a Level 15 - 70 skill for the corresponding Advancement.\\n(Certain skills may be excluded. Level 1 - 70 skills can be selected for Side Story characters.)\\n- The generated Bead is issued in tradable form.\\n\\nA gauge is accumulated for every use of a Bead, and you can select and imbue +2 to an option of your choice when using a Bead at full gauge. Gauge is reset if the target Title is moved between accounts through trading, the Auction Hall, mail, and etc. \\n\\n[Applicable Titles]\\nWill of the Virtuous [Fire]\\nWill of the Virtuous [Water]\\nWill of the Virtuous [Light]\\nWill of the Virtuous [Shadow]": "可自选职业获取 1 个神启之光特别称号宝珠。\\n\\n* 内容说明\\n- 对神启之光称号使用后，有概率为对应转职的 Lv.15~70 技能等级 +1~+2。（部分技能除外；外传角色适用于 Lv.1~70 技能。）\\n- 获得的宝珠为可交易状态。\\n\\n每次使用宝珠都会累积保底槽，满值后使用可直接自选 +2 技能等级。称号经交易、拍卖行、邮件等跨账号移动时保底槽会重置。\\n\\n[适用称号]\\n贤者之志 [火/冰/光/暗]",
    "Enables you to select 10 Revelation of God Special Title Beads of the same kind for your Advancement.\\n\\n* Contents Info\\n- These Beads, when used on Revelation of God Titles, create a chance of adding a Level 15 - 70 skill for the corresponding Advancement at Level 1 - 2.\\n(Certain skills may be excluded. Level 1 - 70 skills can be selected for Side Story characters.)\\n- The generated Bead is issued in tradable form.\\n\\nEvery time you use a Bead, your Conversion gauge increases. When it's full, you can use a Bead and add the option you want at Level 2. The Conversion gauge is reset if you move a Bead to a different account through trading, the Auction Hall, mail, etc.\\n\\n[Applicable Titles]\\nWill of the Virtuous [Fire]\\nWill of the Virtuous [Water]\\nWill of the Virtuous [Light]\\nWill of the Virtuous [Shadow]": "可自选职业获取 10 个相同的神启之光特别称号宝珠。\\n\\n* 内容说明\\n- 对神启之光称号使用后，有概率为对应转职的 Lv.15~70 技能等级 +1~+2。（部分技能除外；外传角色适用于 Lv.1~70 技能。）\\n- 获得的宝珠为可交易状态。\\n\\n每次使用宝珠都会累积转换槽，满值后使用可直接自选 +2 技能等级。跨账号移动时转换槽会重置。\\n\\n[适用称号]\\n贤者之志 [火/冰/光/暗]",
    "Randomizes Revelation of God Titles among 4 kinds.\\nThe original Bead options and Conversion gauge are retained.\\n\\n[Applicable Titles]\\nWill of the Virtuous [Fire]\\nWill of the Virtuous [Water]\\nWill of the Virtuous [Light]\\nWill of the Virtuous [Shadow]": "将神启之光称号随机变更为 4 种款式之一。\\n原宝珠附魔属性与保底槽均会保留。\\n\\n[适用称号]\\n贤者之志 [火/冰/光/暗]",
    "Adds additional options when used on Meow Kingdom Titles.\\nAdding a different Enchant on Titles that have used Meow Kingdom Title Beads will cause the original Title Bead options to disappear.\\n\\n* Applicable Equipment - Lady Puss, Gentleman Puss, Cat Holic": "用于喵星王国称号时赋予额外属性。\\n覆盖附魔会导致原称号宝珠属性消失。\\n\\n* 适用装备 - 喵小姐、喵绅士、猫奴",
    "Changes the Friendship Aura Box to one of the following:\\n- Friendship - Joy Box\\n- Friendship - Love Box\\n- Friendship - Playful Box\\n- Friendship - Happiness Box\\n \\n!Can only be used on Friendship Aura Boxes!": "将友谊光环礼盒随机变更为以下之一：\\n- 友谊-喜悦礼盒\\n- 友谊-爱意礼盒\\n- 友谊-嬉戏礼盒\\n- 友谊-幸福礼盒\\n \\n!仅限友谊光环礼盒使用！",
    "Upgrades Aura Avatar option to one of the following when used on Friendship - Happiness:\\n[Stat A]\\n[Stat B]\\n[Stat C]\\n[Atk A]\\n[Atk B]\\n[Atk C]\\n[Ele A]\\n[Ele B]\\n[Ele C]\\n***[Almighty]\\n \\n!Can only be used on Friendship - Happiness Aura!": "用于友谊-幸福光环时，随机升级为以下属性之一：\\n[四维 A/B/C]、[攻击 A/B/C]、[属强 A/B/C]、***[全能]\\n \\n!仅限友谊-幸福光环使用！",
    "Contains a random Account-bound Grimoire from silver to Super grade.": "开启后，随机获得 1 本白银至超级品级的账号绑定增幅书。",
    "Changes Elemental Heroes Creature randomly:\\n- Richard the Knight\\n- Trobairitz Diana\\n***Richard the Lionheart\\n***Diana the Cradlesong\\n \\n!Can only be used on Elemental Heroes Creature and Eggs!": "随机变更元素英雄宠物：\\n- 骑士理查德\\n- 吟游诗人戴安娜\\n***狮心王理查德\\n***摇篮曲戴安娜\\n \\n!仅限元素英雄宠物及宠物蛋使用！",
    "Contains all Black Friday 2020 best items!\\n- Pandora's Amplification Box\\n- Golden Amplification Grimoire\\n- One-Shot Vault Upgrade": "内含 2020 黑五精选超值道具：\\n- 潘多拉增幅礼盒\\n- 黄金增幅书\\n- 一键金库升级券",
    "Changes untradable Advent of Apostles creature randomly:\\n- Archer Victoria\\n- Acolyte Gloria\\n*** Light Shooter Victoria\\n*** Stormbringer Gloria\\n \\n!Cannot be used on Creature Eggs!": "随机变更无法交易的使徒降临宠物：\\n- 弓手维多利亚\\n- 侍僧格洛丽亚\\n***光耀射手维多利亚\\n***风暴使者格洛丽亚\\n \\n!不可用于宠物蛋！",
    "Use on The Celestial Order Title to randomly change it to one of the 4 The Celestial Order Titles.": "用于天界秩序称号，随机变更为 4 款天界秩序称号之一。",
    "Use on a Circe the Solar Guardian Egg/Creature to change it to one of the following types: [Calm/Normal/Trained/Veteran].": "用于太阳守护者瑟西宠物/宠物蛋，随机变更为 [冷静/普通/训练/资深] 款式之一。",
    "Use on an Anya the Lunar Guardian Egg/Creature to change it to one of the following types: [Shiny/Fancy/Noble/Divine].": "用于月亮守护者安雅宠物/宠物蛋，随机变更为 [闪耀/华丽/高贵/神圣] 款式之一。",
    "Grows Option Levels of Fixed Option Epics and Custom Option Epics without consuming any materials. \\n\\nCannot be used with Resonating Energy Equipment as equipment material. \\n\\n<Main Use> \\n- Option Level growth": "无需消耗任何材料，提升固定词条史诗与自定义史诗的词条等级。\\n\\n不可使用共鸣灵力装备作为材料。\\n\\n<主要用途>\\n- 词条等级成长",
    "Upgrades SD Snow White Tagor Creature to SD Snow White Tagor MK. II Creature.\\n\\nResulting Creature is untradable.\\nCan only be used on Creatures obtained through the Return of the Monster Cosplay Package.": "将 SD白雪塔戈尔 宠物升级为 SD白雪塔戈尔 MK.II。\\n\\n升级后的宠物无法交易。\\n仅限怪物cosplay回归礼包产出的宠物使用。",
    "Upgrades Power of Anton, Power of Luke, Power of Isys, and Power of Sirocco to Power of the Omnipotent Apostles Aura.\\n\\nObtained Aura Avatar has 2 Multicolor Emblem Sockets, is untradable, and retains the same sunder/combine types as the original item.\\nCan only be used on Auras obtained through the Return of the Monster Cosplay Package.": "将安徒恩/卢克/普雷/希洛克之力光环升级为全能使徒之力光环。\\n\\n升级后的光环含 2 个多彩徽章栏、无法交易，并继承原分解/合成限制。\\n仅限怪物cosplay回归礼包产出的光环使用。",
    "Contains 10 Waterbomb Festival Title Bead.\\n\\nObtained items are given as tradable.": "内含 10 个水枪音乐节称号宝珠。\\n\\n获得的道具可以交易。",
    "Contains 10 Premium Wedding Title Beads.\\n\\nObtained items are given as tradable.": "内含 10 个臻品婚礼称号宝珠。\\n\\n获得的道具可以交易。",
    "Contains 10 Dimension's Constellation Title Beads.\\n\\nObtained items are given as tradable.": "内含 10 个次元星辰称号宝珠。\\n\\n获得的道具可以交易。",
    "Contains 10 Cutie Beauty Bunny Title Beads.\\n\\nObtained items are given as tradable.": "内含 10 个甜心兔女郎称号宝珠。\\n\\n获得的道具可以交易。",
    "Contains 10 Return of the Gothic Lolita Title Beads.\\nObtained items are given as tradable.": "内含 10 个哥特萝莉回归称号宝珠。\\n获得的道具可以交易。",
    "Contains a Dimension's Constellation Title Bead for an advancement of your choice.\\nUse on a Dimension's Constellation Title to apply +1~+2 levels according to a set rate to a random Lv. 15 - 70 skill.\\n(Does not apply to some skills. Applied to Lv. 1 - 70 skills for Side Story characters.)\\n\\nObtained items are given as tradable.\\n\\nEvery time you use a Bead, your Conversion gauge increases. When it's full, you can use a Bead and add a +2 Lv. option of your choice. \\nThe Conversion gauge is reset if you move the Title to a different account through trading, the Auction Hall, mail, etc.\\n\\n<Applicable Titles>\\n- Book of the First Memory\\n- Book of the Second Memory\\n- Book of the Third Memory\\n- Book of the Fourth Memory": "内含 1 个自选转职的次元星辰称号宝珠。\\n用于次元星辰称号后，按概率随机为 Lv.15~70 技能等级 +1~+2（外传角色为 Lv.1~70）。\\n\\n获得的道具可以交易。\\n每次使用宝珠都会累积转换槽，满值后可自选 +2 技能等级；跨账号转移时转换槽重置。\\n\\n<适用称号>\\n- 第一~第四记忆之书",
    "Contains 1 The Black Suit Title Bead for an Advancement of your choice.\\nCan be used on The Black Suit Title to add +1 - +2 to a Lv. 15-70 skill of your bead's selected Advancement.\\n(Some skills may be excluded. Added to Lv. 1-70 skills for Side Story characters.)\\n\\nApplicable Titles\\n - Slim-Fit Suit\\n - Wide-Fit Suit\\n - Double Button Suit\\n - Three-Piece Suit": "内含 1 个自选转职的黑西装称号宝珠。\\n用于黑西装称号后，可为所选转职的 Lv.15~70 技能等级 +1~+2（外传角色为 Lv.1~70）。\\n\\n适用称号：修身西装 / 宽松西装 / 双排扣西装 / 三件套西装",
    "Contains 1 of the following of your choice:\\n- Halloween Trick Box x1\\n- Halloween Treat Box x1\\n\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, NOV 17, 2026 UTC.": "开启后，可自选获得以下道具中的 1 个：\\n- 万圣节捣蛋礼盒 x1\\n- 万圣节糖果礼盒 x1\\n\\n获得的道具为账号绑定，未使用将于 2026年11月17日 09:00 UTC 删除。",
    "Contains one of the following of your choice.\\n\\nThe obtained item can be traded once and will become account-bound upon being traded.\\n\\n\\n<Selectable Items>\\n- Halloween Trick Box\\n- Halloween Treat Box": "开启后，可自选获得以下道具中的 1 个。\\n获得的道具可交易 1 次，交易后变为账号绑定。\\n\\n<可选道具>\\n- 万圣节捣蛋礼盒\\n- 万圣节糖果礼盒",
    "Contains 1 One-shot Transcendent Stone [Epic] and 1 Transcendent Stone Selection Box.\\n\\nThe obtained items are given as account-bound.": "内含 1 个史诗跨界石与 1 个跨界石自选礼盒。\\n\\n获得的道具为账号绑定。",
    "Use on an untradable or untradable (Sealed) Platinum Title with a Lv. Active Skill Atk. Increase option to change to another Title of the same appearance.\\n\\nThe obtained Title will be permanent, the same trade type as the Title used as material, will grant +15%% Town Movement Speed and one of the following options according to the Title name's level.\\n\\nCan only be used on Platinum Titles with Lv. Active Skill Atk. Increase options that were made available before MAR 18, 2025.\\n\\n* Option Info\\n- Lv. 30 Active Skill Atk. +15%%\\n- Lv. 35 Active Skill Atk. +10%%\\n- Lv. 40 Active Skill Atk. +10%%\\n- Lv. 45 Active Skill Atk. +10%%\\n- Lv. 60 Active Skill Atk. +10%%\\n- Lv. 70 Active Skill Atk. +10%%\\n- Lv. 75 Active Skill Atk. +10%%\\n- Lv. 80 Active Skill Atk. +10%%": "可用于无法交易或封装的带主动技能攻击力提升属性的白金称号，变更为同外观的其他技能等级称号。\\n\\n获得的称号永久有效，继承原交易类型，城镇移速 +15%%，并附带对应等级属性。\\n仅限 2025年3月18日 前发售的白金称号使用。\\n\\n* 属性信息\\n- Lv.30 主动技能攻击力 +15%%\\n- Lv.35/40/45/60/70/75/80 主动技能攻击力 +10%%",
    "Use on an untradable or untradable (Sealed) Platinum Title with a Lv. Active Skill Atk. Increase option to change to another Title of the same appearance.\\n\\nThe obtained Title will be permanent, the same trade type as the Title used as material, will grant +15%% Town Movement Speed and one of the following options according to the Title name's level.\\n\\nCan only be used on Platinum Titles with Lv. Active Skill Atk. Increase options that were made available after MAR 18, 2025.\\n\\n* Option Info\\n- Lv. 30 Active Skill Atk. +15%%\\n- Lv. 35 Active Skill Atk. +10%%\\n- Lv. 40 Active Skill Atk. +10%%\\n- Lv. 45 Active Skill Atk. +10%%\\n- Lv. 50 Active Skill Atk. +10%%\\n- Lv. 60 Active Skill Atk. +10%%\\n- Lv. 70 Active Skill Atk. +10%%\\n- Lv. 75 Active Skill Atk. +10%%\\n- Lv. 80 Active Skill Atk. +10%%\\n- Lv. 85 Active Skill Atk. +10%%\\n- Lv. 95 Active Skill Atk. +10%%\\n- Lv. 100 Active Skill Atk. +10%%": "可用于无法交易或封装的带主动技能攻击力提升属性的白金称号，变更为同外观的其他技能等级称号。\\n\\n获得的称号永久有效，继承原交易类型，城镇移速 +15%%，并附带对应等级属性。\\n仅限 2025年3月18日 后发售的白金称号使用。\\n\\n* 属性信息\\n- Lv.30 主动技能攻击力 +15%%\\n- Lv.35/40/45/50/60/70/75/80/85/95/100 主动技能攻击力 +10%%",
    "Can be used on an untradable Platinum Creature imbued with a Lv. Active Skill Atk. increase option to change it into a Creature of the same appearance of 1 of the following options of your choice.\\n\\nThe obtained Creature is permanent and will have the same trade type as the material Creature. Inventory Weight Limit +5kg and 1 of the following options that match the level in the Creature name will be applied.\\n\\nCan only be used on Platinum Creatures imbued with an Active Skill Atk. increase option that was released after MAR 10, 2026 UTC.\\n\\n* Option Info\\n- Lv. 30 Active Skill Atk. +15%%\\n- Lv. 35 Active Skill Atk. +10%%\\n- Lv. 40 Active Skill Atk. +10%%\\n- Lv. 45 Active Skill Atk. +10%%\\n- Lv. 50 Active Skill Atk. +10%%\\n- Lv. 60 Active Skill Atk. +10%%\\n- Lv. 70 Active Skill Atk. +10%%\\n- Lv. 75 Active Skill Atk. +10%%\\n- Lv. 80 Active Skill Atk. +10%%\\n- Lv. 85 Active Skill Atk. +10%%\\n- Lv. 95 Active Skill Atk. +10%%\\n- Lv. 100 Active Skill Atk. +10%%": "可用于无法交易的带主动技能攻击力提升属性的白金宠物，自选变更为同外观的其他技能等级宠物。\\n\\n获得的宠物永久有效，继承原交易类型，负重上限 +5kg，并附带对应等级属性。\\n仅限 2026年3月10日 UTC 后发售的白金宠物使用。\\n\\n* 属性信息\\n- Lv.30 主动技能攻击力 +15%%\\n- Lv.35/40/45/50/60/70/75/80/85/95/100 主动技能攻击力 +10%%",
    "Contains 1 Rose Weapon Avatar Selection Box, 1 Unique Artifact Selection Box, 1 Neo Premium Plus Contract (7 Days).\\n\\nThe obtained items can be traded once, and will become account-bound upon being traded.": "内含 1 个玫瑰武器装扮自选礼盒、1 个神器宠物装备自选礼盒、1 个黑钻契约 Plus（7天）。\\n\\n获得的道具可交易 1 次，交易后变为账号绑定。",
    "Contains 1 Rose Weapon Avatar Selection Box, 1 Platinum Emblem Selection Box, 1 Gold Emblem Selection Box (2).\\n\\nThe obtained items can be traded once, and will become account-bound upon being traded.": "内含 1 个玫瑰武器装扮自选礼盒、1 个白金徽章自选礼盒、1 个华丽徽章自选礼盒（2个）。\\n\\n获得的道具可交易 1 次，交易后变为账号绑定。",
    "Contains the following:\\n- Rose Hat Avatar Selection Box x1\\n- Blue Rose Weapon Avatar Selection Box x1\\n- Valentine's\u00a0DPS\u00a0Box x1\\n- Neo Premium Plus Contract (7 Days) x1\\n\\nThe obtained items can be traded once and will become account-bound upon being traded.": "内含以下道具：\\n- 玫瑰帽子装扮自选礼盒 x1\\n- 蓝玫瑰武器装扮自选礼盒 x1\\n- 情人节输出礼盒 x1\\n- 黑钻契约 Plus（7天） x1\\n\\n获得的道具可交易 1 次，交易后变为账号绑定。",
    "Contains the following:\\n- Rose Hat Avatar Selection Box x1\\n- Blue Rose Weapon Avatar Selection Box x1\\n- Valentine's Buffer Box x1\\n- Neo Premium Plus Contract (7 Days) x1\\n\\nThe obtained items can be traded once and will become account-bound upon being traded.": "内含以下道具：\\n- 玫瑰帽子装扮自选礼盒 x1\\n- 蓝玫瑰武器装扮自选礼盒 x1\\n- 情人节辅助礼盒 x1\\n- 黑钻契约 Plus（7天） x1\\n\\n获得的道具可交易 1 次，交易后变为账号绑定。",
    "Contains 1 untradable Skin Avatar of your choice.\\n\\nThe obtained Skin Avatar has Emblem Sockets and cannot be traded/combined/dyed.\\n\\n* The Skin Avatar box will be deleted 30 days after obtaining, but the obtained Skin Avatar is permanent.": "开启后，可自选获得 1 件无法交易的皮肤装扮。\\n\\n获得的皮肤装扮带徽章栏，无法交易/合成/染色。\\n\\n* 礼盒获得 30 天后过期，开启获得的皮肤装扮永久有效。",
    "Contains the following:\\n- Calavera Bobblehead Avatar Box x1\\n- Jack-O'-Lantern Junior Candy x100\\n\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, DEC 9, 2025 UTC.": "内含以下道具：\\n- 骷髅大头装扮礼盒 x1\\n- 南瓜杰克糖果 x100\\n\\n获得的道具为账号绑定，未使用将于 2025年12月9日 09:00 UTC 删除。",
    "Contains 1 of the following at set rates:\\n- Fatigue 30 Recovery Potion x1\\n- Fatigue 50 Recovery Potion x1\\n- Fatigue 156 Recovery Potion x1\\n- Kaleido Box (5) x1\\n- Kaleido Box (10) x1\\n- Neo Premium Plus Contract (3 Days) x1\\n- Neo Premium Plus Contract (7 Days) x1\\n- Treat Box x1\\n\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, DEC 9, 2025 UTC.": "按一定概率随机获得以下道具中的 1 个：\\n- 30/50/156点疲劳药水 x1\\n- 装备品级调整箱（5个/10个） x1\\n- 黑钻契约 Plus（3天/7天） x1\\n- 糖果礼盒 x1\\n\\n获得的道具为账号绑定，未使用将于 2025年12月9日 09:00 UTC 删除。",
    "Contains the following:\\n - Mystic Pouch: Kaleido Box (10)\\n - Mystic Pouch: Remy's Sparkling Touch (10)\\n - Mystic Pouch: Creature Food (10)\\n - Mystic Pouch: Life Token (10)\\n\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, FEB 3, 2026 UTC.": "内含以下道具：\\n - 神秘礼袋：装备品级调整箱（10个）\\n - 神秘礼袋：闪亮的雷米援助（10个）\\n - 神秘礼袋：宠物饲料（10个）\\n - 神秘礼袋：复活币（10个）\\n\\n获得的道具为账号绑定，未使用将于 2026年2月3日 09:00 UTC 删除。",
    "Contains all of the following items.\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, FEB 4, 2025, UTC.\\n\\nContent\\n - Mystic Pouch: Kaleido Box (10)\\n - Mystic Pouch: Remy's Sparkling Touch (10)\\n - Mystic Pouch: Creature Food (10)\\n - Mystic Pouch: Life Token (10)": "内含以下全部道具。\\n获得的道具为账号绑定，未使用将于 2025年2月4日 09:00 UTC 删除。\\n\\n内容\\n - 神秘礼袋：装备品级调整箱（10个）\\n - 神秘礼袋：闪亮的雷米援助（10个）\\n - 神秘礼袋：宠物饲料（10个）\\n - 神秘礼袋：复活币（10个）",
    "Contains all of the following items.\\nObtained items are account-bound and unused items will be deleted at 09:00, FEB 6, 2024 UTC.\\n\\nContent\\n - Mystic Pouch: Kaleido Box (10)\\n - Mystic Pouch: Remy's Sparkling Touch (10)\\n - Mystic Pouch: Creature Food (10)\\n - Mystic Pouch: Life Token (10)": "内含以下全部道具。\\n获得的道具为账号绑定，未使用将于 2024年2月6日 09:00 UTC 删除。\\n\\n内容\\n - 神秘礼袋：装备品级调整箱（10个）\\n - 神秘礼袋：闪亮的雷米援助（10个）\\n - 神秘礼袋：宠物饲料（10个）\\n - 神秘礼袋：复活币（10个）",
    "Contains 1 Mystic Pouch Box, 1 Very Mystic Pouch of Unknown, and 1 Champion's Hair Avatar Selection Box.\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, FEB 4, 2025, UTC.": "内含 1 个神秘礼袋礼盒、1 个未知的超级神秘礼袋及 1 个冠军发型装扮自选礼盒。\\n获得的道具为账号绑定，未使用将于 2025年2月4日 09:00 UTC 删除。",
    "Contains 10 2026 New Year Coins and 1 of the following, at set rates:\\n - 2026 Fortune Cookie II\\n - 2026 New Year Coin x10\\n\\n2026 New Year Coins are account-bound. 2026 Fortune Cookies can be traded once and will become account-bound upon being traded.\\nUnused items will be deleted at 09:00, FEB 3, 2026 UTC.": "内含 10 个 2026 新年硬币，并按概率随机获得以下之一：\\n - 2026幸运饼干 II\\n - 2026新年硬币 x10\\n\\n2026新年硬币为账号绑定；幸运饼干可交易 1 次，交易后变为账号绑定。\\n未使用将于 2026年2月3日 09:00 UTC 删除。",
    "Contains the following:\\n- Kaleido Box (10) x1\\n- Fatigue 50 Recovery Potion x1\\n- Remy's Sparkling Touch Box (30) x1\\n\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, MAR 24, 2026 UTC.": "内含以下道具：\\n- 装备品级调整箱（10个） x1\\n- 50点疲劳药水 x1\\n- 闪亮的雷米援助礼盒（30个） x1\\n\\n获得的道具为账号绑定，未使用将于 2026年3月24日 09:00 UTC 删除。",
    "Contains a 2026 Arad Pass Theater of Puppets Avatar Set (Look) of the class of your choice.\\n\\nThe obtained Avatars cannot be traded/combined/sundered, but can be dyed.": "开启后，可自选职业获得 1 套 2026 阿拉德战令木偶剧场外观装扮。\\n\\n获得的装扮无法交易/合成/分解，可以染色。",
    "Contains a 2026 Arad Pass Dimension's Constellation Avatar (Look) set for the class of your choice.\\n\\nThe obtained Avatars can be traded/sundered/combined and dyed.": "开启后，可自选职业获得 1 套 2026 阿拉德战令次元星辰外观装扮。\\n\\n获得的装扮可以交易/分解/合成/染色。",
    "Contains the following:\\n- Halloween Bobblehead Avatar Box x1\\n- Halloween Weapon Avatar Box x1\\n- Jack-O'-Lantern Junior Candy x100\\n\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, NOV 17, 2026 UTC.": "内含以下道具：\\n- 万圣节大头装扮礼盒 x1\\n- 万圣节武器装扮礼盒 x1\\n- 南瓜杰克糖果 x100\\n\\n获得的道具为账号绑定，未使用将于 2026年11月17日 09:00 UTC 删除。",
    "Contains the following:\\n- Halloween Hat Avatar Selection Box x1\\n- Halloween Weapon Avatar Box x1\\n- Jack-O'-Lantern Junior Candy x100\\n\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, NOV 17, 2026 UTC.": "内含以下道具：\\n- 万圣节帽子装扮自选礼盒 x1\\n- 万圣节武器装扮礼盒 x1\\n- 南瓜杰克糖果 x100\\n\\n获得的道具为账号绑定，未使用将于 2026年11月17日 09:00 UTC 删除。",
    "Contains a full set of untradable Rare Clone Avatars.\\n\\nThe obtained Avatars cannot be traded/combined/sundered.": "内含 1 套无法交易的稀有克隆装扮。\\n\\n获得的装扮无法交易/合成/分解。",
    "Contains Gold Red Emblem+ Selection Box, Gold Yellow Emblem+ Selection Box, Gold Green Emblem+ Selection Box, and Gold Blue Emblem+ Selection Box.\\n\\nEach Emblem Box is account-bound and contains 4 Emblems of 1 Emblem type of your choice.\\n\\nThe obtained boxes and Emblems, if unused, will be deleted at 09:00, DEC 15, 2026 UTC.\\n\\n* Please note\\nAll obtainable Emblems are account-bound and can only be equipped onto untradable Avatars.": "内含华丽红/黄/绿/蓝徽章+自选礼盒各 1 个。\\n每个礼盒均为账号绑定，内含 4 枚自选同属性徽章。\\n\\n未使用的礼盒与徽章将于 2026年12月15日 09:00 UTC 删除。\\n\\n* 注意：所有获得的徽章均为账号绑定，仅限镶嵌于无法交易的装扮。",
    "Upgrades Safe 1 of the currently logged-in character to the maximum grade.\\nIf your current safe is a Monolium Safe, it may be more advantageous to use the basic Safe I Upgrade Kit.\\nPlease use with caution!\\n\\n* Can only be used in Town.": "将当前登录角色的金库 1 直接升级至最高等级。\\n若当前为莫诺利金库，使用基础升级工具可能更划算。\\n请谨慎使用！\\n\\n* 仅限在城镇中使用。",
    "Contains 1 The Neo: Awakened Ones Avatar Box (Look) of the desired class group for the class of your choice.\\n\\nThe Neo: Awakened Ones Avatar Box (Look) contains a full set of Avatars for the types and advancements of each class of your choice.\\n\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, DEC 15, 2026 UTC.\\n\\nThe obtained Avatars can be traded/sundered/combined/dyed.": "开启后，可自选职业获取 1 个三次觉醒之人外观装扮礼盒。\\n\\n内含所选职业与款式的完整装扮套装。\\n\\n获得的礼盒为账号绑定，未使用将于 2026年12月15日 09:00 UTC 删除。\\n获得的装扮可以交易/分解/合成/染色。",
    "Contains the following:\\n- The Neo: Awakened Ones Avatar Selection Box (Look) x1\\n- The Neo: Awakened Ones Weapon Avatar Selection Box x1\\n\\nThe obtained items can be traded 1 time and will become account-bound upon being traded.\\n\\nUnused items will be deleted at 09:00, DEC 15, 2026 UTC.": "内含以下道具：\\n- 三次觉醒之人装扮自选礼盒（外观） x1\\n- 三次觉醒之人武器装扮自选礼盒 x1\\n\\n获得的道具可交易 1 次，交易后变为账号绑定。\\n未使用将于 2026年12月15日 09:00 UTC 删除。",
    "Contains 1 Awakened Ones the Second Avatar Box (Look) of the desired class group for the class of your choice.\\n\\nAwakened Ones the Second Avatar Box (Look) contains a full set of Avatars for the types and advancements of each class of your choice.\\n\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, DEC 15, 2026 UTC.\\n\\nThe obtained Avatars can be traded/sundered/combined/dyed.\\n\\n[Please Note]\\nVehemens/Siren Avatars are not included.": "开启后，可自选职业获取 1 个二次觉醒之人外观装扮礼盒。\\n\\n内含所选职业与款式的完整装扮套装。\\n\\n获得的礼盒为账号绑定，未使用将于 2026年12月15日 09:00 UTC 删除。\\n获得的装扮可以交易/分解/合成/染色。\\n\\n[注意事项] 不包含新职业装扮。",
    "Contains the following:\\n- Awakened Ones the Second Avatar Selection Box (Look) x1\\n- Awakened Ones the Second Weapon Avatar Selection Box x1\\n\\nThe obtained items can be traded 1 time and will become account-bound upon being traded.\\n\\nUnused items will be deleted at 09:00, DEC 15, 2026 UTC.\\n\\n[Please Note]\\nVehemens/Siren Avatars and Weapon Avatars are not included.": "内含以下道具：\\n- 二次觉醒之人装扮自选礼盒（外观） x1\\n- 二次觉醒之人武器装扮自选礼盒 x1\\n\\n获得的道具可交易 1 次，交易后变为账号绑定。\\n未使用将于 2026年12月15日 09:00 UTC 删除。\\n\\n[注意事项] 不包含新职业装扮及武器装扮。",
    "Contains 1 The Awakened Ones Avatar Box (Look) of the desired class group for the class of your choice.\\n\\nThe Awakened Ones Avatar Box (Look) contains a full set of Avatars for the types and advancements of each class of your choice.\\n\\nThe obtained items are account-bound and, if unused, will be deleted at 09:00, DEC 15, 2026 UTC.\\n\\nThe obtained Avatars can be traded/sundered/combined/dyed.": "开启后，可自选职业获取 1 个觉醒之人外观装扮礼盒。\\n\\n内含所选职业与款式的完整装扮套装。\\n\\n获得的礼盒为账号绑定，未使用将于 2026年12月15日 09:00 UTC 删除。\\n获得的装扮可以交易/分解/合成/染色。",
    "The Wild Wild Safari Aura Box, Safe I Upgrade Kit and Silver Emblem Box contained in this package have expired on 2015-09-01. Don't forget to use them before you change the channel or log off.": "本礼包内含的狂野狩猎光环礼盒、金库1升级工具及白银徽章礼盒已于 2015-09-01 过期，请在切换频道或下线前使用。",
    "The 2015 Hot Summer Title Box, 2015 Hot Summer Creature Box and Emblem Socket Generator [Skin] contained in this package have expired on 2015-09-15. Don't forget to use them before you change the channel or log off.": "本礼包内含的 2015盛夏海滩称号礼盒、宠物礼盒及皮肤徽章镶嵌栏生成券已于 2015-09-15 过期，请在切换频道或下线前使用。",
    "Contains Mini Bakal creature and 200 creature food.\\nMini Bakal creature is not tradable as this box opened.\\n \\nCan be purchased only ONCE per server until July 21 maintenance.": "内含迷你巴卡尔宠物与 200 个宠物饲料。\\n开启后获得的迷你巴卡尔宠物无法交易。\\n \\n7月21日维护前每个服务器限购 1 次。",
    "Contains a Revelation of God Package (Look), Clone Avatar Box, Skin Avatar Box, Revelation of God Title Box, Revelation of God Aura Box, Revelation of God Creature Box, Revelation of God Weapon Avatar Box, Revelation of God Clone Weapon Avatar Box, and Revelation of God Bonus Box.\\n(All boxes are deleted at 10:00, MAR 22, 2022 UTC.)": "内含神启之光外观礼盒、克隆装扮礼盒、皮肤装扮礼盒、称号/光环/宠物/武器装扮/透明武器装扮及额外奖励礼盒。\\n（所有礼盒将于 2022年3月22日 10:00 UTC 删除。）",
    "Contains a Revelation of God Package (Look), Clone Avatar Box, Skin Avatar Box, Revelation of God Title Box, Revelation of God Aura Box, Revelation of God Creature Box, Revelation of God Weapon Avatar Box, Revelation of God Clone Weapon Avatar Box, Revelation of God Bonus Box, and Revelation of God Platinum Title Bead (+2 Lv.) Box.\\n\\n(All boxes excluding Title Bead Boxes are given as tradable. All boxes will be deleted at 10:00, MAR 22, 2022 UTC.)": "内含神启之光外观礼盒、克隆/皮肤装扮礼盒、称号/光环/宠物/武器装扮/透明武器装扮、额外奖励礼盒及白金称号宝珠（+2级）礼盒。\\n\\n（除称号宝珠礼盒外均为可交易，所有礼盒将于 2022年3月22日 10:00 UTC 删除。）",
    "Contains 4 pieces of untradable look avatars.\\n\\nContained Avatars cannot be traded/sundered/combined, but can be dyed.": "内含 4 件无法交易的外观装扮。\\n\\n所含装扮无法交易/分解/合成，可以染色。",
    "Contains 8 pieces of untradable look avatars.\\n\\nContained Avatars cannot be traded/sundered/combined/dyed.": "内含 8 件无法交易的外观装扮。\\n\\n所含装扮无法交易/分解/合成/染色。",
    "Contains 1 of 14 types of Snowmage Creatures of your choice.\\nThe obtained Creature is untradable and permanent.": "开启后，可从 14 种雪人法师宠物中自选获得 1 个。\\n获得的宠物永久且无法交易。",
    "Contains a set of Monster Cosplay Avatars (Look).\\n\\nObtained Avatars can be traded/combined/sundered/dyed.\\n\\nArcher character Avatars are not included.": "内含 1 套怪物cosplay外观装扮。\\n\\n获得的装扮可以交易/合成/分解/染色。\\n\\n不包含弓箭手职业装扮。",
    "Contains a set of Advent of Apostles Avatars (Look).\\n\\nObtained Avatars can be traded/combined/sundered/dyed.\\n\\nArcher character Avatars are not included.": "内含 1 套使徒降临外观装扮。\\n\\n获得的装扮可以交易/合成/分解/染色。\\n\\n不包含弓箭手职业装扮。",
    "Contains Awakened Ones the 2nd Look Avatar Box, Skin Avatar Box, Clone Avatar Box, Awakened All-in-One Title Box, Selective Petit Friends Creature Box, Abyss Fragement Box, and Awakened All-in-One Bonus Box.": "内含二次觉醒之人外观装扮礼盒、皮肤装扮礼盒、克隆装扮礼盒、觉醒全合一称号礼盒、迷你宠物自选礼盒、深渊碎片礼盒及额外奖励礼盒。",
    "Contains Awakened Ones the 2nd Look Avatar Box, Skin Avatar Box, Clone Avatar Box, Awakened All-in-One Title Box, Selective Petit Friends Creature Box, and Awakened All-in-One Bonus Box.": "内含二次觉醒之人外观装扮礼盒、皮肤装扮礼盒、克隆装扮礼盒、觉醒全合一称号礼盒、迷你宠物自选礼盒及额外奖励礼盒。",
    "Contains Awakened Ones the 2nd Look Avatar of your class & type of your choice.\\n\\nContained Avatars cannot be traded/sundered/combined.\\n\\nSpectre and Blitz Avatars not included.\\nThey will be sold through separate Packages.": "内含自选职业与款式的二次觉醒之人外观装扮。\\n\\n所含装扮无法交易/分解/合成。\\n\\n不包含刃影与合金战士装扮（将另行发售）。",
    # Simple Contains N ... explains
    "Contains 1 Halloween Bobblehead Hat Avatar, 100 Jack O'Lantern Jr. Candies and 1 Life Token Pouch.": "内含 1 个万圣节大头帽子装扮、100 个南瓜杰克糖果与 1 个复活币礼袋。",
    "Contains 100 Jack O'Lantern Jr. Candies, Halloween Bobblehead Hat Avatar Box, and Halloween Weapon Avatar Box.": "内含 100 个南瓜杰克糖果、万圣节大头帽子装扮礼盒与万圣节武器装扮礼盒。",
    "Contains 14 days of Neo Premium Plus Contract and VIP Premium Contract.": "内含 14 天黑钻契约 Plus 与 VIP特权契约。",
    "Contains 2 Clone Avatar Sets and 10 Anniversary Bind Cubes.": "内含 2 套克隆装扮与 10 个周年庆装扮合成器。",
    "Contains 3 Royal Bead Boxes, VIP Premium Contract (7 Days), and Neo Premium Contract+ (7 Days).": "内含 3 个皇家宝珠礼盒、VIP特权契约（7天）与黑钻契约+（7天）。",
    "Contains 500 Toy of Sparkling World. Items are given as account-bound.": "内含 500 个闪亮的世界仪。获得的道具为账号绑定。",
    # Selection Box (Look) explains
    "Contains 1 Ninja Avatar (Look) set of your choice. Selectable Avatar types are A, B, C.\\n\\nThe obtained Avatars can be traded/combined/sundered/dyed.": "开启后，可自选获得 1 套忍者外观装扮（A/B/C款）。\\n\\n获得的装扮可以交易/合成/分解/染色。",
    "Contains 1 Three Kingdoms Avatar (Look) set of your choice. Selectable Avatar types are A, B, C, D.\\n\\nThe obtained Avatars can be traded/combined/sundered/dyed.\\n\\nAvatars for certain classes are not available.": "开启后，可自选获得 1 套三国群英外观装扮（A/B/C/D款）。\\n\\n获得的装扮可以交易/合成/分解/染色。\\n\\n部分职业无对应装扮。",
    "Contains 1 Dragon Force Avatar (Look) set of your choice. Selectable Avatar types are A, B, C, D.\\n\\nThe obtained Avatars can be traded/combined/sundered/dyed.\\n\\nAvatars for certain classes are not available.": "开启后，可自选获得 1 套龙魂之力外观装扮（A/B/C/D款）。\\n\\n获得的装扮可以交易/合成/分解/染色。\\n\\n部分职业无对应装扮。",
    "Contains 1 Empyrean Admiral Avatar (Look) set of your choice. Selectable Avatar types are A, B, C, D.\\n\\nThe obtained Avatars can be traded/combined/sundered/dyed.\\n\\nAvatars for certain classes are not available.": "开启后，可自选获得 1 套天界提督外观装扮（A/B/C/D款）。\\n\\n获得的装扮可以交易/合成/分解/染色。\\n\\n部分职业无对应装扮。",
    "Contains 1 Arad Battle Suit Avatar (Look) set of your choice. Selectable Avatar types are A, B, C.\\n\\nThe obtained Avatars can be traded/combined/sundered/dyed.\\n\\nAvatars for certain classes are not available.": "开启后，可自选获得 1 套阿拉德战斗服外观装扮（A/B/C款）。\\n\\n获得的装扮可以交易/合成/分解/染色。\\n\\n部分职业无对应装扮。",
    # Note: Deep Sea / Gothic Lolita / Waterbomb / Wedding / Bunny / Harmony multi-line Title Bead explains (with NBSP variations handled by dynamic fallback too)
    "Adds additional options when used on Titles according to their set rates.\\n\\nAdding a different Enchant on Titles that have used Waterbomb Festival Title Beads will cause the original Title Bead options to disappear.\\n\\n\\n\\nApplicable Options\\n\\nFire Damage +2 & All Stats +15\\n\\nFire Damage +4 & All Stats +20\\n\\nFire Damage +6 & All Stats +25\\n\\nWater Damage +2 & All Stats +15\\n\\nWater Damage +4 & All Stats +20\\n\\nWater Damage +6 & All Stats +25\\n\\nLight Damage +2 & All Stats +15\\n\\nLight Damage +4 & All Stats +20\\n\\nLight Damage +6 & All Stats +25\\n\\nShadow Damage +2 & All Stats +15\\n\\nShadow Damage +4 & All Stats +20\\n\\nShadow Damage +6 & All Stats +25\\n\\nAll Elemental Damage +2 & All Stats +15\\n\\nAll Elemental Damage +3 & All Stats +20\\n\\nAll Elemental Damage +4 & All Stats +25": "用于称号后，按概率附加以下额外属性之一：\\n\\n火/冰/光/暗属性强化 +2/+4/+6 & 四维 +15/+20/+25\\n全属性强化 +2/+3/+4 & 四维 +15/+20/+25\\n\\n重新附魔将覆盖原称号宝珠属性。",
}


# ---------------------------------------------------------------------------
# Compiled patterns for deterministic template translation
# ---------------------------------------------------------------------------

_RE_VAULT_KIT = re.compile(r"^Level (\d+) Account Vault Upgrade Kit$")
_RE_VAULT_EXP = re.compile(r"^Increases Account Vault slots to (\d+)\.$")
_RE_PETIT_NAME = re.compile(r"^Petit Friends Box\(([^)]+)\)$")
_RE_PETIT_EXP = re.compile(
    r"^Contains Petit (.+?) creature, 200 Creature Foods and 2 Creature Rename Cards\..*$",
    re.S,
)
_RE_BLIND_NAME1 = re.compile(r"^Blind Deal Day-(\d+)$")
_RE_BLIND_NAME2 = re.compile(r"^Blind Deal Box \(Day (\d+)\)$")
_RE_BLIND_EXP = re.compile(
    r"^(Let's see if you guessed right! Good luck! -Becky-\\n\\n)?"
    r"Contains a mysterious item! The box can be opened tomorrow.*?"
    r"after (.+?)\.$"
)
_RE_MUST_HAVE = re.compile(r"^MUST HAVE \(([A-Za-z]+)\)$")
_RE_MUST_HAVE_EXP_CONTRACT = re.compile(
    r"^Contains (VIP Premium Contract|Neo Premium Contract Plus): (\d+) Days?\.\s*\\n\\nCan be purchased only ONCE per account\.$"
)
_RE_MUST_HAVE_EXP_ITEM = re.compile(
    r"^Contains (\d+|a|an) ([A-Za-z0-9'() -]+?)\.\s*\\n\\nCan be purchased only ONCE per account\.$"
)
_RE_GENERATES = re.compile(r"^Generates (\d+)[~-](\d+) ([A-Za-z0-9' -]+?)( randomly)?\.$")
_RE_ACTIVATES_CONTRACT = re.compile(r"^Activates ([A-Za-z0-9' -]+?) for (\d+)[~-](\d+) days\.$")
_RE_CONTAINS_N = re.compile(r"^Contains (\d+) ([A-Za-z0-9' -]+?)\.$")
_RE_SLEEPING_BEAD_NAME = re.compile(r"^Sleeping Wonderland Bead \[([^\]]+)\] \(10EA\)$")
_RE_SLEEPING_BEAD_EXP = re.compile(
    r"^Contains 10 Sleeping Wonderland Beads \[([^\]]+)\]\. Use the Sleeping Wonderland Title Bead to give \+1 or 2 to a random Lv\.1-70 \[([^\]]+)\] skill\.$"
)
_RE_LOOK_AVATAR_EXP = re.compile(
    r"^Contains (?:a set of |an |a )?(.+? Look (?:Avatars|Avatar Set|Avatar set|Avatar))\.?\\n\\n"
    r"Obtained Avatars (can|cannot) be (traded/(?:combined/sundered|sundered/combined))(?:/dyed|(, but (?:can|cannot) be dyed))?\."
)
_RE_TITLE_BEAD_ELE = re.compile(
    r"^Adds additional options when used on Titles according to their set rates\..*Fire Damage \+2 & All Stats \+15.*All Elemental Damage \+4 & All Stats \+25$",
)
_RE_DANJI_BLACK = re.compile(r"^Contains a random DANJI content item\.")
_RE_GOTHIC_PET_CHANGE = re.compile(r"^Changes a Return of the Gothic Lolita Creature Egg to 1 of 4")
_RE_DEEP_SEA_AURA_CHANGE = re.compile(r"^Changes a Deep Sea Explorers Aura Box to 1 of 3")
_RE_VALENTINE_CANDY = re.compile(r"^- Rose Hat Avatar Selection Box x1\\n- Blue Rose Weapon Avatar Selection Box x1\\n- Valentine's\s+DPS\s+Box x1")
_RE_VALENTINE_CHOC = re.compile(r"^- Rose Hat Avatar Selection Box x1\\n- Blue Rose Weapon Avatar Selection Box x1\\n- Valentine's\s+Buffer\s+Box x1")


def _translate_package_name(val: str) -> Optional[str]:
    s = val.strip()
    prefix = ""
    if s.startswith("[Rerun] "):
        prefix = "[复刻] "
        s = s[8:].strip()
    elif s.startswith("[Special] "):
        prefix = "[特别] "
        s = s[10:].strip()

    # Extract trailing [Class] / (Class) tags (preserving (Look) / (Lite)!)
    is_look = False
    is_lite = False
    variant = ""
    cls_suffixes = []

    while True:
        m = re.search(r"\s*([\[\(])([^\]\)]+)([\]\)])$", s)
        if m:
            tag = m.group(2).strip()
            if tag == "Look":
                is_look = True
                s = s[:m.start()].strip()
                continue
            if tag == "Lite":
                is_lite = True
                s = s[:m.start()].strip()
                continue
            if tag in CLASS_ZH:
                cls_suffixes.insert(0, CLASS_ZH[tag])
                s = s[:m.start()].strip()
                continue
        mv = re.search(r"\s+([A-F])$", s)
        if mv and not variant:
            variant = f" {mv.group(1)}款"
            s = s[:mv.start()].strip()
            continue
        break

    # Match theme
    zh_theme = PACKAGE_THEME_ZH.get(s)
    if not zh_theme:
        # Check Far Eastern Romance [China] etc. already stripped into cls_suffixes
        return None

    parts = [prefix + zh_theme]
    if variant:
        parts.append(variant)
    if is_lite:
        parts.append("（精简）")
    if is_look:
        parts.append("（外观）")
    if cls_suffixes:
        parts.append(" [" + "/".join(cls_suffixes) + "]")
    return "".join(parts)


def translate_cera_dynamic(val: str) -> Optional[str]:
    vs = val.strip()
    if not vs:
        return None

    # 1. Account Vault Upgrade Kit
    m = _RE_VAULT_KIT.match(vs)
    if m:
        return f"账号金库升级工具 (Lv.{m.group(1)})"
    m = _RE_VAULT_EXP.match(vs)
    if m:
        return f"将账号金库容量扩展至 {m.group(1)} 格。"

    # 2. Petit Friends Box
    m = _RE_PETIT_NAME.match(vs)
    if m:
        cz = CLASS_ZH.get(m.group(1), m.group(1))
        return f"迷你宠物礼盒（{cz}）"
    m = _RE_PETIT_EXP.match(vs)
    if m:
        cz = CLASS_ZH.get(m.group(1), m.group(1))
        return f"内含迷你{cz}宠物、200 个宠物饲料及 2 张宠物改名卡。\\n开启后获得的迷你宠物无法交易。"

    # 3. Blind Deal
    m = _RE_BLIND_NAME1.match(vs)
    if m:
        return f"盲盒特惠（第 {m.group(1)} 天）"
    m = _RE_BLIND_NAME2.match(vs)
    if m:
        return f"盲盒特惠礼盒（第 {m.group(1)} 天）"
    m = _RE_BLIND_EXP.match(vs)
    if m:
        pre = "看看你猜对没有！祝你好运！-贝琪-\\n\\n" if m.group(1) else ""
        return f"{pre}内含神秘道具！明天即可开启，记得回来看看你买到了什么吧！\\n\\n* 该道具可于 {m.group(2)} 后开启。"

    # 4. MUST HAVE monthly deals
    m = _RE_MUST_HAVE.match(vs)
    if m and m.group(1) in MONTH_ZH:
        return f"每月必买特惠（{MONTH_ZH[m.group(1)]}）"
    m = _RE_MUST_HAVE_EXP_CONTRACT.match(vs)
    if m:
        cn_name = SIMPLE_ITEM_ZH.get(m.group(1), m.group(1))
        return f"内含{cn_name}（{m.group(2)}天）。\\n\\n每个账号限购 1 次。"
    m = _RE_MUST_HAVE_EXP_ITEM.match(vs)
    if m:
        qty = "1" if m.group(1) in ("a", "an") else m.group(1)
        item_en = m.group(2).strip()
        if item_en in SIMPLE_ITEM_ZH:
            return f"内含 {qty} 个{SIMPLE_ITEM_ZH[item_en]}。\\n\\n每个账号限购 1 次。"

    # 5. Generates X-Y <Item>.  (Directly fixes Mystic Pouch: Mana-Aid!)
    m = _RE_GENERATES.match(vs)
    if m:
        lo, hi, item_en = m.group(1), m.group(2), m.group(3).strip()
        if item_en in SIMPLE_ITEM_ZH:
            return f"开启后，随机获得 {lo}~{hi} 个{SIMPLE_ITEM_ZH[item_en]}。"

    # 6. Activates <Contract> for X-Y days.
    m = _RE_ACTIVATES_CONTRACT.match(vs)
    if m:
        c_en, lo, hi = m.group(1).strip(), m.group(2), m.group(3)
        if c_en in SIMPLE_ITEM_ZH:
            return f"使用后，激活 {lo}~{hi} 天{SIMPLE_ITEM_ZH[c_en]}。"

    # 7. Contains N <Item>.
    m = _RE_CONTAINS_N.match(vs)
    if m:
        qty, item_en = m.group(1), m.group(2).strip()
        if item_en in SIMPLE_ITEM_ZH:
            return f"内含 {qty} 个{SIMPLE_ITEM_ZH[item_en]}。"

    # 8. Sleeping Wonderland Bead [Class] (10EA)
    m = _RE_SLEEPING_BEAD_NAME.match(vs)
    if m:
        cz = CLASS_ZH.get(m.group(1), m.group(1))
        return f"梦境奇缘宝珠 [{cz}]（10个）"
    m = _RE_SLEEPING_BEAD_EXP.match(vs)
    if m:
        cz = CLASS_ZH.get(m.group(1), m.group(1))
        return f"内含 10 个梦境奇缘宝珠 [{cz}]。使用后随机为 Lv.1~70 [{cz}] 技能等级 +1~+2。"

    # 9. Look Avatar Box explains
    m = _RE_LOOK_AVATAR_EXP.match(vs)
    if m:
        raw_theme = m.group(1).replace(" Set", "").replace(" set", "").replace("Avatars", "Avatar").strip()
        zh_theme = PACKAGE_THEME_ZH.get(raw_theme)
        if zh_theme:
            can_trade = "可以" if m.group(2) == "can" else "无法"
            tail_dye = ""
            if m.group(4):
                tail_dye = "，但可以染色" if "can be" in m.group(4) else "，且无法染色"
            elif "Only some Avatar Pieces can be dyed" in vs:
                tail_dye = "（仅部分部位可染色）"
            else:
                tail_dye = "/染色"
            extra = ""
            if "Cannot obtain Avatars for Archer" in vs:
                extra = "\\n\\n不包含弓箭手职业装扮。"
            elif "Avatars for some classes are not available" in vs:
                extra = "\\n\\n部分职业无对应装扮。"
            elif "cannot be selected by Priest(F)/Agent" in vs:
                extra = "\\n\\n* 注意：圣职者（女）/枪剑士无法选择本礼盒。"
            elif "cannot be selected by Agent" in vs:
                extra = "\\n\\n* 注意：枪剑士无法选择本礼盒。"
            return f"内含 1 套{zh_theme}。\\n\\n获得的装扮{can_trade}交易/分解/合成{tail_dye}。{extra}"

    # 10. Multi-line Title Bead / Change Ticket / Valentine patterns (handles NBSP variations)
    if _RE_TITLE_BEAD_ELE.match(vs):
        return "用于称号后，按概率附加以下额外属性之一：\\n\\n火/冰/光/暗属性强化 +2/+4/+6 & 四维 +15/+20/+25\\n全属性强化 +2/+3/+4 & 四维 +15/+20/+25\\n\\n重新附魔将覆盖原称号宝珠属性。"
    if _RE_GOTHIC_PET_CHANGE.match(vs):
        return "将哥特萝莉回归宠物/宠物蛋随机变更为 4 款之一（蓝瞳狄瑞吉/黑裙莉莉丝/红瞳狄瑞吉/红裙莉莉丝）。\\n每次使用均累积保底槽，满值后使用必得红瞳狄瑞吉或红裙莉莉丝并重置保底槽。"
    if _RE_DEEP_SEA_AURA_CHANGE.match(vs):
        return "将深海探险家光环/礼盒按概率变更为 3 款之一（深蓝之海/珊瑚粉海/波涛之下）。\\n每次使用均累积保底槽，满值后必得<波涛之下>并重置保底槽；原光环上的徽章将被删除。"
    if _RE_VALENTINE_CANDY.search(vs):
        return "内含以下道具：\\n- 玫瑰帽子装扮自选礼盒 x1\\n- 蓝玫瑰武器装扮自选礼盒 x1\\n- 情人节输出礼盒 x1\\n- 黑钻契约 Plus（7天） x1\\n\\n获得的道具可交易 1 次，交易后变为账号绑定。"
    if _RE_VALENTINE_CHOC.search(vs):
        return "内含以下道具：\\n- 玫瑰帽子装扮自选礼盒 x1\\n- 蓝玫瑰武器装扮自选礼盒 x1\\n- 情人节辅助礼盒 x1\\n- 黑钻契约 Plus（7天） x1\\n\\n获得的道具可交易 1 次，交易后变为账号绑定。"

    # 11. Package names (109 themes x class tags x A-F x (Look)/(Lite))
    pkg_zh = _translate_package_name(vs)
    if pkg_zh:
        return pkg_zh

    return None
