#pragma once
// Binary-verified 115US equipment & avatar disassembly protocol codec.
// Verified against DFO.exe v2.38.8.22:
//   - CMD 26  (0x1a) sender: 0x145be9980 (NPC disassembler / CNRDItemToolWindow)
//   - ACK 26  (0x1a) reader: 0x145364440
//   - CMD 235 (0xeb) sender: 0x145be9700 (Player / profession disassembler)
//   - ACK 235 (0xeb) reader: 0x14537cad0
//   - ACK 408 (0x198) reader: 0x14536a910 (Profession extraction)
//
// Item IDs verified in runtime/native/items_115us.tsv & item_catalog_115us.sqlite:
//   3033: 黑色小晶块 ('M', stack 999999)
//   3034: 白色小晶块 ('M', stack 999999)
//   3035: 红色小晶块 ('M', stack 999999)
//   3036: 蓝色小晶块 ('M', stack 999999)
//   3037: 无色小晶块 ('M', stack 999999)
//   3262: 金色小晶块 ('M', stack 999999)
//   3227: 魔力溶解剂 ('P', stack 999999)
//   2500000..2500004: 闪耀的红色徽章 [力量/智力/体力/精神/所有属性] ('B', stack 1000)

#include "native_item_catalog.hpp"
#include "store.hpp"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace dfo115::native_disjoint {

using byte = std::uint8_t;
using Bytes = std::vector<byte>;

constexpr std::uint32_t kBlackCubeFragment = 3033u;
constexpr std::uint32_t kWhiteCubeFragment = 3034u;
constexpr std::uint32_t kRedCubeFragment   = 3035u;
constexpr std::uint32_t kBlueCubeFragment  = 3036u;
constexpr std::uint32_t kClearCubeFragment = 3037u;
constexpr std::uint32_t kGoldCubeFragment  = 3262u;
constexpr std::uint32_t kManaSolvent       = 3227u;
constexpr std::uint32_t kRedEmblemBase     = 2500000u; // 2500000..2500004

constexpr std::uint16_t kNpcDisassemblerId = 0xffffu;

struct DisjointSlotEntry {
    std::uint16_t slot{};
    std::uint32_t param{};
};

struct NpcDisjointRequest {
    std::uint8_t space{};
    std::uint16_t target_id{kNpcDisassemblerId};
    std::vector<DisjointSlotEntry> items;
};

struct PlayerDisjointRequest {
    std::uint16_t target_actor{};
    std::uint8_t space{};
    std::vector<DisjointSlotEntry> items;
};

struct DisjointRewardEntry {
    std::uint16_t slot{};
    std::uint32_t template_id{};
    std::uint32_t delta{};
};

struct DisjointYield {
    std::uint32_t template_id{};
    std::uint32_t amount{};
};

namespace detail {
inline bool read_u8(std::span<const byte>& sp, std::uint8_t& out) noexcept {
    if (sp.empty()) return false;
    out = sp[0];
    sp = sp.subspan(1);
    return true;
}
inline bool read_u16(std::span<const byte>& sp, std::uint16_t& out) noexcept {
    if (sp.size() < 2) return false;
    out = static_cast<std::uint16_t>(sp[0] | (static_cast<std::uint16_t>(sp[1]) << 8));
    sp = sp.subspan(2);
    return true;
}
inline bool read_u32(std::span<const byte>& sp, std::uint32_t& out) noexcept {
    if (sp.size() < 4) return false;
    out = static_cast<std::uint32_t>(sp[0]) |
          (static_cast<std::uint32_t>(sp[1]) << 8) |
          (static_cast<std::uint32_t>(sp[2]) << 16) |
          (static_cast<std::uint32_t>(sp[3]) << 24);
    sp = sp.subspan(4);
    return true;
}
inline bool trailing_zero_padding(std::span<const byte> sp) noexcept {
    for (byte b : sp) {
        if (b != 0) return false;
    }
    return true;
}
inline void put_u8(Bytes& out, std::uint8_t v) { out.push_back(v); }
inline void put_u16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v));
    out.push_back(static_cast<byte>(v >> 8));
}
inline void put_u32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
} // namespace detail

// CMD 26 (0x1a): u8 space, u16 target_id, u8 count, count*(u16 slot, u32 param) + zero pad.
inline std::optional<NpcDisjointRequest> decode_cmd26_npc_disjoint(std::span<const byte> payload) {
    std::span<const byte> sp = payload;
    NpcDisjointRequest req{};
    std::uint8_t count = 0;
    if (!detail::read_u8(sp, req.space) ||
        !detail::read_u16(sp, req.target_id) ||
        !detail::read_u8(sp, count)) {
        return std::nullopt;
    }
    if (req.space > 1u || count == 0u) return std::nullopt;
    req.items.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        DisjointSlotEntry e{};
        if (!detail::read_u16(sp, e.slot) || !detail::read_u32(sp, e.param)) {
            return std::nullopt;
        }
        req.items.push_back(e);
    }
    if (!detail::trailing_zero_padding(sp)) return std::nullopt;
    return req;
}

