#include "../src/channel_wire.hpp"
#include <functional>
#include <iostream>

namespace cw = dfo115::channel_wire;
namespace {
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
template<class F> void rejected(F fn, const char* message) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error(message);
}
std::string hex(std::span<const cw::byte> data) {
    constexpr std::string_view table = "0123456789abcdef";
    std::string out;
    for (const auto c : data) { out += table[c >> 4]; out += table[c & 15]; }
    return out;
}
cw::Bytes request(cw::byte id, std::span<const cw::byte> body = {}) {
    auto result = cw::response(id, body); result[0] = 0; return result;
}
}
int main() {
    try {
        cw::Bytes preface_body(32, 0xa5);
        auto preface = request(11, preface_body);
        auto script = request(9), directory = request(1);
        auto all = preface;
        all.insert(all.end(), script.begin(), script.end());
        all.insert(all.end(), directory.begin(), directory.end());
        require(all.size() == 65, "coalesced size");
        for (std::size_t split = 0; split <= all.size(); ++split) {
            cw::Parser parser;
            auto a = parser.feed(std::span<const cw::byte>(all).first(split));
            auto b = parser.feed(std::span<const cw::byte>(all).subspan(split));
            a.insert(a.end(), b.begin(), b.end()); parser.finish();
            require(a.size() == 3 && a[0].id == 11 && a[1].id == 9 && a[2].id == 1 &&
                a[0].body == preface_body && a[1].body.empty() && a[2].body.empty(), "split parser mismatch");
        }
        cw::Parser bytewise;
        std::size_t count = 0;
        for (const auto b : all) count += bytewise.feed(std::span<const cw::byte>(&b, 1)).size();
        bytewise.finish(); require(count == 3, "bytewise parse");
        for (std::size_t n : {std::size_t(1), std::size_t(10), std::size_t(12), std::size_t(42)}) {
            cw::Parser p; p.feed(std::span<const cw::byte>(preface).first(n));
            rejected([&] { p.finish(); }, "truncation accepted");
        }
        for (const int kind : {0, 1, 2, 3}) {
            auto b = script;
            if (kind == 0) b[0] = 1;
            if (kind == 1) b[10] = 0;
            if (kind == 2) cw::put_u32le(std::span<cw::byte>(b).subspan(2), 10);
            if (kind == 3) cw::put_u32le(std::span<cw::byte>(b).subspan(2), 65);
            cw::Parser p;
            rejected([&] { p.feed(b); }, "invalid header accepted");
            rejected([&] { p.feed(script); }, "poisoned parser reused");
        }
        cw::Parser limited(0, 64, 2);
        rejected([&] { limited.feed(all); }, "unbounded stream accepted");
        auto reserved = script; reserved[6] = 0x12; reserved[9] = 0x34;
        cw::Parser rp; auto rf = rp.feed(reserved); rp.finish();
        require(rf.size() == 1 && rf[0].reserved[0] == 0x12 && rf[0].reserved[3] == 0x34, "reserved bytes lost");

        const std::array<cw::byte, 16> nist_key{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
        const std::array<cw::byte, 16> nist_plain{0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,
            0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
        const auto nist = cw::aes128_ecb_encrypt(nist_plain, nist_key);
        require(hex(nist) == "69c4e0d86a7b0430d8cdb78070b4c55a", "NIST AES128 ECB vector mismatch");
        const auto key = cw::key_text_from_seed(nist_key); // Public fixed lab seed only.
        require(key == "000102030405060708090a0b0c0d0e0f", "hex key text mismatch");
        auto reply = cw::key_reply(key);
        cw::Parser response_parser(1, 1024);
        auto parsed_reply = response_parser.feed(reply); response_parser.finish();
        require(reply.size() == 47 && parsed_reply.size() == 1 && parsed_reply[0].id == 12 &&
            parsed_reply[0].body.size() == 36 &&
            std::all_of(parsed_reply[0].body.begin(), parsed_reply[0].body.begin() + 4, [](cw::byte b) { return b == 0; }),
            "key reply layout mismatch");
        rejected([&] { cw::key_reply("not-a-key"); }, "invalid key accepted");
        rejected([&] { cw::encrypted_response(1, {}, key); }, "non-directory crypto id accepted");
        const std::string lab_plain = "dfo115-channel-candidate-lab-only";
        const auto plain = std::span<const cw::byte>(reinterpret_cast<const cw::byte*>(lab_plain.data()), lab_plain.size());
        const auto encoded = cw::encrypted_response(10, plain, key);
        require(encoded.size() >= cw::header_size && cw::u32le(std::span<const cw::byte>(encoded).subspan(2,4)) == encoded.size(),
            "encoded total mismatch");
        const cw::Bytes large(70000, 0x5a);
        const auto large_zlib = cw::zlib_stored(large);
        require(large_zlib.size() == 70000 + 2 + 10 + 4, "stored-block size mismatch");
        const auto empty = cw::zlib_stored({});
        require(hex(empty) == "7801010000ffff00000001", "empty zlib mismatch");
        cw::validate_key_text(cw::new_key_text());
        std::cout << "{\"self_test\":true,\"target_execution\":false,\"split_positions\":66,"
            "\"candidate_only\":true,\"nist_cipher_hex\":\"" << hex(nist) << "\","
            "\"lab_key_ascii32\":\"" << key << "\",\"lab_plain_hex\":\"" << hex(plain) << "\","
            "\"lab_id10_response_hex\":\"" << hex(encoded) << "\",\"empty_zlib_hex\":\"" << hex(empty) << "\","
            "\"large_zlib_hex\":\"" << hex(large_zlib) << "\"}\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
