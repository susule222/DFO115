#pragma once
// Legacy-derived slot11 Combat candidate, NOT yet independently 115US verified.
// Fixed key16/block8, BE64; transport alignment is 8, NOT 16.
// Block primitive only: no implicit padding, network, auth, ACK, or key acquisition.
// Tables and direction provenance: ../third_party/combat/PROVENANCE.json.
#include "combat_tables.hpp"
#include <span>
#include <stdexcept>

namespace dfo115::combat {
using byte = std::uint8_t;
inline constexpr std::size_t key_bytes = 16;
inline constexpr std::size_t block_bytes = 8;
inline constexpr std::size_t transport_alignment = 8;
inline constexpr std::size_t legacy_slot = 11;
inline constexpr std::size_t legacy_key_offset = 262;

namespace detail {
inline std::uint64_t read_be(std::span<const byte> in) {
    std::uint64_t v = 0;
    for (const byte b : in) v = (v << 8) | b;
    return v;
}
inline std::uint64_t mix(std::uint64_t v) {
    std::uint64_t out = 0;
    for (unsigned i = 0; i < 8; ++i)
        out ^= tables[i][static_cast<byte>(v >> (56 - 8 * i))];
    return out;
}
inline std::uint64_t sub(std::uint64_t v) {
    std::uint64_t out = 0;
    for (unsigned i = 0; i < 8; ++i)
        out = (out << 8) | static_cast<byte>(tables[7][static_cast<byte>(v >> (56 - 8 * i))]);
    return out;
}
}

class Cipher final {
    std::array<std::uint64_t,9> forward_{}, reverse_{};
    static void block(std::span<const byte> src, std::span<byte> dst,
                      const std::array<std::uint64_t,9>& schedule) {
        if (src.size() != block_bytes || dst.size() != block_bytes)
            throw std::runtime_error("Combat requires exactly one 8-byte input/output block");
        auto v = detail::read_be(src) ^ schedule[0];
        for (unsigned r = 1; r < 8; ++r) v = detail::mix(v) ^ schedule[r];
        v = detail::sub(v) ^ schedule[8];
        // Entire input consumed before writing: in-place and partial overlap safe.
        for (unsigned i = 0; i < 8; ++i) dst[i] = static_cast<byte>(v >> (56 - 8 * i));
    }
public:
    explicit Cipher(std::span<const byte> key) {
        if (key.size() != key_bytes) throw std::runtime_error("Combat requires exactly 16 key bytes");
        auto previous = detail::read_be(key.first(8));
        auto current = detail::read_be(key.subspan(8));
        for (unsigned r = 0; r < 9; ++r) {
            std::uint64_t rc = 0;
            for (unsigned j = 0; j < 8; ++j) rc = (rc << 8) | static_cast<byte>(detail::tables[7][r * 8 + j]);
            const auto next = detail::mix(current) ^ previous ^ rc;
            forward_[r] = next;
            previous = current; current = next;
        }
        reverse_[0] = forward_[8]; reverse_[8] = forward_[0];
        for (unsigned r = 1; r < 8; ++r) reverse_[r] = detail::mix(detail::sub(forward_[8-r]));
    }
    void encrypt(std::span<const byte> src, std::span<byte> dst) const { block(src,dst,forward_); }
    void decrypt(std::span<const byte> src, std::span<byte> dst) const { block(src,dst,reverse_); }
};
}
