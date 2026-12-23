#pragma once
// Active Events & Event Gift system for 115US local service.
// Safe permanent local events (FP Express 115, Three Buff 89, Daily Gift 320, etc.)
// Verified handlers: NOTI 108 (0x145785650), NOTI 559 (0x144e35530), CMD 680/681.
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace dfo115::native_events {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;

inline constexpr std::uint16_t event_fatigue_express = 115;
inline constexpr std::uint16_t event_three_buff = 89;
inline constexpr std::uint16_t event_daily_gift = 320;

struct ActiveEventEntry {
    std::uint16_t event_id{};
    std::uint32_t start_unix{};
    std::uint32_t end_unix{};
};

struct EventInitParam {
    std::uint16_t event_id{};
    std::array<std::uint32_t, 12> params{};
};

struct EventCommand {
    std::uint32_t event_id{};
    std::vector<std::uint32_t> args;
};

struct UseStackableActionRequest {
    std::uint16_t slot{};
    byte list{};
    std::uint32_t arg0{};
    std::uint32_t action_type{};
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
inline void put16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v)); out.push_back(static_cast<byte>(v >> 8));
}
inline void put32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
} // namespace detail

inline const std::vector<ActiveEventEntry>& default_active_events() {
    static const std::vector<ActiveEventEntry> list = {
        {event_three_buff,      1700000000u, 2000000000u},
        {event_fatigue_express, 1700000000u, 2000000000u},
        {event_daily_gift,      1700000000u, 2000000000u},
    };
    return list;
}

inline std::optional<EventCommand> decode_event_command(std::span<const byte> p) {
    if (p.size() < 4) return std::nullopt;
    EventCommand c;
    c.event_id = detail::u32(p, 0);
    const std::size_t n = (p.size() - 4) / 4;
    for (std::size_t i = 0; i < n && i < 16; ++i) {
        c.args.push_back(detail::u32(p, 4 + i * 4));
    }
    return c;
}

inline Bytes encode_event_action_success(std::uint32_t event_id, const std::array<std::uint32_t, 10>& params = {}) {
    Bytes p{1};
    detail::put32(p, event_id);
    for (const auto v : params) detail::put32(p, v);
    return p;
}

inline Bytes encode_event_refusal(std::uint16_t err = 1) {
    Bytes p{0};
    detail::put16(p, err);
    return p;
}

inline std::optional<UseStackableActionRequest> decode_use_stackable_action(std::span<const byte> p) {
    if (p.size() < 11) return std::nullopt;
    return UseStackableActionRequest{
        detail::u16(p, 0),
        p[2],
        detail::u32(p, 3),
        detail::u32(p, 7)
    };
}

inline Bytes encode_use_stackable_action_success(const UseStackableActionRequest& r) {
    Bytes p{1};
    detail::put16(p, r.slot);
    p.push_back(r.list);
    detail::put32(p, r.action_type);
    return p;
}

// Safe empty/initial event gift update (NOTI 559)
inline Bytes encode_event_gift_update_empty() {
    Bytes p;
    detail::put16(p, 0);
    return p;
}

// Safe active event list (NOTI 108 — compact count=0 or entries)
inline Bytes encode_active_events(std::span<const ActiveEventEntry> entries,
                                  std::span<const EventInitParam> params = {}) {
    Bytes p;
    const auto n = static_cast<std::uint16_t>(std::min<std::size_t>(entries.size(), 255));
    detail::put16(p, n);
    for (std::size_t i = 0; i < n; ++i) {
        detail::put16(p, entries[i].event_id);
        detail::put32(p, entries[i].start_unix);
        detail::put32(p, entries[i].end_unix);
    }
    const auto np = static_cast<byte>(std::min<std::size_t>(params.size(), 255));
    p.push_back(np);
    for (std::size_t i = 0; i < np; ++i) {
        detail::put16(p, params[i].event_id);
        for (const auto v : params[i].params) detail::put32(p, v);
    }
    return p;
}

} // namespace dfo115::native_events
