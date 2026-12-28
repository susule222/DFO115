#pragma once
// Binary-verified 115US (DFO.exe v2.38.8.22) Explorer Club / Adventure Club module.
// Every struct size, field offset, and packet codec is verified against DFO.exe:
//   NOTI 1331 (0x143d59820), ACK 1395 (0x143d51a60), NOTI 1337 (0x143d59970),
//   NOTI 1343 (0x143d59bd0), ACK 1406 (0x143d511d0), ACK 1468 (0x143d51730),
//   ACK 1469 (0x143d52020), ACK 1470 (0x143d519c0), ACK 1491 (0x143d51630),
//   ACK 2139 (0x143d51480), NOTI 2425 (0x143d59480), NOTI 1363 (0x1453d01c0),
//   ACK 1430 (0x14538aa80), ACK 1431 (0x145353e80), ACK 1436 (0x14537bc70),
//   ACK 1983 (0x142677c90), ACK 1984 (0x142678750), NOTI 2168/2169 (0x142678820),
//   NOTI 2170 (0x142679680), Squad ACK 1719/1811 & NOTI 1879/1880/1881.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dfo115::native_adventure {
using byte = unsigned char;
using Bytes = std::vector<byte>;

// Exact 115US binary struct sizes.
inline constexpr std::size_t kAdventurerInfoBlobSize = 0x2994u; // 0x1418 outer + 0x157c collection
inline constexpr std::size_t kCollectionBlobSize     = 0x157cu; // 100 * 0x34 + 100 * 3
inline constexpr std::size_t kCollectionEntrySize    = 0x34u;   // 52 bytes
inline constexpr std::size_t kCollectionMaxSlots     = 100u;
inline constexpr std::size_t kShopSlotCount          = 5u;
inline constexpr std::size_t kShopBuyMaxEntries      = 512u;
inline constexpr std::size_t kContentCounterSlots    = 100u;
inline constexpr std::size_t kLevelExpBlobSize       = 0x18u;   // 24 bytes for NOTI 1337
inline constexpr std::size_t kDetailBlobSize         = 0x81u;   // 129 bytes
inline constexpr std::size_t kSquadSaveBlobSize      = 0x213u;  // 531 bytes
inline constexpr std::uint64_t kGrowthCapsuleUnitExp = 1000000ull;

namespace detail {
inline void put16(Bytes& p, std::uint16_t v) {
    p.push_back(static_cast<byte>(v & 0xffu));
    p.push_back(static_cast<byte>((v >> 8) & 0xffu));
}
inline void put32(Bytes& p, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) p.push_back(static_cast<byte>((v >> (i * 8)) & 0xffu));
}
inline void put64(Bytes& p, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) p.push_back(static_cast<byte>((v >> (i * 8)) & 0xffu));
}
inline void put16_at(Bytes& b, std::size_t off, std::uint16_t v) {
    b[off]     = static_cast<byte>(v & 0xffu);
    b[off + 1] = static_cast<byte>((v >> 8) & 0xffu);
}
inline void put32_at(Bytes& b, std::size_t off, std::uint32_t v) {
    for (std::size_t i = 0; i < 4; ++i) b[off + i] = static_cast<byte>((v >> (i * 8)) & 0xffu);
}
inline void put64_at(Bytes& b, std::size_t off, std::uint64_t v) {
    for (std::size_t i = 0; i < 8; ++i) b[off + i] = static_cast<byte>((v >> (i * 8)) & 0xffu);
}
inline void put_str(Bytes& p, std::string_view s, std::size_t max_len) {
    const auto n = std::min(s.size(), max_len);
    put32(p, static_cast<std::uint32_t>(n));
    p.insert(p.end(), s.data(), s.data() + n);
}
inline std::uint32_t rd32(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint32_t>(p[off]) |
           (static_cast<std::uint32_t>(p[off + 1]) << 8) |
           (static_cast<std::uint32_t>(p[off + 2]) << 16) |
           (static_cast<std::uint32_t>(p[off + 3]) << 24);
}
inline std::uint16_t rd16(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint16_t>(static_cast<unsigned>(p[off]) |
                                      (static_cast<unsigned>(p[off + 1]) << 8));
}
inline void put_f32(Bytes& p, float v) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    put32(p, bits);
}
inline std::string hex_encode(std::span<const byte> data) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(data.size() * 2);
    for (byte b : data) {
        out.push_back(kHex[(b >> 4) & 0xf]);
        out.push_back(kHex[b & 0xf]);
    }
    return out;
}
inline Bytes hex_decode(std::string_view hex) {
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    Bytes out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        const int hi = nib(hex[i]), lo = nib(hex[i + 1]);
        if (hi < 0 || lo < 0) break;
        out.push_back(static_cast<byte>((hi << 4) | lo));
    }
    return out;
}
} // namespace detail

struct LevelEntry {
    std::uint32_t level{1};
    std::uint64_t required_exp{};
    std::uint32_t stat_bonus{};
};

