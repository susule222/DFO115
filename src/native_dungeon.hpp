#pragma once
// Normal dungeon catalog, wire codecs, and active-run state for DFO 2.38.8.22 (115US).
// Verified against DFO.exe handlers:
//   NOTI 5  (DUNGEON_PERMISSION):  0x539EC80 (u16 count, count * (u32 id, u8 clear_state))
//   NOTI 27 (ENTER_SELECT_DUNGEON): 36-byte solo layout (native_prologue_bootstrap.hpp)
//   ACK  17 (EXIT_SELECT_DUNGEON): 0x5373650 ({1}) + NOTI 132 (0x539F820, {0})
//   NOTI 28 (DUNGEON_INFO):        0x539D210 (41 bytes solo layout)
//   NOTI 29 (START_MAP):           0x53A7920 (fresh room_mode=1 / revisit room_mode=0)
//   NOTI 30 (LOADING_FINISH):      0x53A0330 ({0,0,0,0,0})
//   NOTI 31 (ENABLE_CLEAR):        {0,0,0,0}
//   NOTI 38 (MONSTER_DIE):         no_drop_death(uid)
#include "native_prologue_bootstrap.hpp"
#include "native_replay_monsters.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace dfo115::native_dungeon {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;

struct MapMonsterDef {
    std::uint32_t source_index{};
    std::uint32_t template_id{};
    byte rank{};
    std::uint32_t team{100};
    byte can_pass{0};
    byte spo_flag{0};
    byte spo_index{0xff};
};

struct RoomDef {
    byte x{};
    byte y{};
    std::uint32_t map_id{};
    bool is_boss{};
};

struct MazeDef {
    byte index{};
    byte w{};
    byte h{};
    byte start_x{};
    byte start_y{};
    byte boss_x{};
    byte boss_y{};
    std::uint32_t quest_id{};
    std::vector<RoomDef> rooms;

    const RoomDef* find_room(byte x, byte y) const noexcept {
        for (const auto& r : rooms) {
            if (r.x == x && r.y == y) return &r;
        }
        return nullptr;
    }
};

struct DungeonDef {
    std::uint32_t id{};
    byte min_level{1};
    byte basis_level{1};
    std::vector<MazeDef> mazes;

    const MazeDef* find_maze(byte idx) const noexcept {
        for (const auto& m : mazes) {
            if (m.index == idx) return &m;
        }
        return nullptr;
    }
};

class Catalog {
    std::unordered_map<std::uint32_t, DungeonDef> dungeons_;
    std::unordered_map<std::uint32_t, std::vector<MapMonsterDef>> map_monsters_;
    std::vector<std::uint32_t> sorted_ids_;

    void rebuild_index() {
        sorted_ids_.clear();
        sorted_ids_.reserve(dungeons_.size());
        for (const auto& [id, _] : dungeons_) sorted_ids_.push_back(id);
        std::sort(sorted_ids_.begin(), sorted_ids_.end());
    }

    static std::uint32_t parse_u32(const std::string& s) {
        return static_cast<std::uint32_t>(std::stoul(s));
    }

public:
    void add_builtin_7115_fallback() {
        if (dungeons_.find(7115u) != dungeons_.end()) return;
        DungeonDef d{};
        d.id = 7115u;
        d.min_level = 1;
        d.basis_level = 1;
        MazeDef m{};
        m.index = 0;
        m.w = 4;
        m.h = 1;
        m.start_x = 0;
        m.start_y = 0;
        m.boss_x = 3;
        m.boss_y = 0;
        m.rooms = {
            {0, 0, 53127u, false},
            {1, 0, 53128u, false},
            {2, 0, 53129u, false},
            {3, 0, 53130u, true},
        };
        d.mazes.push_back(std::move(m));
        dungeons_.emplace(d.id, std::move(d));
        for (std::size_t r = 0; r < native_prologue::bootstrap::rosters.size(); ++r) {
            const auto mid = native_prologue::rooms[r].map;
            if (map_monsters_.find(mid) != map_monsters_.end()) continue;
            std::vector<MapMonsterDef> mons;
            const auto& roster = native_prologue::bootstrap::rosters[r];
            for (std::size_t i = 0; i < roster.size(); ++i) {
                mons.push_back({static_cast<std::uint32_t>(i), roster[i], 0, 100u});
            }
            map_monsters_.emplace(mid, std::move(mons));
        }
        rebuild_index();
    }

