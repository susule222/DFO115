#pragma once
// 115US 2.38.8.22 verified skill-tree mutation wire decoders & ACK encoders:
// - CMD/ACK 29  (BUY_SKILL: sender 0x145a083e0 / 0x145fdfd0a, ACK 0x14535b5f0)
// - CMD/ACK 483 (SKILL_INIT / Reset: sender 0x14571bf7a, ACK 0x1456e9270)
// - CMD/ACK 28  (MOVE_SKILL: ACK 0x14535e310)
// - CMD/ACK 331 (CUSTOMIZE_SKILL: sender 0x145fe75da, ACK 0x145388b70)
#include "native_skills_layout.hpp"
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace dfo115::native_skills_mutation {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;

struct BuyEntry {
    std::uint16_t id{};
    byte refund{}; // 0 = learn/upgrade, 1 = refund/decrease
    byte delta{};
};

struct VpIntensionEntry {
    std::uint16_t id{};
    std::uint32_t option{};
    byte flag{};
};

struct VpVariationEntry {
    std::uint16_t id{};
    std::uint32_t option{};
    byte active{};
    byte empty{};
};

namespace detail {
inline std::uint16_t read_u16le(std::span<const byte> p, std::size_t off) noexcept {
    return static_cast<std::uint16_t>(
        static_cast<unsigned>(p[off]) | (static_cast<unsigned>(p[off + 1]) << 8));
}
inline std::uint32_t read_u32le(std::span<const byte> p, std::size_t off) noexcept {
    return static_cast<std::uint32_t>(p[off]) |
           (static_cast<std::uint32_t>(p[off + 1]) << 8) |
           (static_cast<std::uint32_t>(p[off + 2]) << 16) |
           (static_cast<std::uint32_t>(p[off + 3]) << 24);
}
inline void push_u16le(Bytes& p, std::uint16_t v) {
    p.push_back(static_cast<byte>(v));
    p.push_back(static_cast<byte>(v >> 8));
}
inline void push_u32le(Bytes& p, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p.push_back(static_cast<byte>(v >> (8 * i)));
}
} // namespace detail

struct BuyRequest {
    byte tree{}; // 0 or 1 (wire 0xff normalized to 0)
    std::vector<BuyEntry> entries;
    byte flag0{};
    byte flag1{};
    bool has_vp_intension{};
    std::array<VpIntensionEntry, 3> vp_intensions{};
    bool has_vp_variation{};
    std::array<VpVariationEntry, 5> vp_variations{};
};

inline std::optional<BuyRequest> decode_buy_skill(std::span<const byte> p) noexcept {
    if (p.size() < 3) return std::nullopt;
    BuyRequest r{};
    r.tree = (p[0] == 0xff) ? byte{0} : p[0];
    if (r.tree > 1) return std::nullopt;
    const std::size_t n = p[1];
    const std::size_t end = 2 + n * 4;
    if (n > 128 || p.size() < end + 1) return std::nullopt;
    r.entries.reserve(n);
    for (std::size_t i = 2; i < end; i += 4) {
        const auto id = detail::read_u16le(p, i);
        const byte refund = p[i + 2];
        const byte delta = p[i + 3];
        if (id == 0 || id == 0xffff || delta == 0 || refund > 1) return std::nullopt;
        r.entries.push_back({id, refund, delta});
    }
    r.flag0 = p[end];
    r.flag1 = (end + 1 < p.size()) ? p[end + 1] : byte{0};
    std::size_t off = end + 2;
    if (off < p.size()) {
        const byte has_i = p[off++];
        if (has_i != 0) {
            if (p.size() - off < 21) return std::nullopt;
            for (std::size_t i = 0; i < 3; ++i) {
                r.vp_intensions[i].id = detail::read_u16le(p, off);
                r.vp_intensions[i].option = detail::read_u32le(p, off + 2);
                r.vp_intensions[i].flag = p[off + 6];
                off += 7;
            }
            r.has_vp_intension = true;
        }
    }
    if (off < p.size()) {
        const byte has_v = p[off++];
        if (has_v != 0) {
            if (p.size() - off < 40) return std::nullopt;
            for (std::size_t i = 0; i < 5; ++i) {
                r.vp_variations[i].id = detail::read_u16le(p, off);
                r.vp_variations[i].option = detail::read_u32le(p, off + 2);
                r.vp_variations[i].active = p[off + 6];
                r.vp_variations[i].empty = p[off + 7];
                off += 8;
            }
            r.has_vp_variation = true;
        }
    }
    if (n == 0 && !r.has_vp_intension && !r.has_vp_variation) return std::nullopt;
    return r;
}

// Verified against 2.38.8.22 ACK29 (0x14535b5f0..0x14535c120):
// u8(1), u8(tree), u16(sp), u16(tp), u8(count),
// count * (u8(slot), u16(id), u8(rank), u8(0)),
// u8(flag0),
// u8(has_vp_intension) [if !=0: 3*(u16 id, u32 opt, u8 flag)],
// u8(has_vp_variation) [if !=0: u32 vp_point + 5*(u16 id, u32 opt, u8 active, u8 empty)].
inline Bytes encode_buy_skill_ack(byte tree, std::uint16_t sp, std::uint16_t tp,
                                  std::span<const native_skills::Skill> changed,
                                  bool has_vp_intension,
                                  const std::array<VpIntensionEntry, 3>& vp_intensions,
                                  bool has_vp_variation,
                                  std::uint32_t vp_point,
                                  const std::array<VpVariationEntry, 5>& vp_variations,
                                  byte flag0 = 0) {
    if (tree > 1 || changed.size() > 255) throw std::runtime_error("invalid ACK29 shape");
    Bytes p;
    p.reserve(10 + changed.size() * 5 + (has_vp_intension ? 21 : 0) + (has_vp_variation ? 44 : 0));
    p.push_back(1);
    p.push_back(tree);
    detail::push_u16le(p, sp);
    detail::push_u16le(p, tp);
    p.push_back(static_cast<byte>(changed.size()));
    for (const auto& s : changed) {
        const unsigned slot = (s.slot == 65535u) ? 255u : s.slot;
        if (slot > 255u || s.id == 0 || s.id >= 65535u || s.rank > 255u)
            throw std::runtime_error("invalid ACK29 skill entry");
        p.push_back(static_cast<byte>(slot));
        detail::push_u16le(p, static_cast<std::uint16_t>(s.id));
        p.push_back(static_cast<byte>(s.rank));
        p.push_back(0); // no inline command override
    }
    p.push_back(flag0); // [rbp-0x30]
    p.push_back(has_vp_intension ? byte{1} : byte{0}); // [rbp-0x21]
    if (has_vp_intension) {
        for (const auto& vi : vp_intensions) {
            detail::push_u16le(p, vi.id);
            detail::push_u32le(p, vi.option);
            p.push_back(vi.flag);
        }
    }
    p.push_back(has_vp_variation ? byte{1} : byte{0}); // [rbp-0x20]
    if (has_vp_variation) {
        detail::push_u32le(p, vp_point);
        for (const auto& vv : vp_variations) {
            detail::push_u16le(p, vv.id);
            detail::push_u32le(p, vv.option);
            p.push_back(vv.active);
            p.push_back(vv.empty);
        }
    }
    return p;
}

inline Bytes encode_buy_skill_ack(byte tree, std::uint16_t sp, std::uint16_t tp,
                                  std::span<const native_skills::Skill> changed) {
    return encode_buy_skill_ack(tree, sp, tp, changed, false, {}, false, 0, {}, 0);
}

inline Bytes encode_buy_skill_refusal(std::uint16_t code = 1) {
    return {0, static_cast<byte>(code), static_cast<byte>(code >> 8)};
}

struct SkillInitRequest {
    byte tree{};
    byte mode{};
    byte reason{};
};

// Verified against 2.38.8.22 CMD483 sender 0x14571bf7a: u8(tree), u8(1), u8(7).
inline std::optional<SkillInitRequest> decode_skill_init(std::span<const byte> p) noexcept {
    if (p.size() < 3) return std::nullopt;
    const byte tree = (p[0] == 0xff) ? byte{0} : p[0];
    if (tree > 1) return std::nullopt;
    return SkillInitRequest{tree, p[1], p[2]};
}

// Verified against 2.38.8.22 ACK483 handler 0x1456e9270: u8(1), u8(tree), u8(silent=0).
inline Bytes encode_skill_init_ack(byte tree, byte silent = 0) {
    if (tree > 1) throw std::runtime_error("invalid ACK483 tree");
    return {1, tree, silent};
}

inline Bytes encode_skill_init_refusal(std::uint16_t code = 1) {
    return {0, static_cast<byte>(code), static_cast<byte>(code >> 8)};
}

struct SkillMoveRequest {
    byte tree{};
    byte from{};
    byte to{};
};

// Verified against 2.38.8.22 CMD28: u8(tree), u8(from), u8(to), 4x 0xff marker.
// to == 255 unslots the skill from the hotbar.
inline std::optional<SkillMoveRequest> decode_skill_move(std::span<const byte> p) noexcept {
    if (p.size() < 7) return std::nullopt;
    const byte tree = (p[0] == 0xff) ? byte{0} : p[0];
    if (tree > 1) return std::nullopt;
    if (p[3] != 0xff || p[4] != 0xff || p[5] != 0xff || p[6] != 0xff) return std::nullopt;
    const byte from = p[1], to = p[2];
    if (from == 255 || from == to) return std::nullopt;
    return SkillMoveRequest{tree, from, to};
}

inline Bytes encode_skill_move_ack(const SkillMoveRequest& r) {
    return {1, r.tree, r.from, r.to};
}

inline Bytes encode_skill_move_refusal(std::uint16_t code = 1) {
    return {0, static_cast<byte>(code), static_cast<byte>(code >> 8)};
}

struct SkillBatchMoveRequest {
    byte tree{};
    std::vector<std::pair<byte, byte>> moves;
};

// Verified against 2.38.8.22 CMD2179 sender 0x145fefd1e:
// u8(tree), u8(count), count * (u8(from), u8(to)), 4x 0xff marker.
inline std::optional<SkillBatchMoveRequest> decode_skill_batch_move(std::span<const byte> p) noexcept {
    if (p.size() < 8) return std::nullopt;
    SkillBatchMoveRequest r{};
    r.tree = (p[0] == 0xff) ? byte{0} : p[0];
    if (r.tree > 1) return std::nullopt;
    const std::size_t count = p[1];
    const std::size_t marker_off = 2 + count * 2;
    if (count == 0 || count > 64 || p.size() < marker_off + 4) return std::nullopt;
    if (p[marker_off] != 0xff || p[marker_off + 1] != 0xff ||
        p[marker_off + 2] != 0xff || p[marker_off + 3] != 0xff) return std::nullopt;
    r.moves.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const byte from = p[2 + i * 2];
        const byte to = p[2 + i * 2 + 1];
        if (from == 255 || from == to) return std::nullopt;
        r.moves.emplace_back(from, to);
    }
    return r;
}

