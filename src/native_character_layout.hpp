#pragma once
#include "native_progression.hpp"
// Source-derived 2.38 candidate, NOT the US100/V224 roster encoder.
// Reference (read only): server-us100/internal/game/protocol/characters.go
// CharacterList, DecodeNameRequest, DecodeCreateRequest, CreateSuccess.
// Deliberately male-Slayer-only: level 1, no advancement/equipment, fatigue 156.
// Unknown source fields remain explicit zero fixtures. No town-entry claim.
#include <algorithm>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace dfo115::native_character {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
inline constexpr bool native_115_layout_verified = false;
inline constexpr bool male_slayer_only = true;
inline constexpr std::uint16_t capacity = 16;
inline constexpr std::uint16_t base_capacity_115 = 23;
inline constexpr std::uint16_t max_purchasable_slots_115 = 77;
inline constexpr std::uint16_t max_capacity_115 = 100;
inline constexpr std::size_t row_fixed_bytes = 111; // Includes slot and name length.
struct Row {
    std::uint16_t slot;
    std::string name;
    byte level = 1;
    byte job = 0;
    byte grow_type = 0;
    std::uint32_t fame = 0;
};

namespace detail {
inline void name_valid(std::string_view name) {
    if (name.empty() || name.size() > 20) throw std::runtime_error("candidate character name length");
    for (const unsigned char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
            throw std::runtime_error("candidate character name must be ASCII alphanumeric");
}
inline void u16(Bytes& out, std::uint16_t n) {
    out.push_back(static_cast<byte>(n)); out.push_back(static_cast<byte>(n >> 8));
}
inline void u32(Bytes& out, std::uint32_t n) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(n >> (8 * i)));
}
inline std::uint32_t read32(std::span<const byte> in) {
    if (in.size() < 4) throw std::runtime_error("candidate character name truncated length");
    return static_cast<std::uint32_t>(in[0]) | (static_cast<std::uint32_t>(in[1]) << 8) |
        (static_cast<std::uint32_t>(in[2]) << 16) | (static_cast<std::uint32_t>(in[3]) << 24);
}
inline void zero(Bytes& out, std::size_t count) { out.insert(out.end(), count, 0); }
inline void name(Bytes& out, std::string_view value) {
    name_valid(value); u32(out, static_cast<std::uint32_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}
inline std::string read_name(std::span<const byte> in) {
    const auto n = read32(in);
    if (n == 0 || n > 20 || n > in.size() - 4)
        throw std::runtime_error("candidate character name truncated or oversized");
    std::string value(in.begin() + 4, in.begin() + 4 + n);
    name_valid(value); return value;
}
inline bool padding_valid(std::span<const byte> tail, std::size_t alignment) {
    return tail.size() < alignment && std::all_of(tail.begin(), tail.end(), [](byte b) { return b == 0; });
}
inline void padding(std::span<const byte> tail, std::size_t alignment) {
    if (!padding_valid(tail, alignment)) throw std::runtime_error("candidate character padding invalid");
}
}