struct ShopItem {
    std::uint8_t shop_idx{};
    std::uint32_t item_id{};
    std::uint32_t item_count{1};
    std::uint32_t cost{};
    std::uint32_t buy_limit{};
    std::uint32_t min_club_level{1};
};

struct AchievementDef {
    std::uint32_t id{};
    std::uint32_t category_id{1};
    std::uint32_t tier{2};
    std::uint32_t target_value{1};
    std::uint32_t reward_points{10};
    std::uint32_t reward_item_id{};
    std::uint32_t reward_item_count{};
    std::vector<std::pair<std::uint32_t, std::uint32_t>> reward_items;
    std::string cond_type;
    std::int32_t cond_param0{-1};
    std::vector<std::uint32_t> cond_targets;

    bool matches_target(std::uint32_t v) const {
        if (cond_targets.empty()) return true;
        return std::find(cond_targets.begin(), cond_targets.end(), v) != cond_targets.end();
    }
};

struct ReputationDef {
    std::uint32_t id{};
    std::vector<std::uint32_t> req_reps;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> req_achs;
    std::uint32_t req_cat_id{};
    std::uint32_t req_cat_points{};
};

inline float compute_achievement_rank_pct(std::uint32_t total_points,
                                          std::uint32_t higher_accounts,
                                          std::uint32_t ranked_accounts) {
    if (total_points == 0) return 0.0f;
    if (ranked_accounts <= 1u) {
        return std::clamp(100.0f - static_cast<float>(total_points) * 0.01f, 0.1f, 99.9f);
    }
    return std::clamp(
        100.0f * static_cast<float>(higher_accounts + 1u) / static_cast<float>(ranked_accounts),
        0.1f, 100.0f);
}

class Catalog {
public:
    Catalog() { add_builtin_defaults(); }

