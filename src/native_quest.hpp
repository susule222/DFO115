#pragma once
// Quest system wire encoders/decoders and PVF-backed 115US quest catalog.
// Verified 2.38.8.22 handlers:
//   NOTI 21  (0x1453b38f0): AvailableQuests (u32 pb_len + PB{2:level, repeated 4:quest_id})
//   NOTI 291 (0x1453cee60): QuestTriggers   (u16 count, count*(u16 qid, u32 remaining), u32(0), u32(0))
//   NOTI 342 (0x1453ba340): CompletedQuests (u32 count, count*u32 qid)
//   NOTI 561 (0x1453b3f20): QuestTriggerUpdate (3 empty u32 list counts)
//   ACK  31  (0x145352510): AcceptQuest     (u8 ok, u16 qid, u32 remaining, u8 party_count)
//   ACK  32  (0x14536e6f0): AbandonQuest    (u8 ok, u16 qid)
//   ACK  34  (0x14536b3e0): FinishQuest     (u8 ok, u16 qid, u8 0, u32 exp_gain, u8 0, u8 0, u8 0)
// NOTE: In DFO wire protocol, the u32 quest trigger value is REMAINING countdown to 0.
//       0 means READY TO SUBMIT. Non-zero means IN PROGRESS (client must NOT auto-submit).
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "native_progression.hpp"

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
    std::string grade;
    std::string type;
    std::int32_t sub_type{-1};
    std::uint16_t min_level{1};
    std::uint16_t max_level{10000};
    std::uint8_t repeatable{0}; // 0=once, 1=repeat, 2=daily
    std::uint64_t exp_reward{};
    std::uint32_t gold_reward{};
    std::vector<std::string> jobs;
    std::vector<std::vector<std::uint16_t>> prereq_groups;
    std::vector<std::int32_t> objectives;
    std::vector<QuestRewardItem> items;
};

namespace detail {
inline std::uint16_t u16(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint16_t>(static_cast<unsigned>(p[off]) |
                                     (static_cast<unsigned>(p[off + 1]) << 8));
}
inline void put16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v));
    out.push_back(static_cast<byte>(v >> 8));
}
inline void put32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8u * i)));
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
inline std::vector<std::string> split(std::string_view s, char delim) {
    std::vector<std::string> out;
    if (s.empty()) return out;
    std::size_t start = 0;
    while (start <= s.size()) {
        const auto pos = s.find(delim, start);
        if (pos == std::string_view::npos) {
            out.emplace_back(s.substr(start));
            break;
        }
        out.emplace_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}
inline std::uint32_t pack_slots(const std::array<std::uint32_t, 3>& s) noexcept {
    return (s[0] & 0x1ffu) | ((s[1] & 0x1ffu) << 9) | ((s[2] & 0x1ffu) << 18);
}
inline std::array<std::uint32_t, 3> unpack_slots(std::uint32_t packed) noexcept {
    return {packed & 0x1ffu, (packed >> 9) & 0x1ffu, (packed >> 18) & 0x1ffu};
}
inline std::string_view job_tag_for_id(std::uint8_t job_id) noexcept {
    switch (job_id) {
    case 0: return "[swordman]";
    case 1: return "[fighter]";
    case 2: return "[gunner]";
    case 3: return "[mage]";
    case 4: return "[priest]";
    case 5: return "[at gunner]";
    case 6: return "[thief]";
    case 7: return "[at fighter]";
    case 8: return "[at mage]";
    case 9: return "[demonic swordman]";
    case 10: return "[creator mage]";
    case 11: return "[at swordman]";
    case 12: return "[knight]";
    case 13: return "[demonic lancer]";
    case 14: return "[at priest]";
    case 15: return "[gunblader]";
    case 16: return "[archer]";
    default: return "[swordman]";
    }
}
inline bool is_client_gated_type(std::string_view t) noexcept {
    return t == "[look cinematic]" || t == "[question]" || t == "[play only]" ||
           t == "[use item]" || t == "[custom quest]" || t == "[custom multi condition]" ||
           t == "[ui click]" || t == "[send chatting]" || t == "[level up]" ||
           t == "[awakening]" || t == "[equipped item]" || t == "[equipped item index]" ||
           t == "[no conditions]";
}
inline bool is_supported_offer_type(std::string_view t) noexcept {
    return t == "[clear map]" || t == "[meet npc]" || t == "[reach the range]" ||
           t == "[seek n meet npc]" || t == "[seeking]" || t == "[clear a dungeon]" ||
           t == "[clear dungeon index]" || t == "[clear elvenmere dungeon]" ||
           t == "[condition under clear]" || t == "[hunt monster]" || t == "[hunt enemy]" ||
           t == "[clear quest]" || t == "[clear multi quest]" || t == "[quest clear]" ||
           is_client_gated_type(t);
}
} // namespace detail