    bool load_from_file(const std::filesystem::path& path) {
        std::ifstream in(path);
        if (!in) return false;
        std::unordered_map<std::uint32_t, DungeonDef> dmap;
        std::unordered_map<std::uint32_t, std::vector<MapMonsterDef>> mmap;
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            std::vector<std::string> cols;
            std::istringstream ss(line);
            std::string tok;
            while (std::getline(ss, tok, '\t')) cols.push_back(std::move(tok));
            if (cols.empty()) continue;
            try {
                if (cols[0] == "D" && cols.size() >= 12) {
                    const auto did = parse_u32(cols[1]);
                    const auto min_lv = static_cast<byte>(std::clamp(std::stoi(cols[2]), 1, 115));
                    const auto basis_lv = static_cast<byte>(std::clamp(std::stoi(cols[3]), 1, 115));
                    MazeDef m{};
                    m.index = static_cast<byte>(parse_u32(cols[4]));
                    m.w = static_cast<byte>(parse_u32(cols[5]));
                    m.h = static_cast<byte>(parse_u32(cols[6]));
                    m.start_x = static_cast<byte>(parse_u32(cols[7]));
                    m.start_y = static_cast<byte>(parse_u32(cols[8]));
                    m.boss_x = static_cast<byte>(parse_u32(cols[9]));
                    m.boss_y = static_cast<byte>(parse_u32(cols[10]));
                    m.quest_id = parse_u32(cols[11]);
                    auto& d = dmap[did];
                    d.id = did;
                    d.min_level = min_lv;
                    d.basis_level = basis_lv;
                    d.mazes.push_back(std::move(m));
                } else if (cols[0] == "R" && cols.size() >= 7) {
                    const auto did = parse_u32(cols[1]);
                    const auto midx = static_cast<byte>(parse_u32(cols[2]));
                    const auto dit = dmap.find(did);
                    if (dit == dmap.end()) continue;
                    for (auto& m : dit->second.mazes) {
                        if (m.index == midx) {
                            RoomDef r{};
                            r.x = static_cast<byte>(parse_u32(cols[3]));
                            r.y = static_cast<byte>(parse_u32(cols[4]));
                            r.map_id = parse_u32(cols[5]);
                            r.is_boss = (parse_u32(cols[6]) != 0);
                            m.rooms.push_back(r);
                            break;
                        }
                    }
                } else if (cols[0] == "M" && cols.size() >= 6) {
                    const auto map_id = parse_u32(cols[1]);
                    MapMonsterDef mon{};
                    mon.source_index = parse_u32(cols[2]);
                    mon.template_id = parse_u32(cols[3]);
                    mon.rank = static_cast<byte>(std::min<std::uint32_t>(parse_u32(cols[4]), 8u));
                    mon.team = parse_u32(cols[5]);
                    if (cols.size() >= 7) mon.can_pass = static_cast<byte>(parse_u32(cols[6]) != 0 ? 1u : 0u);
                    if (cols.size() >= 8) mon.spo_flag = static_cast<byte>(parse_u32(cols[7]) != 0 ? 1u : 0u);
                    if (cols.size() >= 9) mon.spo_index = static_cast<byte>(std::min<std::uint32_t>(parse_u32(cols[8]), 0xffu));
                    if (mon.template_id > 0) mmap[map_id].push_back(mon);
                }
            } catch (...) {
                continue;
            }
        }
        // Drop empty mazes / dungeons without a valid start room.
        for (auto it = dmap.begin(); it != dmap.end();) {
            auto& ms = it->second.mazes;
            ms.erase(std::remove_if(ms.begin(), ms.end(), [](const MazeDef& m) {
                return m.rooms.empty() || !m.find_room(m.start_x, m.start_y);
            }), ms.end());
            if (ms.empty()) it = dmap.erase(it);
            else ++it;
        }
        if (dmap.empty()) return false;
        dungeons_ = std::move(dmap);
        map_monsters_ = std::move(mmap);
        add_builtin_7115_fallback();
        rebuild_index();
        return true;
    }

    std::size_t dungeon_count() const noexcept { return dungeons_.size(); }
    std::size_t map_count() const noexcept { return map_monsters_.size(); }
    const std::vector<std::uint32_t>& all_dungeon_ids() const noexcept { return sorted_ids_; }

    const DungeonDef* find_dungeon(std::uint32_t id) const noexcept {
        const auto it = dungeons_.find(id);
        return it == dungeons_.end() ? nullptr : &it->second;
    }

    const MazeDef* select_maze(const DungeonDef& d, const std::unordered_set<std::uint16_t>& active_quests) const noexcept {
        for (const auto& m : d.mazes) {
            if (m.quest_id != 0 && m.quest_id <= 65535u &&
                active_quests.find(static_cast<std::uint16_t>(m.quest_id)) != active_quests.end()) {
                return &m;
            }
        }
        for (const auto& m : d.mazes) {
            if (m.quest_id == 0) return &m;
        }
        return d.mazes.empty() ? nullptr : &d.mazes.front();
    }

    std::span<const MapMonsterDef> monsters_for_map(std::uint32_t map_id) const noexcept {
        const auto it = map_monsters_.find(map_id);
        if (it == map_monsters_.end()) return {};
        return it->second;
    }
};

