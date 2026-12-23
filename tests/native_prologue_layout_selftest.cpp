#include "../src/native_prologue_layout.hpp"
#include "../src/native_prologue_bootstrap.hpp"
#include <iostream>

namespace p=dfo115::native_prologue;
namespace b=p::bootstrap;
static void require(bool test){if(!test)throw std::runtime_error("native prologue scope assertion");}
template<class Fn> static void rejects(Fn fn){try{fn();}catch(const std::runtime_error&){return;}throw std::runtime_error("expected invalid original prologue layout");}
static void bootstrap_layout(){
    // Distinct canaries prove shape/ordering, not plausible live scalars.
    b::SoloSelectFields select{2,0x13121110,0x17161514,0x1918,0x1b1a,0x1f1e1d1c,true,1,0x3332};
    constexpr std::array<p::byte,36> want_select{
        0,0,2,0,0,0,0,0x10,0x11,0x12,0x13,0,0x14,0x15,0x16,0x17,0,0,0,
        0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f,1,1,0,0,0,0x32,0x33,0,0};
    require(b::select_fields(select)==want_select);
    select.l=2;rejects([&]{(void)b::select_fields(select);});

    const b::DungeonFields dungeon{4,0x0605,{7,8,9,10,11,12},0x0f0e,0x1110,18,
        {23,24,25,26,27,28},30,0x201f,0x2221,0x2423,0x28272625};
    constexpr std::array<p::byte,41> want_dungeon{0xcb,0x1b,0,0,4,5,6,7,8,9,10,11,12,0,14,15,16,17,18,
        255,255,255,255,23,24,25,26,27,28,0,30,31,32,33,34,35,36,37,38,39,40};
    require(b::dungeon_fields(dungeon)==want_dungeon);

    b::FirstRoomFields room{0,0x44332211,7,8,0x99123456,{},1,{{
        {0x0103,0x1112,0x13,true,false,-1,0x21222324,false},
        {0x0104,0x2122,0x14,false,true,-2,0x25262728,true},
        {0x0105,0x3132,0x15,false,false,0,100,false}}},0x82};
    for(std::size_t i=0;i<room.entry_parameters.size();++i)room.entry_parameters[i]=static_cast<p::byte>(i+0x30);
    const auto actual=b::first_room_fields(room);
    constexpr std::array<p::byte,37> header{0,0,0,0x11,0x22,0x33,0x44,7,8,0x56,0x34,0x12,0x99,
        0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x40,0x41,
        1,0x87,0xcf,0,0,3};
    for(std::size_t i=0;i<header.size();++i)require(actual[i]==header[i]);
    constexpr std::array<p::byte,22> first_row{0x12,0x11,0,0,0,0,3,1,0xf9,0xf5,0,0,1,0x13,1,0,0xff,0x24,0x23,0x22,0x21,0};
    for(std::size_t i=0;i<first_row.size();++i)require(actual[37+i]==first_row[i]);
    require(actual[61]==1&&actual[83]==2&&actual[103]==0&&actual[104]==0x82&&actual[105]==0&&actual[106]==255);
    room.monsters.back().runtime_id=room.monsters.front().runtime_id;
    rejects([&]{(void)b::first_room_fields(room);});
    room.monsters.back().runtime_id=0x0105;room.room_mode=0;
    rejects([&]{(void)b::first_room_fields(room);});
}
int main(){
    constexpr std::array<p::byte,8> gate{0xcb,0x1b,0,0,0,0,0,0},town{};
    require(p::decode_gate(gate)==7115&&p::is_supported_tutorial_gate(gate));
    require(p::decode_gate(town)==0&&!p::is_supported_tutorial_gate(town));
    const std::array<p::byte,8> high{0xcb,0x1b,0x01,0x80,0,0,0,0};
    require(p::decode_gate(high)==0x80011bcbu&&!p::is_supported_tutorial_gate(high));
    auto invalid=gate;invalid[7]=1;
    rejects([&]{(void)p::decode_gate(invalid);});
    rejects([&]{(void)p::decode_gate(std::span(gate).first(4));});
    auto select=std::array<p::byte,32>{0xcb,0x1b,0,0,0,0,0,3,0x7b};
    select[25]=0x41;
    auto request=p::decode_select(select);
    require(request.route==7115&&request.entry_mode==3&&request.native_tail.front()==0x7b&&request.native_tail.back()==0x41);
    select[26]=1;rejects([&]{(void)p::decode_select(select);});
    rejects([&]{(void)p::decode_select(std::span(select).first(26));});
    static_assert(p::return_town==38&&p::return_area==0&&p::return_x==1677&&p::return_y==222);
    static_assert(!p::intro_after_dungeon&&p::no_fatigue);
    for(p::byte x=0;x<4;++x){const auto r=p::room_at(x,0);require(r&&r->map==53127u+x&&r->boss==(x==3));}
    require(!p::room_at(4,0)&&!p::room_at(0,1)&&!p::room_at(255,0));
    bootstrap_layout();
    std::cout<<"PASS native_prologue_layout original request checks and offline first-room field offsets\n";
}
