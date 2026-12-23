#pragma once
// Profession / Expert Job system (Enchanter=1, Alchemist=2, Disassembler=3, Animator=4).
// Verified 2.38.8.22 handlers: NOTI 205 (0x1453f6b60), ACK 236 (0x14537ac00),
// ACK 239 (0x14536e4e0), ACK 240 (0x14538b880), ACK 603 (0x14537b8f0).
#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace dfo115::native_profession {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;

inline constexpr byte job_none = 0;
inline constexpr byte job_enchanter = 1;
inline constexpr byte job_alchemist = 2;
inline constexpr byte job_disassembler = 3;
inline constexpr byte job_animator = 4;

struct CraftRequest {
    std::uint32_t recipe_id{};
    std::uint16_t count{};
    std::uint16_t card_slot{};
};

struct CraftOutput {
    std::uint32_t template_id{};
    std::uint32_t per_craft_amount{};
};

struct EnchantCraftRequest {
    std::uint32_t card_slot{};
    std::uint32_t target_slot{};
    std::uint32_t count{};
};

struct RecipeDef {
    std::uint32_t recipe_id{};
    byte job{};
    std::uint32_t output_template{};
    std::uint32_t output_amount{1};
    std::uint32_t gold_cost{};
    std::uint32_t exp_gain{25};
};

namespace detail {
inline std::uint16_t u16(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint16_t>(static_cast<unsigned>(p[off]) |
                                     (static_cast<unsigned>(p[off + 1]) << 8));
}
inline std::uint32_t u32(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint32_t>(p[off]) |
           (static_cast<std::uint32_t>(p[off + 1]) << 8) |
           (static_cast<std::uint32_t>(p[off + 2]) << 16) |
           (static_cast<std::uint32_t>(p[off + 3]) << 24);
}
inline void put32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
inline void put16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v)); out.push_back(static_cast<byte>(v >> 8));
}
inline bool all_zero(std::span<const byte> p) {
    return std::all_of(p.begin(), p.end(), [](byte b) { return b == 0; });
}
} // namespace detail

inline const std::vector<RecipeDef>& default_recipes() {
    static const std::vector<RecipeDef> list = {
        {1001, job_alchemist, 1000, 5, 500, 30},
        {1002, job_alchemist, 1001, 2, 1000, 50},
        {2001, job_enchanter, 2000, 1, 800, 40},
        {4001, job_animator,  4000, 1, 1200, 45},
    };
    return list;
}

inline const RecipeDef* find_recipe(std::uint32_t recipe_id) {
    for (const auto& r : default_recipes()) {
        if (r.recipe_id == recipe_id) return &r;
    }
    return nullptr;
}

// NOTI 205 (0x0cd, verified 2.38.8.22 at 0x1453f6b60):
// u8 giveupCount, u8 job,
//   if job==3: u32 shopLevel, u32 shopEndurance
//   if job in {1,2,4}: u8 recipeCount, N*u32 recipeID
//     if job==1: u8 rarityCount, M*u8 rarity, u32 shopLevel, u32 shopEndurance
inline Bytes encode_expert_job_info(byte giveup_count, byte job,
                                    const std::vector<std::uint32_t>& recipes,
                                    const std::vector<byte>& rarities,
                                    std::uint32_t shop_level,
                                    std::uint32_t shop_endurance) {
    Bytes p{giveup_count, job};
    if (job == job_disassembler) {
        detail::put32(p, shop_level);
        detail::put32(p, shop_endurance);
    } else if (job == job_enchanter || job == job_alchemist || job == job_animator) {
        const auto rc = static_cast<byte>(std::min<std::size_t>(recipes.size(), 255));
        p.push_back(rc);
        for (std::size_t i = 0; i < rc; ++i) detail::put32(p, recipes[i]);
        if (job == job_enchanter) {
            const auto rr = static_cast<byte>(std::min<std::size_t>(rarities.size(), 255));
            p.push_back(rr);
            for (std::size_t i = 0; i < rr; ++i) p.push_back(rarities[i]);
            detail::put32(p, shop_level);
            detail::put32(p, shop_endurance);
        }
    }
    return p;
}

inline std::optional<CraftRequest> decode_craft(std::span<const byte> p) {
    if (p.size() != 8 && p.size() != 16) return std::nullopt;
    if (p.size() > 8 && !detail::all_zero(p.subspan(8))) return std::nullopt;
    CraftRequest r{detail::u32(p, 0), detail::u16(p, 4), detail::u16(p, 6)};
    if (r.recipe_id == 0 || r.count == 0 || r.count > 9999) return std::nullopt;
    return r;
}

inline Bytes encode_craft_success(std::span<const CraftOutput> items,
                                  std::uint32_t success_count,
                                  std::uint32_t fail_count = 0,
                                  byte bonus_count = 0) {
    const auto n = static_cast<byte>(std::min<std::size_t>(items.size(), 255));
    Bytes p{1, n};
    for (std::size_t i = 0; i < n; ++i) {
        detail::put32(p, items[i].template_id);
        detail::put32(p, items[i].per_craft_amount);
    }
    detail::put32(p, success_count);
    detail::put32(p, fail_count);
    p.push_back(bonus_count);
    return p;
}

inline Bytes encode_refusal(std::uint16_t err = 1) {
    Bytes p{0};
    detail::put16(p, err);
    return p;
}

inline Bytes encode_give_up_success(std::uint32_t new_gold, byte giveup_count) {
    Bytes p{1};
    detail::put32(p, new_gold);
    p.push_back(giveup_count);
    p.push_back(0);
    return p;
}

inline Bytes encode_repair_success(std::uint32_t new_gold, std::uint32_t new_endurance) {
    Bytes p{1};
    detail::put32(p, new_gold);
    detail::put32(p, new_endurance);
    return p;
}

inline Bytes encode_repair_self_success() { return {1}; }

inline Bytes encode_upgrade_success(std::uint32_t new_gold, std::uint32_t new_level, std::uint32_t new_endurance) {
    Bytes p{1};
    detail::put32(p, new_gold);
    detail::put32(p, new_level);
    detail::put32(p, new_endurance);
    return p;
}

inline std::optional<EnchantCraftRequest> decode_enchant_craft(std::span<const byte> p) {
    if (p.size() != 12 && p.size() != 16) return std::nullopt;
    if (p.size() > 12 && !detail::all_zero(p.subspan(12))) return std::nullopt;
    EnchantCraftRequest r{detail::u32(p, 0), detail::u32(p, 4), detail::u32(p, 8)};
    if (r.count == 0 || r.count > 100) return std::nullopt;
    return r;
}

inline Bytes encode_enchant_craft_success(std::span<const CraftOutput> items) {
    const auto n = static_cast<byte>(std::min<std::size_t>(items.size(), 255));
    Bytes p{1, n};
    for (std::size_t i = 0; i < n; ++i) {
        detail::put32(p, items[i].template_id);
        detail::put32(p, items[i].per_craft_amount);
    }
    return p;
}

} // namespace dfo115::native_profession
