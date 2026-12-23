#include "../src/native_inventory_move_layout.hpp"
#include <iostream>
#include <vector>
using namespace dfo115::native_inventory_move;
template<class F> void rejects(F f) {
    try { f(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("expected rejection");
}
void check(bool v) { if (!v) throw std::runtime_error("check failed"); }
int main() {
    try {
        const std::array<byte, 32> raw{0,65,0,0xe8,3,0,0,0,0,0,0,0,66,0,
            0,0,0,0,0,0,0,0,0xff,0xff,0xff,0xff,0,0,0,0,0,0};
        auto r = decode_request(raw); validate_empty_bag_move(r);
        check(r.source_slot == 65 && r.destination_slot == 66 && r.source_template == 1000);
        check(r.count == 0 && r.selection == 0xffffffffu);
        const std::array<byte, 12> expected{1,0,65,0,0,0,0,0,0,66,0,0};
        check(success_ack(r) == expected);
        check(success_ack(decode_request(std::span<const byte>(raw).first(29))) == expected);
        auto reversed=r;std::swap(reversed.source_slot,reversed.destination_slot);std::swap(reversed.source_template,reversed.destination_template);
        const std::array<byte,12> reverse_ack{1,0,66,0,0,0,0,0,0,65,0,0};
        check(success_ack(reversed)==reverse_ack);
        check(owned_move(reversed).occupied==65&&owned_move(reversed).empty==66);
        check(owned_move(r).occupied==65&&owned_move(r).empty==66);
        auto neither=r;neither.source_template=0;rejects([&]{(void)owned_move(neither);});
        auto both=r;both.destination_template=1000;rejects([&]{(void)owned_move(both);});
        for (std::size_t n = 0; n < 40; ++n) {
            if (n == 29 || n == 32) continue;
            rejects([&] { (void)decode_request(std::vector<byte>(n)); });
        }
        for (std::size_t i = 29; i < 32; ++i) {
            auto b = raw; b[i] = 1; rejects([&] { (void)decode_request(b); });
        }
        for (const std::size_t i : {0u,7u,11u,14u,18u,22u,26u,27u,28u}) {
            auto b = raw; b[i] ^= 1;
            auto unsupported = decode_request(b); // decode is independent of policy
            rejects([&] { validate_empty_bag_move(unsupported); });
            rejects([&] { (void)success_ack(unsupported); });
        }
        for (const std::uint16_t slot : {std::uint16_t{0},std::uint16_t{64},std::uint16_t{105},std::uint16_t{65535}}) {
            auto b = r; b.source_slot = slot; rejects([&] { validate_empty_bag_move(b); });
            b = r; b.destination_slot = slot; rejects([&] { validate_empty_bag_move(b); });
        }
        auto b = r; b.destination_slot = b.source_slot;
        rejects([&] { validate_empty_bag_move(b); });
        b = r; b.source_template = 10400; rejects([&] { validate_empty_bag_move(b); });
        b = r; b.source_slot = 104; b.destination_slot = 65; validate_empty_bag_move(b);
        check(success_ack(b)[2] == 104 && success_ack(b)[9] == 65);
        std::cout << "native_inventory_move_layout_selftest PASS (static layout only)\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
