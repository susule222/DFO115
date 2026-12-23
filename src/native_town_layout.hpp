#pragma once
// Pure candidate decoders for DECRYPTED, still cipher-padded client bodies.
// Read-only reference: 100us/server-us100/internal/game/protocol/
// tutorial.go:14-36 and world.go:8-27; docs/protocol/world-quests.md:8-24.
// These old 2.38.2.34 schemas are not automatically verified for 2.38.8.22.
// CMD143 reports tutorial progress; it is NOT proven to close the currently
// visible Recommended Content Guide. CMD623 is NOT CMD35 and is unsupported.
// This module performs no networking, persistence, authorization, or rewards.
#include <algorithm>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace dfo115::native_town {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
inline constexpr bool native_115_layout_verified = false;
inline constexpr bool implements_motion_623 = false;
struct TutorialChange { byte index; bool completed; };
struct Move { std::uint16_t x; std::uint16_t y; byte motion; std::uint16_t speed; };

namespace detail {
inline std::uint16_t u16(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint16_t>(static_cast<unsigned>(p[off]) |
                                     (static_cast<unsigned>(p[off + 1]) << 8));
}
inline std::uint32_t u32(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint32_t>(p[off]) | (static_cast<std::uint32_t>(p[off + 1]) << 8) |
        (static_cast<std::uint32_t>(p[off + 2]) << 16) | (static_cast<std::uint32_t>(p[off + 3]) << 24);
}
inline bool zero(std::span<const byte> p) {
    return std::all_of(p.begin(), p.end(), [](byte b) { return b == 0; });
}
}

// CMD143 uses slot3 Twofish, alignment16: u8 operation0, u32 index<101,
// u8 completed0/1, ten zero padding bytes. The old flexible helper allowed
// unpadded input; this network-facing layout intentionally requires exactly16.
inline TutorialChange decode_tutorial_change(std::span<const byte> p) {
    if (p.size() != 16 || p[0] != 0 || p[5] > 1 || !detail::zero(p.subspan(6)))
        throw std::runtime_error("candidate CMD143 length, operation, boolean or padding invalid");
    const auto index = detail::u32(p, 1);
    if (index >= 101) throw std::runtime_error("candidate CMD143 index outside old array");
    return {static_cast<byte>(index), p[5] != 0};
}

// ACK143 body success1, optional rewardCount0. Caller sends ONLY after the
// authenticated character's explicitly reported bit is durably recorded.
inline Bytes tutorial_saved_ack() { return {1, 0}; }

// CMD35 uses MODIFIED Blowfish slot7, alignment8; standard Blowfish is wrong.
// Layout: u16 x, u16 y, u8 motion, u16 speed, one zero padding byte.
// Motion/speed are retained, NOT interpreted as authority or validated by a
// made-up whitelist. All u16 coordinates are wire-legal, NOT map-legal.
// Caller must bind selected actor/current map and validate current-PVF geometry.
// Source reference does NOT provide a movement speed/time anti-teleport rule.
inline Move decode_move(std::span<const byte> p) {
    if (p.size() != 8 || p[7] != 0)
        throw std::runtime_error("candidate CMD35 length or padding invalid");
    return {detail::u16(p, 0), detail::u16(p, 2), p[4], detail::u16(p, 5)};
}
}
