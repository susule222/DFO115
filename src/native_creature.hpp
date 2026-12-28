#pragma once
// Binary-verified 115US (DFO.exe v2.38.8.22) Creature / Pet protocol codec.
// Verified against DFO.exe:
//   - GetInventoryBySpace(7) @ 0x145b02c08 -> g_CreatureInventory (0x14e8e7a70)
//   - NOTI 13 space=7 @ 0x1453c65dd..0x1453c71fb: u8(7) + u16(expanded) + u16(count) + count*181B
//   - NOTI 14 space=7 @ 0x1453da1f0: u8(7) + u16(count) + count*181B
//   - ACK 19 space=7 @ 0x145374901: supports 7 <-> 3 and 7 <-> 7
//   - CMD 272 (0x110) sender @ 0x14612a94c / ACK 272 reader @ 0x145366c40
//   - CMD 247 (0xf7)  sender @ 0x145bdd3b8 / ACK 247 reader @ 0x145371490
//   - CMD 248 (0xf8)  sender @ 0x145bdcc2d / ACK 248 reader @ 0x145371130

#include "native_inventory_layout.hpp"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace dfo115::native_creature {

using byte = std::uint8_t;
using Bytes = std::vector<byte>;

constexpr std::uint8_t kCreatureSpace = 7u;
constexpr std::uint8_t kWornSpace     = 3u;
constexpr std::uint32_t kCreatureFoodItemId   = 24u; // 宠物饲料
constexpr std::uint32_t kCreatureRenameItemId = 25u; // 宠物换名卡
constexpr std::uint32_t kCreatureAuthItemId   = 26u; // 宠物权限书

namespace detail {
inline void put_u8(Bytes& out, std::uint8_t v) { out.push_back(v); }
inline void put_u16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v));
    out.push_back(static_cast<byte>(v >> 8));
}
inline void put_u32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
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
inline bool trailing_zero(std::span<const byte> sp) noexcept {
    for (byte b : sp) {
        if (b != 0) return false;
    }
    return true;
}
} // namespace detail

// Common refusal for creature ACKs: u8(0), u16 error_code.
inline Bytes encode_refusal(std::uint16_t error_code = 1u) {
    Bytes out;
    out.reserve(3);
    detail::put_u8(out, 0u);
    detail::put_u16(out, error_code);
    return out;
}

// NOTI 13 space=7: u8(7) + u16(expanded_slots) + u16(count) + count * 181B.
inline Bytes encode_noti13_creature_bag(std::span<const native_inventory::OrdinaryItem> items,
                                        std::uint16_t expanded_slots = 0u) {
    const std::size_t n = std::min<std::size_t>(items.size(), native_inventory::max_rows);
    Bytes out;
    out.reserve(5 + n * native_inventory::ordinary_record_size);
    detail::put_u8(out, kCreatureSpace);
    detail::put_u16(out, expanded_slots);
    detail::put_u16(out, static_cast<std::uint16_t>(n));
    for (std::size_t i = 0; i < n; ++i) {
        const auto row = native_inventory::ordinary_record(items[i]);
        out.insert(out.end(), row.begin(), row.end());
    }
    return out;
}

// NOTI 14 space=7: u8(7) + u16(count) + count * 181B.
inline Bytes encode_noti14_creature_items(std::span<const native_inventory::OrdinaryItem> items) {
    const std::size_t n = std::min<std::size_t>(items.size(), native_inventory::max_rows);
    Bytes out;
    out.reserve(3 + n * native_inventory::ordinary_record_size);
    detail::put_u8(out, kCreatureSpace);
    detail::put_u16(out, static_cast<std::uint16_t>(n));
    for (std::size_t i = 0; i < n; ++i) {
        const auto row = native_inventory::ordinary_record(items[i]);
        out.insert(out.end(), row.begin(), row.end());
    }
    return out;
}

// CMD 272 (0x110) sender @ 0x14612a94c:
//   u8(0), u16 item_slot, u8 target_space (3 or 7), u16 target_slot, u32 param.
struct CreatureInteractRequest {
    std::uint8_t flag{};
    std::uint16_t item_slot{};
    std::uint8_t target_space{};
    std::uint16_t target_slot{};
    std::uint32_t param{};
};

inline std::optional<CreatureInteractRequest> decode_cmd272_creature_interact(std::span<const byte> payload) {
    std::span<const byte> sp = payload;
    CreatureInteractRequest r{};
    if (!detail::read_u8(sp, r.flag) ||
        !detail::read_u16(sp, r.item_slot) ||
        !detail::read_u8(sp, r.target_space) ||
        !detail::read_u16(sp, r.target_slot) ||
        !detail::read_u32(sp, r.param)) {
        return std::nullopt;
    }
    if (!detail::trailing_zero(sp)) return std::nullopt;
    if (r.target_space != 3u && r.target_space != 7u) return std::nullopt;
    return r;
}

