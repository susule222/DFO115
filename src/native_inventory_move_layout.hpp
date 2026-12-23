#pragma once
// 115US 2.38.8.22 native CMD19 / kind1 ACK19, NOT kind0 skills NOTI19.
// Static provenance: evidence/inventory-move-layout.md. No DB or wire crypto.
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace dfo115::native_inventory_move {
using byte = std::uint8_t;
inline constexpr std::size_t logical_request_size = 29;
inline constexpr std::size_t padded_request_size = 32;
struct Request {
    byte source_space{};
    std::uint16_t source_slot{};
    std::uint32_t source_template{};
    std::uint32_t count{};
    byte destination_space{};
    std::uint16_t destination_slot{};
    std::uint32_t destination_template{};
    std::uint32_t extra{};
    std::uint32_t selection{};
    std::array<byte, 3> flags{};
};
inline Request decode_request(std::span<const byte> body) {
    if (body.size() != logical_request_size && body.size() != padded_request_size)
        throw std::runtime_error("CMD19 request must be 29 logical or 32 padded bytes");
    for (std::size_t i = logical_request_size; i < body.size(); ++i)
        if (body[i]) throw std::runtime_error("CMD19 nonzero padding");
    const auto u16 = [&](std::size_t o) { return static_cast<std::uint16_t>(
        static_cast<unsigned>(body[o]) | (static_cast<unsigned>(body[o + 1]) << 8)); };
    const auto u32 = [&](std::size_t o) { return static_cast<std::uint32_t>(body[o]) |
        (static_cast<std::uint32_t>(body[o + 1]) << 8) |
        (static_cast<std::uint32_t>(body[o + 2]) << 16) |
        (static_cast<std::uint32_t>(body[o + 3]) << 24); };
    return {body[0], u16(1), u32(3), u32(7), body[11], u16(12), u32(14),
            u32(18), u32(22), {body[26], body[27], body[28]}};
}
// Narrow test-item policy, NOT a general item move validator. Caller MUST first
// authenticate/authorize the selected actor, verify frame checksum and sequence,
// then atomically prove source ownership/template/quantity and destination empty.
// Native same-space sender writes count=0; ACK applies a full slot swap, not split.
inline void validate_empty_bag_move(const Request& r) {
    if (r.source_space != 0 || r.destination_space != 0 ||
        r.source_slot < 65 || r.source_slot > 104 ||
        r.destination_slot < 65 || r.destination_slot > 104 ||
        r.source_slot == r.destination_slot ||
        !((r.source_template == 1000 && r.destination_template == 0) ||
          (r.source_template == 0 && r.destination_template == 1000)) ||
        r.count != 0 || r.extra != 0 ||
        r.selection != 0xffffffffu || r.flags != std::array<byte, 3>{})
        throw std::runtime_error("CMD19 unsupported ordinary empty-target move");
}
// The live original drag65->66 sends empty66 FIRST and occupied65 SECOND.
// Wire endpoint names do not establish drag direction. Normalize ownership for
// persistence, but preserve original wire ordering in the native symmetric ACK.
struct MoveSlots { std::uint16_t occupied, empty; };
inline MoveSlots owned_move(const Request& r) {
    validate_empty_bag_move(r);
    return r.source_template == 1000 ? MoveSlots{r.source_slot,r.destination_slot}
                                    : MoveSlots{r.destination_slot,r.source_slot};
}
// Emit ONCE, ONLY after successful atomic persistence. Duplicate success ACKs
// swap the client's slots again. Includes status=1, excludes outer wire framing.
inline std::array<byte, 12> success_ack(const Request& r) {
    validate_empty_bag_move(r);
    std::array<byte, 12> b{1, r.source_space};
    b[2] = static_cast<byte>(r.source_slot);
    b[3] = static_cast<byte>(r.source_slot >> 8);
    for (unsigned i = 0; i < 4; ++i) b[4 + i] = static_cast<byte>(r.count >> (8 * i));
    b[8] = r.destination_space;
    b[9] = static_cast<byte>(r.destination_slot);
    b[10] = static_cast<byte>(r.destination_slot >> 8);
    return b;
}
// Failure-code semantics have not been verified for 115; no guessed error ACK.
}