    bool load_levels(const std::filesystem::path& path) {
        std::ifstream f(path);
        if (!f) return false;
        std::vector<LevelEntry> loaded;
        std::string line;
        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream ss(line);
            LevelEntry e{};
            if (!(ss >> e.level >> e.required_exp)) continue;
            ss >> e.stat_bonus;
            if (e.level == 0) continue;
            loaded.push_back(e);
        }
        if (loaded.empty()) return false;
        std::sort(loaded.begin(), loaded.end(), [](const auto& a, const auto& b) { return a.level < b.level; });
        levels_ = std::move(loaded);
        return true;
    }

    bool load_shop(const std::filesystem::path& path) {
        std::ifstream f(path);
        if (!f) return false;
        std::unordered_map<std::uint64_t, ShopItem> map;
        std::vector<ShopItem> list;
        std::string line;
        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream ss(line);
            unsigned sidx = 0;
            ShopItem it{};
            if (!(ss >> sidx >> it.item_id >> it.item_count >> it.cost >> it.buy_limit)) continue;
            ss >> it.min_club_level;
            it.shop_idx = static_cast<std::uint8_t>(std::min<unsigned>(sidx, 4u));
            it.item_count = std::max<std::uint32_t>(1u, it.item_count);
            it.min_club_level = std::max<std::uint32_t>(1u, it.min_club_level);
            const auto key = make_shop_key(it.shop_idx, it.item_id);
            if (!map.contains(key)) {
                map.emplace(key, it);
                list.push_back(it);
            }
        }
        if (list.empty()) return false;
        shop_items_ = std::move(list);
        shop_index_ = std::move(map);
        return true;
    }

    bool load_achievements(const std::filesystem::path& path) {
        std::ifstream f(path);
        if (!f) return false;
        std::vector<AchievementDef> list;
        std::unordered_map<std::uint32_t, std::size_t> idx;
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            // Strip UTF-8 BOM if present on the first data line
            if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
            if (line.empty() || line[0] == '#') continue;
            std::istringstream ss(line);
            std::string kind;
            AchievementDef d{};
            if (!(ss >> kind >> d.id >> d.category_id >> d.tier >> d.target_value >> d.reward_points)) continue;
            ss >> d.reward_item_id >> d.reward_item_count;
            std::string reward_items_tok, cond_type_tok, cond_param_tok, cond_targets_tok;
            if (ss >> reward_items_tok && reward_items_tok != "-") {
                std::istringstream rs(reward_items_tok);
                std::string pair_str;
                while (std::getline(rs, pair_str, ',')) {
                    const auto colon = pair_str.find(':');
                    if (colon == std::string::npos) continue;
                    try {
                        const auto iid = static_cast<std::uint32_t>(std::stoul(pair_str.substr(0, colon)));
                        const auto cnt = static_cast<std::uint32_t>(std::stoul(pair_str.substr(colon + 1)));
                        if (iid > 0 && cnt > 0) d.reward_items.emplace_back(iid, cnt);
                    } catch (...) {}
                }
            }
            if (d.reward_items.empty() && d.reward_item_id > 0 && d.reward_item_count > 0) {
                d.reward_items.emplace_back(d.reward_item_id, d.reward_item_count);
            }
            if (ss >> cond_type_tok && cond_type_tok != "-") {
                d.cond_type = cond_type_tok;
            }
            if (ss >> cond_param_tok && cond_param_tok != "-") {
                try { d.cond_param0 = static_cast<std::int32_t>(std::stol(cond_param_tok)); } catch (...) {}
            }
            if (ss >> cond_targets_tok && cond_targets_tok != "-") {
                std::istringstream ts(cond_targets_tok);
                std::string tok;
                while (std::getline(ts, tok, ',')) {
                    if (tok.empty()) continue;
                    try { d.cond_targets.push_back(static_cast<std::uint32_t>(std::stoul(tok))); } catch (...) {}
                }
            }
            if (d.id == 0) continue;
            d.tier = std::max<std::uint32_t>(2u, d.tier);
            d.target_value = std::max<std::uint32_t>(1u, d.target_value);
            if (!idx.contains(d.id)) {
                idx.emplace(d.id, list.size());
                list.push_back(std::move(d));
            }
        }
        if (list.empty()) return false;
        achievements_ = std::move(list);
        ach_index_ = std::move(idx);
        return true;
    }

    bool load_reputations(const std::filesystem::path& path) {
        std::ifstream f(path);
        if (!f) return false;
        std::vector<ReputationDef> list;
        std::unordered_map<std::uint32_t, std::size_t> idx;
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
            if (line.empty() || line[0] == '#') continue;
            std::istringstream ss(line);
            ReputationDef r{};
            std::string req_reps_tok, req_achs_tok;
            if (!(ss >> r.id >> req_reps_tok >> req_achs_tok >> r.req_cat_id >> r.req_cat_points)) continue;
            if (r.id == 0) continue;
            if (req_reps_tok != "-") {
                std::istringstream rs(req_reps_tok);
                std::string tok;
                while (std::getline(rs, tok, ',')) {
                    if (tok.empty()) continue;
                    try {
                        const auto v = static_cast<std::uint32_t>(std::stoul(tok));
                        if (v > 0) r.req_reps.push_back(v);
                    } catch (...) {}
                }
            }
            if (req_achs_tok != "-") {
                std::istringstream as(req_achs_tok);
                std::string pair_str;
                while (std::getline(as, pair_str, ',')) {
                    const auto colon = pair_str.find(':');
                    if (colon == std::string::npos) continue;
                    try {
                        const auto aid = static_cast<std::uint32_t>(std::stoul(pair_str.substr(0, colon)));
                        const auto tr = static_cast<std::uint32_t>(std::stoul(pair_str.substr(colon + 1)));
                        if (aid > 0 && tr > 0) r.req_achs.emplace_back(aid, tr);
                    } catch (...) {}
                }
            }
            if (!idx.contains(r.id)) {
                idx.emplace(r.id, list.size());
                list.push_back(std::move(r));
            }
        }
        if (list.empty()) return false;
        reputations_ = std::move(list);
        rep_index_ = std::move(idx);
        return true;
    }

    std::uint32_t level_for_exp(std::uint64_t total_exp) const {
        std::uint32_t lv = 1;
        for (const auto& e : levels_) {
            if (total_exp >= e.required_exp) lv = e.level;
            else break;
        }
        return std::max<std::uint32_t>(1u, lv);
    }

    std::uint64_t next_level_exp(std::uint32_t level) const {
        for (const auto& e : levels_) {
            if (e.level > level) return e.required_exp;
        }
        if (!levels_.empty()) return std::max<std::uint64_t>(1u, levels_.back().required_exp);
        return 500000000ull;
    }

    std::uint32_t stat_bonus_for_level(std::uint32_t level) const {
        std::uint32_t bonus = 0;
        for (const auto& e : levels_) {
            if (e.level <= level) bonus = e.stat_bonus;
            else break;
        }
        return bonus;
    }

    const ShopItem* find_shop_item(std::uint8_t shop_idx, std::uint32_t item_id) const {
        const auto it = shop_index_.find(make_shop_key(shop_idx, item_id));
        return it == shop_index_.end() ? nullptr : &it->second;
    }

    const AchievementDef* find_achievement(std::uint32_t id) const {
        const auto it = ach_index_.find(id);
        return it == ach_index_.end() ? nullptr : &achievements_[it->second];
    }

    const ReputationDef* find_reputation(std::uint32_t id) const {
        const auto it = rep_index_.find(id);
        return it == rep_index_.end() ? nullptr : &reputations_[it->second];
    }

    bool is_reputation_unlocked(std::uint32_t rep_id,
                                const std::unordered_map<std::uint32_t, std::uint32_t>& cat_points,
                                const std::unordered_map<std::uint32_t, std::uint32_t>& obj_tiers,
                                int depth = 0) const {
        if (depth > 4) return false;
        const auto* r = find_reputation(rep_id);
        if (!r) return false;
        for (const auto sub_id : r->req_reps) {
            if (!is_reputation_unlocked(sub_id, cat_points, obj_tiers, depth + 1)) return false;
        }
        for (const auto& [ach_id, req_tier] : r->req_achs) {
            const auto it = obj_tiers.find(ach_id);
            if (it == obj_tiers.end() || it->second < req_tier + 1u) return false;
        }
        if (r->req_cat_id != 0) {
            const auto it = cat_points.find(r->req_cat_id);
            if (it == cat_points.end() || it->second < r->req_cat_points) return false;
        }
        return true;
    }

    const std::vector<ShopItem>& shop_items() const { return shop_items_; }
    const std::vector<AchievementDef>& achievements() const { return achievements_; }
    const std::vector<ReputationDef>& reputations() const { return reputations_; }
    std::size_t level_count() const { return levels_.size(); }
    std::size_t shop_count() const { return shop_items_.size(); }
    std::size_t achievement_count() const { return achievements_.size(); }
    std::size_t reputation_count() const { return reputations_.size(); }