// Verified against 2.38.8.22 ACK2179 handler 0x14535e4e0:
// u8(1), u8(tree), u8(count), count * (u8(from), u8(to)).
inline Bytes encode_skill_batch_move_ack(const SkillBatchMoveRequest& r) {
    if (r.tree > 1 || r.moves.size() > 255) throw std::runtime_error("invalid ACK2179 shape");
    Bytes p;
    p.reserve(3 + r.moves.size() * 2);
    p.push_back(1);
    p.push_back(r.tree);
    p.push_back(static_cast<byte>(r.moves.size()));
    for (const auto& [from, to] : r.moves) {
        p.push_back(from);
        p.push_back(to);
    }
    return p;
}

inline Bytes encode_skill_batch_move_refusal(std::uint16_t code = 1) {
    return {0, static_cast<byte>(code), static_cast<byte>(code >> 8)};
}

inline bool valid_skill_command(std::span<const byte> keys) noexcept {
    if (keys.size() > 8) return false;
    if (keys.empty()) return true;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const byte v = keys[i];
        if (i + 1 == keys.size()) {
            const bool trigger = (v == 4 || v == 5 || v == 6 || v == 8);
            const bool single_bad = (i == 0 && (v == 5 || v == 6));
            return trigger && !single_bad;
        }
        if (v > 12 || (v >= 4 && v <= 8)) return false;
    }
    return false;
}

