#pragma once
// PVF-backed 115US item classification catalog for Space 0 inventory tabs.
// Space 0 tab boundaries verified against DFO 2.38.8.22 (DFO115US/DFO.exe)
// at 0x1459ccaf0 and 0x145bcd0c0:
//   Quick slots:   1..8   (slot 0 is gold pseudo-item)
//   Equipment:     9..64  (base unlocked 9..48, 40 slots; non-stackable, data=0)
//   Consumable:   65..120 (base unlocked 65..104, 40 slots; stackable, durability=0)
//   Material:    121..176 (base unlocked 121..160, 40 slots; stackable, durability=0)
//   Quest:       177..232 (base unlocked 177..216, 40 slots; stackable, durability=0)
//   Profession:  233..288 (base unlocked 233..272, 40 slots; stackable, durability=0)
//   Emblem:      289..360 (stackable, durability=0; safe under both 0x16b and 0x17c caps)
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace dfo115::native_item {

enum class Category : std::uint8_t {
    Unknown = 0,
    Equipment = 1,
    Consumable = 2,
    Material = 3,
    Quest = 4,
    Profession = 5,
    Emblem = 6,
    NonSpace0 = 7,
    Avatar = 8,
    Creature = 9,
};

struct SlotRange {
    std::uint16_t min_slot{};
    std::uint16_t unlocked_max{};
    std::uint16_t hard_max{};
};

inline constexpr SlotRange slot_range_for(Category c, std::uint16_t expanded_slots = 0) noexcept {
    const auto unlock = [expanded_slots](std::uint16_t base_max, std::uint16_t hard_max) constexpr noexcept -> std::uint16_t {
        const std::uint32_t candidate = static_cast<std::uint32_t>(base_max) + static_cast<std::uint32_t>(expanded_slots);
        return candidate > hard_max ? hard_max : static_cast<std::uint16_t>(candidate);
    };
    switch (c) {
    case Category::Equipment:  return {9u,   unlock(48u, 64u),   64u};
    case Category::Consumable: return {65u,  unlock(104u, 120u), 120u};
    case Category::Material:   return {121u, unlock(160u, 176u), 176u};
    case Category::Quest:      return {177u, unlock(216u, 232u), 232u};
    case Category::Profession: return {233u, unlock(272u, 288u), 288u};
    case Category::Emblem:     return {289u, 360u,               360u};
    default:                   return {0u,   0u,                 0u};
    }
}

inline constexpr bool is_space0_category(Category c) noexcept {
    return c >= Category::Equipment && c <= Category::Emblem;
}

inline constexpr bool is_stackable_category(Category c) noexcept {
    return c >= Category::Consumable && c <= Category::Emblem;
}

inline constexpr bool is_avatar_category(Category c) noexcept {
    return c == Category::Avatar;
}

inline constexpr bool is_creature_category(Category c) noexcept {
    return c == Category::Creature;
}

inline constexpr const char* category_name(Category c) noexcept {
    switch (c) {
    case Category::Equipment:  return "equipment";
    case Category::Consumable: return "consumable";
    case Category::Material:   return "material";
    case Category::Quest:      return "quest";
    case Category::Profession: return "profession";
    case Category::Emblem:     return "emblem";
    case Category::NonSpace0:  return "non_space0";
    case Category::Avatar:     return "avatar";
    case Category::Creature:   return "creature";
    default:                   return "unknown";
    }
}

inline constexpr Category category_from_code(char ch) noexcept {
    switch (ch) {
    case 'E': return Category::Equipment;
    case 'C': return Category::Consumable;
    case 'M': return Category::Material;
    case 'Q': return Category::Quest;
    case 'P': return Category::Profession;
    case 'B': return Category::Emblem;
    case 'X': return Category::NonSpace0;
    case 'A': return Category::Avatar;
    case 'R': return Category::Creature;
    default:  return Category::Unknown;
    }
}

struct ItemDef {
    std::uint32_t template_id{};
    std::uint32_t stack_limit{1};
    std::uint16_t durability{0};
    Category category{Category::Unknown};
    std::uint32_t fame{0};
};

class Catalog {
    std::vector<ItemDef> items_;
    bool sorted_{true};

    static bool parse_u32(std::string_view sv, std::uint32_t& out) noexcept {
        if (sv.empty()) return false;
        const char* first = sv.data();
        const char* last = first + sv.size();
        const auto [ptr, ec] = std::from_chars(first, last, out);
        return ec == std::errc{} && ptr == last;
    }

public:
    void clear() noexcept {
        items_.clear();
        sorted_ = true;
    }

    void add_entry(ItemDef def) {
        if (def.template_id == 0) return;
        if (def.stack_limit == 0) def.stack_limit = 1;
        if (!items_.empty() && def.template_id <= items_.back().template_id) sorted_ = false;
        items_.push_back(def);
    }

    void finalize() {
        if (!sorted_) {
            std::stable_sort(items_.begin(), items_.end(), [](const ItemDef& a, const ItemDef& b) {
                return a.template_id < b.template_id;
            });
            sorted_ = true;
        }
        if (items_.size() <= 1) return;
        std::size_t write = 0;
        for (std::size_t read = 1; read < items_.size(); ++read) {
            if (items_[read].template_id == items_[write].template_id) {
                // Keep the last entry for a duplicate template_id (matches stackable overriding equipment).
                items_[write] = items_[read];
            } else {
                ++write;
                items_[write] = items_[read];
            }
        }
        items_.resize(write + 1);
    }

    bool load_from_file(const std::filesystem::path& path) {
        std::ifstream in(path);
        if (!in) return false;
        std::vector<ItemDef> parsed;
        parsed.reserve(400000);
        bool is_sorted = true;
        std::uint32_t prev_id = 0;
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            std::string_view sv(line);
            const auto t1 = sv.find('\t');
            if (t1 == std::string_view::npos) continue;
            const auto t2 = sv.find('\t', t1 + 1);
            if (t2 == std::string_view::npos) continue;
            const auto t3 = sv.find('\t', t2 + 1);
            if (t3 == std::string_view::npos) continue;
            const auto col_id = sv.substr(0, t1);
            const auto col_cat = sv.substr(t1 + 1, t2 - t1 - 1);
            const auto col_dur = sv.substr(t2 + 1, t3 - t2 - 1);
            const auto t4 = sv.find('\t', t3 + 1);
            const auto col_stk = (t4 == std::string_view::npos)
                ? sv.substr(t3 + 1)
                : sv.substr(t3 + 1, t4 - t3 - 1);
            std::uint32_t id = 0, dur = 0, stk = 0, fame = 0;
            if (t4 != std::string_view::npos) {
                const auto t5 = sv.find('\t', t4 + 1);
                const auto col_fame = (t5 == std::string_view::npos)
                    ? sv.substr(t4 + 1)
                    : sv.substr(t4 + 1, t5 - t4 - 1);
                if (!parse_u32(col_fame, fame)) fame = 0;
            }
            if (!parse_u32(col_id, id) || id == 0) continue;
            if (col_cat.size() != 1) continue;
            const auto cat = category_from_code(col_cat[0]);
            if (cat == Category::Unknown) continue;
            if (!parse_u32(col_dur, dur)) dur = 0;
            if (!parse_u32(col_stk, stk) || stk == 0) stk = 1;
            if (dur > 65535u) dur = 65535u;
            if (!parsed.empty() && id <= prev_id) is_sorted = false;
            prev_id = id;
            parsed.push_back(ItemDef{id, stk, static_cast<std::uint16_t>(dur), cat, fame});
        }
        if (parsed.empty()) return false;
        items_ = std::move(parsed);
        sorted_ = is_sorted;
        finalize();
        return true;
    }

    std::size_t size() const noexcept { return items_.size(); }

    const ItemDef* find(std::uint32_t template_id) const noexcept {
        if (template_id == 0 || items_.empty()) return nullptr;
        const auto it = std::lower_bound(items_.begin(), items_.end(), template_id,
            [](const ItemDef& d, std::uint32_t id) { return d.template_id < id; });
        if (it == items_.end() || it->template_id != template_id) return nullptr;
        return &(*it);
    }
};

} // namespace dfo115::native_item