// CMD 235 (0xeb): u16 target_actor, u8 space, u8 count, count*(u16 slot, u32 param) + zero pad.
inline std::optional<PlayerDisjointRequest> decode_cmd235_player_disjoint(std::span<const byte> payload) {
    std::span<const byte> sp = payload;
    PlayerDisjointRequest req{};
    std::uint8_t count = 0;
    if (!detail::read_u16(sp, req.target_actor) ||
        !detail::read_u8(sp, req.space) ||
        !detail::read_u8(sp, count)) {
        return std::nullopt;
    }
    if (req.space > 1u || count == 0u) return std::nullopt;
    req.items.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        DisjointSlotEntry e{};
        if (!detail::read_u16(sp, e.slot) || !detail::read_u32(sp, e.param)) {
            return std::nullopt;
        }
        req.items.push_back(e);
    }
    if (!detail::trailing_zero_padding(sp)) return std::nullopt;
    return req;
}

// Common refusal format for ACK 26 / ACK 235 / ACK 408: u8 0, u16 error_code.
inline Bytes encode_refusal(std::uint16_t error_code = 1u) {
    Bytes out;
    out.reserve(3);
    detail::put_u8(out, 0u);
    detail::put_u16(out, error_code);
    return out;
}

// ACK 26 (0x1a) success (0x145364440):
//   u8 1
//   u8 removed_count
//   removed_count * u16 removed_slot
//   u8 space
//   u16 target_id
//   u8 reward_count
//   reward_count * (u16 reward_slot, u32 reward_item_id, u32 reward_delta)
// No trailing bytes.
inline Bytes encode_ack26_disjoint_ok(std::span<const std::uint16_t> removed_slots,
                                      std::uint8_t space,
                                      std::uint16_t target_id,
                                      std::span<const DisjointRewardEntry> rewards) {
    const std::size_t rem_n = std::min<std::size_t>(removed_slots.size(), 255u);
    const std::size_t rew_n = std::min<std::size_t>(rewards.size(), 255u);
    Bytes out;
    out.reserve(6 + rem_n * 2 + rew_n * 10);
    detail::put_u8(out, 1u);
    detail::put_u8(out, static_cast<std::uint8_t>(rem_n));
    for (std::size_t i = 0; i < rem_n; ++i) {
        detail::put_u16(out, removed_slots[i]);
    }
    detail::put_u8(out, space);
    detail::put_u16(out, target_id);
    detail::put_u8(out, static_cast<std::uint8_t>(rew_n));
    for (std::size_t i = 0; i < rew_n; ++i) {
        detail::put_u16(out, rewards[i].slot);
        detail::put_u32(out, rewards[i].template_id);
        detail::put_u32(out, rewards[i].delta);
    }
    return out;
}

// ACK 235 (0xeb) success (0x14537cad0):
//   identical to ACK 26, plus two trailing u32s (0x14537d4cc, 0x14537d4d6):
//   u32 new_gold
//   u32 new_endurance
inline Bytes encode_ack235_disjoint_ok(std::span<const std::uint16_t> removed_slots,
                                       std::uint8_t space,
                                       std::uint16_t target_actor,
                                       std::span<const DisjointRewardEntry> rewards,
                                       std::uint32_t new_gold,
                                       std::uint32_t new_endurance) {
    Bytes out = encode_ack26_disjoint_ok(removed_slots, space, target_actor, rewards);
    detail::put_u32(out, new_gold);
    detail::put_u32(out, new_endurance);
    return out;
}

// ACK 408 (0x198) success (0x14536a910):
//   u8 1, u8 space, u16 removed_slot, u8 reward_count,
//   reward_count * (u16 slot, u32 item_id, u32 delta)
inline Bytes encode_ack408_extract_ok(std::uint8_t space,
                                      std::uint16_t removed_slot,
                                      std::span<const DisjointRewardEntry> rewards) {
    const std::size_t rew_n = std::min<std::size_t>(rewards.size(), 255u);
    Bytes out;
    out.reserve(5 + rew_n * 10);
    detail::put_u8(out, 1u);
    detail::put_u8(out, space);
    detail::put_u16(out, removed_slot);
    detail::put_u8(out, static_cast<std::uint8_t>(rew_n));
    for (std::size_t i = 0; i < rew_n; ++i) {
        detail::put_u16(out, rewards[i].slot);
        detail::put_u32(out, rewards[i].template_id);
        detail::put_u32(out, rewards[i].delta);
    }
    return out;
}