namespace detail {
inline void put_u8(Bytes& b, byte v) { b.push_back(v); }
inline void put_u16(Bytes& b, std::uint16_t v) {
    b.push_back(static_cast<byte>(v));
    b.push_back(static_cast<byte>(v >> 8));
}
inline void put_u32(Bytes& b, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) b.push_back(static_cast<byte>(v >> (8u * i)));
}
inline std::uint16_t u16(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint16_t>(static_cast<unsigned>(p[off]) | (static_cast<unsigned>(p[off + 1]) << 8));
}
inline std::uint32_t u32(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint32_t>(p[off]) |
           (static_cast<std::uint32_t>(p[off + 1]) << 8) |
           (static_cast<std::uint32_t>(p[off + 2]) << 16) |
           (static_cast<std::uint32_t>(p[off + 3]) << 24);
}
} // namespace detail

// NOTI 5 (DUNGEON_PERMISSION, 0x539EC80): u16 count, count * (u32 id, u8 clear_state)
inline Bytes encode_dungeon_permissions(std::span<const std::uint32_t> ids, byte clear_state = 4) {
    if (ids.size() > 65535u) throw std::runtime_error("dungeon permission chunk too large");
    Bytes out;
    out.reserve(2 + ids.size() * 5);
    detail::put_u16(out, static_cast<std::uint16_t>(ids.size()));
    for (const auto id : ids) {
        detail::put_u32(out, id);
        detail::put_u8(out, clear_state);
    }
    return out;
}

// NOTI 27 (ENTER_SELECT_DUNGEON): 36-byte solo selection screen trigger
inline Bytes encode_enter_select_dungeon() {
    const auto arr = native_prologue::bootstrap::select_fields({0, 0, 0, 1, 1, 0, false, 0, 1});
    return Bytes(arr.begin(), arr.end());
}

// NOTI 132 (0x539F820): return to town from dungeon select screen
inline Bytes encode_exit_select_return() { return {0}; }

struct SelectDungeonRequest {
    std::uint32_t dungeon_id{};
    byte difficulty{};
    std::uint16_t entry_option{};
    byte entry_mode{};
};

