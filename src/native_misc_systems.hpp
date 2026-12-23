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

// Safe Adventure Overview ACK (CMD 1395, verified at 0x143d51a60):
// mode 0/1: u8(1) + u32 mode + u8 server_id + u32 account_id + u16 actor_id
//         + u32 created_date + 4*u8 flags
//         + READ_BLOB(16 bytes: u32 club_level + u32 0 + u64 club_exp)
//         + READ_STR(club_name, <=16 bytes)
//         + u16 detail_count(0) + u32 honor_rank_id(0) + u16 emblem_frame(0)
//         + u8 emblem_type(0) + u32 extra_u32(0)
// mode 2:   u8(1) + u32(2) + u8 server_id + u32 account_id + u16 actor_id + u32(0)
struct AdventureOverviewReq {
    std::uint16_t actor_id{};
    std::uint32_t mode{};
};

inline std::optional<AdventureOverviewReq> decode_adventure_overview_req(std::span<const byte> p) {
    if (p.size() < 6) return std::nullopt;
    AdventureOverviewReq r{};
    r.actor_id = static_cast<std::uint16_t>(static_cast<unsigned>(p[0]) |
                                            (static_cast<unsigned>(p[1]) << 8));
    r.mode = static_cast<std::uint32_t>(p[2]) |
             (static_cast<std::uint32_t>(p[3]) << 8) |
             (static_cast<std::uint32_t>(p[4]) << 16) |
             (static_cast<std::uint32_t>(p[5]) << 24);
    return r;
}

inline Bytes encode_adventure_overview_mode2_ack(byte server_id,
                                                 std::uint32_t account_id,
                                                 std::uint16_t actor_id) {
    Bytes p{1};
    detail::put32(p, 2u);
    p.push_back(server_id);
    detail::put32(p, account_id);
    detail::put16(p, actor_id);
    detail::put32(p, 0u); // READ_BLOB len = 0
    return p;
}

inline Bytes encode_adventure_overview_ack(std::uint8_t char_level,
                                           byte server_id = 1,
                                           std::uint32_t account_id = 1,
                                           std::uint16_t actor_id = 1,
                                           std::string_view club_name = "DFO115",
                                           std::uint32_t mode = 0) {
    Bytes p{1};
    detail::put32(p, mode);
    p.push_back(server_id);
    detail::put32(p, account_id);
    detail::put16(p, actor_id);
    detail::put32(p, 20260101u); // created_date
    p.push_back(0); p.push_back(0); p.push_back(0); p.push_back(0); // flags[4]
    detail::put32(p, 16u); // blob len
    detail::put32(p, std::max<std::uint32_t>(1u, char_level)); // club_level
    detail::put32(p, 0u);
    detail::put32(p, 0u); // club_exp lo
    detail::put32(p, 0u); // club_exp hi
    const auto clamped_len = std::min<std::size_t>(club_name.size(), 16u);
    detail::put32(p, static_cast<std::uint32_t>(clamped_len));
    p.insert(p.end(), club_name.data(), club_name.data() + clamped_len);
    detail::put16(p, 0u); // detail_count
    detail::put32(p, 0u); // honor_rank_id
    detail::put16(p, 0u); // emblem_frame
    p.push_back(0);       // emblem_type
    detail::put32(p, 0u); // extra_u32
    return p;
}

// NOTI 1363 (Explorer Club Name, verified at 0x1453d01c0):
// READ_STR(club_name, <=16 bytes) + 3 * u8(0).
inline Bytes encode_adventure_club_name_noti1363(std::string_view club_name) {
    Bytes p;
    const auto clamped_len = std::min<std::size_t>(club_name.size(), 16u);
    detail::put32(p, static_cast<std::uint32_t>(clamped_len));
    p.insert(p.end(), club_name.data(), club_name.data() + clamped_len);
    p.push_back(0);
    p.push_back(0);
    p.push_back(0);
    return p;
}

// ACK 2285 (Exit Confirmation Dialog UI 0x24a, verified at 0x145341630):
// u8(1) + 0x80 zero bytes (129 bytes total). Fewer than 128 payload bytes crashes 0x146f9af50.
inline Bytes encode_exit_dialog_ack() {
    Bytes p(129, 0);
    p[0] = 1;
    return p;
}

// ACK 1301 (Return to Village, verified at 0x145376c60):
// u8(1) + u32 town + u32 area (9 bytes total).
inline Bytes encode_village_return_ack(std::uint32_t town, std::uint32_t area) {
    Bytes p{1};
    detail::put32(p, town);
    detail::put32(p, area);
    return p;
}

// ACK 1565 (Menu / Adventure sub-query, verified at 0x1445d56f0 -> 0x1445db210):
// u8(1) + 0x58 bytes (u32 category, u32 result=0, 20*u32 ids) = 89 bytes total.
inline Bytes encode_cmd1565_ack(std::span<const byte> req) {
    Bytes p(89, 0);
    p[0] = 1;
    if (req.size() >= 4) {
        p[1] = req[0];
        p[2] = req[1];
        p[3] = req[2];
        p[4] = req[3];
    }
    return p;
}

