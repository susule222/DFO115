#pragma once
// LEGACY-DERIVED CANDIDATE ONLY. 13-byte game-request framing and only the
// old ID1554 / slot0 XTEA-BE codec. No ACK generation or account authentication.
// Compatibility with the 115US client must be separately demonstrated.
#include "game_preface.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace dfo115::game_request {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
inline constexpr std::size_t client_header_size = 13;
inline constexpr std::size_t absolute_frame_limit = 1024 * 1024;
inline constexpr bool implements_account_authentication = false;
inline constexpr bool native_115_compatibility_verified = false;

namespace detail {
inline std::uint16_t u16le(std::span<const byte> in) {
    if (in.size() < 2) throw std::runtime_error("candidate u16 truncated");
    return static_cast<std::uint16_t>(static_cast<unsigned>(in[0]) |
                                      (static_cast<unsigned>(in[1]) << 8));
}
inline std::uint32_t u32le(std::span<const byte> in) {
    if (in.size() < 4) throw std::runtime_error("candidate u32 truncated");
    return static_cast<std::uint32_t>(in[0]) | (static_cast<std::uint32_t>(in[1]) << 8) |
        (static_cast<std::uint32_t>(in[2]) << 16) | (static_cast<std::uint32_t>(in[3]) << 24);
}
inline std::uint32_t u32be(std::span<const byte> in) {
    if (in.size() < 4) throw std::runtime_error("candidate BE word truncated");
    return (static_cast<std::uint32_t>(in[0]) << 24) | (static_cast<std::uint32_t>(in[1]) << 16) |
        (static_cast<std::uint32_t>(in[2]) << 8) | static_cast<std::uint32_t>(in[3]);
}
inline void put_u32be(std::span<byte> out, std::uint32_t n) {
    if (out.size() < 4) throw std::runtime_error("candidate BE output truncated");
    for (unsigned i = 0; i < 4; ++i) out[i] = static_cast<byte>(n >> (24 - 8 * i));
}
inline std::size_t header_total(std::span<const byte> header, std::size_t maximum) {
    if (header.size() < client_header_size || header[0] > 1)
        throw std::runtime_error("invalid candidate client header");
    const auto total = static_cast<std::size_t>(u32le(header.subspan(3, 4)));
    if (total < client_header_size || total > maximum)
        throw std::runtime_error("candidate client frame size outside bound");
    return total;
}
// Standard XTEA's big-endian key and block words, 32 cycles (64 half-rounds).
// The old slot0 wrapper requires 16-byte payload alignment despite 8-byte blocks.
inline void xtea_be_decrypt(std::span<const byte> key, std::span<const byte> block,
                            std::span<byte> out) {
    if (key.size() != 16 || block.size() != 8 || out.size() != 8)
        throw std::runtime_error("candidate XTEA primitive sizes invalid");
    std::array<std::uint32_t, 4> words{};
    for (std::size_t i = 0; i < words.size(); ++i) words[i] = u32be(key.subspan(i * 4, 4));
    auto v0 = u32be(block.first(4));
    auto v1 = u32be(block.subspan(4, 4));
    std::uint32_t sum = 0xc6ef3720u;
    for (unsigned cycle = 0; cycle < 32; ++cycle) {
        v1 -= (((v0 << 4) ^ (v0 >> 5)) + v0) ^ (sum + words[(sum >> 11) & 3u]);
        sum -= 0x9e3779b9u;
        v0 -= (((v1 << 4) ^ (v1 >> 5)) + v1) ^ (sum + words[sum & 3u]);
    }
    put_u32be(out.first(4), v0);
    put_u32be(out.subspan(4, 4), v1);
}
}

struct Frame {
    Bytes raw;
    byte kind{};
    std::uint16_t id{};
    std::uint16_t sequence{};
};
inline Frame parse_frame(std::span<const byte> raw) {
    const auto total = detail::header_total(raw, absolute_frame_limit);
    if (raw.size() != total) throw std::runtime_error("candidate frame truncated or has trailing bytes");
    return {Bytes(raw.begin(), raw.end()), raw[0], detail::u16le(raw.subspan(1, 2)),
            detail::u16le(raw.subspan(11, 2))};
}