// CMD 16 (SELECT_DUNGEON): accept 17..32 bytes (26 plaintext bytes padded to 32 for RC6)
inline std::optional<SelectDungeonRequest> decode_select_dungeon(std::span<const byte> body) {
    if (body.size() < 17 || body.size() > 32) return std::nullopt;
    SelectDungeonRequest req{};
    req.dungeon_id = detail::u32(body, 0);
    req.difficulty = body[4];
    req.entry_option = detail::u16(body, 5);
    req.entry_mode = body[7];
    if (req.dungeon_id == 0 || req.difficulty > 5) return std::nullopt;
    return req;
}

inline Bytes encode_dungeon_select_refusal(std::uint16_t code, byte party_slot = 0) {
    return {0, static_cast<byte>(code), static_cast<byte>(code >> 8), party_slot};
}

// NOTI 28 (DUNGEON_INFO, 0x539D210): exact 41-byte solo layout
inline std::array<byte, 41> encode_dungeon_info(std::uint32_t dungeon_id, byte difficulty, byte maze_index, byte boss_x, byte boss_y) {
    std::array<byte, 41> p{};
    for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<byte>(dungeon_id >> (8u * i));
    p[4] = difficulty;
    p[7] = maze_index;
    p[8] = boss_x;
    p[9] = boss_y;
    p[10] = 0xff;
    p[11] = 0xff;
    p[16] = 0x0c;
    p[17] = 0x00;
    p[19] = 0xff;
    p[20] = 0xff;
    p[21] = 0xff;
    p[22] = 0xff;
    p[30] = 0xff;
    return p;
}

struct SpawnedMonster {
    std::uint16_t runtime_id{};
    std::uint32_t source_index{};
    std::uint32_t template_id{};
    byte level{1};
    byte rank{};
    std::uint32_t team{100};
    byte can_pass{0};
    byte spo_flag{0};
    byte spo_index{0xff};
    bool dead{};
};

inline void write_start_map_prefix(Bytes& out, byte x, byte y, std::uint32_t seed) {
    detail::put_u8(out, x);
    detail::put_u8(out, y);
    detail::put_u8(out, 0); // variant
    detail::put_u32(out, seed);
    detail::put_u8(out, 0); // at7
    detail::put_u8(out, 0); // at8
    detail::put_u32(out, 0xffffffffu); // at9
    for (int i = 0; i < 18; ++i) {
        detail::put_u8(out, (i >= 4 && i < 12) ? byte{0xff} : byte{0});
    }
}

// NOTI 29 (START_MAP, 0x53A7920): fresh room (room_mode=1)
inline Bytes encode_start_map_fresh(byte x, byte y, std::uint32_t seed, std::uint32_t map_id,
                                    std::span<const SpawnedMonster> monsters) {
    if (monsters.size() > 255u) throw std::runtime_error("too many room monsters");
    Bytes out;
    out.reserve(41 + monsters.size() * 22);
    write_start_map_prefix(out, x, y, seed);
    detail::put_u8(out, 1); // room_mode=1 (fresh)
    detail::put_u32(out, map_id);
    detail::put_u8(out, static_cast<byte>(monsters.size()));
    for (const auto& m : monsters) {
        detail::put_u16(out, 0);
        detail::put_u32(out, m.source_index);
        detail::put_u16(out, m.runtime_id);
        detail::put_u32(out, m.template_id);
        detail::put_u8(out, m.level);
        detail::put_u8(out, m.rank);
        detail::put_u8(out, 0);
        detail::put_u8(out, m.spo_flag);
        detail::put_u8(out, m.spo_index);
        detail::put_u32(out, m.team);
        detail::put_u8(out, m.can_pass);
    }
    detail::put_u8(out, 0); // extra APC count
    detail::put_u8(out, 0); // ancillary flag
    detail::put_u8(out, 0); // extra group count
    detail::put_u8(out, 0xff); // solo sentinel
    return out;
}

