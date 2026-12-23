#include "../src/native_town_layout.hpp"
#include <array>
#include <iostream>
#include <string_view>

namespace nt = dfo115::native_town;
namespace {
void require(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
template<class F> void reject(F fn) {
    try { fn(); } catch(const std::runtime_error&) { return; }
    throw std::runtime_error("malformed native town body accepted");
}
}
int main(int argc, char** argv) {
    try {
        if (argc != 1 && !(argc == 2 && std::string_view(argv[1]) == "--self-test"))
            throw std::runtime_error("usage: native_town_layout_selftest [--self-test]");
        // Old 2.38 live09 documented plaintext, not fabricated from decoder.
        const std::array<nt::byte,8> move{0x31,0x02,0xea,0,5,100,0,0};
        const auto m=nt::decode_move(move);
        require(m.x==561 && m.y==234 && m.motion==5 && m.speed==100,"native live09 movement vector");
        for(std::size_t n=0;n<8;++n) reject([&]{(void)nt::decode_move(std::span<const nt::byte>(move).first(n));});
        auto bad_move=nt::Bytes(move.begin(),move.end());
        bad_move.push_back(0); reject([&]{(void)nt::decode_move(bad_move);});
        bad_move.resize(8);bad_move[7]=1;reject([&]{(void)nt::decode_move(bad_move);});
        const std::array<nt::byte,8> extremes{255,255,255,255,255,255,255,0};
        const auto raw=nt::decode_move(extremes);
        require(raw.x==65535 && raw.y==65535 && raw.motion==255 && raw.speed==65535,
                "wire fields preserved without fabricated semantic limits");
        std::array<nt::byte,16> tutorial{};
        tutorial[1]=100;tutorial[5]=1;
        auto t=nt::decode_tutorial_change(tutorial);
        require(t.index==100 && t.completed,"tutorial upper index and completion");
        tutorial[1]=0;tutorial[5]=0;t=nt::decode_tutorial_change(tutorial);
        require(t.index==0 && !t.completed,"tutorial clears reported bit");
        for(std::size_t n=0;n<16;++n)reject([&]{(void)nt::decode_tutorial_change(std::span<const nt::byte>(tutorial).first(n));});
        auto bad=tutorial;bad[0]=1;reject([&]{(void)nt::decode_tutorial_change(bad);});
        bad=tutorial;bad[1]=101;reject([&]{(void)nt::decode_tutorial_change(bad);});
        bad=tutorial;bad[2]=1;reject([&]{(void)nt::decode_tutorial_change(bad);});
        bad=tutorial;bad[5]=2;reject([&]{(void)nt::decode_tutorial_change(bad);});
        for(std::size_t off=6;off<16;++off){bad=tutorial;bad[off]=1;reject([&]{(void)nt::decode_tutorial_change(bad);});}
        nt::Bytes long_tutorial(tutorial.begin(),tutorial.end());long_tutorial.resize(32);
        reject([&]{(void)nt::decode_tutorial_change(long_tutorial);});
        require(nt::tutorial_saved_ack()==nt::Bytes{1,0},"tutorial success grants no rewards");
        std::cout << R"({"self_test":true,"tutorial_padded_bytes":16,"move_padded_bytes":8,"native_115_layout_verified":false,"implements_motion_623":false,"target_execution":false})" << '\n';
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
