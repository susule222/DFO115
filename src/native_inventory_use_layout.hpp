#pragma once
// Original115 2.38.8.22 STATIC LAYOUT ONLY, not enabled game functionality.
// CMD44 sender145be7fc7..145be8089, ACK145390740, token1457ab460.
// NOTI14 handler1453da1f0 explicitly handles worn space3. Coat slot14 needs no
// variable trailer; other types may. See evidence/inventory-use-wear-reference.md.
// No persistence, item mutation, HP calculation, cooldown, cipher or network.
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace dfo115::native_inventory_use {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
inline constexpr bool live_enabled = false;
inline constexpr std::size_t use_body_size = 15;
struct UseRequest {
    std::uint16_t slot{};
    byte space{};
    std::uint32_t token{};
    std::uint32_t template_id{};
    std::uint32_t tail{};
};
namespace detail {
inline std::uint16_t u16(std::span<const byte> p, std::size_t at) {
    return static_cast<std::uint16_t>(unsigned(p[at]) | (unsigned(p[at+1]) << 8));
}
inline std::uint32_t u32(std::span<const byte> p, std::size_t at) {
    return std::uint32_t(p[at]) | (std::uint32_t(p[at+1]) << 8) |
        (std::uint32_t(p[at+2]) << 16) | (std::uint32_t(p[at+3]) << 24);
}
inline void add16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v)); out.push_back(static_cast<byte>(v >> 8));
}
inline void add32(Bytes& out, std::uint32_t v) {
    for (unsigned n=0;n<4;++n) out.push_back(static_cast<byte>(v >> (8*n)));
}
}

// Structural decode preserves every sender field. It is NOT authorization.
// Unsupported spaces/tails are visible to inspection rather than silently lost.
inline UseRequest decode_exact(std::span<const byte> p) {
    if (p.size()!=use_body_size) throw std::runtime_error("CMD44 exact body must be 15 bytes");
    return {detail::u16(p,0),p[2],detail::u32(p,3),detail::u32(p,7),detail::u32(p,11)};
}
// Optional adapter for an existing codec returning the 16-byte zero-padded body.
// This does not assert or implement a cipher selection.
inline UseRequest decode_zero_padded(std::span<const byte> p) {
    if (p.size()!=16 || p[15]!=0) throw std::runtime_error("CMD44 zero-padded body must be 16 bytes");
    return decode_exact(p.first(use_body_size));
}

inline void validate_ordinary_shape(const UseRequest& r) {
    if (r.space!=0 || r.slot==0 || r.slot>0x7fff ||
        r.template_id==0 || r.template_id==0xffffffffU || r.tail!=0)
        throw std::runtime_error("CMD44 unsupported ordinary request shape");
    // Token is opaque32 and echoed exactly, including zero if native sends it.
    // PVF type/count, slot partition, ownership, cooldown, replay protection and
    // server-authoritative heal/waste transaction remain caller requirements.
}

// Only call after a successful authoritative transaction; this layout library
// cannot establish one. Native ACK consumes/decrements the local item itself.
// Echo token/template, do not replace them with zero or invent a serial.
inline Bytes success_ack(const UseRequest& committed) {
    validate_ordinary_shape(committed);
    Bytes out{1}; out.reserve(12);
    detail::add16(out,committed.slot); out.push_back(committed.space);
    detail::add32(out,committed.token); detail::add32(out,committed.template_id);
    return out;
}

// Deliberately one proven template/type:10400 ordinary coat14. Full181-byte
// authoritative record is preserved, NOT rebuilt from template/quantity alone.
// Unknown quality, seal, random, durability semantics are not normalized here.
// Does NOT prove the row's item attributes, resulting defense, or ownership.
using ItemRecord = std::array<byte,181>;
inline Bytes worn_coat10400_update(const ItemRecord& committed_record) {
    if (detail::u16(committed_record,0)!=14 || detail::u32(committed_record,2)!=10400)
        throw std::runtime_error("NOTI14 candidate only supports template10400 worn coat slot14");
    Bytes out{3,1,0}; // space3, one row, no coat-specific trailer.
    out.insert(out.end(),committed_record.begin(),committed_record.end());
    return out;
}
} // namespace dfo115::native_inventory_use