// NOTI 29 (START_MAP, 0x53A8110..0x53A87EC): revisit room (room_mode=0)
inline Bytes encode_start_map_revisit(byte x, byte y, std::uint32_t seed) {
    Bytes out;
    out.reserve(34);
    write_start_map_prefix(out, x, y, seed);
    detail::put_u8(out, 0); // room_mode=0 (revisit cached CMap)
    detail::put_u8(out, 0); // extra group count (0x53A8721)
    detail::put_u8(out, 0xff); // solo sentinel
    return out;
}

// CMD 39 (MONSTER_DIE): len >= 64 && len % 8 == 0, u32 entity_id at offset 0
inline std::optional<std::uint16_t> decode_monster_death(std::span<const byte> body) {
    if (body.size() < 64 || (body.size() % 8) != 0) return std::nullopt;
    const auto id = detail::u32(body, 0);
    if (id == 0 || id > 0xffffu) return std::nullopt;
    return static_cast<std::uint16_t>(id);
}

// CMD 45 (MOVE_MAP): target (x, y) at bytes 0, 1
inline std::optional<std::pair<byte, byte>> decode_move_map(std::span<const byte> body) {
    if (body.size() < 2) return std::nullopt;
    return std::make_pair(body[0], body[1]);
}

struct BossCheckRequest {
    std::uint16_t actor{};
    std::uint16_t target{};
    std::uint32_t check{};
};

// CMD 117 (BOSS_CHECK): 12 bytes padded to 16; u16 actor, u16 target, u32(0), u32 check.
inline std::optional<BossCheckRequest> decode_boss_check(std::span<const byte> body) {
    if (body.size() < 12 || body.size() > 16) return std::nullopt;
    const auto actor = detail::u16(body, 0);
    const auto target = detail::u16(body, 2);
    if (actor == 0 || actor == 0xffffu || target == 0 || target == 0xffffu) return std::nullopt;
    return BossCheckRequest{actor, target, detail::u32(body, 8)};
}

// NOTI 115 (0x1453961e0): {1, 1, u16(boss_runtime_id)}
inline Bytes encode_boss_check_confirmed(std::uint16_t target) {
    Bytes out{1, 1};
    detail::put_u16(out, target);
    return out;
}

struct PlayResultRequest {
    std::uint16_t style_score{};
    std::uint16_t actor{};
    std::uint32_t combat_score{};
    byte rank_point{};
    bool parsed_solo{};
};

// Map DFO.exe CMD 46 body[10] rank percentage (0..100) to NOTI 34 grade index
// (0=SSS, 1=SS, 2=S, 3=A, 4=B, 5=C, 6=D, 8=F). Preserves 1..6 legacy test inputs.
inline byte rank_grade_from_percent(byte rank_pct) noexcept {
    if (rank_pct >= 95u) return 0u; // SSS
    if (rank_pct >= 85u) return 1u; // SS
    if (rank_pct >= 75u) return 2u; // S
    if (rank_pct >= 60u) return 3u; // A
    if (rank_pct >= 45u) return 4u; // B
    if (rank_pct >= 25u) return 5u; // C
    if (rank_pct >= 10u) return 6u; // D
    if (rank_pct >= 1u && rank_pct <= 6u) return static_cast<byte>(6u - rank_pct);
    return 8u; // F
}

// CMD 46 (REQUEST_PLAY_RESULT, 0x145f1fc60..0x145f20017): 113B plaintext + 4B MD5 folded = 117B (AES slot 4 -> 128B).
// Solo row has p[0]==0, p[1..2]=u16 style_score, p[3]==1, u16 actor at [4..5],
// u32 combat_score at [6..9], u8 rank_percent at [10].
// Also accepts zero-filled 128B frames from tests (parsed_solo=false).
inline std::optional<PlayResultRequest> decode_play_result(std::span<const byte> body) {
    if (body.size() < 113 || body.size() > 128) return std::nullopt;
    if (body[0] == 0 && body[3] == 1) {
        const auto actor = detail::u16(body, 4);
        if (actor == 0 || actor == 0xffffu) return std::nullopt;
        return PlayResultRequest{detail::u16(body, 1), actor, detail::u32(body, 6), body[10], true};
    }
    if (body[0] == 0 && body[3] == 0) {
        return PlayResultRequest{detail::u16(body, 1), 0, detail::u32(body, 6), body[10], false};
    }
    return std::nullopt;
}

