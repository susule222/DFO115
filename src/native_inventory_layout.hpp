#pragma once
// DFO 2.38.8.22 plaintext NOTI13 space0 layout, independently checked against
// pinned original EXE handler 0x1453c6270. See evidence/native-inventory-layout.md.
// No persistence, item grants, PVF lookup, cipher, packet header or socket here.
// A structurally valid row is NOT proof that a template/slot is legal in-game.
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace dfo115::native_inventory {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
inline constexpr std::size_t ordinary_record_size = 181;
inline constexpr std::size_t max_rows = 256; // Deliberate local policy, not client capacity.
using OrdinaryRecord = std::array<byte, ordinary_record_size>;

// Basic ordinary item only: no avatar, timed item, seal/enchant/random option,
// cash item, creature, gold pseudo-item or worn-appearance serialization.
// Caller must validate PVF identity/type, required level/job, category slot,
// legal stack limit and authoritative ownership before storing or emitting it.
struct OrdinaryItem {
    std::uint16_t slot{};
    std::uint32_t template_id{};
    std::uint32_t data{}; // Stack quantity for stackables; do not assume for gear.
    std::uint16_t durability{};
};

namespace detail {
inline void put16(std::span<byte> p, std::size_t at, std::uint16_t value) {
    p[at] = static_cast<byte>(value); p[at + 1] = static_cast<byte>(value >> 8);
}
inline void put32(std::span<byte> p, std::size_t at, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) p[at + i] = static_cast<byte>(value >> (8 * i));
}
}

inline OrdinaryRecord ordinary_record(const OrdinaryItem& item) {
    // Native parser sign-extends slot16. Slot0/template0 currency convention is
    // historical evidence only, not independently resolved for this 115 build.
    if (item.slot == 0 || item.slot > 0x7fff || item.template_id == 0)
        throw std::runtime_error("ordinary inventory identity bounds");
    OrdinaryRecord row{};
    detail::put16(row, 0, item.slot);
    detail::put32(row, 2, item.template_id);
    detail::put32(row, 6, item.data);
    detail::put16(row, 11, item.durability);
    return row;
}

// expanded_slots means EXTRA unlocked slots, NOT total bag capacity and NOT
// a count of lock entries. Native UI computes expanded_slots >> 3. Zero is the
// bounded initial default; caller must authorize any nonzero expansion.
inline Bytes normal_bag(std::span<const OrdinaryItem> items = {},
                        std::uint16_t expanded_slots = 0) {
    if (items.size() > max_rows || expanded_slots % 8 != 0)
        throw std::runtime_error("ordinary inventory list bounds");
    std::array<bool, 0x8000> seen{};
    Bytes result(5, 0); // u8 space0, u16 expanded_slots, u16 row_count.
    detail::put16(result, 1, expanded_slots);
    detail::put16(result, 3, static_cast<std::uint16_t>(items.size()));
    result.reserve(5 + items.size() * ordinary_record_size);
    for (const auto& item : items) {
        const auto row = ordinary_record(item);
        if (seen[item.slot]) throw std::runtime_error("duplicate inventory slot");
        seen[item.slot] = true;
        result.insert(result.end(), row.begin(), row.end());
    }
    return result;
}

// Personal Safe (space=2) and Account Vault (space=0x2d), verified against
// DFO 2.38.8.22 NOTI 13 handler 0x1453c6270: u8 space, u16 capacity, u16 count,
// followed by count * 181B item records (no trailing bytes when count == 0).
// Calls SetCargoCapacity(capacity, 0/1) at 0x146adb6e0; valid personal safe
// table capacities (0x14008f6f0) start at 8, 24, 40 (multiples of 8).
inline Bytes cargo_space(byte space, std::uint16_t capacity,
                         std::span<const OrdinaryItem> items = {}) {
    if (space != 2 && space != 0x2d)
        throw std::runtime_error("unsupported cargo space");
    if (capacity < 8 || capacity % 8 != 0)
        throw std::runtime_error("cargo capacity must be a positive multiple of 8");
    if (items.size() > max_rows)
        throw std::runtime_error("cargo item list bounds");
    std::array<bool, 0x8000> seen{};
    Bytes result(5, 0);
    result[0] = space;
    detail::put16(result, 1, capacity);
    detail::put16(result, 3, static_cast<std::uint16_t>(items.size()));
    result.reserve(5 + items.size() * ordinary_record_size);
    for (const auto& item : items) {
        const auto row = ordinary_record(item);
        if (seen[item.slot]) throw std::runtime_error("duplicate cargo slot");
        seen[item.slot] = true;
        result.insert(result.end(), row.begin(), row.end());
    }
    return result;
}
} // namespace dfo115::native_inventory