private:
    static std::uint64_t make_shop_key(std::uint8_t shop_idx, std::uint32_t item_id) {
        return (static_cast<std::uint64_t>(shop_idx) << 32) | static_cast<std::uint64_t>(item_id);
    }

    void add_builtin_defaults() {
        levels_.clear();
        std::uint64_t exp = 0;
        for (std::uint32_t lv = 1; lv <= 60; ++lv) {
            levels_.push_back({lv, exp, lv == 1 ? 100u : 100u + (lv - 1) * 10u});
            exp += 500000000ull + static_cast<std::uint64_t>(lv - 1) * 30000000ull;
        }
        // Core 115US Explorer Club shop fallback items (matches adventurersystem2018.etc).
        const ShopItem defaults[] = {
            {0, 10327304, 2, 1, 20, 1},
            {0, 10327296, 2, 2, 17, 1},
            {0, 10327297, 2, 5, 12, 1},
            {0, 10327298, 2, 8, 10, 1},
            {0, 10327299, 2, 15, 10, 1},
            {0, 10327300, 5, 30, 5, 1},
            {0, 10332975, 10, 25, 10, 1},
            {3, 10316361, 1, 100, 150, 1},
            {3, 10348507, 1, 60, 12, 1},
        };
        for (const auto& it : defaults) {
            shop_items_.push_back(it);
            shop_index_.emplace(make_shop_key(it.shop_idx, it.item_id), it);
        }
    }

    std::vector<LevelEntry> levels_;
    std::vector<ShopItem> shop_items_;
    std::unordered_map<std::uint64_t, ShopItem> shop_index_;
    std::vector<AchievementDef> achievements_;
    std::unordered_map<std::uint32_t, std::size_t> ach_index_;
    std::vector<ReputationDef> reputations_;
    std::unordered_map<std::uint32_t, std::size_t> rep_index_;
};

// 52-byte CollectionEntry verified at 0x143d4f9d0.
struct CollectionEntry {
    std::uint8_t job{};
    std::uint8_t grow_type{};
    std::uint32_t char_id{};
    std::uint32_t server_slot_extra{};
    std::string name;
    std::uint8_t level{1};
    std::uint16_t job_adv_or_server{};
    std::uint32_t fame{};
};

struct ShopBalance {
    std::uint32_t points{};
    std::uint32_t exp{};
};

struct ShopBuyCount {
    std::uint32_t item_id{};
    std::uint32_t bought_count{};
};

struct DetailEntry {
    byte key{};
    std::array<byte, kDetailBlobSize> data{};
};

struct AchievementCatRow {
    std::uint32_t id{};
    std::uint32_t tier{};
    std::uint32_t value{};
};

// 115US objective row: 5 u32s (verified at 0x1426789c0..0x1426789fb & 0x142678de3..0x142678e07).
struct AchievementObjRow {
    std::uint32_t obj_id{};
    std::uint32_t f1{};
    std::uint32_t f2{};
    std::uint32_t f3{};
    std::uint32_t f4{};
};

struct AchievementSnapshot {
    std::vector<AchievementCatRow> categories;
    std::vector<AchievementObjRow> objectives;
    std::uint32_t main_challenge_id{};
    std::int16_t main_challenge_extra{};
    float progress_pct{0.0f};
};

