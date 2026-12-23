#include "../src/native_equipment_layout.hpp"
#include <iostream>
using namespace dfo115::native_equipment;
void check(bool v) { if (!v) throw std::runtime_error("check failed"); }
template<class F> void reject(F f) {
    try { f(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("missing rejection");
}
int main() {
    try {
        const std::array<byte,32> wear{0,9,0,0xa0,0x28,0,0,1,0,0,0,3,14,0,
            0,0,0,0,0,0,0,0,0xff,0xff,0xff,0xff,0,0,0,0,0,0};
        auto r=decode_request(wear);
        check(validate_coat10400_exchange(r).direction==Direction::wear);
        const std::array<byte,12> ack{1,0,9,0,1,0,0,0,3,14,0,0};
        check(dfo115::native_equipment::success_ack(r)==ack);
        r.source_template=0; r.destination_template=10400;
        check(validate_coat10400_exchange(r).direction==Direction::unwear);
        check(dfo115::native_equipment::success_ack(r)==ack); // native operation swaps occupied endpoints
        for (const auto slot:{8,49,65}) {
            auto v=r; v.source_slot=static_cast<std::uint16_t>(slot);
            reject([&]{ (void)dfo115::native_equipment::success_ack(v); });
        }
        auto bad=r; bad.source_space=3; bad.destination_space=0;
        reject([&]{ (void)dfo115::native_equipment::success_ack(bad); });
        bad=r; bad.count=0; reject([&]{ (void)dfo115::native_equipment::success_ack(bad); });
        bad=r; bad.source_template=10400; reject([&]{ (void)dfo115::native_equipment::success_ack(bad); });
        bad=r; bad.destination_slot=15; reject([&]{ (void)dfo115::native_equipment::success_ack(bad); });
        for (unsigned i=0;i<3;++i) { bad=r; bad.flags[i]=1;
            reject([&]{ (void)dfo115::native_equipment::success_ack(bad); }); }
        bad=r; bad.extra=1; reject([&]{ (void)dfo115::native_equipment::success_ack(bad); });
        bad=r; bad.selection=0; reject([&]{ (void)dfo115::native_equipment::success_ack(bad); });
        auto p=wear; p[31]=1; reject([&]{ (void)decode_request(p); });
        const auto clear=clear_coat14_update();
        check(clear.size()==184 && clear[0]==3 && clear[1]==1 && clear[3]==14);
        for(std::size_t i=0;i<clear.size();++i) {
            const byte expected=i==0?3:i==1?1:i==3?14:(i>=5&&i<9)?0xff:0;
            check(clear[i]==expected);
        }
        std::cout<<"native_equipment_layout_selftest PASS (static-only candidate)\n";
        return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
}
