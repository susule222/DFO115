#pragma once
// Guild system wire encoders/decoders for 115US 2.38.8.22.
// Verified handlers: NOTI 70 (0x1453f8a90), NOTI 237 (0x1453f8000),
// NOTI 308 (0x1453fa700), CMD 67 (0x145344c10), CMD 1499 (0x145349390), CMD 753 (0x1453596a0).
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "native_inventory_layout.hpp"
#include "store.hpp"

namespace dfo115::native_guild {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;

namespace detail {
inline void put16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v)); out.push_back(static_cast<byte>(v >> 8));
}
inline void put32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
inline void put_str(Bytes& out, std::string_view s, std::size_t max_bytes = 255) {
    std::string clean;
    clean.reserve(std::min(s.size(), max_bytes));
    for (char c : s) {
        if (c == '\0') continue;
        clean.push_back(c);
        if (clean.size() >= max_bytes) break;
    }
    put32(out, static_cast<std::uint32_t>(clean.size()));
    out.insert(out.end(), clean.begin(), clean.end());
}
inline std::optional<std::string> read_str(std::span<const byte>& p, std::size_t max_bytes = 255) {
    if (p.size() < 4) return std::nullopt;
    const std::uint32_t n = static_cast<std::uint32_t>(p[0]) |
                            (static_cast<std::uint32_t>(p[1]) << 8) |
                            (static_cast<std::uint32_t>(p[2]) << 16) |
                            (static_cast<std::uint32_t>(p[3]) << 24);
    if (n > max_bytes || p.size() < 4 + n) return std::nullopt;
    std::string out(reinterpret_cast<const char*>(p.data() + 4), n);
    p = p.subspan(4 + n);
    return out;
}
} // namespace detail

inline Bytes ack_ok() { return {1}; }
inline Bytes ack_err(std::uint16_t code = 1) {
    Bytes p{0}; detail::put16(p, code); return p;
}

inline Bytes encode_guild_info(const dfo::Store::GuildRecord& g,
                               const std::vector<dfo::Store::GuildContentRecord>& contents,
                               byte my_grade = 0,
                               std::uint16_t recommend_channel = 1) {
    Bytes p;
    detail::put_str(p, g.name, 49);
    p.push_back(g.level);
    p.push_back(g.sub_level);
    detail::put16(p, 50); // max members
    p.push_back(5);       // max grade
    detail::put_str(p, g.notice, 255);
    p.push_back(my_grade);
    p.push_back(0); // has emblem
    p.push_back(0); // flag31
    detail::put32(p, g.mark);
    detail::put32(p, g.fund);
    detail::put_str(p, g.promote_msg, 255);
    detail::put16(p, recommend_channel);
    detail::put_str(p, g.master_name, 49);
    static constexpr std::array<const char*, 6> default_grades = {
        "Master", "SubMaster", "Officer", "Member", "Newbie", "Guest"
    };
    for (int i = 0; i < 6; ++i) detail::put32(p, i == 0 ? 0xffffffffu : (i == 1 ? 0x0000ffffu : 0u));
    for (int i = 0; i < 6; ++i) detail::put_str(p, default_grades[i], 32);
    const auto n = static_cast<byte>(std::min<std::size_t>(contents.size(), 255));
    p.push_back(n);
    for (std::size_t i = 0; i < n; ++i) {
        p.push_back(contents[i].content_type);
        detail::put32(p, contents[i].content_id);
        p.push_back(contents[i].flag);
        detail::put32(p, static_cast<std::uint32_t>(contents[i].expire_unix));
    }
    detail::put32(p, g.mileage);
    p.push_back(g.join_mode);
    detail::put32(p, g.exp);
    detail::put32(p, g.exp_max);
    return p;
}

// ACK 67/79/139/140/141 (verified 2.38.8.22 handler 0x14536fd50):
// ok=0 returns immediately; ok=1 reads u32 guild_id, optional (str name + u16)
// for cmd 67/140, u16 member_count (0 safe), and trailing u32 for cmd 140/141.
inline Bytes encode_guild_member_list_ack(std::uint32_t guild_id,
                                          std::string_view guild_name,
                                          bool include_header,
                                          bool include_tail = false) {
    Bytes p{1};
    detail::put32(p, guild_id);
    if (include_header) {
        detail::put_str(p, guild_name, 30);
        detail::put16(p, 0);
    }
    detail::put16(p, 0); // safe member count = 0 (avoids unverified row stride)
    if (include_tail) {
        detail::put32(p, 0);
    }
    return p;
}

inline Bytes encode_guild_member_list_ack(const std::vector<dfo::Store::GuildMemberRecord>& members) {
    if (members.empty()) return ack_err(1);
    return encode_guild_member_list_ack(members.front().guild_id, "", true, false);
}

inline Bytes encode_guild_cargo_noti(std::uint32_t capacity, const std::vector<dfo::NativeInventoryItem>& items) {
    Bytes p;
    detail::put32(p, capacity);
    const auto n = static_cast<std::uint16_t>(std::min<std::size_t>(items.size(), 256));
    detail::put16(p, n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto row = native_inventory::ordinary_record({
            static_cast<std::uint16_t>(items[i].slot),
            items[i].template_id,
            items[i].data,
            items[i].durability
        });
        p.insert(p.end(), row.begin(), row.end());
    }
    return p;
}

inline Bytes encode_join_guild_info_empty() {
    return {0};
}

inline Bytes encode_guild_coin_noti(std::uint32_t coins) {
    Bytes p;
    detail::put32(p, coins);
    return p;
}

inline Bytes encode_guild_notice_noti(std::string_view notice) {
    Bytes p;
    detail::put_str(p, notice, 255);
    return p;
}

inline Bytes encode_guild_rename_noti(std::string_view name) {
    Bytes p;
    detail::put_str(p, name, 49);
    return p;
}

inline Bytes encode_guild_member_memo_noti(std::string_view char_name, std::string_view memo) {
    Bytes p;
    detail::put_str(p, char_name, 20);
    detail::put_str(p, memo, 64);
    return p;
}

inline Bytes encode_guild_secede_noti(std::uint32_t guild_id, std::uint32_t char_id, byte reason,
                                      std::string_view guild_name, std::string_view char_name) {
    Bytes p;
    detail::put32(p, guild_id);
    detail::put32(p, char_id);
    p.push_back(reason);
    detail::put_str(p, guild_name, 49);
    detail::put_str(p, char_name, 20);
    return p;
}

inline Bytes encode_guild_ranking_empty_ack() {
    Bytes p{1};
    p.push_back(0); // count = 0
    detail::put16(p, 0);
    detail::put16(p, 0);
    return p;
}

inline Bytes encode_guild_search_ack(const std::vector<dfo::Store::GuildRecord>& guilds) {
    Bytes p{1};
    const auto n = static_cast<std::uint16_t>(std::min<std::size_t>(guilds.size(), 50));
    detail::put16(p, n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto& g = guilds[i];
        detail::put32(p, g.id);
        detail::put_str(p, g.name, 49);
        detail::put_str(p, g.master_name, 20);
        p.push_back(g.level);
        detail::put32(p, g.exp);
        detail::put32(p, g.fund);
    }
    return p;
}

} // namespace dfo115::native_guild
