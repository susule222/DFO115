#include "../src/native_inventory_layout.hpp"
#include <algorithm>
#include <iostream>

// Current-PVF identity and restrictions are checked by
// tools/inventory115_candidate_fixtures.py, not inferred from this constant.
// No grant/persistence/network/client side effects. Display test only.
int main() {
    namespace ni = dfo115::native_inventory;
    try {
        const std::array items{ni::OrdinaryItem{65,1000,1,0}};
        const auto body=ni::normal_bag(items);
        const std::array<ni::byte,15> prefix{0,0,0,1,0,65,0,0xe8,3,0,0,1,0,0,0};
        if(body.size()!=186 || !std::equal(prefix.begin(),prefix.end(),body.begin()) ||
           !std::all_of(body.begin()+15,body.end(),[](auto v){return v==0;}))
            throw std::runtime_error("PVF1000 display fixture differs from independent Python struct pack");
        const std::array dual_items{ni::OrdinaryItem{9,10400,0,60}, ni::OrdinaryItem{65,1000,1,0}};
        const auto dual=ni::normal_bag(dual_items);
        const std::array<ni::byte,18> dual_prefix{0,0,0,2,0,9,0,0xa0,0x28,0,0,0,0,0,0,0,60,0};
        if(dual.size()!=367 || !std::equal(dual_prefix.begin(),dual_prefix.end(),dual.begin()) ||
           !std::equal(body.begin()+5,body.end(),dual.begin()+186) ||
           !std::all_of(dual.begin()+18,dual.begin()+186,[](auto v){return v==0;}))
            throw std::runtime_error("two-row Data0 equipment display candidate mismatch");
        std::cout<<"native_inventory_pvf_fixture_selftest PASS: template1000 slot65 count1; not client acceptance\n";
        return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
}
