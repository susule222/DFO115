#include "../src/game_request.hpp"
#include <iostream>
#include <string>
#include <string_view>

namespace gr = dfo115::game_request;
namespace gp = dfo115::game_preface;
namespace {
void require(bool value, const char* why) { if (!value) throw std::runtime_error(why); }
template<class F> void reject(F fn, const char* why) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error(why);
}
std::string hex(std::span<const gr::byte> bytes) {
    constexpr std::string_view chars = "0123456789abcdef";
    std::string out;
    for (const auto b : bytes) { out += chars[b >> 4]; out += chars[b & 15]; }
    return out;
}
gr::Bytes unhex(std::string_view value) {
    if (value.size() % 2) throw std::runtime_error("odd test hex");
    const auto nibble = [](char c) -> unsigned {
        if (c >= '0' && c <= '9') return static_cast<unsigned>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<unsigned>(c - 'a' + 10);
        throw std::runtime_error("bad test hex");
    };
    gr::Bytes out;
    for (std::size_t i = 0; i < value.size(); i += 2)
        out.push_back(static_cast<gr::byte>((nibble(value[i]) << 4) | nibble(value[i + 1])));
    return out;
}
}
int main(int argc, char** argv) {
    try {
        if (argc != 1 && !(argc == 2 && std::string_view(argv[1]) == "--self-test"))
            throw std::runtime_error("usage: dfo115_game_request_selftest [--self-test]");
        gp::Seed seed{};
        for (std::size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<gr::byte>(i % 127 + 1);
        // Independent Python encryption + table-based CRC generated this vector.
        const auto synthetic = unhex("0112061d000000c700000034122e276dc92bbe319d1fcc28d69a292432");
        const auto expected = unhex("000102030405060708090a0b0c0d0e0f");
        const auto decoded = gr::decode_precheck(seed, synthetic);
        require(decoded.supported && decoded.checksum_matches && decoded.id == 1554 &&
                decoded.sequence == 0x1234 && decoded.plain == expected, "independent precheck vector mismatch");

        // Read-only historical US100 frame_test.go fixture using public pattern keys.
        // Retained padding is not interpreted as fields or discarded.
        const auto historical = unhex("0112061d000000a4cd490b0000146454ff9e3d495038ea07a1ee5cc1bd");
        const auto old = gr::decode_precheck(seed, historical);
        require(old.supported && old.checksum_matches && old.sequence == 0 &&
                hex(old.plain) == "0500000070726f626500400b00000000", "historical fixed fixture mismatch");

        // Standard primitive zero-key vector (not valid as a runtime seed table).
        const auto zero_cipher = unhex("dee9d4d8f7131ed9");
        std::array<gr::byte, 16> zero_key{};
        std::array<gr::byte, 8> zero_plain{};
        gr::detail::xtea_be_decrypt(zero_key, zero_cipher, zero_plain);
        require(hex(zero_plain) == "0000000000000000", "standard XTEA BE zero vector mismatch");

        for (std::size_t split = 0; split <= synthetic.size(); ++split) {
            gr::Parser p;
            auto a = p.feed(std::span<const gr::byte>(synthetic).first(split));
            auto b = p.feed(std::span<const gr::byte>(synthetic).subspan(split));
            a.insert(a.end(), b.begin(), b.end()); p.finish();
            require(a.size() == 1 && a[0].raw == synthetic && p.frames_parsed() == 1,
                    "split candidate framing mismatch");
        }
        gr::Parser bytewise;
        std::size_t framed = 0;
        for (const auto b : synthetic) framed += bytewise.feed(std::span<const gr::byte>(&b, 1)).size();
        bytewise.finish(); require(framed == 1, "bytewise candidate framing mismatch");
        auto joined = synthetic; joined.insert(joined.end(), historical.begin(), historical.end());
        gr::Parser coalesced;
        const auto packets = coalesced.feed(joined); coalesced.finish();
        require(packets.size() == 2 && packets[1].raw == historical, "coalesced candidate frames lost");
        require(gr::decode_precheck(seed, packets[1]).checksum_matches, "Frame overload decode mismatch");

        for (const std::size_t n : {std::size_t(1), std::size_t(12), std::size_t(13), std::size_t(28)}) {
            gr::Parser p; p.feed(std::span<const gr::byte>(synthetic).first(n));
            reject([&] { p.finish(); }, "truncated candidate stream accepted");
            reject([&] { p.feed(synthetic); }, "poisoned candidate parser reused");
            reject([&] { gr::decode_precheck(seed, std::span<const gr::byte>(synthetic).first(n)); },
                   "truncated candidate frame decoded");
        }
        for (const std::uint32_t total : {0u, 12u, 1048577u, 0xffffffffu}) {
            auto bad = synthetic;
            for (unsigned i = 0; i < 4; ++i) bad[3 + i] = static_cast<gr::byte>(total >> (8 * i));
            gr::Parser p;
            reject([&] { p.feed(bad); }, "bad candidate total accepted");
        }
        auto bad_kind = synthetic; bad_kind[0] = 2;
        reject([&] { gr::parse_frame(bad_kind); }, "bad candidate kind accepted");
        reject([&] { gr::decode_precheck(seed, joined); }, "two frames accepted as one");
        gr::Parser limited(64, 1);
        reject([&] { limited.feed(joined); }, "candidate frame-count limit ignored");
        gr::Parser small(28, 2);
        reject([&] { small.feed(synthetic); }, "candidate per-frame bound ignored");
        reject([&] { gr::Parser p(12, 1); (void)p; }, "too-small parser limit accepted");
        reject([&] { gr::Parser p(64, 0); (void)p; }, "zero frame-count limit accepted");
        auto misaligned = synthetic; misaligned.pop_back(); misaligned[3] = 28;
        reject([&] { gr::decode_precheck(seed, misaligned); }, "misaligned precheck body accepted");
        reject([&] { gr::decode_precheck(std::span<const gr::byte>(seed).first(1023), synthetic); },
               "short candidate seed accepted");
        auto invalid_seed = seed; invalid_seed[0] = 0;
        reject([&] { gr::decode_precheck(invalid_seed, synthetic); }, "invalid candidate seed accepted");

        // Checksum failure is explicit, never successful authentication or ACK.
        auto corrupted = synthetic; corrupted[7] ^= 1;
        const auto failed = gr::decode_precheck(seed, corrupted);
        require(failed.supported && !failed.checksum_matches, "checksum failure accepted");
        auto changed_seq = synthetic; changed_seq[11] ^= 1;
        require(!gr::decode_precheck(seed, changed_seq).checksum_matches, "sequence omitted from checksum");
        auto changed_body = synthetic; changed_body[13] ^= 1;
        require(!gr::decode_precheck(seed, changed_body).checksum_matches, "payload corruption accepted");
        for (const std::uint16_t id : {std::uint16_t(1), std::uint16_t(14), std::uint16_t(1568)}) {
            auto unsupported = synthetic;
            unsupported[1] = static_cast<gr::byte>(id); unsupported[2] = static_cast<gr::byte>(id >> 8);
            const auto r = gr::decode_precheck(seed, unsupported);
            require(!r.supported && !r.checksum_matches && r.plain.empty() && r.id == id,
                    "unsupported packet silently decoded");
        }
        auto wrong_direction = synthetic; wrong_direction[0] = 0;
        require(!gr::decode_precheck(seed, wrong_direction).supported, "NOTI1554 treated as command");
        require(!gr::implements_account_authentication && !gr::native_115_compatibility_verified,
                "candidate boundary changed");

        std::cout << "{\"self_test\":true,\"legacy_derived_candidate\":true,"
            "\"native_115_compatibility_verified\":false,\"account_authentication\":false,"
            "\"network_operations\":false,\"target_execution\":false,\"ack_generated\":false,"
            "\"parser_split_positions\":" << (synthetic.size() + 1) <<
            ",\"synthetic_frame_hex\":\"" << hex(synthetic) << "\",\"synthetic_plain_hex\":\"" << hex(decoded.plain) <<
            "\",\"synthetic_checksum_matches\":true,\"historical_fixture_frame_hex\":\"" << hex(historical) <<
            "\",\"historical_fixture_plain_hex\":\"" << hex(old.plain) <<
            "\",\"historical_fixture_checksum_matches\":true,\"unsupported_rejected\":true,"
            "\"malformed_rejected\":true,\"corruption_flagged\":true}\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
