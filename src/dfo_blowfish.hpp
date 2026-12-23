#pragma once
// DFO-specific Blowfish slot7 interoperability candidate, NOT standard Blowfish.
// Read-only legacy source + synthetic native vector provenance and constant
// license: ../third_party/dfo-blowfish/. Native 115US behavior remains unverified.
// No network, frame builder, key acquisition, ACK or account authentication.
#include "dfo_blowfish_tables.hpp"
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>

namespace dfo115::blowfish {
using byte = std::uint8_t;
inline constexpr std::size_t key_bytes = 56;
inline constexpr std::size_t block_bytes = 8;
inline constexpr std::size_t legacy_slot = 7;
inline constexpr std::size_t legacy_key_offset = 166;

namespace detail {
inline std::uint32_t be32(std::span<const byte> in) {
    return (static_cast<std::uint32_t>(in[0]) << 24) | (static_cast<std::uint32_t>(in[1]) << 16) |
        (static_cast<std::uint32_t>(in[2]) << 8) | static_cast<std::uint32_t>(in[3]);
}
inline void put32(std::span<byte> out, std::uint32_t word) {
    for (unsigned i = 0; i < 4; ++i) out[i] = static_cast<byte>(word >> (24 - i * 8));
}
}

class Cipher final {
    std::array<std::uint32_t, 18> p_{detail::pi_P};
    std::array<std::array<std::uint32_t, 256>, 4> s_{
        detail::pi_S0, detail::pi_S1, detail::pi_S2, detail::pi_S3};

    std::uint32_t f(std::uint32_t x) const {
        return ((s_[0][x >> 24] + s_[1][(x >> 16) & 255u]) ^ s_[2][(x >> 8) & 255u]) + s_[3][x & 255u];
    }
    std::pair<std::uint32_t, std::uint32_t> encrypt_words(std::uint32_t l, std::uint32_t r) const {
        for (std::size_t i = 0; i < 16; ++i) {
            l ^= p_[i]; r ^= f(l); std::swap(l, r);
        }
        std::swap(l, r);
        return {l ^ p_[17], r ^ p_[16]};
    }
    std::pair<std::uint32_t, std::uint32_t> decrypt_words(std::uint32_t l, std::uint32_t r) const {
        for (std::size_t i = 17; i > 1; --i) {
            l ^= p_[i]; r ^= f(l); std::swap(l, r);
        }
        std::swap(l, r);
        return {l ^ p_[0], r ^ p_[1]};
    }
public:
    explicit Cipher(std::span<const byte> key) {
        if (key.size() != key_bytes) throw std::runtime_error("DFO Blowfish key must be exactly 56 bytes");
        std::size_t j = 0;
        for (auto& word : p_) {
            std::uint32_t mix = 0;
            for (unsigned k = 0; k < 4; ++k) {
                mix = (mix << 8) | key[j]; j = (j + 1) % key.size();
            }
            word ^= mix;
        }
        std::uint32_t l = 0, r = 0;
        // Deliberately partial expansion. Do NOT replace these bounds with the
        // standard algorithm's 18 / 256: doing so breaks the legacy vectors.
        for (std::size_t i = 0; i < 10; i += 2) {
            const auto next = encrypt_words(l, r); l = next.first; r = next.second;
            p_[i] = l; p_[i + 1] = r;
        }
        for (auto& box : s_) {
            for (std::size_t i = 0; i < 128; i += 2) {
                const auto next = encrypt_words(l, r); l = next.first; r = next.second;
                box[i] = l; box[i + 1] = r;
            }
        }
    }
    void encrypt(std::span<const byte> input, std::span<byte> output) const {
        if (input.size() != block_bytes || output.size() != block_bytes)
            throw std::runtime_error("DFO Blowfish block must be exactly 8 bytes");
        const auto value = encrypt_words(detail::be32(input.first(4)), detail::be32(input.subspan(4, 4)));
        detail::put32(output.first(4), value.first); detail::put32(output.subspan(4, 4), value.second);
    }
    void decrypt(std::span<const byte> input, std::span<byte> output) const {
        if (input.size() != block_bytes || output.size() != block_bytes)
            throw std::runtime_error("DFO Blowfish block must be exactly 8 bytes");
        const auto value = decrypt_words(detail::be32(input.first(4)), detail::be32(input.subspan(4, 4)));
        detail::put32(output.first(4), value.first); detail::put32(output.subspan(4, 4), value.second);
    }
};
}
