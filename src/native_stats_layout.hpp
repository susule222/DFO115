#pragma once
// Original115 2.38.8.22 NOTI2 mode1, parser14572fda0 and converter147694020.
// Unarmed, empty equipment/skill collections candidate, NOT combat persistence.
// All Stats values are WIRE units. Source PVF conversion belongs to the caller.
// Unknown 250B prefix and optional scalar/flag meanings remain experimental zero.
// Mode0 matching actor MUST already exist; parser otherwise returns mid-row.
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace dfo115::native_stats {
struct Stats {
    std::uint32_t hp{}, mp{};
    std::array<std::uint16_t, 4> core{};
    std::array<std::int16_t, 4> element{};
    std::array<std::int16_t, 19> status{};
    std::int32_t inventory{};
    std::array<std::int16_t, 2> regeneration{};
    std::uint32_t movement{};
    std::array<std::uint16_t, 2> attack_casting{};
    std::array<std::int16_t, 2> recovery_jump{};
    std::int32_t weight{};
    std::uint8_t base_percent{};
    float extra{};
};
namespace detail {
inline void u16(std::vector<std::uint8_t>& p, std::uint16_t v) {
    p.push_back(static_cast<std::uint8_t>(v));
    p.push_back(static_cast<std::uint8_t>(v >> 8));
}
inline void u32(std::vector<std::uint8_t>& p, std::uint32_t v) {
    u16(p, static_cast<std::uint16_t>(v)); u16(p, static_cast<std::uint16_t>(v >> 16));
}
inline void zeros(std::vector<std::uint8_t>& p, std::size_t n) { p.insert(p.end(), n, 0); }
}
inline std::vector<std::uint8_t> packed(const Stats& s) {
    if (!std::isfinite(s.extra)) throw std::invalid_argument("stats extra must be finite");
    std::vector<std::uint8_t> p; p.reserve(91);
    detail::u32(p, s.hp); detail::u32(p, s.mp);
    for (auto v : s.core) detail::u16(p, v);
    for (auto v : s.element) detail::u16(p, static_cast<std::uint16_t>(v));
    for (auto v : s.status) detail::u16(p, static_cast<std::uint16_t>(v));
    detail::u32(p, static_cast<std::uint32_t>(s.inventory));
    for (auto v : s.regeneration) detail::u16(p, static_cast<std::uint16_t>(v));
    detail::u32(p, s.movement);
    for (auto v : s.attack_casting) detail::u16(p, v);
    for (auto v : s.recovery_jump) detail::u16(p, static_cast<std::uint16_t>(v));
    detail::u32(p, static_cast<std::uint32_t>(s.weight));
    p.push_back(s.base_percent); detail::u32(p, std::bit_cast<std::uint32_t>(s.extra));
    return p;
}
struct Entry {
    std::uint16_t actor{};
    std::array<std::uint8_t, 2> context{1, 1};
    std::uint64_t experience{};
    Stats stats{};
    std::uint32_t fame{};
};
inline std::vector<std::uint8_t> actor_addition(const Entry& s) {
    if (s.actor == 0 || s.actor == 0xffff) throw std::invalid_argument("invalid stats actor");
    const auto stats = packed(s.stats);
    std::vector<std::uint8_t> p; p.reserve(509);
    p.push_back(1); detail::u16(p, 1); // mode and row count,14572a9c4..a9cd
    p.insert(p.end(), s.context.begin(), s.context.end());
    detail::zeros(p, 19); // 0x00..0x12 of 250B raw prefix (base 0x14e8d2fa0)
    detail::u32(p, s.fame); // +0x13 (0x14e8d2fb3) -> 0x145ffdb90(actor, fame)
    detail::zeros(p, 227); // 0x17..0xF9 (19 + 4 + 227 == 250 bytes)
    detail::u16(p, s.actor);
    detail::u32(p, static_cast<std::uint32_t>(s.experience));
    detail::u32(p, static_cast<std::uint32_t>(s.experience >> 32));
    detail::u32(p, 91); p.insert(p.end(), stats.begin(), stats.end());
    p.push_back(0); // 145730032
    detail::zeros(p, 14); // 1453b1d30: u8 rows,u32 scalar,u8 count,u64 flags
    detail::zeros(p, 3); // 14572ec7b u16 +14572ec8a u8 switching count
    detail::zeros(p, 8); //14573007d,1457300b7
    p.push_back(0xff); // native initial selected-tree sentinel14573012c
    for (int tree = 0; tree != 2; ++tree) {
        p.push_back(0); // zero skills
        detail::zeros(p, 3 * 6 + 5 * 7); // three u16/u32;five u16/u32/u8
    }
    detail::zeros(p, 4); // creature,extended skill count,2 unknown skill flags
    detail::zeros(p, 8); // u32 collection count and scalar
    detail::zeros(p, 2); //14572bf40 count,1457306ac tail
    return p;
}
} // namespace dfo115::native_stats
