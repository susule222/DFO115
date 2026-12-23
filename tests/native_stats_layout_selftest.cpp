#include "../src/native_stats_layout.hpp"
#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace dfo115::native_stats;
static void check(bool v) { if (!v) throw std::runtime_error("stats layout selftest"); }
static std::uint32_t u32(const std::vector<std::uint8_t>& p, std::size_t i) {
    return p.at(i) | (std::uint32_t(p.at(i+1))<<8) | (std::uint32_t(p.at(i+2))<<16) | (std::uint32_t(p.at(i+3))<<24);
}
int main() {
    // Synthetic mixed-sign wire vector for offsets; NOT the PVF baseline fixture.
    Stats s; s.hp=5200;s.mp=4800;s.core={1015,1015,985,985};
    s.element={0,0,-200,200};s.status[18]=-7;s.inventory=48000;
    s.regeneration={0,50};s.movement=850;s.attack_casting={850,700};
    s.recovery_jump={600,430};s.weight=50000;s.base_percent=100;s.extra=1.25f;
    auto p=packed(s);check(p.size()==91);check(u32(p,0)==5200&&u32(p,4)==4800);
    check(p[8]==0xf7&&p[9]==3&&p[0x14]==0x38&&p[0x15]==0xff);
    check(p[0x3c]==0xf9&&p[0x3d]==0xff&&u32(p,0x3e)==48000);
    check(p[0x44]==50&&u32(p,0x46)==850&&p[0x4a]==0x52&&p[0x4b]==3);
    check(p[0x4c]==0xbc&&p[0x4d]==2&&p[0x4e]==0x58&&p[0x4f]==2);
    check(p[0x50]==0xae&&p[0x51]==1&&u32(p,0x52)==50000);
    check(p[0x56]==100&&u32(p,0x57)==0x3fa00000);
    Entry e;e.actor=0x1234;e.experience=0x0102030405060708ULL;e.stats=s;
    auto b=actor_addition(e);check(b.size()==509&&b[0]==1&&b[1]==1&&b[2]==0);
    check(b[3]==1&&b[4]==1);check(std::all_of(b.begin()+5,b.begin()+255,[](auto x){return x==0;}));
    check(b[255]==0x34&&b[256]==0x12&&u32(b,257)==0x05060708&&u32(b,261)==0x01020304);
    check(u32(b,265)==91&&std::equal(p.begin(),p.end(),b.begin()+269));
    check(b[386]==0xff);check(std::all_of(b.begin()+360,b.begin()+386,[](auto x){return x==0;}));
    check(std::all_of(b.begin()+387,b.end(),[](auto x){return x==0;}));
    for(auto actor : {0,65535}) { e.actor=static_cast<std::uint16_t>(actor);bool threw=false;try{(void)actor_addition(e);}catch(const std::invalid_argument&){threw=true;}check(threw); }
    s.extra=std::numeric_limits<float>::quiet_NaN();bool threw=false;try{(void)packed(s);}catch(const std::invalid_argument&){threw=true;}check(threw);
    std::cout << "native stats layout: 115 packed91 mode1-509 offsets PASS\n";
}