struct OverviewState {
    byte server_id{1};
    std::uint32_t account_id{1};
    std::uint16_t actor_id{1};
    std::uint32_t created_date{20260101u};
    std::array<byte, 4> flags{};
    std::uint32_t club_level{1};
    std::uint64_t club_exp{};
    std::uint32_t optimal_clears{};
    std::uint32_t consecutive_days{1};
    std::uint64_t growth_capsule_exp{};
    std::uint32_t growth_capsule_claimed{};
    std::string club_name{};
    std::array<ShopBalance, kShopSlotCount> shops{};
    std::vector<ShopBuyCount> shop_buys;
    std::vector<CollectionEntry> collection;
    std::vector<std::pair<std::int32_t, std::uint32_t>> content_counters;
    std::vector<DetailEntry> detail_entries;
    std::uint32_t honor_rank_id{};
    std::uint16_t emblem_frame{};
    byte emblem_type{};
    std::uint32_t extra_u32{};
    AchievementSnapshot achievements;
};

// Encode one 52-byte CollectionEntry (verified at 0x143d4f9d0).
inline std::array<byte, kCollectionEntrySize> encode_collection_entry(const CollectionEntry& e) {
    std::array<byte, kCollectionEntrySize> buf{};
    buf[0x00] = e.job;
    buf[0x01] = e.grow_type;
    for (std::size_t i = 0; i < 4; ++i) buf[0x04 + i] = static_cast<byte>((e.char_id >> (i * 8)) & 0xffu);
    for (std::size_t i = 0; i < 4; ++i) buf[0x08 + i] = static_cast<byte>((e.server_slot_extra >> (i * 8)) & 0xffu);
    const auto name_len = std::min<std::size_t>(e.name.size(), 29u);
    if (name_len > 0) std::memcpy(buf.data() + 0x0c, e.name.data(), name_len);
    buf[0x2a] = std::max<std::uint8_t>(1u, e.level);
    buf[0x2c] = static_cast<byte>(e.job_adv_or_server & 0xffu);
    buf[0x2d] = static_cast<byte>((e.job_adv_or_server >> 8) & 0xffu);
    for (std::size_t i = 0; i < 4; ++i) buf[0x30 + i] = static_cast<byte>((e.fame >> (i * 8)) & 0xffu);
    return buf;
}

// Encode 0x157c-byte CollectionBlob (verified at 0x143d544f0 & 0x143d5b160).
inline Bytes encode_collection_blob(const std::vector<CollectionEntry>& entries) {
    Bytes blob(kCollectionBlobSize, 0);
    const auto count = std::min<std::size_t>(entries.size(), kCollectionMaxSlots);
    for (std::size_t i = 0; i < count; ++i) {
        const auto row = encode_collection_entry(entries[i]);
        std::memcpy(blob.data() + i * kCollectionEntrySize, row.data(), row.size());
        if (entries[i].char_id != 0) {
            const std::size_t flag_off = 0x1450u + i * 3u;
            blob[flag_off]     = entries[i].job;
            blob[flag_off + 1] = entries[i].grow_type;
            blob[flag_off + 2] = 1;
        }
    }
    return blob;
}

// Encode 0x2994-byte AdventurerInfo blob (0x1418 outer + 0x157c collection).
inline Bytes encode_adventurer_info_blob(const OverviewState& o) {
    Bytes blob(kAdventurerInfoBlobSize, 0);
    detail::put32_at(blob, 0x0000u, std::max<std::uint32_t>(1u, o.club_level));
    detail::put64_at(blob, 0x0008u, o.club_exp);
    detail::put32_at(blob, 0x0010u, o.optimal_clears);
    detail::put32_at(blob, 0x0014u, std::max<std::uint32_t>(1u, o.consecutive_days));
    const auto col_count = static_cast<std::uint16_t>(std::min<std::size_t>(o.collection.size(), kCollectionMaxSlots));
    detail::put16_at(blob, 0x0044u, col_count);

    // 5 shop balances at +0x0048..+0x006f.
    for (std::size_t i = 0; i < kShopSlotCount; ++i) {
        detail::put32_at(blob, 0x0048u + i * 8u, o.shops[i].points);
        detail::put32_at(blob, 0x0048u + i * 8u + 4u, o.shops[i].exp);
    }
    // Up to 512 shop buy counts at +0x0070..+0x106f.
    const auto buy_count = std::min<std::size_t>(o.shop_buys.size(), kShopBuyMaxEntries);
    for (std::size_t i = 0; i < buy_count; ++i) {
        detail::put32_at(blob, 0x0070u + i * 8u, o.shop_buys[i].item_id);
        detail::put32_at(blob, 0x0070u + i * 8u + 4u, o.shop_buys[i].bought_count);
    }
    // Growth capsule EXP & claimed count at +0x1070 / +0x1078.
    detail::put64_at(blob, 0x1070u, o.growth_capsule_exp);
    detail::put32_at(blob, 0x1078u, o.growth_capsule_claimed);

    // 100 content counter pairs at +0x10ec..+0x140b; unused slots MUST be {-1, 0} (0x143d5ad10).
    for (std::size_t i = 0; i < kContentCounterSlots; ++i) {
        const std::size_t off = 0x10ecu + i * 8u;
        if (i < o.content_counters.size()) {
            detail::put32_at(blob, off, static_cast<std::uint32_t>(o.content_counters[i].first));
            detail::put32_at(blob, off + 4u, o.content_counters[i].second);
        } else {
            detail::put32_at(blob, off, 0xffffffffu);
            detail::put32_at(blob, off + 4u, 0u);
        }
    }

    // Embedded 0x157c-byte CollectionBlob at +0x1418.
    const auto col = encode_collection_blob(o.collection);
    std::memcpy(blob.data() + 0x1418u, col.data(), col.size());
    return blob;
}