// ACK 272 (0x110) reader @ 0x145366c40: u8(1), u8 target_space, u16 target_slot.
inline Bytes encode_ack272_ok(std::uint8_t target_space, std::uint16_t target_slot) {
    Bytes out;
    out.reserve(4);
    detail::put_u8(out, 1u);
    detail::put_u8(out, target_space);
    detail::put_u16(out, target_slot);
    return out;
}

// CMD 247 (0xf7) sender @ 0x145bdd3b8: u8 src_space, u16 src_slot, u32 count, [opt u16 dst_slot]
struct CargoOrCreatureInRequest {
    std::uint8_t src_space{};
    std::uint16_t src_slot{};
    std::uint32_t count{};
    std::uint16_t dst_slot{};
};

inline std::optional<CargoOrCreatureInRequest> decode_cmd247_cargo_or_creature_in(std::span<const byte> payload) {
    std::span<const byte> sp = payload;
    CargoOrCreatureInRequest r{};
    if (!detail::read_u8(sp, r.src_space) ||
        !detail::read_u16(sp, r.src_slot) ||
        !detail::read_u32(sp, r.count)) {
        return std::nullopt;
    }
    if (sp.size() >= 2) {
        (void)detail::read_u16(sp, r.dst_slot);
    }
    return r;
}

// ACK 247 (0xf7) reader @ 0x145371490:
//   u8(1), u8 src_space, u16 src_slot, u32 count, u16 dst_slot.
inline Bytes encode_ack247_ok(std::uint8_t src_space, std::uint16_t src_slot,
                              std::uint32_t count, std::uint16_t dst_slot) {
    Bytes out;
    out.reserve(10);
    detail::put_u8(out, 1u);
    detail::put_u8(out, src_space);
    detail::put_u16(out, src_slot);
    detail::put_u32(out, count);
    detail::put_u16(out, dst_slot);
    return out;
}

// CMD 248 (0xf8) sender @ 0x145bdcc2d: u16 src_slot, u32 item_id_or_param, u32 count, u8 dst_space
struct CargoOrCreatureOutRequest {
    std::uint16_t src_slot{};
    std::uint32_t param{};
    std::uint32_t count{};
    std::uint8_t dst_space{};
};

inline std::optional<CargoOrCreatureOutRequest> decode_cmd248_cargo_or_creature_out(std::span<const byte> payload) {
    std::span<const byte> sp = payload;
    CargoOrCreatureOutRequest r{};
    if (!detail::read_u16(sp, r.src_slot) ||
        !detail::read_u32(sp, r.param) ||
        !detail::read_u32(sp, r.count) ||
        !detail::read_u8(sp, r.dst_space)) {
        return std::nullopt;
    }
    return r;
}

// ACK 248 (0xf8) reader @ 0x145371130:
//   u8(1), u16 src_slot, u8 dst_space, u16 dst_slot, u32 count.
inline Bytes encode_ack248_ok(std::uint16_t src_slot, std::uint8_t dst_space,
                              std::uint16_t dst_slot, std::uint32_t count) {
    Bytes out;
    out.reserve(10);
    detail::put_u8(out, 1u);
    detail::put_u16(out, src_slot);
    detail::put_u8(out, dst_space);
    detail::put_u16(out, dst_slot);
    detail::put_u32(out, count);
    return out;
}

// Known 115US creature egg -> creature mappings verified against item_catalog_115us.sqlite.
inline std::optional<std::uint32_t> resolve_creature_egg_output(std::uint32_t egg_template_id) noexcept {
    switch (egg_template_id) {
    case 63006u: return 63000u; // 宠物蛋 (佛拉斯) -> 佛拉斯
    case 63007u: return 63003u; // 宠物蛋 (恰克斯) -> 恰克斯
    case 63013u: return 63008u; // 宠物蛋 (波堤斯) -> 波堤斯
    case 63014u: return 63009u; // 宠物蛋 (玛巴斯) -> 玛巴斯
    case 63015u: return 63010u; // 宠物蛋 (巴拉姆) -> 巴拉姆
    case 63016u: return 63011u; // 宠物蛋 (哈艮地) -> 哈艮地
    case 63017u: return 63012u; // 宠物蛋 (比利士) -> 比利士
    case 63018u: return 63019u; // 宠物蛋 (撒共)   -> 撒共
    case 63022u: return 63023u; // 宠物蛋 (波比)   -> 波比
    default: return std::nullopt;
    }
}

} // namespace dfo115::native_creature