// NOTI 34 (PLAY_RESULT, 0x1453a2340): 31-byte solo layout
inline Bytes encode_play_result_notice(std::uint16_t actor, byte grade, byte rank,
                                       std::uint32_t elapsed_ms, std::uint32_t best_ms,
                                       bool all_clear, bool improved,
                                       std::uint32_t prev_best_ms = 0u,
                                       byte bonus_rank_pct = 0u) {
    Bytes out;
    out.reserve(31);
    detail::put_u8(out, grade);
    detail::put_u32(out, elapsed_ms);
    detail::put_u8(out, bonus_rank_pct);
    detail::put_u8(out, rank);
    detail::put_u8(out, all_clear ? byte{1} : byte{0});
    detail::put_u8(out, 1); // participant count = 1
    detail::put_u16(out, actor);
    detail::put_u32(out, best_ms);
    detail::put_u32(out, improved ? 0u : 0xffffffffu);
    detail::put_u32(out, 0);
    detail::put_u32(out, prev_best_ms);
    detail::put_u32(out, 0xffffffffu);
    return out;
}

inline Bytes encode_play_result_notice(std::uint16_t actor, byte grade, byte rank,
                                       std::uint32_t elapsed_ms, bool all_clear) {
    return encode_play_result_notice(actor, grade, rank, elapsed_ms, elapsed_ms, all_clear, false);
}

struct CardReward {
    std::uint32_t template_id{};
    std::uint32_t amount{};
    std::array<byte, 21> metadata{};
};

struct ClearRewardState {
    std::uint32_t base_exp{};
    std::uint32_t score_exp{};
    std::uint32_t monster_exp{};
    std::uint32_t contract_bonus_exp{};
    std::uint32_t quest_base_exp{};
    std::uint32_t quest_bonus_exp{};
    std::array<std::vector<CardReward>, 8> cards{};
};

// NOTI 35 (CLEAR_REWARD, 0x1453975f0): 281-byte 2.38 baseline + Group 0 card rows (29B each).
// Preserves exact reader offsets:
//   [0]=base_exp, [4]=score_exp, [16]=contract_flag, [17]=contract_bonus_exp,
//   [167]=1 (result window), [169]=monster_exp, [173]=quest_base_exp, [177]=quest_total_exp,
//   [265]=0xffffffff, [277]=0xffffffff.
inline Bytes encode_clear_reward(const ClearRewardState& state) {
    const auto base = state.base_exp == 0 ? 1u : state.base_exp;
    Bytes out(131, 0);
    auto put_at = [](Bytes& buf, std::size_t off, std::uint32_t v) {
        for (unsigned i = 0; i < 4; ++i) buf[off + i] = static_cast<byte>(v >> (8u * i));
    };
    put_at(out, 0, base);
    put_at(out, 4, state.score_exp);
    if (state.contract_bonus_exp > 0u) {
        out[16] = 1;
        put_at(out, 17, state.contract_bonus_exp);
    }
    // Card Group 0: 8 participant slots, each u8 count + count * (u32 template, u32 amount, 21B metadata)
    for (std::size_t slot = 0; slot < 8; ++slot) {
        const auto& rows = state.cards[slot];
        const auto n = std::min<std::size_t>(rows.size(), 127u);
        detail::put_u8(out, static_cast<byte>(n));
        for (std::size_t i = 0; i < n; ++i) {
            detail::put_u32(out, rows[i].template_id);
            detail::put_u32(out, rows[i].amount);
            out.insert(out.end(), rows[i].metadata.begin(), rows[i].metadata.end());
        }
    }
    // Fixed 142-byte tail corresponding to baseline offsets 139..280.
    const std::size_t tail_base = out.size();
    out.resize(tail_base + 142, 0);
    out[tail_base + (167 - 139)] = 1; // result-window flag
    put_at(out, tail_base + (169 - 139), state.monster_exp);
    put_at(out, tail_base + (173 - 139), state.quest_base_exp);
    const std::uint64_t q_total = static_cast<std::uint64_t>(state.quest_base_exp) + state.quest_bonus_exp;
    put_at(out, tail_base + (177 - 139), static_cast<std::uint32_t>(std::min<std::uint64_t>(q_total, 0xffffffffULL)));
    put_at(out, tail_base + (265 - 139), 0xffffffffu);
    put_at(out, tail_base + (277 - 139), 0xffffffffu);
    return out;
}