// Incremental TCP parser, preserving the original header and refusing partial
// EOF, excessive sizes/counts, or reuse after an invalid stream. Reserved bytes
// 8..10 are retained but deliberately not interpreted or forced to zero.
class Parser {
    std::size_t maximum_frame_;
    std::size_t maximum_frames_;
    std::size_t parsed_{};
    std::size_t target_{client_header_size};
    Bytes pending_;
    bool failed_{};
    [[noreturn]] void fail(const char* why) {
        failed_ = true;
        pending_.clear();
        throw std::runtime_error(why);
    }
public:
    explicit Parser(std::size_t maximum_frame = 64 * 1024, std::size_t maximum_frames = 16)
        : maximum_frame_(maximum_frame), maximum_frames_(maximum_frames) {
        if (maximum_frame < client_header_size || maximum_frame > absolute_frame_limit ||
            maximum_frames == 0 || maximum_frames > 65536)
            throw std::runtime_error("candidate parser limits invalid");
    }
    std::size_t buffered_bytes() const { return pending_.size(); }
    std::size_t frames_parsed() const { return parsed_; }
    std::vector<Frame> feed(std::span<const byte> input) {
        if (failed_) throw std::runtime_error("candidate parser is poisoned");
        std::vector<Frame> output;
        std::size_t offset = 0;
        while (offset < input.size()) {
            if (parsed_ >= maximum_frames_) fail("candidate stream frame-count limit reached");
            const auto count = (std::min)(target_ - pending_.size(), input.size() - offset);
            const auto part = input.subspan(offset, count);
            pending_.insert(pending_.end(), part.begin(), part.end());
            offset += count;
            if (pending_.size() < target_) continue;
            if (target_ == client_header_size) {
                try { target_ = detail::header_total(pending_, maximum_frame_); }
                catch (const std::runtime_error&) { fail("invalid candidate stream header"); }
            }
            if (pending_.size() == target_) {
                output.push_back(parse_frame(pending_));
                ++parsed_;
                pending_.clear();
                target_ = client_header_size;
            }
        }
        return output;
    }
    void finish() {
        if (failed_) throw std::runtime_error("candidate parser is poisoned");
        if (!pending_.empty()) fail("truncated candidate client stream");
    }
};

struct PrecheckResult {
    byte kind{};
    std::uint16_t id{};
    std::uint16_t sequence{};
    bool supported{}; // ONLY kind1 / ID1554; not authentication or compatibility.
    bool checksum_matches{};
    byte header_checksum{};
    byte calculated_checksum{};
    Bytes plain; // Includes padding; no schema interpretation and no implicit logging.
};

inline PrecheckResult decode_precheck(std::span<const byte> seed, std::span<const byte> raw) {
    game_preface::validate_seed(seed);
    const auto frame = parse_frame(raw);
    PrecheckResult result;
    result.kind = frame.kind;
    result.id = frame.id;
    result.sequence = frame.sequence;
    result.header_checksum = raw[7];
    // Do NOT decode arbitrary IDs sharing slot0: their business meaning is unverified.
    if (frame.kind != 1 || frame.id != 1554) return result;
    const auto cipher = raw.subspan(client_header_size);
    if (cipher.size() % 16 != 0) throw std::runtime_error("candidate ID1554 payload alignment invalid");
    result.plain.resize(cipher.size());
    for (std::size_t i = 0; i < cipher.size(); i += 8)
        detail::xtea_be_decrypt(seed.first(16), cipher.subspan(i, 8),
                                std::span<byte>(result.plain).subspan(i, 8));
    Bytes check_input{raw[11], raw[12]};
    check_input.insert(check_input.end(), result.plain.begin(), result.plain.end());
    result.calculated_checksum = game_preface::checksum(check_input);
    result.checksum_matches = result.calculated_checksum == result.header_checksum;
    result.supported = true;
    return result;
}
inline PrecheckResult decode_precheck(std::span<const byte> seed, const Frame& frame) {
    return decode_precheck(seed, std::span<const byte>(frame.raw));
}
}
