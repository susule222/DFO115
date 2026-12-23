#pragma once
// Isolated candidate BODY encoders derived from the documented 2.38.2.34
// parser. NOT verified for 2.38.8.22. Never use the US224 127-byte mode0 prefix.
// Read-only references under 100us/server-us100:
// internal/game/protocol/select_character.go:56-127 (ACK4),
// docs/protocol/entry-userinfo.md:43-83 (2.38 mode0 read-width table),
// internal/game/protocol/area_users.go:5-29 / docs/protocol/area-users.md.
// Mode0 unknown fields are deliberately ZERO, not claimed official defaults.
// The table does NOT identify all initial flag values of the historical live
// acceptance. Thus this is NOT a byte-identical replay of that accepted run.
// Male Slayer, level 1, no equipment, no stats/skills/inventory/town semantics.
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace dfo115::native_entry {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
inline constexpr std::string_view reference_client = "2.38.2.34";
inline constexpr bool native_115_layout_verified = false;
inline constexpr bool unknown_mode0_fields_are_zero = true;
struct State {
    std::string name;
    std::uint16_t actor{}; // Scene identity: NEVER the zero-based roster slot.
    std::uint32_t created_time{};
    std::uint32_t town{};
    std::uint32_t area{};
    std::uint16_t x{};
    std::uint16_t y{};
    byte channel_id=1;
};
namespace detail {
inline void validate(const State& s) {
    if (s.actor == 0 || s.actor == 0xffff)
        throw std::runtime_error("entry candidate actor must be in 1..65534");
    if (s.name.empty() || s.name.size() > 20)
        throw std::runtime_error("entry candidate name length");
    for (const unsigned char c : s.name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
            throw std::runtime_error("entry candidate name must be ASCII alphanumeric");
    if (s.town > 65535 || s.area > 65535)
        throw std::runtime_error("entry candidate town or area exceeds source limit");
}
inline void u16(Bytes& p, std::uint16_t n) {
    p.push_back(static_cast<byte>(n)); p.push_back(static_cast<byte>(n >> 8));
}
inline void u32(Bytes& p, std::uint32_t n) {
    for (unsigned i = 0; i < 4; ++i) p.push_back(static_cast<byte>(n >> (8 * i)));
}
inline void zeros(Bytes& p, std::size_t n) { p.insert(p.end(), n, 0); }
}

// Server kind1 ID4: AES slot4, key seed[124:140], zero pad16 by wire layer.
// 240-byte empty-quest/premium/tutorial variant of SelectProbeSuccess.
inline Bytes select_success(const State& s) {
    detail::validate(s);
    Bytes p{1};
    detail::u32(p, 0); // +1 unknown prefix, NOT slot nor actor.
    detail::u32(p, s.created_time); // +5
    detail::u16(p, s.actor); // +9 MyServerId
    detail::u16(p, 0); detail::u16(p, 156); detail::u16(p, 0); // +11 fatigue used/limit/usedMax
    p.push_back(0); // +17 no premium entries
    detail::u32(p, 0); // +18 cash
    for (unsigned i = 0; i < 30; ++i) { detail::u16(p, 0xffff); detail::u32(p, 0); }
    detail::u32(p, 0); // +202 overflow quest count
    for (unsigned i = 0; i < 4; ++i) detail::u32(p, 0); // +206 unknown quest fields
    detail::u32(p, 0); // +222 WorldKind unknown: do NOT substitute town ID.
    p.push_back(0); p.push_back(0); // +226 tutorial flag, completed count
    detail::u16(p, 0); detail::u16(p, 0); // +228 tail16 pair
    p.push_back(0); detail::u16(p, 0); // +232 arena, fatigue tail
    p.push_back(0); detail::u32(p, 0); // +235 second/third quest collections
    return p;
}

// Server kind0 ID2 mode0: custom RC6 slot2, zero pad16 by wire layer.
// Each group below corresponds to a row in the 2.38 parser read-width table.
// No US224 status/sentinel values are transplanted into unknown 2.38 fields.
inline Bytes actor_basic(const State& s) {
    detail::validate(s);
    Bytes p{0, 1, 0, 1, s.channel_id}; // mode0, rowCount1, server1/channel
    detail::zeros(p, 160); // 14563ecd2 raw160 (including empty inline strings)
    detail::u16(p, s.actor); // +165 14563ed31
    detail::u32(p, static_cast<std::uint32_t>(s.name.size())); // +167
    p.insert(p.end(), s.name.begin(), s.name.end()); // +171
    p.insert(p.end(), {0, 0, 1, 0, 0}); // profession/grow/level/PvP/state
    p.push_back(0); detail::u32(p, 0); // equipment count0, scalar
    detail::zeros(p, 4); p.push_back(0); // four bytes, cosmetic count0
    detail::u32(p, 0); detail::u32(p, 0); p.push_back(0); detail::u32(p, 0); p.push_back(0);
    detail::u32(p, 0); detail::u32(p, 0); p.push_back(0); // 1456394b0 scalar, empty string, byte
    p.push_back(0); detail::u32(p, 0); detail::u32(p, 0); // premium0, 2*u32
    detail::u32(p, 0); detail::u32(p, 0); detail::u16(p, 0); detail::u32(p, 0); // string0,u32,u16,u32
    detail::zeros(p, 3); p.push_back(0); detail::u32(p, 0); // 14563f338..f36c / 145639dc0
    p.push_back(0); detail::u32(p, 0); detail::u32(p, 0); detail::u16(p, 0);
    detail::u32(p, 0); detail::zeros(p, 8); // 14563f3db..f430 / 14563a240
    p.push_back(0); detail::u32(p, 0); p.push_back(0); detail::u16(p, 0); p.push_back(0); // 14563fc24..1456401d4
    detail::u16(p, 0); p.push_back(0); detail::u16(p, 0); p.push_back(0); detail::zeros(p, 3);
    detail::u32(p, 0); detail::u32(p, 0); // 1456407ca / 14563c140 count0
    detail::zeros(p, 6); detail::u32(p, 0); detail::u32(p, 0); detail::u32(p, 0);
    return p;
}

// Server kind0 ID24: XOR32 slot10, key seed[254:262], pad4 by wire layer.
// 19-byte one-actor body. Flags0/1/1 are documented old native initial values;
// their business meanings remain unknown. The caller supplies PVF-checked map
// and spawn; no map ID/coordinate defaults are hidden in this serializer.
inline Bytes town_entry(const State& s) {
    detail::validate(s);
    Bytes p;
    detail::u32(p, s.town); detail::u32(p, s.area); detail::u16(p, 1);
    detail::u16(p, s.actor); detail::u16(p, s.x); detail::u16(p, s.y);
    p.insert(p.end(), {0, 1, 1}); return p;
}
}