inline Bytes roster(std::span<const Row> rows, std::uint16_t slot_capacity = capacity) {
    if (slot_capacity < 1 || slot_capacity > max_capacity_115)
        throw std::runtime_error("candidate roster slot capacity out of bounds");
    if (rows.size() > slot_capacity) throw std::runtime_error("candidate roster capacity exceeded");
    Bytes out{2, 1, 1}; // mode2, server1, channel1
    detail::u16(out, slot_capacity); detail::u16(out, 0); detail::u16(out, 0);
    detail::u32(out, 0); detail::u16(out, static_cast<std::uint16_t>(rows.size()));
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const auto& row = rows[index];
        if (row.level < 1 || row.level > 115) throw std::runtime_error("unsupported roster level");
        if (row.slot != index) throw std::runtime_error("candidate roster slots must be sequential positions");
        detail::u16(out, row.slot); detail::name(out, row.name);
        // RosterRowPad=0. Fields follow CharacterList, not CharacterListV224.
        out.insert(out.end(), {0, row.job, row.grow_type, row.level, 0, 0}); // reserved, profession, advancement, level, unknowns
        out.push_back(0); // equipment count
        detail::u32(out, 0); detail::zero(out, 4);
        out.push_back(0); // cosmetic collection count
        detail::u32(out, 0); detail::u32(out, 0);
        out.push_back(0); detail::u32(out, 0); out.push_back(0);
        out.push_back(0); // premium PC room helper
        detail::u32(out, 0); out.push_back(1); // source default status bit
        detail::zero(out, 8 + 28); detail::u32(out, 0); detail::u16(out, 0);
        detail::zero(out, 3);
        detail::u32(out, row.fame); // Verified 2.38.8.22 0x1457313a7 -> [char_info + 0x6b4] (cur_fame)
        for (unsigned i = 1; i < 4; ++i) detail::u32(out, 0);
        detail::u16(out, 156); detail::u16(out, 0); detail::u32(out, 0);
    }
    out.insert(out.end(), {1, 0}); // page1, no event
    detail::u32(out, 0); detail::u32(out, 0);
    return out;
}

// Takes decrypted payload, including optional zero cipher padding. Like the
// source decoder, no full padding block is permitted; unpadded input is legal.
inline std::string name_request(std::span<const byte> plain) {
    auto name = detail::read_name(plain);
    detail::padding(plain.subspan(4 + name.size()), 16);
    return name;
}

struct CreateRequest {
    byte profession{};
    std::string name;
    Bytes options; // Raw candidate option bytes; no inferred business meaning.
    bool option_count_ambiguous{};
    // Padding can make the source's 10-vs-12-byte choice ambiguous. Preserve
    // all bytes after name too so no experiment loses evidence.
    Bytes option_and_padding_bytes;
};

inline bool observed_basic_options(const CreateRequest& request) {
    // 2.38.8.22 PID4076, normal male Slayer user-created request. Byte8=1 is
    // observed, not interpreted as promotion/age/growth. No other profile yet.
    constexpr byte observed[]{0,0,0,0,0,0,255,0,1,0,0,0};
    return request.profession==0 && request.options.size()==std::size(observed) &&
        std::equal(std::begin(observed),std::end(observed),request.options.begin());
}

inline CreateRequest create_request(std::span<const byte> plain) {
    if (plain.empty() || plain[0] != 0) throw std::runtime_error("candidate creation supports male Slayer only");
    CreateRequest result;
    result.profession = plain[0]; result.name = detail::read_name(plain.subspan(1));
    const auto tail = plain.subspan(5 + result.name.size());
    if (tail.size() < 10) throw std::runtime_error("candidate creation options truncated");
    constexpr byte known_suffix[]{0, 0, 0, 255, 0};
    if (!std::equal(std::begin(known_suffix), std::end(known_suffix), tail.begin() + 3))
        throw std::runtime_error("candidate creation option layout unsupported");
    // Match old DecodeCreateRequest precedence, but explicitly expose the
    // ambiguity rather than claiming zero padding proves twelve options.
    const std::size_t count = tail.size() >= 12 ? 12 : 10;
    detail::padding(tail.subspan(count), 8);
    result.options.assign(tail.begin(), tail.begin() + count);
    result.option_and_padding_bytes.assign(tail.begin(), tail.end());
    result.option_count_ambiguous = count == 12 && detail::padding_valid(tail.subspan(10), 8);
    return result;
}

inline Bytes create_success(std::uint16_t slot, std::string_view name, std::uint16_t slot_capacity = capacity) {
    if (slot >= slot_capacity) throw std::runtime_error("candidate creation slot outside capacity");
    Bytes out{1}; detail::u16(out, slot); detail::name(out, name); return out;
}
}
