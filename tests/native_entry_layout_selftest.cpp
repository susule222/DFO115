#include "../src/native_entry_layout.hpp"
#include <algorithm>
#include <iostream>
#include <span>

namespace ne = dfo115::native_entry;
namespace {
void require(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
template<class F> void reject(F fn) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("entry candidate accepted invalid state");
}
std::uint32_t u32(std::span<const ne::byte> p, std::size_t off) {
    return static_cast<std::uint32_t>(p[off]) | (static_cast<std::uint32_t>(p[off+1])<<8) |
        (static_cast<std::uint32_t>(p[off+2])<<16) | (static_cast<std::uint32_t>(p[off+3])<<24);
}
std::uint16_t u16(std::span<const ne::byte> p, std::size_t off) {
    return static_cast<std::uint16_t>(static_cast<unsigned>(p[off]) | (static_cast<unsigned>(p[off+1])<<8));
}
}
int main(int argc, char** argv) {
    try {
        if (argc != 1 && !(argc == 2 && std::string_view(argv[1]) == "--self-test"))
            throw std::runtime_error("usage: native_entry_layout_selftest [--self-test]");
        const ne::State s{"LabSlayer9",3,0x12345678,38,0,561,234};
        const auto select=ne::select_success(s);
        require(select.size()==240 && select[0]==1, "ACK4 body width");
        require(u32(select,1)==0 && u32(select,5)==s.created_time && u16(select,9)==s.actor,
                "ACK4 identity and time offsets");
        require(u16(select,11)==0 && u16(select,13)==156 && u16(select,15)==0 && select[17]==0,
                "ACK4 fatigue and no-premium fields");
        require(u32(select,18)==0 && u32(select,202)==0 && u32(select,222)==0,
                "ACK4 cash overflow WorldKind (not town)");
        for(std::size_t off=22;off<202;off+=6)
            require(u16(select,off)==0xffff && u32(select,off+2)==0,"ACK4 empty quest sentinel");
        require(std::all_of(select.begin()+226,select.end(),[](auto b){return b==0;}),"ACK4 empty tail");
        auto with_tut=s; with_tut.completed_tutorials={1,2,30,31,36};
        const auto select_tut=ne::select_success(with_tut);
        require(select_tut.size()==245 && select_tut[226]==0 && select_tut[227]==5 &&
                select_tut[228]==1 && select_tut[229]==2 && select_tut[230]==30 &&
                select_tut[231]==31 && select_tut[232]==36,"ACK4 completed tutorials");
        auto with_ctr=s; with_ctr.active_contracts={{std::uint8_t{118},2592000ull}};
        const auto select_ctr=ne::select_success(with_ctr);
        require(select_ctr.size()==249 && select_ctr[17]==1 && select_ctr[18]==118 &&
                u32(select_ctr,19)==2592000u && u32(select_ctr,23)==0u,"ACK4 active contracts");
        auto bad_tut=s; bad_tut.completed_tutorials={101};
        reject([&]{(void)ne::select_success(bad_tut);});
        const auto actor=ne::actor_basic(s);
        require(actor.size()==307+s.name.size(),"2.38 mode0 width");
        require(actor[0]==0 && u16(actor,1)==1 && actor[3]==1 && actor[4]==1,"mode0 context");
        require(std::all_of(actor.begin()+5,actor.begin()+165,[](auto b){return b==0;}),"raw160 zero candidate prefix");
        require(u16(actor,165)==s.actor && u32(actor,167)==s.name.size(),"2.38 actor identity cursor");
        require(std::equal(s.name.begin(),s.name.end(),actor.begin()+171),"2.38 actor name cursor");
        const auto after=171+s.name.size();
        require(actor[after]==0 && actor[after+1]==0 && actor[after+2]==1,"male Slayer level1");
        require(std::all_of(actor.begin()+after+3,actor.end(),[](auto b){return b==0;}),"unknown fields remain zero not V224 sentinels");
        const ne::Bytes town_expected{0x26,0,0,0,0,0,0,0,1,0,3,0,0x31,2,0xea,0,0,1,1};
        require(ne::town_entry(s)==town_expected,"documented old one-actor town vector");
        auto alternate=s; alternate.actor=65534; alternate.town=65535; alternate.area=65535;
        alternate.x=65535; alternate.y=65535; alternate.name="A";
        require(ne::actor_basic(alternate).size()==308,"single-character name width");
        require(u16(ne::select_success(alternate),9)==65534 && u16(ne::actor_basic(alternate),165)==65534 &&
                u16(ne::town_entry(alternate),10)==65534,"all packets bind same scene actor");
        require(u32(ne::town_entry(alternate),0)==65535 && u32(ne::town_entry(alternate),4)==65535,
                "town and area full explicit fields");
        for(unsigned which=0;which<6;++which){
            auto bad=s;
            if(which==0)bad.actor=0;
            if(which==1)bad.actor=0xffff;
            if(which==2)bad.name="";
            if(which==3)bad.name="bad_name";
            if(which==4)bad.town=65536;
            if(which==5)bad.area=65536;
            reject([&]{(void)ne::select_success(bad);});
            reject([&]{(void)ne::actor_basic(bad);});
            reject([&]{(void)ne::town_entry(bad);});
        }
        std::cout << R"({"self_test":true,"select_body_bytes":240,"actor_fixed_bytes":307,"town_body_bytes":19,"reference_client":"2.38.2.34","native_115_layout_verified":false,"unknown_mode0_fields_are_zero":true,"target_execution":false})" << '\n';
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
