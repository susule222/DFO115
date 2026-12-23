#pragma once
// Quest system wire encoders/decoders and local 115US quest catalog.
// Verified 2.38.8.22 handlers: NOTI 21 (0x1453b38f0), NOTI 342 (0x1453ba340),
// NOTI 561 (0x1453b3f20), ACK 31 (0x145352510), ACK 32 (0x14536e6f0), ACK 34 (0x14536b3e0).
#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_set>
#include <vector>

namespace dfo115::native_quest {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;

struct QuestSubmitRequest {
    std::uint16_t id{};
    std::uint16_t reward_selection{};
    std::uint16_t option{};
};

struct QuestRewardItem {
    std::uint32_t template_id{};
    std::uint32_t count{};
    std::uint16_t durability{};
};

struct QuestDef {
    std::uint16_t id{};
    std::uint8_t min_level{1};
    std::uint16_t prereq_id{};
    std::uint32_t exp_reward{};
    std::uint32_t gold_reward{};
    std::vector<QuestRewardItem> items;
    std::uint32_t trigger_town{}; // non-zero => auto-progress on entering town/area
    std::uint32_t trigger_area{};
};

namespace detail {
inline std::uint16_t u16(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint16_t>(static_cast<unsigned>(p[off]) |
                                     (static_cast<unsigned>(p[off + 1]) << 8));
}
inline void put16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v)); out.push_back(static_cast<byte>(v >> 8));
}
inline void put32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
inline void varint(Bytes& out, std::uint32_t value) {
    do {
        const auto part = static_cast<byte>(value & 0x7fu);
        value >>= 7;
        out.push_back(static_cast<byte>(part | (value ? 0x80u : 0u)));
    } while (value);
}
inline void pb_varint(Bytes& out, unsigned field, std::uint32_t value) {
    varint(out, field << 3);
    varint(out, value);
}
inline bool all_zero(std::span<const byte> p) {
    return std::all_of(p.begin(), p.end(), [](byte b) { return b == 0; });
}
} // namespace detail

// Local safe starter/Elvenguard/Seria/profession/guild quest catalog.
inline const std::vector<QuestDef>& catalog() {
    static const std::vector<QuestDef> defs = {
        {3145, 1, 0,    500,  5000, {{1000, 10, 0}}, 38, 1},   // Visit Seria's Room
        {3146, 1, 3145, 1200, 10000, {{1000, 20, 0}}, 38, 0},  // Return to Elvenguard
        {3147, 2, 3146, 2500, 15000, {}, 8, 0},                // Visit Guild Hideout
        {3148, 5, 0,    5000, 25000, {{1000, 30, 0}}, 38, 3},  // Visit Hendon Myre
        {3149, 10, 0,   12000, 50000, {}, 0, 0},               // Expert Job Intro
    };
    return defs;
}

inline const QuestDef* find_def(std::uint16_t qid) {
    for (const auto& d : catalog()) {
        if (d.id == qid) return &d;
    }
    return nullptr;
}

// Compute acceptable quest IDs for a character level given active/completed sets.
inline std::vector<std::uint32_t> acceptable_ids(
    std::uint8_t level,
    const std::unordered_set<std::uint16_t>& active,
    const std::unordered_set<std::uint16_t>& completed) {
    std::vector<std::uint32_t> out;
    for (const auto& d : catalog()) {
        if (level < d.min_level) continue;
        if (active.contains(d.id) || completed.contains(d.id)) continue;
        if (d.prereq_id && !completed.contains(d.prereq_id)) continue;
        out.push_back(d.id);
    }
    return out;
}

// CMD 31 (Accept) / CMD 32 (Abandon): u16 marker (== cmd_id), u16 quest_id, zero pad.
inline std::optional<std::uint16_t> decode_quest_request(std::uint16_t cmd_id, std::span<const byte> p) {
    if (cmd_id != 31 && cmd_id != 32) return std::nullopt;
    if (p.size() < 4 || detail::u16(p, 0) != cmd_id) return std::nullopt;
    if (p.size() > 4 && !detail::all_zero(p.subspan(4))) return std::nullopt;
    const auto qid = detail::u16(p, 2);
    if (qid == 0 || qid == 0xffff) return std::nullopt;
    return qid;
}

// CMD 34 (Submit): u16(34), u16 quest_id, u16 reward_sel, u16 option.
inline std::optional<QuestSubmitRequest> decode_quest_submit(std::span<const byte> p) {
    if (p.size() < 8 || detail::u16(p, 0) != 34) return std::nullopt;
    if (p.size() > 8 && !detail::all_zero(p.subspan(8))) return std::nullopt;
    const auto qid = detail::u16(p, 2);
    if (qid == 0 || qid == 0xffff) return std::nullopt;
    return QuestSubmitRequest{qid, detail::u16(p, 4), detail::u16(p, 6)};
}

// ACK 31 success: u8(1), u16 quest_id, u32 progress, u8 party_count(0)
inline Bytes encode_quest_accepted(std::uint16_t qid, std::uint32_t progress = 0) {
    Bytes p{1};
    detail::put16(p, qid);
    detail::put32(p, progress);
    p.push_back(0);
    return p;
}

// ACK 32 success: u8(1), u16 quest_id
inline Bytes encode_quest_abandoned(std::uint16_t qid) {
    Bytes p{1};
    detail::put16(p, qid);
    return p;
}

// ACK 34 success (no inline item rows; items sent via NOTI 13)
inline Bytes encode_quest_finished(std::uint16_t qid, std::uint32_t exp_gain) {
    Bytes p{1};
    detail::put16(p, qid);
    p.push_back(0);
    detail::put32(p, exp_gain);
    p.insert(p.end(), {0, 0, 0});
    return p;
}

inline Bytes encode_quest_refusal(std::uint16_t code = 19) {
    Bytes p{0};
    detail::put16(p, code);
    return p;
}

// NOTI 21 (AvailableQuests, 0x1453b38f0): u32 pb_len + PB{ field2=level, repeated field4=quest_ids }
inline Bytes encode_available_quests(std::uint8_t level, const std::vector<std::uint32_t>& ids) {
    Bytes pb;
    detail::pb_varint(pb, 2, level);
    for (const auto id : ids) {
        if (id > 0 && id < 40000) detail::pb_varint(pb, 4, id);
    }
    Bytes out;
    detail::put32(out, static_cast<std::uint32_t>(pb.size()));
    out.insert(out.end(), pb.begin(), pb.end());
    return out;
}

// NOTI 342 (CompletedQuests, 0x1453ba340): u32 count + count * u32 quest_id
inline Bytes encode_completed_quests(const std::vector<std::uint32_t>& ids) {
    Bytes out;
    const auto n = static_cast<std::uint32_t>(std::min<std::size_t>(ids.size(), 40000));
    detail::put32(out, n);
    for (std::uint32_t i = 0; i < n; ++i) {
        if (ids[i] > 0 && ids[i] < 40000) detail::put32(out, ids[i]);
        else detail::put32(out, 0);
    }
    return out;
}

// NOTI 561 (QuestTriggerUpdate, 0x1453b3f20): 3 empty u32 list counts (12 bytes)
// verified at 0x1453b3f4d, 0x1453b4147, 0x1453b41a9.
inline Bytes encode_quest_triggers_empty() {
    Bytes out;
    detail::put32(out, 0);
    detail::put32(out, 0);
    detail::put32(out, 0);
    return out;
}

} // namespace dfo115::native_quest
