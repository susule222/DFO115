#pragma once
// Original115 coat10400: live request confirmed wire slot14 (not PVF numeric15).
// See evidence/equipment-protocol-reference.md. No storage, socket, or HP writes.
#include "native_inventory_move_layout.hpp"
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>
namespace dfo115::native_equipment {
using byte = std::uint8_t;
using Request = native_inventory_move::Request;
enum class Direction { wear, unwear };
struct Exchange {
    Direction direction;
    std::uint16_t bag_slot;
    std::uint16_t equipment_slot;
};
inline Request decode_request(std::span<const byte> body) {
    return native_inventory_move::decode_request(body);
}
// IMPORTANT: native normal wear AND unwear sender serializes bag first, worn
// second. The occupied side changes; space order does not. A reversed 3->0 wire
// order has not been proved compatible with ACK19, so is intentionally rejected.
inline Exchange validate_coat10400_exchange(const Request& r) {
    if (r.source_space != 0 || r.destination_space != 3 ||
        r.source_slot < 9 || r.source_slot > 48 || r.destination_slot != 14 ||
        r.count != 1 || r.extra != 0 || r.selection != 0xffffffffu ||
        r.flags != std::array<byte, 3>{})
        throw std::runtime_error("unsupported115 coat exchange shape");
    if (r.source_template == 10400 && r.destination_template == 0)
        return {Direction::wear, r.source_slot, 14};
    if (r.source_template == 0 && r.destination_template == 10400)
        return {Direction::unwear, r.source_slot, 14};
    throw std::runtime_error("coat exchange requires one10400 and one empty endpoint");
}
// Only after DB ownership, equipment compatibility, empty destination, canonical
// full-record preservation and atomic commit. Emit once; ACK performs local swap.
inline std::array<byte, 12> success_ack(const Request& r) {
    (void)validate_coat10400_exchange(r);
    return {1,0,static_cast<byte>(r.source_slot),static_cast<byte>(r.source_slot >> 8),
            1,0,0,0,3,14,0,0};
}
// NOTI14 is incremental: count0 does not clear omitted equipment. Deletion is
// templateFFFFFFFF with a full181-byte row. Static candidate, not live verified.
// Existing worn_item_update helper remains the normal restore encoder.
inline std::array<byte, 184> clear_coat14_update() {
    std::array<byte, 184> b{};
    b[0] = 3; b[1] = 1; b[3] = 14;
    for (std::size_t i = 5; i < 9; ++i) b[i] = 0xff;
    return b;
}
// No currentHP/currentMP notification is encoded without native parser proof.

// --- Generalized 115US 2.38.8.22 encoders (full_systems_enabled only) ---
struct WornRecordItem {
    std::uint16_t slot{};
    std::uint32_t template_id{};
    std::uint32_t data{};
    std::uint16_t durability{};
    bool is_avatar{false};
    std::uint32_t option_val{0};
    std::int64_t expire_unix{0};
};

inline std::array<byte, 12> encode_general_success_ack(const Request& r) {
    std::array<byte, 12> b{};
    b[0] = 1;
    b[1] = r.source_space;
    b[2] = static_cast<byte>(r.source_slot);
    b[3] = static_cast<byte>(r.source_slot >> 8);
    for (unsigned i = 0; i < 4; ++i) b[4 + i] = static_cast<byte>(r.count >> (8 * i));
    b[8] = r.destination_space;
    b[9] = static_cast<byte>(r.destination_slot);
    b[10] = static_cast<byte>(r.destination_slot >> 8);
    b[11] = 0;
    return b;
}

// Verified ACK 19 failure branch @ 0x145375f6c..0x145375fb0:
// u8(0), u8 src_space, u8 dst_space, u32 err_code, u8(0).
inline std::array<byte, 8> encode_general_failure_ack(byte src_space, byte dst_space,
                                                      std::uint32_t err_code = 1u) {
    std::array<byte, 8> b{};
    b[0] = 0;
    b[1] = src_space;
    b[2] = dst_space;
    for (unsigned i = 0; i < 4; ++i) b[3 + i] = static_cast<byte>(err_code >> (8 * i));
    b[7] = 0;
    return b;
}

// Verified NOTI 14 space=3 @ 0x1453da1f0..0x1453da582.
// Note: slot 0 IS valid (Hat Avatar), so build the 181B row directly.
inline std::vector<byte> encode_noti14_worn_items(std::span<const WornRecordItem> items) {
    std::vector<byte> out;
    std::size_t valid_count = 0;
    for (const auto& it : items) {
        if (it.slot <= 49 && it.template_id != 0) ++valid_count;
    }
    if (valid_count > 0xffffu) throw std::runtime_error("worn item count overflow");
    out.push_back(3); // space = 3 (worn)
    out.push_back(static_cast<byte>(valid_count));
    out.push_back(static_cast<byte>(valid_count >> 8));
    for (const auto& it : items) {
        if (it.slot > 49 || it.template_id == 0) continue;
        std::array<byte, 181> row{};
        row[0] = static_cast<byte>(it.slot);
        row[1] = static_cast<byte>(it.slot >> 8);
        for (unsigned i = 0; i < 4; ++i) row[2 + i] = static_cast<byte>(it.template_id >> (8 * i));
        for (unsigned i = 0; i < 4; ++i) row[6 + i] = static_cast<byte>(it.data >> (8 * i));
        row[11] = static_cast<byte>(it.durability);
        row[12] = static_cast<byte>(it.durability >> 8);
        out.insert(out.end(), row.begin(), row.end());
        if (it.is_avatar) {
            // 12B avatar trailer: Tr1(u32 option_val) + Tr2(u32 expire_unix) + IsAvatarItem(u32)
            const std::uint32_t tr2 = (it.expire_unix > 0 && it.expire_unix <= 0x7fffffffll)
                ? static_cast<std::uint32_t>(it.expire_unix) : 0u;
            for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(it.option_val >> (8 * i)));
            for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(tr2 >> (8 * i)));
            out.insert(out.end(), 4, 0);
        }
    }
    return out;
}

