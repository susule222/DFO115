#pragma once
// 2.38.8.22 original readers. Offline layout builders only: scalar semantics
// and original-client admission must be verified before wiring any live send.
#include "native_prologue_layout.hpp"
#include <vector>

namespace dfo115::native_prologue::bootstrap {
namespace detail {
struct Writer {
    std::vector<byte> bytes;
    void u8(byte value){bytes.push_back(value);}
    void u16(std::uint16_t value){u8(static_cast<byte>(value));u8(static_cast<byte>(value>>8));}
    void u32(std::uint32_t value){u16(static_cast<std::uint16_t>(value));u16(static_cast<std::uint16_t>(value>>16));}
    template<std::size_t N> std::array<byte,N> take()const{
        if(bytes.size()!=N)throw std::logic_error("original prologue frame size drift");
        std::array<byte,N> out{};
        for(std::size_t i=0;i<N;++i)out[i]=bytes[i];
        return out;
    }
};
}

// Only the local solo branch (F0=F1=0) and empty optional lists. Names
// follow the ordered reader table in evidence/prologue115-first-room-reference.md.
struct SoloSelectFields {
    byte f2;
    std::uint32_t b,d;
    std::uint16_t h,i;
    std::uint32_t j;
    bool k;
    std::uint32_t l;
    std::uint16_t m;
};
inline std::array<byte,36> select_fields(const SoloSelectFields& s){
    if(s.l>1)throw std::runtime_error("NOTI27 normalized field L invalid");
    detail::Writer w;
    w.u8(0);w.u8(0);w.u8(s.f2);w.u32(0);w.u32(s.b);w.u8(0);w.u32(s.d);
    w.u8(0);w.u8(0);w.u8(0);w.u16(s.h);w.u16(s.i);w.u32(s.j);w.u8(s.k?1:0);
    w.u32(s.l);w.u16(s.m);w.u8(0);w.u8(0);
    return w.take<36>();
}

// Normal solo 7115, no optional outer maze rows or special mode init.
// Offsets are the reader offsets with both list lengths zero.
struct DungeonFields {
    byte difficulty;
    std::uint16_t at5;
    std::array<byte,6> at7;
    std::uint16_t at14,at16;
    byte at18;
    std::array<byte,6> at23;
    byte at30;
    std::uint16_t at31,at33,at35;
    std::uint32_t at37;
};
inline std::array<byte,41> dungeon_fields(const DungeonFields& s){
    detail::Writer w;
    w.u32(slayer_route);w.u8(s.difficulty);w.u16(s.at5);
    for(const auto v:s.at7)w.u8(v);
    w.u8(0);w.u16(s.at14);w.u16(s.at16);w.u8(s.at18);
    w.u32(0xffffffffu); // skip the unrelated special initialization branch
    for(const auto v:s.at23)w.u8(v);
    w.u8(0);w.u8(s.at30);w.u16(s.at31);w.u16(s.at33);w.u16(s.at35);w.u32(s.at37);
    return w.take<41>();
}

struct FirstRoomMonsterFields {
    std::uint16_t runtime_id,at0;
    byte at13;
    bool at14,at15;
    std::int8_t at16;
    std::uint32_t at17;
    bool at21;
};
template<std::size_t N> struct FreshRoomFields {
    byte variant;
    std::uint32_t seed;
    byte at7,at8;
    std::uint32_t at9;
    std::array<byte,18> entry_parameters;
    byte room_mode;
    std::array<FirstRoomMonsterFields,N> monsters;
    byte ancillary_flag;
};
using FirstRoomFields=FreshRoomFields<3>;
inline constexpr std::size_t monster_width=22, first_room_width=41+3*monster_width;
// Source order: evidence/pvf-native-prologue-room-5312{7,8,9}.json and
// 53130.json. The two APCs of 53129 are not monster ordinals, and scripted
// objects of 53130 are not evidence for granting a dungeon clear.
inline constexpr std::array<std::uint32_t,3> m27{62969,62969,62969},m28{62965,62965,62970};
inline constexpr std::array<std::uint32_t,5> m29{62969,62969,62969,62972,62972},m30{62971,62965,62966,62967,62968};
inline constexpr std::array<std::span<const std::uint32_t>,4> rosters{m27,m28,m29,m30};
static_assert(rosters.size()==rooms.size());
inline std::uint16_t first_uid(byte x){
    if(x>=rosters.size())throw std::runtime_error("unknown replay room");
    std::size_t total=0;
    for(std::size_t i=0;i<x;++i)total+=rosters[i].size();
    return static_cast<std::uint16_t>(total);
}
template<std::size_t N>
inline std::array<byte,41+N*monster_width> solo_map_fields(const FreshRoomFields<N>& s,byte x){
    if(x>=rosters.size()||N!=rosters[x].size())throw std::runtime_error("unknown prologue room profile");
    if((s.room_mode!=1&&s.room_mode!=2)||s.variant!=0)
        throw std::runtime_error("NOTI29 requires ordinary variant and fresh mode");
    detail::Writer w;
    w.u8(rooms[x].x);w.u8(rooms[x].y);w.u8(s.variant);w.u32(s.seed);w.u8(s.at7);w.u8(s.at8);w.u32(s.at9);
    for(const auto v:s.entry_parameters)w.u8(v);
    w.u8(s.room_mode);w.u32(rooms[x].map);w.u8(static_cast<byte>(s.monsters.size()));
    for(std::size_t i=0;i<s.monsters.size();++i){
        const auto& row=s.monsters[i];
        for(std::size_t j=0;j<i;++j)if(s.monsters[j].runtime_id==row.runtime_id)
            throw std::runtime_error("NOTI29 duplicate room runtime ID");
        // Ordinal, template and level from the selected map; coordinates
        // come from the source ordinal on the client, not from a wire guess.
        w.u16(row.at0);w.u32(static_cast<std::uint32_t>(i));w.u16(row.runtime_id);
        w.u32(rosters[x][i]);w.u8(1);w.u8(row.at13);w.u8(row.at14?1:0);w.u8(row.at15?1:0);
        w.u8(static_cast<byte>(row.at16));w.u32(row.at17);w.u8(row.at21?1:0);
    }
    w.u8(0);w.u8(s.ancillary_flag);w.u8(0);w.u8(0xff);
    return w.take<41+N*monster_width>();
}
inline std::array<byte,first_room_width> first_room_fields(const FirstRoomFields& s){
    return solo_map_fields(s,0);
}
// Original NOTI3 reads count, then actor u16 and state u8. Unlike a town
// roster slot, actor is the same scene key used by both NOTI2 records.
inline std::array<byte,4> solo_dungeon_state(std::int64_t actor){
    if(actor<=0||actor>=65535)throw std::runtime_error("invalid replay actor");
    return {1,static_cast<byte>(actor),static_cast<byte>(actor>>8),4};
}
inline bool next_right_step(byte current,std::span<const byte> body){
    // 2.38.8.22 sendMoveMapPacket: x,y, 2 DWORDs, special direction flag,
    // per-player metrics and entry parameters. Do not reflect client values.
    return current<rooms.size()-1 && body.size()==160 && body[0]==current+1 &&
           body[1]==0 && body[10]==0 && body.back()==0;
}
}
