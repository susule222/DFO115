#pragma once
// Original 115US 2.38.8.22, ordinary unadvanced male Slayer ONLY.
// PVF tutorialflow.etc + swordman_m.dgn; gated work, not a live room simulator.
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>

namespace dfo115::native_prologue {
using byte=std::uint8_t;
inline constexpr std::string_view tutorialflow_sha256="ae3d9462cdefc38f2b4415d5a33fddc8738a78dc816b85306e69cc2f717a58d8";
inline constexpr std::string_view dungeon_sha256="1bd6bcb0a9434a10d28091b0a458d1c7c157060d29fa14b92c5161bcd3c5c918";
inline constexpr std::string_view intro="Video/Character/Charactor_intro_tuto/intro01_ghost_M.bk2";
inline constexpr bool intro_after_dungeon=false;
inline constexpr std::uint32_t slayer_route=7115;
inline constexpr std::uint32_t return_town=38, return_area=0;
inline constexpr std::uint16_t return_x=1677,return_y=222;
inline constexpr bool no_fatigue=true;
struct Room { byte x,y; std::uint32_t map; bool boss; };
inline constexpr std::array<Room,4> rooms{{{0,0,53127,false},{1,0,53128,false},{2,0,53129,false},{3,0,53130,true}}};

inline std::optional<Room> room_at(byte x,byte y) noexcept {
    if(y!=0||std::size_t(x)>=rooms.size())return std::nullopt;
    return rooms[x];
}

// Original entry sender 146dc9e50 selects the source route and sends CMD15
// before CMD16. The sibling fade path 146de0b9e→146e718e0 also writes a
// single u32. CAST5 slot1 zero-pads the scalar to eight bytes.
inline std::uint32_t decode_gate(std::span<const byte> body) {
    if(body.size()!=8||body[4]||body[5]||body[6]||body[7])throw std::runtime_error("CMD15 body or padding invalid");
    return std::uint32_t(body[0])|(std::uint32_t(body[1])<<8)|(std::uint32_t(body[2])<<16)|(std::uint32_t(body[3])<<24);
}

// Keep ordinary town gate(0) and unfamiliar/other-profession IDs separate.
// This is a shape/scope check, NOT role ownership, live admission or completion.
inline bool is_supported_tutorial_gate(std::span<const byte> body){return decode_gate(body)==slayer_route;}

struct SelectRequest {
    std::uint32_t route{};
    byte difficulty{};
    std::uint16_t entry_option{};
    byte entry_mode{};
    std::array<byte,18> native_tail{};
};

// Original 2.38.8.22 NOTI30 handler 1453a0330 consumes u32 at
// 1453a047e, then u8 at 1453a0498. Solo normal profile; NOT a dungeon clear.
inline constexpr std::array<byte,5> solo_loading_finished{0,0,0,0,0};

// The first-login caller uses 146e45140→146e45c99(CMD16). The common
// send branch ends at 146e46037 after 26 plaintext bytes; RC6 pads to32.
// Semantic names are limited to the first fields; preserve the tail for
// classification, not authorization. Do not copy the old 17-byte shape.
inline SelectRequest decode_select(std::span<const byte> body) {
    if(body.size()!=32)throw std::runtime_error("CMD16 padded size invalid");
    for(const auto p:body.subspan(26))if(p)throw std::runtime_error("CMD16 padding invalid");
    SelectRequest s{std::uint32_t(body[0])|(std::uint32_t(body[1])<<8)|(std::uint32_t(body[2])<<16)|(std::uint32_t(body[3])<<24),
        body[4],static_cast<std::uint16_t>(unsigned(body[5])|(unsigned(body[6])<<8)),body[7],{}};
    for(std::size_t i=0;i<s.native_tail.size();++i)s.native_tail[i]=body[i+8];
    return s;
}
}