// 115US Achievements trailer (verified at 0x142678820):
// cat_count + cat*(3*u32) + obj_count + obj*(5*u32) + u32 main_challenge_id + i16 extra + f32 pct.
inline Bytes encode_achievements_trailer(const AchievementSnapshot& s) {
    Bytes p;
    detail::put32(p, static_cast<std::uint32_t>(s.categories.size()));
    for (const auto& c : s.categories) {
        detail::put32(p, c.id);
        detail::put32(p, c.tier);
        detail::put32(p, c.value);
    }
    detail::put32(p, static_cast<std::uint32_t>(s.objectives.size()));
    for (const auto& obj : s.objectives) {
        detail::put32(p, obj.obj_id);
        detail::put32(p, obj.f1);
        detail::put32(p, obj.f2);
        detail::put32(p, obj.f3);
        detail::put32(p, obj.f4);
    }
    detail::put32(p, s.main_challenge_id);
    detail::put16(p, static_cast<std::uint16_t>(s.main_challenge_extra));
    detail::put_f32(p, s.progress_pct);
    return p;
}

// NOTI 1331 body (also shared by ACK 1395 after leading result=1 byte).
inline Bytes encode_noti1331_overview(const OverviewState& o, std::uint32_t mode = 0u) {
    Bytes p;
    detail::put32(p, mode);
    p.push_back(o.server_id);
    detail::put32(p, o.account_id);
    detail::put16(p, o.actor_id);
    if (mode == 2u) {
        const auto col = encode_collection_blob(o.collection);
        detail::put32(p, static_cast<std::uint32_t>(col.size()));
        p.insert(p.end(), col.begin(), col.end());
        return p;
    }
    detail::put32(p, o.created_date);
    for (byte f : o.flags) p.push_back(f);
    const auto info = encode_adventurer_info_blob(o);
    detail::put32(p, static_cast<std::uint32_t>(info.size()));
    p.insert(p.end(), info.begin(), info.end());
    detail::put_str(p, o.club_name, 48u);
    const auto dcount = static_cast<std::uint16_t>(std::min<std::size_t>(o.detail_entries.size(), 255u));
    detail::put16(p, dcount);
    for (std::size_t i = 0; i < dcount; ++i) {
        p.push_back(o.detail_entries[i].key);
        detail::put32(p, static_cast<std::uint32_t>(kDetailBlobSize));
        p.insert(p.end(), o.detail_entries[i].data.begin(), o.detail_entries[i].data.end());
    }
    detail::put32(p, o.honor_rank_id);
    detail::put16(p, o.emblem_frame);
    p.push_back(o.emblem_type);
    detail::put32(p, o.extra_u32);
    return p;
}

// ACK 1395 (verified at 0x143d51a60): mode==2 MUST append AchievementsTrailer.
inline Bytes encode_ack1395_overview(const OverviewState& o, std::uint32_t mode) {
    Bytes p{1};
    const auto body = encode_noti1331_overview(o, mode);
    p.insert(p.end(), body.begin(), body.end());
    if (mode == 2u) {
        const auto ach = encode_achievements_trailer(o.achievements);
        p.insert(p.end(), ach.begin(), ach.end());
    }
    return p;
}

// NOTI 1337 (verified at 0x143d59970): 24-byte level/exp/next_exp blob + 4 flag bytes.
inline Bytes encode_noti1337_level_exp(std::uint16_t actor_id,
                                       std::uint32_t club_level,
                                       std::uint64_t club_exp,
                                       std::uint64_t next_exp,
                                       std::array<byte, 4> flags = {}) {
    Bytes p;
    detail::put16(p, actor_id);
    detail::put32(p, static_cast<std::uint32_t>(kLevelExpBlobSize));
    detail::put32(p, std::max<std::uint32_t>(1u, club_level));
    detail::put32(p, 0u);
    detail::put64(p, club_exp);
    detail::put64(p, std::max<std::uint64_t>(1u, next_exp));
    for (byte f : flags) p.push_back(f);
    return p;
}

// NOTI 1343 (verified at 0x143d59bd0): shop currency gain toast.
inline Bytes encode_noti1343_shop_toast(std::uint32_t old_pts, std::uint32_t new_pts, byte shop_idx) {
    Bytes p;
    detail::put32(p, old_pts);
    detail::put32(p, new_pts);
    p.push_back(shop_idx);
    return p;
}

