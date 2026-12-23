#include "../src/native_item_effects.hpp"
#include <bit>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace fx = dfo115::native_item_effects;
static void check(bool b) { if (!b) throw std::runtime_error("item effects assertion"); }
template<class F> static void rejected(F fn) {
    try { fn(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("invalid input accepted");
}
int main() {
    std::uint32_t seed=0;
    check(fx::quality_random_step(seed)==1012484U && seed==0xa70427dfU);
    check(fx::quality_random_step(seed)==1716955679U && seed==0xc21f1c8aU);
    check(fx::quality_random_step(seed)==1792309082U && seed==0xaf5aad71U);
    const auto x = fx::male_slayer_lv1_neutral_initial_profile();
    check(x.hp == 1310 && x.mp == 1179);
    const auto nude=fx::male_slayer_lv1_town_fixture(false);
    const auto coat=fx::male_slayer_lv1_town_fixture(true);
    check(nude.vitality==101&&nude.spirit==98&&nude.physical_defense==505&&nude.magical_defense==490);
    check(coat.vitality==102&&coat.spirit==98&&coat.physical_defense==547&&coat.magical_defense==490);
    check(coat.maxima.hp==1321&&coat.maxima.mp==1179);
    // Exact protected-float payloads decoded from r18 PID480, not rounded UI.
    check(std::bit_cast<std::uint32_t>(x.hp_factor) == 1075926212U);
    check(std::bit_cast<std::uint32_t>(x.mp_factor) == 1075663629U);
    check(fx::pve_core_factor(0,15,500)==1);
    check(fx::pve_core_factor(-100,15,500)==1);
    rejected([]{fx::pve_core_factor(101,15,0);});
    rejected([]{fx::pve_core_factor(std::numeric_limits<float>::quiet_NaN(),15,500);});
    check(fx::defense_from_decoded_components(505,1,1,1)==505);
    check(fx::defense_from_decoded_components(-10,1,1,1)==0);
    check(fx::defense_from_decoded_components(100,1.5f,1,1)==150);
    rejected([]{fx::defense_from_decoded_components(1,std::numeric_limits<float>::infinity(),1,1);});
    check(!fx::general_equipment_formula_verified && !fx::strawberry_use_ready);
    check(fx::strawberry_cooldown_active(123,123));
    check(fx::strawberry_cooldown_active(123,10122));
    check(!fx::strawberry_cooldown_active(123,10123));
    check(!fx::strawberry_cooldown_active(123,UINT64_MAX));
    rejected([]{fx::strawberry_cooldown_active(123,122);});
    check(fx::strawberry_cumulative_recovery(0)==0);
    check(fx::strawberry_cumulative_recovery(16)==0);
    check(fx::strawberry_cumulative_recovery(17)==1);
    check(fx::strawberry_cumulative_recovery(500)==30);
    check(fx::strawberry_cumulative_recovery(999)==59);
    check(fx::strawberry_cumulative_recovery(1000)==60);
    check(fx::strawberry_cumulative_recovery(UINT64_MAX)==60);
    check(fx::strawberry_hp_after_tick(1300,1310,0,500)==1310);
    check(fx::strawberry_hp_after_tick(1310,1310,500,1000)==1310);
    check(fx::strawberry_hp_after_tick(100,1310,500,1000)==130);
    check(fx::strawberry_hp_after_tick(100,1310,1000,1000)==100);
    rejected([]{fx::strawberry_hp_after_tick(100,1310,501,500);});
    rejected([]{fx::strawberry_hp_after_tick(1311,1310,0,1000);});
    std::int64_t hp=100;
    for(std::uint64_t t=1;t<=1000;++t) hp=fx::strawberry_hp_after_tick(hp,1310,t-1,t);
    check(hp==160); // partition-independent, never +60 on every server tick.
    std::cout << "PASS native_item_effects source-bound profile and defense primitives\n";
}