// Compute initial REMAINING trigger count (0 means ready to submit).
// Non-zero guarantees DFO.exe will NOT auto-submit CMD 34 upon accept.
inline std::uint32_t initial_remaining(const QuestDef& d) noexcept {
    const auto& t = d.type;
    const auto& c = d.objectives;
    if (t == "[clear map]" || t == "[meet npc]" || t == "[reach the range]" ||
        t == "[seek n meet npc]" || t == "[seeking]" || t == "[clear a dungeon]" ||
        t == "[clear quest]" || t == "[clear multi quest]" || t == "[quest clear]") {
        return 1u;
    }
    if (t == "[clear dungeon index]") {
        return (c.size() >= 2 && c[1] > 0) ? static_cast<std::uint32_t>(c[1]) : 1u;
    }
    if (t == "[clear elvenmere dungeon]") {
        return (c.size() >= 1 && c[0] > 0) ? static_cast<std::uint32_t>(c[0]) : 1u;
    }
    if (t == "[condition under clear]") {
        if (d.sub_type == 6 && c.size() == 2 && c[1] > 5) return static_cast<std::uint32_t>(c[1]);
        if (d.sub_type == 6 && c.size() >= 3 && c[2] > 0) return static_cast<std::uint32_t>(c[2]);
        return 1u;
    }
    if (t == "[hunt monster]") {
        std::array<std::uint32_t, 3> slots{};
        std::size_t nslots = 0;
        if (c.size() >= 5 && (c.size() % 5 == 0) && (c[0] == -4 || c[0] == -2)) {
            for (std::size_t i = 0; i + 4 < c.size() && nslots < 3; i += 5) {
                slots[nslots++] = static_cast<std::uint32_t>(std::clamp(c[i + 4], 1, 511));
            }
        } else if (c.size() >= 4 && (c.size() % 4 == 0)) {
            for (std::size_t i = 0; i + 3 < c.size() && nslots < 3; i += 4) {
                slots[nslots++] = static_cast<std::uint32_t>(std::clamp(c[i + 3], 1, 511));
            }
        }
        return nslots > 0 ? detail::pack_slots(slots) : 1u;
    }
    if (t == "[hunt enemy]") {
        std::array<std::uint32_t, 3> slots{};
        std::size_t nslots = 0;
        if (c.size() >= 5 && (c.size() % 5 == 0)) {
            for (std::size_t i = 0; i + 4 < c.size() && nslots < 3; i += 5) {
                slots[nslots++] = static_cast<std::uint32_t>(std::clamp(c[i + 4], 1, 511));
            }
        }
        return nslots > 0 ? detail::pack_slots(slots) : 1u;
    }
    if (detail::is_client_gated_type(t)) {
        return 0u;
    }
    return 1u;
}