// Merge identical template_ids while preserving first-seen order.
inline void merge_yields(std::vector<DisjointYield>& yields) {
    std::vector<DisjointYield> merged;
    merged.reserve(yields.size());
    std::unordered_map<std::uint32_t, std::size_t> index_by_id;
    for (const auto& y : yields) {
        if (y.template_id == 0u || y.amount == 0u) continue;
        const auto it = index_by_id.find(y.template_id);
        if (it == index_by_id.end()) {
            index_by_id.emplace(y.template_id, merged.size());
            merged.push_back(y);
        } else {
            merged[it->second].amount += y.amount;
        }
    }
    yields.swap(merged);
}

// Deterministic 115US disassembly yield calculation.
//   space == 0 (equipment): Clear Cube (3037), Colored Cube (3033..3036),
//                           and Gold Cube (3262) for high fame or high disassembler level.
//   space == 1 (avatar):    Red Emblem (2500000..2500004) + Clear Cube (3037).
inline std::vector<DisjointYield> compute_disjoint_yields(std::uint8_t space,
                                                          std::uint32_t template_id,
                                                          std::uint32_t fame,
                                                          std::uint16_t durability,
                                                          std::uint32_t disassembler_level = 1u) {
    std::vector<DisjointYield> out;
    if (space == 1u) {
        out.push_back({kRedEmblemBase + (template_id % 5u), 1u});
        out.push_back({kClearCubeFragment, 15u});
        return out;
    }
    const std::uint32_t lv = std::max<std::uint32_t>(1u, disassembler_level);
    const std::uint32_t bonus_pct = std::min<std::uint32_t>(150u, 100u + (lv - 1u) * 5u);
    const std::uint32_t clear_base =
        5u + std::min<std::uint32_t>(fame / 40u, 80u) + std::min<std::uint32_t>(durability / 10u, 10u);
    const std::uint32_t clear_qty = std::max<std::uint32_t>(1u, (clear_base * bonus_pct) / 100u);
    out.push_back({kClearCubeFragment, clear_qty});

    const std::uint32_t color_id = kBlackCubeFragment + (template_id % 4u); // 3033..3036
    const std::uint32_t color_qty = 2u + std::min<std::uint32_t>(fame / 100u, 20u);
    out.push_back({color_id, color_qty});

    if (fame >= 200u || lv >= 4u) {
        const std::uint32_t gold_qty = 1u + std::min<std::uint32_t>(fame / 500u, 10u);
        out.push_back({kGoldCubeFragment, gold_qty});
    }
    return out;
}

// Fallback grant policy when items_115us.tsv is not loaded (e.g. unit tests).
inline dfo::Store::InventoryGrantPolicy fallback_grant_policy(std::uint32_t template_id) noexcept {
    dfo::Store::InventoryGrantPolicy policy;
    policy.stackable = true;
    policy.durability = 0u;
    policy.allow_quickslots = false;
    if ((template_id >= kBlackCubeFragment && template_id <= kClearCubeFragment) ||
        template_id == kGoldCubeFragment) {
        const auto r = native_item::slot_range_for(native_item::Category::Material);
        policy.slot_min = r.min_slot;
        policy.slot_max = r.unlocked_max;
        policy.stack_slot_max = r.hard_max;
        policy.stack_limit = 999999u;
        return policy;
    }
    if (template_id >= kRedEmblemBase && template_id <= kRedEmblemBase + 4u) {
        const auto r = native_item::slot_range_for(native_item::Category::Emblem);
        policy.slot_min = r.min_slot;
        policy.slot_max = r.unlocked_max;
        policy.stack_slot_max = r.hard_max;
        policy.stack_limit = 1000u;
        return policy;
    }
    if (template_id == kManaSolvent) {
        const auto r = native_item::slot_range_for(native_item::Category::Profession);
        policy.slot_min = r.min_slot;
        policy.slot_max = r.unlocked_max;
        policy.stack_slot_max = r.hard_max;
        policy.stack_limit = 999999u;
        return policy;
    }
    const auto r = native_item::slot_range_for(native_item::Category::Material);
    policy.slot_min = r.min_slot;
    policy.slot_max = r.unlocked_max;
    policy.stack_slot_max = r.hard_max;
    policy.stack_limit = 999999u;
    return policy;
}

} // namespace dfo115::native_disjoint