// Verified against 2.38.8.22 CMD331 sender 0x145fe75da:
// u8 count, then count * (u16 skill_id, u8 len, len bytes).
inline std::optional<std::map<std::uint16_t, Bytes>> decode_skill_commands(std::span<const byte> p) {
    if (p.empty()) return std::nullopt;
    std::map<std::uint16_t, Bytes> rows;
    std::size_t off = 1;
    for (unsigned i = 0; i < p[0]; ++i) {
        if (p.size() - off < 3) return std::nullopt;
        const auto id = static_cast<std::uint16_t>(
            static_cast<unsigned>(p[off]) | (static_cast<unsigned>(p[off + 1]) << 8));
        const std::size_t n = p[off + 2];
        off += 3;
        if (id == 0 || id == 0xffff || rows.contains(id) || n > p.size() - off) return std::nullopt;
        const auto seq = p.subspan(off, n);
        if (!valid_skill_command(seq)) return std::nullopt;
        rows.emplace(id, Bytes(seq.begin(), seq.end()));
        off += n;
    }
    for (std::size_t i = off; i < p.size(); ++i)
        if (p[i] != 0) return std::nullopt;
    return rows;
}

inline Bytes encode_skill_commands_ack() { return {1}; }

inline Bytes encode_skill_commands_refusal(std::uint16_t code = 1) {
    return {0, static_cast<byte>(code), static_cast<byte>(code >> 8)};
}
} // namespace dfo115::native_skills_mutation