// ACK 1468 (Adventure Collection empty, verified at 0x143d51730): u8(1) + u8(0).
inline Bytes encode_adventure_collection_empty_ack() {
    return {1, 0};
}

// ACK 375 (Explorer Club Info, verified at 0x146e54e20): 71 bytes with count=0.
inline Bytes encode_explorer_club_info_ack(std::uint16_t target_actor, byte club_level) {
    Bytes p{1};
    detail::put16(p, target_actor);
    p.push_back(3);
    p.push_back(1);
    p.push_back(std::max<byte>(1, club_level));
    p.push_back(0);
    detail::put32(p, 0u);
    detail::put32(p, 0u);
    p.push_back(0); p.push_back(0); p.push_back(0);
    for (int i = 0; i < 4; ++i) detail::put32(p, 0u);
    for (int i = 0; i < 7; ++i) detail::put32(p, 0u);
    p.push_back(0); // count = 0
    detail::put32(p, 0u);
    detail::put32(p, 0u);
    return p;
}

// Generic u16 refusal: u8(0) + u16le(code).
inline Bytes encode_refusal_u16(std::uint16_t code) {
    Bytes p{0};
    detail::put16(p, code);
    return p;
}

// Mailbox (115US verified at 0x145373c00, 0x1453faed0, 0x1453fad30, 0x145373a50, 0x14535dea0).
inline Bytes encode_mailbox_open_ack(byte tab) {
    return {1, tab, 0, 0};
}

inline Bytes encode_mailbox_list_empty_noti97() {
    return {0, 0, 0, 0, 0, 0};
}

inline Bytes encode_new_mail_noti99(std::uint16_t count) {
    Bytes p;
    detail::put16(p, count);
    return p;
}

inline Bytes encode_mailbox_receive_empty_ack(byte tab) {
    Bytes p{1, tab};
    detail::put32(p, 0u);
    return p;
}

inline Bytes encode_mailbox_attachments_empty_ack() {
    Bytes p{1};
    detail::put32(p, 0u);
    return p;
}

// Auction Hall (115US verified at 0x1453ee700, 0x145356520, 0x1453575f0, 0x1453572c0, 0x145357140, 0x1453628a0).
inline Bytes encode_auction_hall_state_noti183(byte state) {
    return {state};
}

inline Bytes encode_auction_price_info_ack(std::uint32_t item_id) {
    Bytes p(65, 0);
    p[0] = 1;
    p[1] = static_cast<byte>(item_id);
    p[2] = static_cast<byte>(item_id >> 8u);
    p[3] = static_cast<byte>(item_id >> 16u);
    p[4] = static_cast<byte>(item_id >> 24u);
    return p;
}

inline Bytes encode_auction_search_empty_ack() {
    return {1, 0, 0, 0, 0, 0, 0};
}

inline Bytes encode_auction_seller_empty_ack() {
    return {1, 0, 0};
}

inline Bytes encode_auction_bid_empty_ack() {
    return {1, 0, 0};
}

inline Bytes encode_auction_history_empty_ack() {
    return {1};
}

// Titlebook (115US verified at 0x145355050, 0x14432e9c0).
inline Bytes encode_titlebook_progress_ack(std::uint32_t quest_id,
                                           std::uint16_t r0 = 0,
                                           std::uint16_t r1 = 0,
                                           std::uint16_t r2 = 0) {
    Bytes p{1};
    detail::put32(p, quest_id);
    detail::put16(p, r0);
    detail::put16(p, r1);
    detail::put16(p, r2);
    return p;
}

inline Bytes encode_titlebook_move_refusal(std::uint16_t code,
                                           std::uint32_t inv_space,
                                           std::uint32_t tab_idx) {
    Bytes p{0};
    detail::put16(p, code);
    detail::put32(p, inv_space);
    detail::put32(p, tab_idx);
    return p;
}

inline Bytes encode_titlebook_skin_ack(std::uint32_t title_item_id) {
    Bytes p{1};
    detail::put32(p, title_item_id);
    return p;
}

// Ranking (115US verified at 0x14536e460, 0x145349390, 0x143055f70).
inline Bytes encode_ranking_1498_empty_ack() {
    Bytes p(137, 0);
    p[0] = 1;
    return p;
}

inline Bytes encode_ranking_1499_empty_ack() {
    return {1, 0, 0, 0, 0, 0};
}

inline Bytes encode_ranking_1500_empty_ack() {
    Bytes p(161, 0);
    p[0] = 1;
    return p;
}

// PvP Channel Info (115US verified at 0x1453787a0): u8(1) + u32(0) + u8(0).
inline Bytes encode_pvp_channel_info_empty_ack() {
    return {1, 0, 0, 0, 0, 0};
}

// Social Op (115US verified at 0x145336b40): u8(1) + u8(op).
inline Bytes encode_social_op_ack(byte op) {
    return {1, op};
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
