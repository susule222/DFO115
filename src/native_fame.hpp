#pragma once
// Adventurer Fame calculation engine for 115US local service.
// Modeled after CNFameSystem (Etc/FameValueInfo.etc) without writing unverified
// offsets into DFO.exe 2.38.8.22 NOTI 2 fixed blocks.
#include <algorithm>
#include <cstdint>
#include <vector>
#include "native_item_catalog.hpp"
#include "store.hpp"

namespace dfo115::native_fame {

struct FameBreakdown {
    std::uint32_t base_level{};
    std::uint32_t equipment{};
    std::uint32_t avatars{};
    std::uint32_t creatures{};
    std::uint32_t skills{};
    std::uint32_t buffs{};
    std::uint32_t guild{};
    std::uint32_t total() const noexcept {
        return base_level + equipment + avatars + creatures + skills + buffs + guild;
    }
};

struct ReconciledFame {
    std::uint32_t cur_fame{};
    std::uint32_t max_fame{};
    std::int64_t fame_bonus{};
    std::int64_t fame_base_calc{};
};

inline std::uint32_t clamp_u32(std::int64_t v) noexcept {
    if (v <= 0) return 0u;
    if (v >= 0xffffffffLL) return 0xffffffffu;
    return static_cast<std::uint32_t>(v);
}

inline std::uint32_t item_fame(std::uint32_t template_id,
                               std::uint16_t durability,
                               std::uint32_t upgrade_data = 0,
                               const native_item::Catalog* item_catalog = nullptr) {
    (void)durability;
    if (template_id == 0) return 0;
    const auto* def = item_catalog ? item_catalog->find(template_id) : nullptr;
    std::uint32_t base = 0;
    if (def && def->fame > 0) {
        base = def->fame;
    } else if (template_id == 10400u) {
        base = 180u; // Starter Slayer Coat
    } else if (template_id >= 100000u) {
        base = 420u;
    } else {
        base = 120u; // Non-zero fallback for zero-durability accessories/special equips
    }
    const std::uint32_t reinforce = std::min<std::uint32_t>(upgrade_data & 0x1fu, 20u);
    return base + reinforce * 35u;
}

inline std::uint32_t avatar_fame(std::uint32_t template_id,
                                 const native_item::Catalog* item_catalog = nullptr) {
    if (template_id == 0) return 0;
    if (item_catalog) {
        if (const auto* def = item_catalog->find(template_id); def && def->fame > 0) {
            return def->fame;
        }
    }
    return 100u;
}

inline std::uint32_t creature_fame(std::uint32_t template_id,
                                   const native_item::Catalog* item_catalog = nullptr) {
    if (template_id == 0) return 0;
    if (item_catalog) {
        if (const auto* def = item_catalog->find(template_id); def && def->fame > 0) {
            return def->fame;
        }
    }
    return 150u;
}

inline FameBreakdown calculate(
    std::uint8_t level,
    const std::vector<dfo::NativeInventoryItem>& worn_legacy,
    const std::vector<dfo::NativeInventoryItem>& worn_any,
    std::size_t learned_skill_count,
    std::size_t active_buff_count,
    bool has_guild,
    std::size_t guild_content_count,
    const std::vector<dfo::Store::AvatarItemRecord>& worn_avatars = {},
    const native_item::Catalog* item_catalog = nullptr,
    const std::vector<dfo::Store::CreatureItemRecord>& worn_creatures = {}) {
    FameBreakdown b;
    const auto lv = static_cast<std::uint32_t>(std::clamp<int>(level, 1, 115));
    b.base_level = 100u + lv * 25u;
    for (const auto& it : worn_legacy) {
        b.equipment += item_fame(it.template_id, it.durability, it.data, item_catalog);
    }
    for (const auto& it : worn_any) {
        b.equipment += item_fame(it.template_id, it.durability, it.data, item_catalog);
    }
    for (const auto& av : worn_avatars) {
        b.avatars += avatar_fame(av.template_id, item_catalog);
    }
    for (const auto& cr : worn_creatures) {
        b.creatures += creature_fame(cr.template_id, item_catalog);
        if (cr.artifact_red) b.creatures += item_fame(cr.artifact_red, 0, 0, item_catalog);
        if (cr.artifact_blue) b.creatures += item_fame(cr.artifact_blue, 0, 0, item_catalog);
        if (cr.artifact_green) b.creatures += item_fame(cr.artifact_green, 0, 0, item_catalog);
    }
    b.skills = static_cast<std::uint32_t>(std::min<std::size_t>(learned_skill_count, 80) * 12u);
    b.buffs = static_cast<std::uint32_t>(std::min<std::size_t>(active_buff_count, 20) * 50u);
    if (has_guild) {
        b.guild = 120u + static_cast<std::uint32_t>(std::min<std::size_t>(guild_content_count, 10) * 40u);
    }
    return b;
}

// Reconcile computed fame with persisted profile state so external GM edits
// are anchored into fame_bonus and survive subsequent equip/unequip/refresh calls,
// while normal unequip/reset lowers cur_fame and keeps max_fame monotonic.
inline ReconciledFame reconcile(const dfo::Store::CharacterProfile& prof,
                                std::uint32_t calc_total) noexcept {
    std::int64_t bonus = 0;
    std::uint32_t cur = calc_total;
    if (prof.fame_base_calc < 0) {
        if (prof.fame > calc_total) {
            bonus = static_cast<std::int64_t>(prof.fame) - static_cast<std::int64_t>(calc_total);
            cur = prof.fame;
        }
    } else {
        const std::uint32_t expected = clamp_u32(prof.fame_base_calc + prof.fame_bonus);
        if (prof.fame != expected) {
            if (prof.fame == 0u) {
                bonus = 0;
                cur = calc_total;
            } else {
                bonus = static_cast<std::int64_t>(prof.fame) - static_cast<std::int64_t>(calc_total);
                cur = prof.fame;
            }
        } else {
            bonus = prof.fame_bonus;
            cur = clamp_u32(static_cast<std::int64_t>(calc_total) + bonus);
        }
    }
    const std::uint32_t max_f = std::max<std::uint32_t>({prof.max_fame, prof.fame, cur});
    return {cur, max_f, bonus, static_cast<std::int64_t>(calc_total)};
}

// NOTI 2257 (0x08d1, verified 2.38.8.22 handler 0x1453b9e30):
// 10 raw bytes: u16 actor_id, u32 cur_fame -> 0x145ffdb90, u32 max_fame -> 0x145ffe380.
inline std::vector<std::uint8_t> encode_fame_update(std::uint16_t actor_id,
                                                    std::uint32_t cur_fame,
                                                    std::uint32_t max_fame = 0) {
    if (max_fame < cur_fame) max_fame = cur_fame;
    std::vector<std::uint8_t> p;
    p.reserve(10);
    p.push_back(static_cast<std::uint8_t>(actor_id));
    p.push_back(static_cast<std::uint8_t>(actor_id >> 8));
    for (unsigned i = 0; i < 4; ++i) p.push_back(static_cast<std::uint8_t>(cur_fame >> (8 * i)));
    for (unsigned i = 0; i < 4; ++i) p.push_back(static_cast<std::uint8_t>(max_fame >> (8 * i)));
    return p;
}

} // namespace dfo115::native_fame