// Verified NOTI 328 (0x148) @ 0x1453c0790 -> 0x1453b1d30 (worn appearance incl. avatar slots 0..11).
inline std::vector<byte> encode_noti328_worn_appearance(std::uint16_t actor_id,
                                                        std::span<const WornRecordItem> items) {
    auto put16 = [](std::vector<byte>& buf, std::uint16_t v) {
        buf.push_back(static_cast<byte>(v));
        buf.push_back(static_cast<byte>(v >> 8));
    };
    auto put32 = [](std::vector<byte>& buf, std::uint32_t v) {
        for (unsigned i = 0; i < 4; ++i) buf.push_back(static_cast<byte>(v >> (8 * i)));
    };
    std::vector<const WornRecordItem*> valid;
    for (const auto& it : items) {
        if (it.slot <= 47 && it.slot != 26 && it.template_id != 0 && valid.size() < 48) {
            valid.push_back(&it);
        }
    }
    std::vector<byte> out;
    put16(out, actor_id);
    // Iteration 0: page 0
    out.push_back(0);
    out.push_back(static_cast<byte>(valid.size()));
    for (const auto* it : valid) {
        out.push_back(static_cast<byte>(it->slot)); // 0x1453b1e5f
        put32(out, it->template_id);                // 0x1453b1e69
        put32(out, it->data);                       // 0x1453b1e72
        out.push_back(0);                           // 0x1453b1e81 upgrade
        put16(out, it->durability);                 // 0x1453b1e8b
        out.insert(out.end(), 2, 0);                // 0x1453b1f13, 0x1453b1f22
        out.insert(out.end(), 10, 0);               // 0x1453b1f68 x10
        put32(out, 0);                              // 0x1453b1f7b clone_id
        put32(out, 0);                              // 0x1453b1f8a aura_extra
        put32(out, 0);                              // 0x1453b1fb2
        out.push_back(0);                           // 0x1453b1fc1
        out.push_back(0);                           // 0x1453b1fd0
        put16(out, 0);                              // 0x1453b1fda
        if (it->is_avatar) {
            // 0x1453b1ff0 Tr1(option_val) + 0x1453b200e Tr2(expire_unix)
            put32(out, it->option_val);
            const std::uint32_t tr2 = (it->expire_unix > 0 && it->expire_unix <= 0x7fffffffll)
                ? static_cast<std::uint32_t>(it->expire_unix) : 0u;
            put32(out, tr2);
        }
        // Verified trailing fields 0x1453b2096..0x1453b245f = 86 zero bytes
        out.insert(out.end(), 86, 0);
    }
    // Post-loop trailer (0x1453b3416..0x1453b34b3): u32(0) + u8(0) + 8 zero bytes
    out.insert(out.end(), 13, 0);
    // Iterations 1 & 2: skip pages
    out.push_back(0xff);
    out.push_back(0xff);
    return out;
}
}