inline std::uint32_t apply_monster_kill(const QuestDef& d, std::uint32_t current_rem,
                                        std::uint32_t dungeon_id, std::uint32_t monster_tpl) noexcept {
    if (current_rem == 0) return 0;
    const auto& c = d.objectives;
    auto slots = detail::unpack_slots(current_rem);
    bool changed = false;
    if (d.type == "[hunt monster]") {
        if (c.size() >= 5 && (c.size() % 5 == 0) && (c[0] == -4 || c[0] == -2)) {
            for (std::size_t i = 0, s = 0; i + 4 < c.size() && s < 3; i += 5, ++s) {
                if (slots[s] == 0) continue;
                const auto tpl = c[i + 2];
                if (tpl == -1 || tpl == 0 || static_cast<std::uint32_t>(tpl) == monster_tpl) {
                    --slots[s];
                    changed = true;
                }
            }
        } else if (c.size() >= 4 && (c.size() % 4 == 0)) {
            for (std::size_t i = 0, s = 0; i + 3 < c.size() && s < 3; i += 4, ++s) {
                if (slots[s] == 0) continue;
                const auto dgn = c[i];
                const auto tpl = c[i + 2];
                const bool dgn_ok = (dgn == -1 || dgn == -2 || dgn == -4 || static_cast<std::uint32_t>(dgn) == dungeon_id);
                const bool tpl_ok = (tpl == -1 || tpl == 0 || static_cast<std::uint32_t>(tpl) == monster_tpl);
                if (dgn_ok && tpl_ok) {
                    --slots[s];
                    changed = true;
                }
            }
        }
    } else if (d.type == "[hunt enemy]") {
        if (c.size() >= 5 && (c.size() % 5 == 0)) {
            for (std::size_t i = 0, s = 0; i + 4 < c.size() && s < 3; i += 5, ++s) {
                if (slots[s] == 0) continue;
                const auto dgn = c[i];
                const auto tpl = c[i + 2];
                const bool dgn_ok = (dgn == -1 || dgn == -2 || dgn == -4 || static_cast<std::uint32_t>(dgn) == dungeon_id);
                const bool tpl_ok = (tpl == -1 || tpl == 0 || static_cast<std::uint32_t>(tpl) == monster_tpl);
                if (dgn_ok && tpl_ok) {
                    --slots[s];
                    changed = true;
                }
            }
        }
    }
    return changed ? detail::pack_slots(slots) : current_rem;
}

inline std::uint32_t apply_room_or_dungeon_clear(const QuestDef& d, std::uint32_t current_rem,
                                                 std::uint32_t dungeon_id,
                                                 const std::unordered_set<std::uint32_t>& cleared_maps,
                                                 bool dungeon_cleared) noexcept {
    if (current_rem == 0) return 0;
    const auto& c = d.objectives;
    if (d.type == "[clear map]") {
        if (!c.empty() && c[0] > 0 && cleared_maps.contains(static_cast<std::uint32_t>(c[0]))) {
            return 0u;
        }
        return current_rem;
    }
    if (!dungeon_cleared) return current_rem;
    if (d.type == "[clear a dungeon]") {
        for (std::size_t i = 0; i + 1 < c.size(); i += 2) {
            if (c[i] == -1 || static_cast<std::uint32_t>(c[i]) == dungeon_id) return 0u;
        }
        return current_rem;
    }
    if (d.type == "[clear dungeon index]" || d.type == "[clear elvenmere dungeon]" ||
        d.type == "[condition under clear]") {
        if (c.empty() || c[0] == -1 || static_cast<std::uint32_t>(c[0]) == dungeon_id) {
            return current_rem - 1u;
        }
    }
    return current_rem;
}

inline std::uint32_t apply_child_quests_completed(const QuestDef& d, std::uint32_t current_rem,
                                                  const std::unordered_set<std::uint16_t>& completed) noexcept {
    if (current_rem == 0) return 0;
    if (d.type != "[clear quest]" && d.type != "[clear multi quest]" && d.type != "[quest clear]") {
        return current_rem;
    }
    if (d.objectives.empty()) return current_rem;
    for (const auto ref : d.objectives) {
        if (ref <= 0 || ref >= 40000) return current_rem;
        if (!completed.contains(static_cast<std::uint16_t>(ref))) return current_rem;
    }
    return 0u;
}

inline bool is_check_settleable(const QuestDef& d) noexcept {
    return d.type == "[meet npc]" || d.type == "[reach the range]" ||
           d.type == "[seek n meet npc]" || d.type == "[seeking]";
}

class Catalog {
    std::unordered_map<std::uint16_t, QuestDef> quests_;
    std::vector<std::uint16_t> sorted_ids_;

