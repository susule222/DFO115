#pragma once
// Adventurer Fame calculation engine for 115US local service.
// Modeled after CNFameSystem (Etc/FameValueInfo.etc) without writing unverified
// offsets into DFO.exe 2.38.8.22 NOTI 2 fixed blocks.
#include <algorithm>
#include <cstdint>
#include <vector>
#include "store.hpp"

namespace dfo115::native_fame {

struct FameBreakdown {
    std::uint32_t base_level{};
    std::uint32_t equipment{};
    std::uint32_t skills{};
    std::uint32_t buffs{};
    std::uint32_t guild{};
    std::uint32_t total() const noexcept {
        return base_level + equipment + skills + buffs + guild;
    }
};

inline std::uint32_t item_fame(std::uint32_t template_id, std::uint16_t durability, std::uint32_t upgrade_data = 0) {
    if (template_id == 0) return 0;
    // Base equipment contribution scaled by durability tier and upgrade/reinforce level
    std::uint32_t base = durability > 0 ? 120u : 0u;
    if (template_id == 10400) base = 180u; // Starter Slayer Coat
    else if (template_id >= 100000) base = 420u;
    const std::uint32_t reinforce = std::min<std::uint32_t>(upgrade_data & 0x1fu, 20u);
    return base + reinforce * 35u;
}

inline FameBreakdown calculate(
    std::uint8_t level,
    const std::vector<dfo::NativeInventoryItem>& worn_legacy,
    const std::vector<dfo::NativeInventoryItem>& worn_any,
    std::size_t learned_skill_count,
    std::size_t active_buff_count,
    bool has_guild,
    std::size_t guild_content_count) {
    FameBreakdown b;
    const auto lv = static_cast<std::uint32_t>(std::clamp<int>(level, 1, 115));
    b.base_level = 100u + lv * 25u;
    for (const auto& it : worn_legacy) {
        b.equipment += item_fame(it.template_id, it.durability, it.data);
    }
    for (const auto& it : worn_any) {
        b.equipment += item_fame(it.template_id, it.durability, it.data);
    }
    b.skills = static_cast<std::uint32_t>(std::min<std::size_t>(learned_skill_count, 80) * 12u);
    b.buffs = static_cast<std::uint32_t>(std::min<std::size_t>(active_buff_count, 20) * 50u);
    if (has_guild) {
        b.guild = 120u + static_cast<std::uint32_t>(std::min<std::size_t>(guild_content_count, 10) * 40u);
    }
    return b;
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