// NOTI 1363 (verified at 0x1453d01c0): club name sync.
inline Bytes encode_noti1363_club_name(std::string_view club_name, byte f0 = 0, byte rename_flag = 0, byte f2 = 0) {
    Bytes p;
    detail::put_str(p, club_name, 48u);
    p.push_back(f0);
    p.push_back(rename_flag);
    p.push_back(f2);
    return p;
}

// Club name ACKs (1430 / 1431 / 1436).
inline Bytes encode_ack1430_club_name(std::string_view name) {
    Bytes p{1};
    detail::put_str(p, name, 48u);
    return p;
}
inline Bytes encode_ack1431_club_name_check(std::string_view name) {
    Bytes p{1};
    detail::put_str(p, name, 48u);
    p.push_back(0);
    detail::put_str(p, "", 40u);
    return p;
}
inline Bytes encode_ack1436_club_name_validate(std::string_view name) {
    Bytes p{1};
    detail::put_str(p, name, 48u);
    return p;
}

inline std::optional<std::string> decode_str_u32(std::span<const byte> p) {
    if (p.size() < 4) return std::nullopt;
    const auto raw_len = detail::rd32(p, 0);
    if (raw_len > 64u || 4u + raw_len > p.size()) return std::nullopt;
    std::string s(reinterpret_cast<const char*>(p.data() + 4), raw_len);
    while (!s.empty() && (s.back() == '\0' || s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    std::size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) ++start;
    s.erase(0, start);
    if (s.empty() || s.size() > 48u) return std::nullopt;
    // Count UTF-8 code points so 1..16 Chinese characters (up to 48 bytes) are allowed.
    std::size_t cp_count = 0;
    for (unsigned char c : s) {
        if ((c & 0xc0u) != 0x80u) ++cp_count;
    }
    if (cp_count == 0 || cp_count > 16u) return std::nullopt;
    return s;
}

// CMD 1406: Shop Buy (u8 shop_idx, u32 item_id, u32 count).
struct ShopBuyReq {
    byte shop_idx{};
    std::uint32_t item_id{};
    std::uint32_t count{};
};
inline std::optional<ShopBuyReq> decode_cmd1406_shop_buy(std::span<const byte> p) {
    if (p.size() < 9) return std::nullopt;
    return ShopBuyReq{p[0], detail::rd32(p, 1), detail::rd32(p, 5)};
}

// CMD 1468: Character Collection Query (u8 group_id, u8 sub_flag).
struct CollectionQueryReq {
    byte group_id{};
    byte sub_flag{};
};
inline std::optional<CollectionQueryReq> decode_cmd1468_collection_query(std::span<const byte> p) {
    if (p.empty()) return std::nullopt;
    return CollectionQueryReq{p[0], p.size() >= 2 ? p[1] : byte{0}};
}

// ACK 1468 (verified at 0x143d51730).
inline Bytes encode_ack1468_collection_query(const std::vector<std::pair<byte, std::vector<CollectionEntry>>>& groups) {
    Bytes p{1};
    const auto gcnt = static_cast<byte>(std::min<std::size_t>(groups.size(), 255u));
    p.push_back(gcnt);
    for (std::size_t g = 0; g < gcnt; ++g) {
        p.push_back(groups[g].first);
        const auto scnt = static_cast<byte>(std::min<std::size_t>(groups[g].second.size(), 255u));
        p.push_back(scnt);
        for (std::size_t i = 0; i < scnt; ++i) {
            const auto row = encode_collection_entry(groups[g].second[i]);
            p.insert(p.end(), row.begin(), row.end());
        }
    }
    return p;
}

// CMD 1469: Character Collection Update (u8 group_id, u32 char_id, u8 slot_idx, u8 sub_flag).
struct CollectionUpdateReq {
    byte group_id{};
    std::uint32_t char_id{};
    byte slot_idx{};
    byte sub_flag{};
};
inline std::optional<CollectionUpdateReq> decode_cmd1469_collection_update(std::span<const byte> p) {
    if (p.size() < 6) return std::nullopt;
    return CollectionUpdateReq{p[0], detail::rd32(p, 1), p[5], p.size() >= 7 ? p[6] : byte{0}};
}

// ACK 1469 (verified at 0x143d52020): u8(1) + READ_LEN_BLOB(52B CollectionEntry).
inline Bytes encode_ack1469_collection_update(const CollectionEntry& e) {
    Bytes p{1};
    const auto row = encode_collection_entry(e);
    detail::put32(p, static_cast<std::uint32_t>(row.size()));
    p.insert(p.end(), row.begin(), row.end());
    return p;
}

// CMD 1470: Character Collection Clear (u8 slot_idx, u8 sub_flag).
struct CollectionClearReq {
    byte slot_idx{};
    byte sub_flag{};
};
inline std::optional<CollectionClearReq> decode_cmd1470_collection_clear(std::span<const byte> p) {
    if (p.empty()) return std::nullopt;
    return CollectionClearReq{p[0], p.size() >= 2 ? p[1] : byte{0}};
}

// CMD 1491: Growth Capsule Claim (u8 count).
inline std::optional<byte> decode_cmd1491_capsule_claim(std::span<const byte> p) {
    if (p.empty()) return std::nullopt;
    return p[0];
}

// CMD 1983: Achievement Claim (u32 mode, u32 target_id).
struct AchievementClaimReq {
    std::uint32_t mode{};
    std::uint32_t target_id{};
};
inline std::optional<AchievementClaimReq> decode_cmd1983_achievement_claim(std::span<const byte> p) {
    if (p.size() < 8) return std::nullopt;
    return AchievementClaimReq{detail::rd32(p, 0), detail::rd32(p, 4)};
}

// ACK 1983 (verified at 0x142677c90): no main challenge trailer.
inline Bytes encode_ack1983_achievement_claim(const AchievementSnapshot& s) {
    Bytes p{1};
    detail::put32(p, static_cast<std::uint32_t>(s.categories.size()));
    for (const auto& c : s.categories) {
        detail::put32(p, c.id);
        detail::put32(p, c.tier);
        detail::put32(p, c.value);
    }
    detail::put32(p, static_cast<std::uint32_t>(s.objectives.size()));
    for (const auto& obj : s.objectives) {
        detail::put32(p, obj.obj_id);
        detail::put32(p, obj.f1);
        detail::put32(p, obj.f2);
        detail::put32(p, obj.f3);
        detail::put32(p, obj.f4);
    }
    return p;
}

// CMD 1984 / ACK 1984: Pin Main Challenge.
inline std::optional<std::uint32_t> decode_cmd1984_main_challenge(std::span<const byte> p) {
    if (p.size() < 4) return std::nullopt;
    return detail::rd32(p, 0);
}
inline Bytes encode_ack1984_main_challenge(std::uint32_t challenge_id) {
    Bytes p{1};
    detail::put32(p, challenge_id);
    return p;
}

// NOTI 2170 (verified at 0x142679680): achievement stage toast.
inline Bytes encode_noti2170_achievement_stage(std::uint16_t stage_type, std::uint16_t actor_id) {
    Bytes p;
    detail::put16(p, stage_type);
    detail::put16(p, actor_id);
    return p;
}

// ACK 2139 (verified at 0x143d51480): u8(1) + 12 zero bytes.
inline Bytes encode_ack2139_ok() {
    Bytes p(13, 0);
    p[0] = 1;
    return p;
}

// NOTI 2425 (verified at 0x143d59480): u32 kind + u32 n1 + n1*u32 + u32 n2 + n2*u32.
inline Bytes encode_noti2425(std::uint32_t kind,
                             const std::vector<std::uint32_t>& a,
                             const std::vector<std::uint32_t>& b) {
    Bytes p;
    detail::put32(p, kind);
    detail::put32(p, static_cast<std::uint32_t>(a.size()));
    for (auto v : a) detail::put32(p, v);
    detail::put32(p, static_cast<std::uint32_t>(b.size()));
    for (auto v : b) detail::put32(p, v);
    return p;
}

// ACK 1726 (verified at 0x14307def0): u8(1) + u8 ok_flag + u32 val.
inline Bytes encode_ack1726(byte ok_flag, std::uint32_t val) {
    Bytes p{1, ok_flag};
    detail::put32(p, val);
    return p;
}

// ACK 1875 (verified at 0x14307dd90): u8(1) + 10 zero bytes.
inline Bytes encode_ack1875() {
    Bytes p(11, 0);
    p[0] = 1;
    return p;
}

// NOTI 1748 (verified at 0x14307e030): u32 val + u8 flag.
inline Bytes encode_noti1748(std::uint32_t val, byte flag) {
    Bytes p;
    detail::put32(p, val);
    p.push_back(flag);
    return p;
}

// NOTI 1760 (verified at 0x14307e0a0): 4 * u32.
inline Bytes encode_noti1760(std::uint32_t v0, std::uint32_t v1, std::uint32_t v2, std::uint32_t v3) {
    Bytes p;
    detail::put32(p, v0);
    detail::put32(p, v1);
    detail::put32(p, v2);
    detail::put32(p, v3);
    return p;
}

// ACK 1960 (verified at 0x145348940): sync server_unix_time (0x14e8e6680) so _localtime32
// inside GetLocalServerTime (0x145b01dd0 -> 0x14267a515) never receives a negative timestamp.
inline Bytes encode_ack1960_server_time(std::int64_t now_unix) {
    const std::int64_t clamped = std::clamp<std::int64_t>(now_unix, 86400ll, 0x7fff0000ll);
    Bytes p{1};
    detail::put32(p, static_cast<std::uint32_t>(clamped));
    return p;
}

inline Bytes encode_refusal_u16(std::uint16_t code) {
    Bytes p{0};
    detail::put16(p, code);
    return p;
}

} // namespace dfo115::native_adventure