    void rebuild_index() {
        sorted_ids_.clear();
        sorted_ids_.reserve(quests_.size());
        for (const auto& [id, _] : quests_) sorted_ids_.push_back(id);
        std::sort(sorted_ids_.begin(), sorted_ids_.end());
    }

public:
    bool load_from_file(const std::filesystem::path& path) {
        std::ifstream in(path);
        if (!in) return false;
        std::unordered_map<std::uint16_t, QuestDef> map;
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            const auto cols = detail::split(line, '\t');
            if (cols.size() < 11 || cols[0] != "Q") continue;
            try {
                const auto qid_u32 = static_cast<std::uint32_t>(std::stoul(cols[1]));
                if (qid_u32 == 0 || qid_u32 >= 40000) continue;
                QuestDef d{};
                d.id = static_cast<std::uint16_t>(qid_u32);
                d.grade = cols[2];
                d.type = cols[3];
                d.sub_type = std::stoi(cols[4]);
                d.min_level = static_cast<std::uint16_t>(std::clamp(std::stoi(cols[5]), 1, 10000));
                d.max_level = static_cast<std::uint16_t>(std::clamp(std::stoi(cols[6]), static_cast<int>(d.min_level), 10000));
                d.repeatable = static_cast<std::uint8_t>(std::clamp(std::stoi(cols[7]), 0, 2));
                const std::uint64_t parsed_exp = cols[8].empty() ? 0ULL : static_cast<std::uint64_t>(std::stoull(cols[8]));
                d.exp_reward = parsed_exp > 0ULL
                    ? parsed_exp
                    : native_progression::quest_fallback_exp_115(d.min_level, d.grade, d.repeatable);
                d.gold_reward = static_cast<std::uint32_t>(std::stoul(cols[9]));
                for (auto& j : detail::split(cols[10], ',')) {
                    if (!j.empty()) d.jobs.push_back(std::move(j));
                }
                if (cols.size() >= 12 && !cols[11].empty()) {
                    for (const auto& grp_s : detail::split(cols[11], ';')) {
                        std::vector<std::uint16_t> grp;
                        for (const auto& pid_s : detail::split(grp_s, ',')) {
                            if (pid_s.empty()) continue;
                            const auto pid = static_cast<std::uint32_t>(std::stoul(pid_s));
                            if (pid > 0 && pid < 40000) grp.push_back(static_cast<std::uint16_t>(pid));
                        }
                        if (!grp.empty()) d.prereq_groups.push_back(std::move(grp));
                    }
                }
                if (cols.size() >= 13 && !cols[12].empty()) {
                    for (const auto& os : detail::split(cols[12], ',')) {
                        if (!os.empty()) d.objectives.push_back(std::stoi(os));
                    }
                }
                if (cols.size() >= 14 && !cols[13].empty()) {
                    for (const auto& rs : detail::split(cols[13], ',')) {
                        const auto colon = rs.find(':');
                        if (colon == std::string::npos) continue;
                        const auto tpl = static_cast<std::uint32_t>(std::stoul(rs.substr(0, colon)));
                        const auto cnt = static_cast<std::uint32_t>(std::stoul(rs.substr(colon + 1)));
                        if (tpl > 0 && cnt > 0) d.items.push_back({tpl, cnt, 0});
                    }
                }
                map.emplace(d.id, std::move(d));
            } catch (...) {
                continue;
            }
        }
        if (map.empty()) return false;
        quests_ = std::move(map);
        rebuild_index();
        return true;
    }

    std::size_t size() const noexcept { return quests_.size(); }

    const QuestDef* find(std::uint16_t qid) const noexcept {
        const auto it = quests_.find(qid);
        return it == quests_.end() ? nullptr : &it->second;
    }

    bool job_eligible(const QuestDef& d, std::uint8_t job_id) const noexcept {
        if (d.jobs.empty()) return true;
        const auto want = detail::job_tag_for_id(job_id);
        for (const auto& j : d.jobs) {
            if (j == "[all]" || j == want) return true;
        }
        return false;
    }

    bool prereqs_satisfied(const QuestDef& d, const std::unordered_set<std::uint16_t>& completed) const noexcept {
        if (d.prereq_groups.empty()) return true;
        for (const auto& grp : d.prereq_groups) {
            bool all_ok = true;
            for (const auto pid : grp) {
                if (!completed.contains(pid)) {
                    all_ok = false;
                    break;
                }
            }
            if (all_ok) return true;
        }
        return false;
    }

    std::vector<std::uint32_t> acceptable_ids(
        std::uint8_t level,
        std::uint8_t job_id,
        const std::unordered_set<std::uint16_t>& active,
        const std::unordered_set<std::uint16_t>& completed) const {
        std::vector<std::uint32_t> out;
        for (const auto qid : sorted_ids_) {
            const auto& d = quests_.at(qid);
            if (!detail::is_supported_offer_type(d.type)) continue;
            if (level < d.min_level || level > d.max_level) continue;
            if (!job_eligible(d, job_id)) continue;
            if (active.contains(d.id)) continue;
            if (completed.contains(d.id) && d.repeatable != 1) continue;
            if (!prereqs_satisfied(d, completed)) continue;
            out.push_back(d.id);
        }
        return out;
    }
};

