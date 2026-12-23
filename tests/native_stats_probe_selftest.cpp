#include "../src/native_stats_probe.hpp"
#include <iostream>
#include <map>
using namespace dfo115::native_stats_probe;
static void check(bool b){if(!b)throw std::runtime_error("stats probe test");}
int main(){
    std::map<Address,std::uint8_t> mem;
    auto put=[&](Address a,std::uint64_t v,int n){for(int i=0;i<n;++i)mem[a+static_cast<Address>(i)]=static_cast<std::uint8_t>(v>>(8*i));};
    auto p32=[&](Address a,std::uint32_t v){put(a,(v+4u)^0x1f2a025cu,4);};
    auto p64=[&](Address a,std::uint64_t v){put(a,(v+8u)^0x1f2a015c4bfa2b1cULL,8);};
    auto pf=[&](Address a,float v){p32(a,std::bit_cast<std::uint32_t>(v));};
    auto read=[&](Address a,std::span<std::uint8_t> out){for(std::size_t i=0;i<out.size();++i){auto it=mem.find(a+i);if(it==mem.end())return false;out[i]=it->second;}return true;};
    constexpr Address actor=0x100000,vt=0x200000,c=0x300000,b=actor+0x4850;
    put(0x14f20e720,c,8);put(0x14f20e728,actor+0x30,8);put(c+8,1,4);put(actor,vt,8);
    for(auto e:std::array<std::array<Address,2>,6>{{{0x1320,0x145d08f40},{0xbc8,0x145d0e740},{0xca0,0x145d0f8e0},{0xbd0,0x145d0e7e0},{0xca8,0x145d0f950},{0x12d0,0x145dc6a30}}})put(vt+e[0],e[1],8);
    put(0x14e8bda50,0,4);p64(actor+0x5488,500);p32(actor+0x5498,400);
    p64(actor+0x23a8,520);p32(actor+0x23e8,480);p32(actor+0x10e50,5200);p32(actor+0x10e58,4800);put(actor+0x10d60,0,4);
    p64(b,520);p32(b+0x40,480);p64(b+0x48,0);p32(b+0x58,0);pf(b+0x60,0);pf(b+0x68,0);pf(b+0x30,0);
    for(int i=0;i<4;++i){pf(b+0x10+8*static_cast<Address>(i),1);pf(b+0x70+8*static_cast<Address>(i),1);}
    auto s=snapshot(read,0x140000000);check(s.actor==actor&&s.current_hp==500&&s.current_mp==400&&s.max_hp==520&&s.max_mp==480&&s.raw_hp==5200);
    pf(b+0x10,2);pf(b+0x60,.5f);p64(b+0x48,10);pf(b+0x30,.5f);pf(b+0x70,2);p32(b+0x58,40);pf(b+0x68,.25f);
    s=snapshot(read,0x140000000);check(s.max_hp==787&&s.max_mp==1250);
    pf(b+0x70,std::numeric_limits<float>::quiet_NaN());bool rejected=false;try{(void)snapshot(read,0x140000000);}catch(const std::runtime_error&){rejected=true;}check(rejected);
    pf(b+0x70,1);put(vt+0x1320,1,8);rejected=false;try{(void)snapshot(read,0x140000000);}catch(const std::runtime_error&){rejected=true;}check(rejected);
    check(decode32((480u+4)^0x1f2a025cu)==480);check(decode64((520ULL+8)^0x1f2a015c4bfa2b1cULL)==520);
    std::cout<<"native stats probe: read-only decoder, max formulas and fail-closed guards PASS\n";
}