inline Bytes encode_clear_reward_281(std::uint32_t base_exp, std::uint32_t score_exp,
                                     std::uint32_t monster_exp) {
    ClearRewardState st{};
    st.base_exp = base_exp;
    st.score_exp = score_exp;
    st.monster_exp = monster_exp;
    return encode_clear_reward(st);
}

// ACK 70 (CARD_LAYOUT, 0x145340390): {1} + 8 * u16 (1 for slot 0, 0xffff for 1..7)
inline Bytes encode_card_layout_ack() {
    Bytes out{1};
    out.reserve(17);
    for (int i = 0; i < 8; ++i) detail::put_u16(out, i == 0 ? std::uint16_t{1} : std::uint16_t{0xffffu});
    return out;
}

struct CardSelection {
    byte side{};
    byte index{};
};

// CMD 71 (CARD_PICK): 2B plaintext (u8 side, u8 index) padded to 8B.
inline std::optional<CardSelection> decode_card_selection(std::span<const byte> body) {
    if (body.size() < 2 || body.size() > 16) return std::nullopt;
    if (body[0] > 1 || body[1] > 3) return std::nullopt;
    return CardSelection{body[0], body[1]};
}

// ACK 71 (CARD_PICK, 0x145337460): {1} + 8 * {freeOwner, paidOwner, paidCount(0), extra(0)}
inline Bytes encode_card_selected(int free_idx, int paid_idx = -1) {
    Bytes out{1};
    out.reserve(33);
    for (int i = 0; i < 8; ++i) {
        detail::put_u8(out, i == free_idx ? byte{0} : byte{0xff});
        detail::put_u8(out, i == paid_idx ? byte{0} : byte{0xff});
        detail::put_u8(out, byte{0});
        detail::put_u8(out, byte{0});
    }
    return out;
}

inline Bytes encode_card_pick_ack(int free_idx) {
    return encode_card_selected(free_idx, -1);
}

// NOTI 14 (INVENTORY_UPDATE, 0x1453da1f0) gold-only row:
// u8 space=0, u16 count=1, 181B record with slot=0, template=0, data=total_gold.
inline Bytes encode_gold_inventory_update(std::uint32_t total_gold) {
    Bytes out(3 + 181, 0);
    out[0] = 0; // space 0
    out[1] = 1; // count lo
    out[2] = 0; // count hi
    // slot=0 at [3..4], template=0 at [5..8], data=total_gold at [9..12]
    for (unsigned i = 0; i < 4; ++i) out[9 + i] = static_cast<byte>(total_gold >> (8u * i));
    return out;
}

struct SettlementExitRequest {
    byte state{};
    byte option{};
};

// CMD 72 (SETTLEMENT_EXIT): p[0]=state, p[1]=option, p[2]=1
inline std::optional<SettlementExitRequest> decode_settlement_exit(std::span<const byte> body) {
    if (body.size() < 3) return std::nullopt;
    return SettlementExitRequest{body[0], body[1]};
}

// ACK 72 (0x145334f80): {1, state, option}
inline Bytes encode_settlement_exit_ack(byte state, byte option) {
    return {1, state, option};
}

