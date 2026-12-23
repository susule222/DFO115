#pragma once
// Buff system (VariousBuffAdd NOTI 473, VariousBuffRemove NOTI 474, SkillTreeSwitch CMD 260).
// Verified 2.38.8.22 handlers: NOTI 473 (0x144ea0430), NOTI 474 (0x144ea0ec0).
#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace dfo115::native_buff {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;

struct VariousBuffEntry {
    std::uint32_t buff_index{};
    std::uint32_t param0{};
    std::uint32_t param1{};
    std::uint32_t overlap{1};
};

namespace detail {
inline void put32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
inline bool all_zero(std::span<const byte> p) {
    return std::all_of(p.begin(), p.end(), [](byte b) { return b == 0; });
}
} // namespace detail

// NOTI 473 (0x1d9, verified at 0x144ea0430): u8 count + count * (u32 buff_idx, u32 p0, u32 p1, u32 overlap)
inline Bytes encode_various_buff_add(std::span<const VariousBuffEntry> entries) {
    const auto n = static_cast<byte>(std::min<std::size_t>(entries.size(), 255));
    Bytes out;
    out.reserve(1 + static_cast<std::size_t>(n) * 16);
    out.push_back(n);
    for (std::size_t i = 0; i < n; ++i) {
        detail::put32(out, entries[i].buff_index);
        detail::put32(out, entries[i].param0);
        detail::put32(out, entries[i].param1);
        detail::put32(out, entries[i].overlap);
    }
    return out;
}

// NOTI 474 (0x1da, verified at 0x144ea0ec0): u8 count + count * u32 buff_index
inline Bytes encode_various_buff_remove(std::span<const std::uint32_t> indices) {
    const auto n = static_cast<byte>(std::min<std::size_t>(indices.size(), 255));
    Bytes out;
    out.reserve(1 + static_cast<std::size_t>(n) * 4);
    out.push_back(n);
    for (std::size_t i = 0; i < n; ++i) {
        detail::put32(out, indices[i]);
    }
    return out;
}

// CMD 260 (SkillTreeSwitch): u8 tree (0 or 1), trailing zero padding.
inline std::optional<byte> decode_skill_tree_switch(std::span<const byte> p) {
    if (p.empty() || p[0] > 1) return std::nullopt;
    if (p.size() > 1 && !detail::all_zero(p.subspan(1))) return std::nullopt;
    return p[0];
}

inline Bytes encode_skill_tree_switch_ack(byte new_tree) {
    return {1, static_cast<byte>(new_tree > 1 ? 0 : new_tree)};
}

} // namespace dfo115::native_buff
