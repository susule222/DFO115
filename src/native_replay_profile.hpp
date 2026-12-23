#pragma once
#include "native_progression.hpp"
#include "native_prologue_layout.hpp"

namespace dfo115::native_prologue::bootstrap {
// Stable scenario slots, not a client-supplied XP value. APCs, script objects
// and loot are deliberately absent. Keep the order of the 7115 PVF maps.
inline constexpr std::array<std::uint32_t,3> m27{62969,62969,62969},m28{62965,62965,62970};
inline constexpr std::array<std::uint32_t,5> m29{62969,62969,62969,62972,62972},m30{62971,62965,62966,62967,62968};
inline constexpr std::array<std::span<const std::uint32_t>,4> rosters{m27,m28,m29,m30};
static_assert(rosters.size()==rooms.size());

// 115US monster/monsterexp.tbl: level 1 -> 30. The four maps spawn
// level 1 even for template 62972. No inferred VIP/party/Boss modifiers.
inline constexpr byte spawn_level=1;
inline constexpr int base_xp=30,level2_threshold=native_progression::thresholds[0],level3_threshold=native_progression::thresholds[1];
// character/exptable.tbl uses cumulative thresholds. The QA balance belongs
// to an explicitly staged replay only; it is never a new-character default.
inline constexpr int qa_credit=900;
inline constexpr byte replay_level(int total){
    return native_progression::from_total(total).level;
}
inline constexpr auto spawn_count=[]{
    int count=0;
    for(const auto& room:rosters)count+=static_cast<int>(room.size());
    return count;
}();
static_assert(spawn_level==1 && spawn_count==16 && spawn_count*base_xp<level2_threshold);
// NOTI37, 2.38.8.22, solo Lv1/2 only. The reader at 1453becc0 uses
// level + absolute XP, not a per-kill delta. No bonus rows or SP changes.
// 25-byte prefix, six u32 bonuses, u8 count, two u32, local u32 + 8B,
// three u32. Only a replay with zero SP/TP uses this profile.
inline std::array<byte,82> solo_experience(int total){
    constexpr int earned_max=spawn_count*base_xp;
    static_assert(earned_max<qa_credit && qa_credit+earned_max<level3_threshold);
    if(total<0||total%base_xp||(total>earned_max&&(total<qa_credit||total>qa_credit+earned_max)))
        throw std::runtime_error("invalid base replay XP");
    std::array<byte,82> body{};
    body[0]=replay_level(total);
    for(unsigned i=0;i<8;++i)
        body[1+i]=static_cast<byte>(static_cast<std::uint64_t>(total)>>(8*i));
    return body;
}
inline std::uint16_t first_uid(byte x){
    if(x>=rosters.size())throw std::runtime_error("unknown replay room");
    std::size_t total=0;
    for(std::size_t i=0;i<x;++i)total+=rosters[i].size();
    return static_cast<std::uint16_t>(total);
}
}