// CMD 31 (Accept) / CMD 32 (Abandon): u16 marker (== cmd_id), u16 quest_id, zero pad.
inline std::optional<std::uint16_t> decode_quest_request(std::uint16_t cmd_id, std::span<const byte> p) {
    if (cmd_id != 31 && cmd_id != 32) return std::nullopt;
    if (p.size() < 4 || detail::u16(p, 0) != cmd_id) return std::nullopt;
    if (p.size() > 4 && !detail::all_zero(p.subspan(4))) return std::nullopt;
    const auto qid = detail::u16(p, 2);
    if (qid == 0 || qid == 0xffff) return std::nullopt;
    return qid;
}

// CMD 33 (QuestCheck): u16(33), u16 quest_id, optional check fields.
inline std::optional<std::uint16_t> decode_quest_check(std::span<const byte> p) {
    if (p.size() < 4 || detail::u16(p, 0) != 33) return std::nullopt;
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

// CMD 498 (0x1f2, verified at 0x145290cd0): Save right-side quest tracker alarm list.
// Wire format: u8 count (0..4) + count * u32le quest_id (zero cipher padding may follow).
inline std::optional<std::vector<std::uint32_t>> decode_quest_alarms_498(std::span<const byte> p) {
    if (p.empty()) return std::nullopt;
    const std::size_t count = p[0];
    if (count > 4 || 1u + count * 4u > p.size()) return std::nullopt;
    std::vector<std::uint32_t> out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t off = 1u + i * 4u;
        const std::uint32_t qid = static_cast<std::uint32_t>(p[off]) |
                                  (static_cast<std::uint32_t>(p[off + 1]) << 8) |
                                  (static_cast<std::uint32_t>(p[off + 2]) << 16) |
                                  (static_cast<std::uint32_t>(p[off + 3]) << 24);
        if (qid == 0 || qid >= 65535u) continue;
        if (std::find(out.begin(), out.end(), qid) == out.end()) out.push_back(qid);
    }
    return out;
}

// ACK 31 success: u8(1), u16 quest_id, u32 remaining, u8 party_count(0)
inline Bytes encode_quest_accepted(std::uint16_t qid, std::uint32_t remaining = 1) {
    Bytes p{1};
    detail::put16(p, qid);
    detail::put32(p, remaining);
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
inline Bytes encode_quest_finished(std::uint16_t qid, std::uint64_t exp_gain) {
    const auto wire_exp = static_cast<std::uint32_t>(std::min<std::uint64_t>(exp_gain, 0xffffffffULL));
    Bytes p{1};
    detail::put16(p, qid);
    p.push_back(0);
    detail::put32(p, wire_exp);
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

// NOTI 291 (QuestTriggers, 0x1453cee60): u16 count, count*(u16 qid, u32 remaining), u32(0), u32(0)
inline Bytes encode_quest_triggers_291(const std::vector<std::pair<std::uint16_t, std::uint32_t>>& active) {
    Bytes out;
    const auto n = static_cast<std::uint16_t>(std::min<std::size_t>(active.size(), 4096));
    out.reserve(2 + n * 6 + 8);
    detail::put16(out, n);
    for (std::uint16_t i = 0; i < n; ++i) {
        detail::put16(out, active[i].first);
        detail::put32(out, active[i].second);
    }
    detail::put32(out, 0);
    detail::put32(out, 0);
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
inline Bytes encode_quest_triggers_empty() {
    Bytes out;
    detail::put32(out, 0);
    detail::put32(out, 0);
    detail::put32(out, 0);
    return out;
}

} // namespace dfo115::native_quest
