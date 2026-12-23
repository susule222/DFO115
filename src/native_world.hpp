#pragma once
// World & town area transitions for DFO 2.38.8.22 (Seria's Room, Elvenguard,
// Guild Hideout, and all 38 seriaroomwarpinfo.etc destinations).
// Pure codecs & PVF-grounded area geometry; no sockets or DB inside this header.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace dfo115::native_world {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;

struct Rect { int x, y, w, h; };
struct Point { std::uint16_t x, y; };
struct TownReturn { std::uint32_t town, area; std::uint16_t x, y; };

struct AreaDef {
    std::uint32_t town{};
    std::uint32_t area{};
    bool is_seria_room{};
    Point default_spawn{};
    std::vector<Rect> walkable;
};

struct AreaChangeRequest {
    std::uint32_t town{};
    std::uint32_t area{};
    std::uint16_t x{};
    std::uint16_t y{};
    byte flag{};
    std::uint32_t prev_town{};
    std::uint16_t prev_area{};
    std::array<byte, 2> tail_flags{};
};

struct AuraTeleportRequest {
    std::uint32_t target_actor_id{};
    std::uint32_t target_npc_id{};
    std::uint32_t town{};
    byte area{};
    std::uint16_t x{};
    std::uint16_t y{};
    byte mode{};
};

namespace detail {
inline std::uint16_t u16(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint16_t>(static_cast<unsigned>(p[off]) |
                                     (static_cast<unsigned>(p[off + 1]) << 8));
}
inline std::uint32_t u32(std::span<const byte> p, std::size_t off) {
    return static_cast<std::uint32_t>(p[off]) |
           (static_cast<std::uint32_t>(p[off + 1]) << 8) |
           (static_cast<std::uint32_t>(p[off + 2]) << 16) |
           (static_cast<std::uint32_t>(p[off + 3]) << 24);
}
inline void put32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
inline bool all_zero(std::span<const byte> p) {
    return std::all_of(p.begin(), p.end(), [](byte b) { return b == 0; });
}
} // namespace detail

inline constexpr bool is_seria_warp_tail(byte b) { return b == 5 || b == 6; }

inline std::optional<AreaChangeRequest> decode_area_change(std::span<const byte> p) {
    if (p.size() < 21 || p.size() > 32) return std::nullopt;
    if (p.size() > 21 && (p.size() - 21) >= 8 && !detail::all_zero(p.subspan(21))) return std::nullopt;
    AreaChangeRequest r;
    r.town = detail::u32(p, 0);
    r.area = detail::u32(p, 4);
    r.x = detail::u16(p, 8);
    r.y = detail::u16(p, 10);
    r.flag = p[12];
    r.prev_town = detail::u32(p, 13);
    r.prev_area = detail::u16(p, 17);
    r.tail_flags[0] = p[19];
    r.tail_flags[1] = p[20];
    if (r.town == 0 || r.town > 65535 || r.area > 65535) return std::nullopt;
    return r;
}

inline Bytes encode_area_change_success() { return {1}; }
inline Bytes encode_area_change_failure(std::uint16_t code, std::uint32_t town, std::uint32_t area) {
    Bytes p{0, static_cast<byte>(code), static_cast<byte>(code >> 8)};
    detail::put32(p, town);
    detail::put32(p, area);
    return p;
}

// ACK 1418 (0x58a, verified 2.38.8.22 at 0x145378150): u8(1) + u32le(return_town)
inline Bytes encode_seria_return_town_ack(std::uint32_t town) {
    Bytes p{1};
    detail::put32(p, town);
    return p;
}

inline std::optional<AuraTeleportRequest> decode_aura_teleport(std::span<const byte> p) {
    if (p.size() < 18 || p.size() > 32) return std::nullopt;
    AuraTeleportRequest r;
    r.target_actor_id = detail::u32(p, 0);
    r.target_npc_id = detail::u32(p, 4);
    r.town = detail::u32(p, 8);
    r.area = p[12];
    r.x = detail::u16(p, 13);
    r.y = detail::u16(p, 15);
    r.mode = p[17];
    if (r.town == 0 || r.town > 65535) return std::nullopt;
    return r;
}

inline Bytes encode_aura_teleport_success() { return {1}; }

