#include "../src/game_preface.hpp"
#include <algorithm>
#include <iostream>
#include <limits>
#include <string>

namespace gp = dfo115::game_preface;
namespace {
void require(bool value, const char* why) { if (!value) throw std::runtime_error(why); }
template<class F> void reject(F fn, const char* why) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error(why);
}
std::string hex(std::span<const gp::byte> bytes) {
    constexpr std::string_view chars = "0123456789abcdef";
    std::string out;
    for (const auto b : bytes) { out += chars[b >> 4]; out += chars[b & 15]; }
    return out;
}
std::string sha256(std::span<const gp::byte> bytes) {
    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        throw std::runtime_error("test SHA256 provider failed");
    std::array<gp::byte, 32> digest{};
    const auto status = BCryptHash(algorithm, nullptr, 0, const_cast<PUCHAR>(bytes.data()),
        static_cast<ULONG>(bytes.size()), digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0) throw std::runtime_error("test SHA256 failed");
    return hex(digest);
}
}
int main(int argc, char** argv) {
    try {
        if (argc != 1 && !(argc == 2 && std::string_view(argv[1]) == "--self-test"))
            throw std::runtime_error("usage: dfo115_game_preface_selftest [--self-test]");
        gp::Seed fixed{};
        for (std::size_t i = 0; i < fixed.size(); ++i) fixed[i] = static_cast<gp::byte>(i % 127 + 1);
        const auto frame = gp::build_banner(fixed, "Local115 Lab", 1, 1);
        const auto digest = sha256(frame);
        require(frame.size() == 1067, "candidate fixed vector length drift");
        require(hex(std::span<const gp::byte>(frame).first(16)) == "0001002b04000000000000e100000000",
                "candidate fixed vector header drift");
        require(digest == "f892f698b3639f1895fc9f210511728684573bed1f5702040f2bf5838e730639",
                "candidate independent fixed vector SHA256 mismatch");
        require(!gp::native_115_compatibility_verified && !gp::implements_account_authentication,
                "candidate boundary changed");
        const auto large_ids = gp::build_banner(fixed, "Local115 Lab",
            (std::numeric_limits<std::uint32_t>::max)(), 128);
        require(large_ids.size() == frame.size() + 5, "protobuf multibyte varint lengths");

        reject([&] { gp::build_banner(std::span<const gp::byte>(fixed).first(1023), "Lab", 1, 1); },
               "short seed accepted");
        gp::Bytes too_long(1025, 1);
        reject([&] { gp::build_banner(too_long, "Lab", 1, 1); }, "long seed accepted");
        for (const gp::byte bad : {gp::byte(0), gp::byte(128), gp::byte(255)}) {
            auto corrupt = fixed; corrupt[511] = bad;
            reject([&] { gp::build_banner(corrupt, "Lab", 1, 1); }, "invalid seed byte accepted");
        }
        reject([&] { gp::build_banner(fixed, "", 1, 1); }, "empty name accepted");
        reject([&] { gp::build_banner(fixed, std::string(65, 'L'), 1, 1); }, "long name accepted");
        reject([&] { gp::build_banner(fixed, std::string_view("L\0b", 3), 1, 1); }, "NUL name accepted");
        reject([&] { gp::build_banner(fixed, "Lab\n", 1, 1); }, "control name accepted");
        reject([&] { gp::build_banner(fixed, "Lab", 0, 1); }, "zero server ID accepted");
        reject([&] { gp::build_banner(fixed, "Lab", 1, 0); }, "zero channel ID accepted");

        const auto a = gp::new_seed(), b = gp::new_seed();
        gp::validate_seed(a); gp::validate_seed(b);
        require(a != b, "two CSPRNG experiment seeds unexpectedly equal");
        // Random seed bytes are deliberately not emitted, only the public fixed vector.
        std::cout << "{\"self_test\":true,\"legacy_derived_candidate\":true,"
            "\"native_115_compatibility_verified\":false,\"account_authentication\":false,"
            "\"target_execution\":false,\"network_operations\":false,"
            "\"fixed_seed_pattern\":\"i%127+1\",\"fixed_frame_bytes\":" << frame.size() <<
            ",\"fixed_frame_hex\":\"" << hex(frame) << "\",\"fixed_frame_sha256\":\"" << digest <<
            "\",\"multibyte_ids_frame_hex\":\"" << hex(large_ids) <<
            "\",\"random_seed_range_valid\":true,\"random_seeds_different\":true,"
            "\"invalid_inputs_rejected\":true}\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
