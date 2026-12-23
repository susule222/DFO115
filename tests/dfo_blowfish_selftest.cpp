#include "../src/dfo_blowfish.hpp"
#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace bf = dfo115::blowfish;
namespace {
using Bytes = std::vector<bf::byte>;
void require(bool value, const char* why) { if (!value) throw std::runtime_error(why); }
template<class F> void reject(F fn) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("invalid Blowfish input accepted");
}
Bytes unhex(std::string_view text) {
    if (text.size() % 2) throw std::runtime_error("odd test hex");
    const auto nibble = [](char c) -> unsigned {
        if (c >= '0' && c <= '9') return static_cast<unsigned>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<unsigned>(c - 'a' + 10);
        throw std::runtime_error("bad test hex");
    };
    Bytes out;
    for (std::size_t i = 0; i < text.size(); i += 2)
        out.push_back(static_cast<bf::byte>((nibble(text[i]) << 4) | nibble(text[i + 1])));
    return out;
}
std::string hex(std::span<const bf::byte> bytes) {
    constexpr std::string_view chars = "0123456789abcdef";
    std::string out;
    for (const auto b : bytes) { out += chars[b >> 4]; out += chars[b & 15]; }
    return out;
}
struct Vector { std::string_view key, plain, cipher; };
constexpr std::array<Vector, 3> native{{
    {"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f202122232425262728292a2b2c2d2e2f3031323334353637",
     "00070e151c232a31383f464d545b626970777e858c939aa1", "68a1dae9198602bca5df34bf890ce020b66ee5c116ab154c"},
    {"0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f202122232425262728292a2b2c2d2e2f303132333435363738",
     "01080f161d242b323940474e555c636a71787f868d949ba2", "9e289330f20e232f23b4de489e2578cb29a19f24088e7f28"},
    {"4748494a4b4c4d4e4f505152535455565758595a5b5c5d5e5f606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e",
     "474e555c636a71787f868d949ba2a9b0b7bec5ccd3dae1e8", "125e300e44017d23b57cb9f6904a4c1af782e4f3d217c8fb"}
}};
}
int main(int argc, char** argv) {
    try {
        const auto option = argc > 1 ? std::string_view(argv[1]) : std::string_view{};
        if (argc > 2 || (!option.empty() && option != "--self-test" && option != "--vectors"))
            throw std::runtime_error("usage: dfo115_blowfish_selftest [--self-test|--vectors]");
        for (const auto& v : native) {
            const auto key = unhex(v.key), plain = unhex(v.plain), expected = unhex(v.cipher);
            bf::Cipher cipher(key);
            Bytes encrypted(plain.size()), decrypted(plain.size());
            for (std::size_t i = 0; i < plain.size(); i += 8) {
                cipher.encrypt(std::span<const bf::byte>(plain).subspan(i, 8), std::span<bf::byte>(encrypted).subspan(i, 8));
                cipher.decrypt(std::span<const bf::byte>(expected).subspan(i, 8), std::span<bf::byte>(decrypted).subspan(i, 8));
            }
            require(encrypted == expected, "legacy native Blowfish encrypt mismatch");
            require(decrypted == plain, "legacy native Blowfish decrypt mismatch");
            for (std::size_t i = 0; i < plain.size(); i += 8) {
                auto block = std::span<bf::byte>(decrypted).subspan(i, 8);
                cipher.encrypt(block, block); cipher.decrypt(block, block);
            }
            require(decrypted == plain, "Blowfish in-place roundtrip failed");
            Bytes overlap(9);
            std::copy_n(plain.begin(), 8, overlap.begin());
            cipher.encrypt(std::span<const bf::byte>(overlap).first(8), std::span<bf::byte>(overlap).subspan(1, 8));
            require(std::equal(expected.begin(), expected.begin() + 8, overlap.begin() + 1), "overlap encrypt failed");
            cipher.decrypt(std::span<const bf::byte>(overlap).subspan(1, 8), std::span<bf::byte>(overlap).first(8));
            require(std::equal(plain.begin(), plain.begin() + 8, overlap.begin()), "overlap decrypt failed");
        }
        const std::array<bf::byte, 56> zero_key{};
        const std::array<bf::byte, 8> zero_plain{};
        std::array<bf::byte, 8> out{};
        bf::Cipher zero(zero_key); zero.encrypt(zero_plain, out);
        require(hex(out) != "4ef997456198dd78", "standard Blowfish accidentally substituted");
        for (const std::size_t n : {std::size_t(0), std::size_t(1), std::size_t(55), std::size_t(57)})
            reject([&] { bf::Cipher bad{Bytes(n)}; (void)bad; });
        for (const std::size_t n : {std::size_t(0), std::size_t(7), std::size_t(9), std::size_t(16)}) {
            reject([&] { zero.encrypt(Bytes(n), out); });
            reject([&] { zero.decrypt(Bytes(n), out); });
            reject([&] { Bytes bad(n); zero.encrypt(zero_plain, bad); });
            reject([&] { Bytes bad(n); zero.decrypt(zero_plain, bad); });
        }
        auto key_tail = zero_key; key_tail[55] = 1;
        bf::Cipher changed(key_tail);
        std::array<bf::byte, 8> different{}; changed.encrypt(zero_plain, different);
        require(different != out, "56th key byte unexpectedly ignored");

        const bool vectors = option == "--vectors";
        if (vectors) std::cout << '[';
        for (unsigned v = 0; v < 64; ++v) {
            std::array<bf::byte, 56> key{};
            std::array<bf::byte, 8> plain{}, encrypted{}, decrypted{};
            for (unsigned i = 0; i < key.size(); ++i) key[i] = static_cast<bf::byte>(v * 37 + i * 29 + (v >> 2));
            for (unsigned i = 0; i < plain.size(); ++i) plain[i] = static_cast<bf::byte>(v * 17 + i * 41 + (v >> 3));
            bf::Cipher cipher(key); cipher.encrypt(plain, encrypted); cipher.decrypt(encrypted, decrypted);
            require(plain == decrypted, "generated Blowfish inverse mismatch");
            if (vectors) {
                if (v) std::cout << ',';
                std::cout << "{\"key\":\"" << hex(key) << "\",\"plain\":\"" << hex(plain)
                    << "\",\"cipher\":\"" << hex(encrypted) << "\"}";
            }
        }
        if (vectors) std::cout << "]\n";
        else std::cout << "{\"self_test\":true,\"legacy_derived_candidate\":true,"
            "\"native_115_compatibility_verified\":false,\"network_operations\":false,"
            "\"target_execution\":false,\"legacy_native_vector_groups\":3,\"legacy_native_blocks\":9,"
            "\"generated_roundtrips\":64,\"exact_spans_enforced\":true,\"in_place\":true,"
            "\"overlap\":true,\"partial_expansion\":true,\"not_standard_blowfish\":true,"
            "\"slot\":7,\"key_offset\":166,\"key_bytes\":56,\"block_bytes\":8}\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
