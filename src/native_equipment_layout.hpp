#pragma once
// Original115 coat10400: live request confirmed wire slot14 (not PVF numeric15).
// See evidence/equipment-protocol-reference.md. No storage, socket, or HP writes.
#include "native_inventory_move_layout.hpp"
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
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
}
