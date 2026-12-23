#pragma once
// LEGACY-DERIVED CANDIDATE ONLY: US100 game-gateway NOTI 1, not the separate
// channel-directory protocol. Compatibility with DFO 2.38.8.22 is unverified.
// No network, target execution, account authentication, or production material.
// Reference: US100 internal/game/wire/{server,us100_codec}.go and dnfpb/noti.go.
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace dfo115::game_preface {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
using Seed = std::array<byte, 1024>;
inline constexpr std::size_t seed_size = 1024;
inline constexpr std::size_t server_header_size = 16;
inline constexpr std::size_t maximum_lab_name_bytes = 64;
inline constexpr bool native_115_compatibility_verified = false;
inline constexpr bool implements_account_authentication = false;

inline void validate_seed(std::span<const byte> seed) {
    if (seed.size() != seed_size) throw std::runtime_error("candidate seed must have 1024 bytes");
    for (const auto b : seed)
        if (b == 0 || b > 0x7f) throw std::runtime_error("candidate seed byte outside 0x01..0x7f");
}

// Fresh per-experiment/per-connection material. Never derive from or read any
// client/production file. Reject 254/255 before modulo mapping to avoid bias.
inline Seed new_seed() {
    Seed result{};
    std::array<byte, 2048> random{};
    std::size_t filled = 0;
    for (unsigned attempt = 0; attempt < 64 && filled < result.size(); ++attempt) {
        if (BCryptGenRandom(nullptr, random.data(), static_cast<ULONG>(random.size()),
                            BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
            throw std::runtime_error("candidate experiment CSPRNG failed");
        for (const auto b : random) {
            if (b >= 254) continue;
            result[filled++] = static_cast<byte>((b % 127) + 1);
            if (filled == result.size()) break;
        }
    }
    if (filled != result.size()) throw std::runtime_error("candidate entropy sampling bound exceeded");
    return result;
}

// Reflected custom CRC32, initial/final XOR 0xffffffff, then byte folding.
// NOT IEEE CRC32, and NOT the checksum rule for a client-formatted packet.
inline byte checksum(std::span<const byte> body) {
    std::uint32_t crc = 0xffffffffu;
    for (const auto b : body) {
        crc ^= b;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0x4db89129u : 0u);
    }
    crc ^= 0xffffffffu;
    return static_cast<byte>(crc ^ (crc >> 8) ^ (crc >> 16) ^ (crc >> 24) ^ 0x18u);
}

namespace detail {
inline void varint(Bytes& out, std::uint32_t value) {
    while (value >= 0x80u) {
        out.push_back(static_cast<byte>((value & 0x7fu) | 0x80u));
        value >>= 7;
    }
    out.push_back(static_cast<byte>(value));
}
inline void put_u32le(std::span<byte> out, std::uint32_t value) {
    if (out.size() < 4) throw std::runtime_error("candidate u32 output truncated");
    for (unsigned i = 0; i < 4; ++i) out[i] = static_cast<byte>(value >> (8 * i));
}
}

// seed1024 may be the public deterministic test vector for offline tests, or a
// new_seed() result for an isolated experiment. Caller owns lifecycle/secrecy.
// Names are deliberately limited to short printable ASCII experiment labels;
// this is a candidate laboratory encoder, not a production channel-name API.
inline Bytes build_banner(std::span<const byte> seed1024, std::string_view name,
                          std::uint32_t serverID, std::uint32_t channelID) {
    validate_seed(seed1024);
    if (name.empty() || name.size() > maximum_lab_name_bytes)
        throw std::runtime_error("candidate lab name length invalid");
    for (const unsigned char c : name)
        if (c < 0x20 || c == 0x7f) throw std::runtime_error("candidate lab name must not contain control characters");
    if (serverID == 0 || channelID == 0)
        throw std::runtime_error("candidate server/channel IDs must be nonzero");

    Bytes pb;
    pb.reserve(seed_size + maximum_lab_name_bytes + 32);
    pb.insert(pb.end(), {0x10, 0x01, 0x1a}); // field2 accept=1; NOT identity authentication.
    detail::varint(pb, static_cast<std::uint32_t>(seed1024.size()));
    pb.insert(pb.end(), seed1024.begin(), seed1024.end());
    pb.push_back(0x22); // field4 channel_name
    detail::varint(pb, static_cast<std::uint32_t>(name.size()));
    pb.insert(pb.end(), name.begin(), name.end());
    pb.push_back(0x38); detail::varint(pb, serverID);
    pb.push_back(0x40); detail::varint(pb, channelID);

    Bytes frame(server_header_size + 4 + pb.size(), 0);
    frame[0] = 0; // NOTI
    frame[1] = 1; // ID=1 little endian; frame[2]=0
    detail::put_u32le(std::span<byte>(frame).subspan(3, 4), static_cast<std::uint32_t>(frame.size()));
    auto body = std::span<byte>(frame).subspan(server_header_size);
    detail::put_u32le(body.first(4), static_cast<std::uint32_t>(pb.size()));
    for (std::size_t i = 0; i < pb.size(); ++i) body[4 + i] = pb[i];
    for (auto& b : body) {
        const auto x = static_cast<byte>(b ^ 0xb5u);
        b = static_cast<byte>((static_cast<unsigned>(x) << 2) | (static_cast<unsigned>(x) >> 6));
    }
    frame[11] = checksum(body); // Only ciphertext body; no padding and no header bytes.
    return frame;
}
}
