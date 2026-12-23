#include "../src/native_inventory_use_layout.hpp"
#include <iostream>

namespace nu=dfo115::native_inventory_use;
namespace {
void require(bool ok,const char* why) { if(!ok) throw std::runtime_error(why); }
template<class F> void rejects(F f) {
    try { f(); } catch(const std::runtime_error&) { return; }
    throw std::runtime_error("invalid shape accepted");
}
}
int main() {
    try {
        // Synthetic bytes from recovered field order, NOT a live capture.
        const nu::Bytes plain{65,0,0,0x78,0x56,0x34,0x12,0xe8,3,0,0,0,0,0,0};
        const auto r=nu::decode_exact(plain);
        require(r.slot==65 && r.space==0 && r.token==0x12345678 &&
                r.template_id==1000 && r.tail==0,"CMD44 offsets");
        const nu::Bytes expected{1,65,0,0,0x78,0x56,0x34,0x12,0xe8,3,0,0};
        require(nu::success_ack(r)==expected,"ACK44 exact 12-byte echo");
        auto padded=plain; padded.push_back(0);
        require(nu::decode_zero_padded(padded).token==r.token,"zero-pad adapter");
        for(std::size_t n=0;n<15;++n)
            rejects([&]{nu::decode_exact(std::span<const nu::byte>(plain).first(n));});
        rejects([&]{nu::decode_exact(padded);});
        rejects([&]{nu::decode_zero_padded(plain);});
        padded[15]=1; rejects([&]{nu::decode_zero_padded(padded);});
        padded.push_back(0); rejects([&]{nu::decode_zero_padded(padded);});
        auto b=r; b.space=3; rejects([&]{nu::success_ack(b);});
        b=r; b.slot=0; rejects([&]{nu::success_ack(b);});
        b=r; b.slot=0x8000; rejects([&]{nu::success_ack(b);});
        b=r; b.template_id=0; rejects([&]{nu::success_ack(b);});
        b=r; b.template_id=0xffffffffU; rejects([&]{nu::success_ack(b);});
        b=r; b.tail=1; rejects([&]{nu::success_ack(b);});
        b=r; b.token=0; require(nu::success_ack(b)[4]==0,"opaque zero token preserved");
        b=r; b.token=0xffffffffU; require(nu::success_ack(b)[7]==0xff,"opaque high token preserved");
        auto unknown=plain; unknown[2]=42; unknown[11]=7;
        const auto u=nu::decode_exact(unknown);
        require(u.space==42 && u.tail==7,"decode preserves unsupported shape");
        rejects([&]{nu::validate_ordinary_shape(u);});

        nu::ItemRecord record{};
        record[0]=14;record[2]=0xa0;record[3]=0x28; //10400
        // Arbitrary synthetic opaque data retained, NOT valid game attributes.
        for(std::size_t n=6;n<record.size();++n) record[n]=static_cast<nu::byte>(n);
        const auto worn=nu::worn_coat10400_update(record);
        require(worn.size()==184 && worn[0]==3 && worn[1]==1 && worn[2]==0,
                "NOTI14 one coat body width/prefix");
        require(std::equal(record.begin(),record.end(),worn.begin()+3),"complete row preservation");
        auto wrong=record;wrong[0]=15;rejects([&]{nu::worn_coat10400_update(wrong);});
        wrong=record;wrong[3]=0;rejects([&]{nu::worn_coat10400_update(wrong);});
        require(!nu::live_enabled,"pure layout not live feature");
        std::cout << "native_inventory_use_layout_selftest PASS: static shapes only; no heal/wear authority or live acceptance\n";
        return 0;
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