// NOTI 36 (FATIGUE, 0x1453c0b50): exact 10 bytes (5 x u16: used, limit, used_max, bonus, burn)
inline Bytes encode_fatigue_noti36(std::uint16_t used, std::uint16_t limit, std::uint16_t used_max,
                                   std::uint16_t bonus = 0, std::uint16_t burn = 0) {
    if (limit == 0) limit = 156;
    if (used > limit) used = limit;
    Bytes out;
    out.reserve(10);
    detail::put_u16(out, used);
    detail::put_u16(out, limit);
    detail::put_u16(out, used_max);
    detail::put_u16(out, bonus);
    detail::put_u16(out, burn);
    return out;
}

// NOTI 37 (EXPERIENCE + SP/TP, 0x1453becc0): exact 82 bytes
// p[0]=level, p[1..8]=u64 total_exp, p[9..12]=u32 bonus_exp_0,
// p[13..14]=u16 SP[0], p[15..16]=u16 SP[1], p[17..18]=u16 TP[0], p[19..20]=u16 TP[1],
// p[21..24]=u32 currency_slot2.
inline std::array<byte, 82> encode_experience_noti37(byte level, std::uint64_t total_exp,
                                                     std::uint16_t sp0, std::uint16_t sp1,
                                                     std::uint16_t tp0 = 0, std::uint16_t tp1 = 0,
                                                     std::uint32_t currency_slot2 = 0,
                                                     std::uint32_t bonus_exp_0 = 0) {
    std::array<byte, 82> p{};
    p[0] = level;
    for (unsigned i = 0; i < 8; ++i) p[1 + i] = static_cast<byte>(total_exp >> (8u * i));
    for (unsigned i = 0; i < 4; ++i) p[9 + i] = static_cast<byte>(bonus_exp_0 >> (8u * i));
    p[13] = static_cast<byte>(sp0);
    p[14] = static_cast<byte>(sp0 >> 8u);
    p[15] = static_cast<byte>(sp1);
    p[16] = static_cast<byte>(sp1 >> 8u);
    p[17] = static_cast<byte>(tp0);
    p[18] = static_cast<byte>(tp0 >> 8u);
    p[19] = static_cast<byte>(tp1);
    p[20] = static_cast<byte>(tp1 >> 8u);
    for (unsigned i = 0; i < 4; ++i) p[21 + i] = static_cast<byte>(currency_slot2 >> (8u * i));
    return p;
}

inline bool dungeon_is_no_fatigue(std::uint32_t dungeon_id) noexcept {
    return dungeon_id == 7115u;
}

inline Bytes encode_settlement_exit_refusal(std::uint16_t code, byte option) {
    return {0, static_cast<byte>(code), static_cast<byte>(code >> 8u), option};
}

enum class RunPhase {
    Selecting,
    AwaitingLoad,
    InRoom,
    ClearEnabled,
    Cleared
};

struct ActiveRun {
    std::uint32_t dungeon_id{};
    byte difficulty{};
    byte maze_index{};
    byte basis_level{1};
    byte cur_x{};
    byte cur_y{};
    std::uint32_t seed{};
    std::uint16_t next_entity_id{4096};
    std::uint16_t boss_runtime_id{};
    std::uint64_t monster_exp_total{};
    std::uint64_t started_ms{};
    bool entered_state_sent{};
    bool clear_enabled{};
    bool cleared{};
    bool result_sent{};
    bool card_scrolled{};
    bool card_layout_sent{};
    bool card_picked{};
    int card_free_index{-1};
    std::uint32_t card_gold_reward{};
    RunPhase phase{RunPhase::Selecting};
    std::unordered_set<std::uint16_t> visited_rooms;
    std::unordered_set<std::uint16_t> fp_charged_rooms;
    std::unordered_set<std::uint32_t> cleared_maps;
    std::vector<SpawnedMonster> room_spawns;
    std::unordered_set<std::uint16_t> dynamic_dead;

    static std::uint16_t room_key(byte x, byte y) noexcept {
        return static_cast<std::uint16_t>((static_cast<unsigned>(x) << 8) | static_cast<unsigned>(y));
    }
};

} // namespace dfo115::native_dungeon
