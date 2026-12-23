#pragma once
// Auxiliary town systems: Title Book (NOTI 345 / CMD 409), Inventory Sort (CMD 20 PB),
// Inventory Delete (CMD 18 PB), NPC Shop Limits (CMD 707), Adventure Overview (CMD 1395),
// and safe ACK helpers for verified live telemetry/query packets.
#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>
#include "store.hpp"

namespace dfo115::native_misc {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;

namespace detail {
inline void put16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v)); out.push_back(static_cast<byte>(v >> 8));
}
inline void put32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
inline void varint(Bytes& out, std::uint32_t v) {
    do {
        const auto part = static_cast<byte>(v & 0x7fu);
        v >>= 7;
        out.push_back(static_cast<byte>(part | (v ? 0x80u : 0u)));
    } while (v);
}
inline void pb_u32(Bytes& out, unsigned field, std::uint32_t v) {
    varint(out, field << 3);
    varint(out, v);
}
inline std::optional<std::uint32_t> read_varint(std::span<const byte>& p) {
    std::uint32_t out = 0;
    unsigned shift = 0;
    while (!p.empty() && shift < 35) {
        const byte b = p[0];
        p = p.subspan(1);
        out |= static_cast<std::uint32_t>(b & 0x7fu) << shift;
        if (!(b & 0x80u)) return out;
        shift += 7;
    }
    return std::nullopt;
}
} // namespace detail

