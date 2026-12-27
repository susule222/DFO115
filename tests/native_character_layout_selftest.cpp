#include "../src/native_character_layout.hpp"
#include <array>
#include <iostream>

namespace nc = dfo115::native_character;
namespace {
void require(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
template<class F> void reject(F fn) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("invalid character input accepted");
}
nc::Bytes named(std::string_view name) {
    nc::Bytes out; nc::detail::name(out, name); return out;
}
nc::Bytes creation(std::string_view name, std::size_t options = 12) {
    nc::Bytes out{0}; nc::detail::name(out, name);
    const auto start = out.size(); out.resize(start + options, 0); out[start + 6] = 255;
    return out;
}
}
int main(int argc, char** argv) {
    try {
        if (argc != 1 && !(argc == 2 && std::string_view(argv[1]) == "--self-test"))
            throw std::runtime_error("usage: native_character_layout_selftest [--self-test]");
        const nc::Bytes expected_empty{2,1,1,16,0,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0};
        nc::Bytes observed=creation("LabSlayer9");observed[5+10+8]=1;observed.resize(32,0);
        require(nc::observed_basic_options(nc::create_request(observed)),"actual115 ordinary create options rejected");
        observed[5+10+8]=0;require(!nc::observed_basic_options(nc::create_request(observed)),"unobserved creation profile accepted");
        require(nc::roster({}) == expected_empty, "empty roster exact vector");
        const std::array<nc::Row, 2> rows{{{0,"Abc123",1,0,0,12345u},{1,"Second",1,0,0,0u}}};
        const auto wire = nc::roster(rows);
        require(wire.size() == 25 + 2 * (111 + 6), "2.38 fixed row width");
        require(wire[13] == 2 && wire[14] == 0, "roster count");
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto start = 15 + i * (111 + 6);
            require(wire[start] == i && wire[start + 1] == 0, "slot position");
            require(wire[start + 2] == 6 && wire[start + 3] == 0, "name length");
            const auto after_name = start + 6 + 6;
            require(wire[after_name + 1] == 0 && wire[after_name + 2] == 0 && wire[after_name + 3] == 1,
                    "male Slayer base level");
            require(wire[after_name + 6] == 0, "empty equipment");
            const auto fame_off = start + 111 + 6 - 24;
            const auto fame_val = static_cast<std::uint32_t>(wire[fame_off]) |
                                  (static_cast<std::uint32_t>(wire[fame_off + 1]) << 8) |
                                  (static_cast<std::uint32_t>(wire[fame_off + 2]) << 16) |
                                  (static_cast<std::uint32_t>(wire[fame_off + 3]) << 24);
            require(fame_val == rows[i].fame, "2.38 roster fame at [char_info+0x6b4]");
            require(wire[start + 111 + 6 - 8] == 156 && wire[start + 111 + 6 - 7] == 0,
                    "2.38 fatigue offset");
        }
        std::vector<nc::Row> full;
        for (std::uint16_t i = 0; i < 16; ++i) full.push_back({i,"Lab" + std::to_string(i)});
        require(nc::roster(full)[13] == 16, "full capacity");
        full.push_back({16,"Overflow"}); reject([&]{(void)nc::roster(full);});
        reject([]{const std::array<nc::Row,1> a{{{1,"Bad"}}};(void)nc::roster(a);});
        for (const std::string name : {"", "bad_name", "bad name", "abcdefghijklmnopqrstu", "\xc3\xa9"})
            reject([&]{(void)nc::create_success(0,name);});
        reject([]{(void)nc::create_success(16,"Fine");});
        auto p = named("Lab123");
        require(nc::name_request(p) == "Lab123", "unpadded name");
        p.resize(16,0); require(nc::name_request(p) == "Lab123", "padded name");
        auto corrupt=p; corrupt.back()=1; reject([&]{(void)nc::name_request(corrupt);});
        for (std::size_t n=0; n<10; ++n) reject([&]{(void)nc::name_request(std::span<const nc::byte>(p).first(n));});
        auto excess=named("A"); excess.resize(excess.size()+16,0); reject([&]{(void)nc::name_request(excess);});
        auto huge=nc::Bytes{255,255,255,255}; reject([&]{(void)nc::name_request(huge);});
        auto c=creation("Lab123"); c[5+6+10]=4; c[5+6+11]=7;
        c.resize((c.size()+7)/8*8,0);
        auto decoded=nc::create_request(c);
        require(decoded.profession==0 && decoded.name=="Lab123" && decoded.options.size()==12 &&
                decoded.options[10]==4 && decoded.options[11]==7 && !decoded.option_count_ambiguous,
                "creation raw options preserved");
        for (std::size_t n=0; n<21; ++n) reject([&]{(void)nc::create_request(std::span<const nc::byte>(c).first(n));});
        auto old=creation("Old",10); require(nc::create_request(old).options.size()==10,"ten option source form");
        auto ambiguous=creation("Old",12); require(nc::create_request(ambiguous).option_count_ambiguous,"padding ambiguity exposed");
        auto bad=c; bad[0]=1; reject([&]{(void)nc::create_request(bad);});
        bad=c; bad[5+6+6]=0; reject([&]{(void)nc::create_request(bad);});
        bad=c; bad.back()=1; reject([&]{(void)nc::create_request(bad);});
        bad=c; bad.resize(bad.size()+8,0); reject([&]{(void)nc::create_request(bad);});
        const nc::Bytes receipt{1,2,0,3,0,0,0,'A','b','3'};
        require(nc::create_success(2,"Ab3")==receipt,"create receipt uses roster slot");
        std::cout << R"({"self_test":true,"empty_roster_bytes":25,"row_fixed_bytes":111,"capacity":16,"male_slayer_only":true,"native_115_layout_verified":false,"target_execution":false})" << '\n';
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