// PVF-verified core areas (from world.generated.json / seriaroomwarpinfo.etc)
inline const std::vector<AreaDef>& core_areas() {
    static const std::vector<AreaDef> areas = {
        // Elvenguard (town 38, area 0)
        {38, 0, false, {561, 234}, {
            {10, 196, 2670, 142}, {1362, 332, 89, 33}, {2265, 133, 109, 80},
            {1418, 163, 210, 80}, {2193, 149, 210, 80}, {571, 172, 210, 80}, {2573, 191, 109, 80}
        }},
        // Seria's Room (town 38, area 1 — new_seria_room.map)
        {38, 1, true, {559, 230}, {
            {468, 144, 155, 220}, {398, 162, 73, 190}, {620, 144, 95, 210},
            {190, 216, 240, 130}, {711, 224, 270, 125}, {795, 225, 180, 50}
        }},
        // Grand Flores Dungeon Gate (town 38, area 2)
        {38, 2, false, {900, 250}, {{32, 197, 1080, 150}}},
        // Hendon Myre bridge (town 38, area 3)
        {38, 3, false, {260, 200}, {{61, 184, 1060, 160}, {207, 165, 120, 30}}},
        // Valley of the Fallen Souls (town 38, area 6)
        {38, 6, false, {260, 220}, {{16, 138, 900, 170}, {199, 193, 700, 150}}},
        // Guild Hideout (town 8, area 0 — guildagit_w.map)
        {8, 0, false, {520, 280}, {
            {105, 180, 540, 290}, {405, 166, 230, 120}, {834, 361, 260, 120},
            {1180, 290, 150, 180}, {28, 320, 140, 150}, {641, 210, 550, 260}
        }},
        // Silver Crown Seria's Room (town 1, area 0)
        {1, 0, true, {559, 230}, {
            {468, 144, 155, 220}, {398, 162, 73, 190}, {620, 144, 95, 210},
            {190, 216, 240, 130}, {711, 224, 270, 125}, {795, 225, 180, 50}
        }},
    };
    return areas;
}

inline const AreaDef* find_area(std::uint32_t town, std::uint32_t area) {
    for (const auto& a : core_areas()) {
        if (a.town == town && a.area == area) return &a;
    }
    return nullptr;
}

// 38 destinations from PVF etc/seriaroom/seriaroomwarpinfo.etc
inline std::optional<TownReturn> seria_warp_target(std::uint32_t town) {
    static constexpr std::array<TownReturn, 38> table{{
        {6, 0, 836, 163},   {9, 0, 215, 210},   {11, 0, 2012, 220}, {14, 0, 321, 212},
        {17, 1, 1320, 190}, {18, 3, 194, 190},  {19, 1, 780, 179},  {20, 1, 780, 179},
        {22, 1, 929, 220},  {30, 1, 699, 229},  {31, 1, 1841, 219}, {32, 3, 704, 208},
        {39, 0, 582, 177},  {40, 0, 470, 180},  {41, 1, 200, 110},  {42, 0, 143, 214},
        {43, 0, 1177, 482}, {46, 0, 573, 87},   {54, 1, 1026, 472}, {60, 1, 1275, 168},
        {68, 1, 589, 152},  {70, 1, 1320, 190}, {80, 0, 1242, 220}, {92, 0, 811, 180},
        {93, 0, 811, 180},  {97, 0, 58, 337},   {130, 0, 370, 155}, {131, 0, 805, 190},
        {132, 0, 370, 155}, {133, 0, 370, 155}, {137, 0, 515, 165}, {139, 0, 770, 240},
        {140, 0, 730, 210}, {142, 0, 252, 280}, {143, 1, 786, 195}, {146, 1, 636, 250},
        {150, 0, 485, 60},  {156, 0, 400, 280},
    }};
    for (const auto& entry : table) {
        if (entry.town == town) return entry;
    }
    return std::nullopt;
}

inline bool is_seria_room(std::uint32_t town, std::uint32_t area) {
    if (const auto* a = find_area(town, area)) return a->is_seria_room;
    // Many towns place Seria's Room at area 1 (or 0 for Silver Crown)
    return false;
}

inline bool rect_contains(const Rect& r, int x, int y) {
    return x >= r.x && y >= r.y && x <= r.x + r.w && y <= r.y + r.h;
}

inline bool in_walkable(const AreaDef& a, int x, int y) {
    return std::any_of(a.walkable.begin(), a.walkable.end(), [&](const Rect& r) {
        return rect_contains(r, x, y);
    });
}

inline Point clamp_to_area(std::uint32_t town, std::uint32_t area, std::uint16_t x, std::uint16_t y) {
    const auto* def = find_area(town, area);
    if (!def || def->walkable.empty()) {
        return {static_cast<std::uint16_t>(std::min<int>(x, 4096)),
                static_cast<std::uint16_t>(std::min<int>(y, 4096))};
    }
    if (in_walkable(*def, x, y)) return {x, y};
    int best_x = def->default_spawn.x;
    int best_y = def->default_spawn.y;
    long long best_d2 = std::numeric_limits<long long>::max();
    for (const auto& r : def->walkable) {
        const int cx = std::clamp<int>(x, r.x, r.x + r.w);
        const int cy = std::clamp<int>(y, r.y, r.y + r.h);
        const long long dx = cx - static_cast<int>(x);
        const long long dy = cy - static_cast<int>(y);
        const long long d2 = dx * dx + dy * dy;
        if (d2 < best_d2) { best_d2 = d2; best_x = cx; best_y = cy; }
    }
    return {static_cast<std::uint16_t>(best_x), static_cast<std::uint16_t>(best_y)};
}

inline bool is_valid_move(std::uint32_t town, std::uint32_t area, int x, int y, bool allow_unknown_town) {
    if (x < 0 || x > 4096 || y < 0 || y > 4096) return false;
    if (const auto* def = find_area(town, area)) {
        return in_walkable(*def, x, y);
    }
    return allow_unknown_town;
}

} // namespace dfo115::native_world
