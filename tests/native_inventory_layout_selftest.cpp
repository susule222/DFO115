#include "../src/native_inventory_layout.hpp"
#include <algorithm>
#include <iostream>

namespace ni = dfo115::native_inventory;
namespace {
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
template<class F> void reject(F fn) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("invalid inventory accepted");
}
}
int main() {
    try {
        require(ni::normal_bag() == ni::Bytes(5, 0), "empty ordinary bag body");
        // Deliberately synthetic encoder unit-test bytes. Not a game item grant.
        const ni::OrdinaryItem fixture{0x1234, 0x78563412, 0x44332211, 0x6655};
        const auto row = ni::ordinary_record(fixture);
        const std::array<ni::byte, 13> prefix{
            0x34,0x12,0x12,0x34,0x56,0x78,0x11,0x22,0x33,0x44,0,0x55,0x66};
        require(row.size() == 181 && std::equal(prefix.begin(),prefix.end(),row.begin()),
                "current 115 row width and little-endian field offsets");
        require(std::all_of(row.begin()+13,row.end(),[](auto b){return b==0;}),
                "unimplemented ordinary attributes remain zero");
        const std::array one{fixture};
        const auto body = ni::normal_bag(one, 16);
        require(body.size()==186 && body[0]==0 && body[1]==16 && body[2]==0 &&
                body[3]==1 && body[4]==0 && std::equal(row.begin(),row.end(),body.begin()+5),
                "space0 count, expansion and no row trailers");
        require(ni::normal_bag({}, 8) == ni::Bytes({0,8,0,0,0}), "expansion is not item count");
        auto bad=fixture; bad.slot=0; reject([&]{ni::ordinary_record(bad);});
        bad=fixture; bad.slot=0x8000; reject([&]{ni::ordinary_record(bad);});
        bad=fixture; bad.template_id=0; reject([&]{ni::ordinary_record(bad);});
        const std::array duplicate{fixture,fixture}; reject([&]{ni::normal_bag(duplicate);});
        reject([]{ni::normal_bag({},1);});
        const std::vector<ni::OrdinaryItem> excessive(ni::max_rows+1,fixture);
        reject([&]{ni::normal_bag(excessive);});
        std::cout << "native_inventory_layout_selftest PASS: 115 static-layout only; no client acceptance\n";
        return 0;
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