// CMD 20 (PB_ENUM_CMDPACKET_SORT_ITEMS): u32 len + PB{ field1=space }
inline std::optional<byte> decode_sort_items_space(std::span<const byte> raw) {
    if (raw.size() < 4) return std::nullopt;
    const std::uint32_t len = static_cast<std::uint32_t>(raw[0]) |
                              (static_cast<std::uint32_t>(raw[1]) << 8) |
                              (static_cast<std::uint32_t>(raw[2]) << 16) |
                              (static_cast<std::uint32_t>(raw[3]) << 24);
    if (len > raw.size() - 4) return std::nullopt;
    auto pb = raw.subspan(4, len);
    while (!pb.empty()) {
        const auto tag = detail::read_varint(pb);
        if (!tag) return std::nullopt;
        const auto field = *tag >> 3;
        const auto wt = *tag & 7u;
        if (wt == 0) {
            const auto val = detail::read_varint(pb);
            if (!val) return std::nullopt;
            if (field == 1) return static_cast<byte>(*val);
        } else if (wt == 2) {
            const auto n = detail::read_varint(pb);
            if (!n || *n > pb.size()) return std::nullopt;
            pb = pb.subspan(*n);
        } else {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

inline Bytes encode_sort_items_ack(byte space, std::uint32_t err_code = 0) {
    Bytes pb;
    detail::pb_u32(pb, 1, space);
    detail::pb_u32(pb, 2, err_code);
    Bytes out;
    detail::put32(out, static_cast<std::uint32_t>(pb.size()));
    out.insert(out.end(), pb.begin(), pb.end());
    return out;
}

struct DeleteItemEntry {
    std::uint16_t delete_type{};
    std::uint16_t slot{};
    std::uint32_t template_id{};
    std::uint32_t count{};
};

struct DeleteItemsRequest {
    byte space{};
    std::vector<DeleteItemEntry> items;
};

inline std::optional<DeleteItemsRequest> decode_delete_items(std::span<const byte> raw) {
    if (raw.size() < 4) return std::nullopt;
    const std::uint32_t len = static_cast<std::uint32_t>(raw[0]) |
                              (static_cast<std::uint32_t>(raw[1]) << 8) |
                              (static_cast<std::uint32_t>(raw[2]) << 16) |
                              (static_cast<std::uint32_t>(raw[3]) << 24);
    if (len > raw.size() - 4) return std::nullopt;
    DeleteItemsRequest req;
    auto pb = raw.subspan(4, len);
    while (!pb.empty()) {
        const auto tag = detail::read_varint(pb);
        if (!tag) return std::nullopt;
        const auto field = *tag >> 3;
        const auto wt = *tag & 7u;
        if (wt == 0) {
            const auto val = detail::read_varint(pb);
            if (!val) return std::nullopt;
            if (field == 2) req.space = static_cast<byte>(*val);
        } else if (wt == 2) {
            const auto n = detail::read_varint(pb);
            if (!n || *n > pb.size()) return std::nullopt;
            auto sub = pb.subspan(0, *n);
            pb = pb.subspan(*n);
            if (field == 3) {
                DeleteItemEntry e;
                while (!sub.empty()) {
                    const auto st = detail::read_varint(sub);
                    if (!st) return std::nullopt;
                    const auto sf = *st >> 3;
                    const auto sw = *st & 7u;
                    if (sw == 0) {
                        const auto sv = detail::read_varint(sub);
                        if (!sv) return std::nullopt;
                        if (sf == 1) e.delete_type = static_cast<std::uint16_t>(*sv);
                        else if (sf == 2) e.slot = static_cast<std::uint16_t>(*sv);
                        else if (sf == 3) e.template_id = *sv;
                        else if (sf == 4) e.count = *sv;
                    } else if (sw == 2) {
                        const auto sn = detail::read_varint(sub);
                        if (!sn || *sn > sub.size()) return std::nullopt;
                        sub = sub.subspan(*sn);
                    } else return std::nullopt;
                }
                if (e.slot > 0 && e.count > 0) req.items.push_back(e);
            }
        } else {
            return std::nullopt;
        }
    }
    return req;
}

inline Bytes encode_delete_items_ack(byte space, const std::vector<DeleteItemEntry>& deleted) {
    Bytes pb;
    detail::pb_u32(pb, 1, 0); // errCode = 0
    detail::pb_u32(pb, 2, space);
    for (const auto& d : deleted) {
        Bytes sub;
        detail::pb_u32(sub, 1, d.slot);
        detail::pb_u32(sub, 2, d.template_id);
        detail::pb_u32(sub, 3, d.count);
        detail::varint(pb, (3u << 3) | 2u);
        detail::varint(pb, static_cast<std::uint32_t>(sub.size()));
        pb.insert(pb.end(), sub.begin(), sub.end());
    }
    Bytes out;
    detail::put32(out, static_cast<std::uint32_t>(pb.size()));
    out.insert(out.end(), pb.begin(), pb.end());
    return out;
}

// NOTI 345 (TitleBookQuests, verified at 0x1453b5f60..0x1453b5ff0):
// u32 count, count * (u32 quest_id, u16 rem0, u16 rem1, u16 rem2), 4 * u32 recent.
inline Bytes encode_titlebook_quests(const std::vector<dfo::Store::TitleBookEntry>& entries) {
    Bytes p;
    detail::put32(p, static_cast<std::uint32_t>(entries.size()));
    for (const auto& e : entries) {
        detail::put32(p, e.quest_id);
        if (e.completed != 0) {
            detail::put16(p, 0);
            detail::put16(p, 0);
            detail::put16(p, 0);
        } else {
            detail::put16(p, 1);
            detail::put16(p, 0);
            detail::put16(p, 0);
        }
    }
    for (int i = 0; i < 4; ++i) detail::put32(p, 0); // recent[4]
    return p;
}

// Safe empty NPC Shop Limits ACK (CMD 707, verified at 0x1453887cc/869/89d/93d):
// u8(1) + 4 empty u32 list counts (17 bytes total).
inline Bytes encode_npc_shop_limits_empty_ack() {
    Bytes p{1};
    detail::put32(p, 0);
    detail::put32(p, 0);
    detail::put32(p, 0);
    detail::put32(p, 0);
    return p;
}

// Safe Adventure Overview ACK (CMD 1395)
inline Bytes encode_adventure_overview_ack(std::uint8_t char_level) {
    Bytes p{1};
    detail::put32(p, std::max<std::uint32_t>(1u, char_level)); // club level
    p.push_back(0);
    detail::put32(p, 0);
    detail::put16(p, 0);
    return p;
}

// Seen Cinematics (NOTI 1352 @ 0x143d4a0e0 / CMD 1417 @ 0x143d4c290)
// Wire: u32le(5000) + 5000-byte bitmask covering IDs 0..39999.
inline constexpr std::uint16_t seen_cinematic_max_id = 40000;
inline constexpr std::size_t seen_cinematic_bytes = seen_cinematic_max_id / 8;

inline Bytes encode_seen_cinematics_mask(std::span<const std::uint16_t> ids) {
    Bytes p(4 + seen_cinematic_bytes, 0);
    p[0] = static_cast<byte>(seen_cinematic_bytes);
    p[1] = static_cast<byte>(seen_cinematic_bytes >> 8);
    p[2] = static_cast<byte>(seen_cinematic_bytes >> 16);
    p[3] = static_cast<byte>(seen_cinematic_bytes >> 24);
    for (const auto id : ids) {
        if (id < seen_cinematic_max_id) {
            p[4 + (id >> 3)] |= static_cast<byte>(1u << (id & 7u));
        }
    }
    return p;
}

inline Bytes encode_seen_cinematics_all() {
    Bytes p(4 + seen_cinematic_bytes, 0xff);
    p[0] = static_cast<byte>(seen_cinematic_bytes);
    p[1] = static_cast<byte>(seen_cinematic_bytes >> 8);
    p[2] = static_cast<byte>(seen_cinematic_bytes >> 16);
    p[3] = static_cast<byte>(seen_cinematic_bytes >> 24);
    return p;
}

inline std::optional<std::uint16_t> decode_record_seen_cinematic(std::span<const byte> p) {
    if (p.size() < 2) return std::nullopt;
    const auto id = static_cast<std::uint16_t>(static_cast<unsigned>(p[0]) |
                                               (static_cast<unsigned>(p[1]) << 8));
    if (id >= seen_cinematic_max_id) return std::nullopt;
    return id;
}

// Story Digest (NOTI 1370 @ 0x1445e0e00 / CMD 1438 @ 0x1445e2d30 / ACK 1438 @ 0x143fe2e90)
inline Bytes encode_story_digest_level(std::uint32_t level) {
    Bytes p;
    detail::put32(p, level);
    return p;
}

inline Bytes encode_story_digest_ack() {
    return {1};
}

} // namespace dfo115::native_misc
