#pragma once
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
