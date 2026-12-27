#pragma once
#include "native_progression.hpp"
// Source-bound unadvanced male Slayer Lv1, read from original115 Script.pvf.
// See evidence/native-basic-swordman-source.json; not a universal character table.
// Skill shortcuts, SP/TP growth, inventory rewards and combat are not fabricated.
#include "native_stats_layout.hpp"
#include "native_skills_layout.hpp"
namespace dfo115::native_baseline {
inline constexpr char source_sha256[]="1b6dc08c1490ae1e15cd2edd4ae91ac72ad4c3952098e99fe8b35a26984e6403";
inline native_stats::Stats slayer_level1_stats(){
    native_stats::Stats s{};
    // Original115 native decoder converts these wire tenths with base_percent100.
    s.hp=5200;s.mp=4800;s.core={1015,1015,985,985};
    s.element={0,0,200,-200};s.inventory=480000;
    s.regeneration={0,500};s.movement=8500;s.attack_casting={8500,7000};
    s.recovery_jump={6000,4300};s.weight=500000;s.base_percent=100;s.extra=0;
    return s;
}
// character/swordman/swordman.chr [growtype 1], pre-advancement only.
// Keep tenths until the native decoder. Always start from the level-one
// sheet, never from an already leveled or equipment-modified record.
inline native_stats::Stats slayer_unadvanced_stats(unsigned level){
    if(level<1||level>115)throw std::runtime_error("unsupported growth level");
    const int n=static_cast<int>(level)-1;
    auto s=slayer_level1_stats();
    s.hp+=550u*static_cast<unsigned>(n);
    s.mp+=350u*static_cast<unsigned>(n);
    constexpr std::array<int,4> per{58,58,52,52};
    for(std::size_t i=0;i<per.size();++i){
        const int v=static_cast<int>(s.core[i])+n*per[i];
        s.core[i]=static_cast<std::uint16_t>(v>65535?65535:v);
    }
    s.inventory+=3000*n;
    s.regeneration[1]=static_cast<std::int16_t>(std::min(30000,static_cast<int>(s.regeneration[1])+25*n));
    s.recovery_jump[0]=static_cast<std::int16_t>(std::min(30000,static_cast<int>(s.recovery_jump[0])+15*n));
    return s;
}
inline native_stats::Stats character_stats_for_job(std::uint8_t job,std::uint8_t grow_type,unsigned level){
    if(level<1||level>115)throw std::runtime_error("unsupported growth level");
    auto s=slayer_unadvanced_stats(level);
    if(job==0&&grow_type==0)return s;
    struct JobMult { std::uint16_t hp,mp,str,vit,intl,spr; };
    // Archetype multipliers (per-cent, 100 = baseline Male Slayer) for all 18 base jobs (0..17):
    // 0:MSlayer, 1:FFighter, 2:MGunner, 3:FMage, 4:MPriest, 5:FGunner, 6:Thief, 7:MMage,
    // 8:MFighter, 9:FSlayer, 10:Creator, 11:DarkKnight, 12:Knight, 13:Lancer, 14:FPriest,
    // 15:Agent, 16:Archer, 17:Extra.
    constexpr std::array<JobMult,18> kExactMults{{
        {100,100,100,100,100,100}, // 0: MSlayer
        {102, 98,104,102, 96, 96}, // 1: FFighter
        { 95,110,100, 95,104,102}, // 2: MGunner
        { 88,128, 84, 88,118,116}, // 3: FMage
        {106,118, 94,108,106,118}, // 4: MPriest
        { 94,112,100, 94,106,104}, // 5: FGunner
        { 92,108,104, 92,102, 96}, // 6: Thief
        { 88,128, 84, 88,118,116}, // 7: MMage
        {106, 96,106,106, 94, 94}, // 8: MFighter
        { 98,104,102, 98,100, 98}, // 9: FSlayer
        { 92,126, 88, 92,118,114}, // 10: Creator
        {102,102,104,102,102, 98}, // 11: Dark Knight
        {108,102,104,108, 98,100}, // 12: Knight
        {102,104,104,102, 98, 96}, // 13: Demonic Lancer
        {106,120, 92,108,108,120}, // 14: FPriest
        { 98,106,104, 98,100, 98}, // 15: Agent
        { 92,116, 98, 92,112,106}, // 16: Archer
        {100,104,102,100,102,100}  // 17: Extra
    }};
    const auto& jm = kExactMults[job < kExactMults.size() ? job : 0u];
    const unsigned adv = grow_type & 0x0fu;
    const unsigned awak = grow_type >> 4u;
    unsigned grow_pct = 100u;
    if (adv > 0u) grow_pct += 5u;
    if (awak == 1u) grow_pct += 10u;
    else if (awak == 2u) grow_pct += 16u;
    else if (awak >= 3u) grow_pct += 24u;
    auto scale_u32 = [](std::uint32_t v, unsigned m, unsigned g) -> std::uint32_t {
        const std::uint64_t r = (static_cast<std::uint64_t>(v) * m / 100ULL) * g / 100ULL;
        return static_cast<std::uint32_t>(std::min<std::uint64_t>(r, 0xffffffffULL));
    };
    auto scale_u16 = [](std::uint16_t v, unsigned m, unsigned g) -> std::uint16_t {
        const std::uint64_t r = (static_cast<std::uint64_t>(v) * m / 100ULL) * g / 100ULL;
        return static_cast<std::uint16_t>(std::min<std::uint64_t>(r, 65535ULL));
    };
    s.hp = scale_u32(s.hp, jm.hp, grow_pct);
    s.mp = scale_u32(s.mp, jm.mp, grow_pct);
    s.core[0] = scale_u16(s.core[0], jm.str, grow_pct);
    s.core[1] = scale_u16(s.core[1], jm.vit, grow_pct);
    s.core[2] = scale_u16(s.core[2], jm.intl, grow_pct);
    s.core[3] = scale_u16(s.core[3], jm.spr, grow_pct);
    return s;
}
inline std::vector<native_skills::Skill> slayer_level1_skills(){
    constexpr std::array<std::int32_t,24> cells{179,7,1,174,1,1,169,1,1,46,1,1,190,1,1,5,1,1,511,1,1,452,1,1};
    return native_skills::initial_skill_rows(cells);
}
inline native_skills::Bytes slayer_skill_info(){
    std::array<native_skills::Tree,2> trees{};
    trees[0].skills=slayer_level1_skills();trees[1].skills=trees[0].skills;
    return native_skills::skill_info(1,trees);
}
}
