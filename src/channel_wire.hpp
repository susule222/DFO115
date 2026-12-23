#pragma once
// Candidate channel-directory transport, structurally observed in the isolated
// 2.38.8.22 client. Response format is a US100-source hypothesis until the native
// client demonstrably consumes it. This module grants no account authentication.
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace dfo115::channel_wire {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
inline constexpr std::size_t header_size = 11;
inline constexpr std::size_t max_payload_bytes = 1024 * 1024;

inline std::uint32_t u32le(std::span<const byte> b) {
    if (b.size() < 4) throw std::runtime_error("u32le truncated");
    return static_cast<std::uint32_t>(b[0]) | static_cast<std::uint32_t>(b[1]) << 8 |
        static_cast<std::uint32_t>(b[2]) << 16 | static_cast<std::uint32_t>(b[3]) << 24;
}
inline void append_u32le(Bytes& out, std::uint32_t n) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(n >> (8 * i)));
}
inline void put_u32le(std::span<byte> out, std::uint32_t n) {
    if (out.size() < 4) throw std::runtime_error("u32le output truncated");
    for (unsigned i = 0; i < 4; ++i) out[i] = static_cast<byte>(n >> (8 * i));
}

struct Frame {
    byte direction{};
    byte id{};
    std::array<byte, 4> reserved{}; // Preserved, not silently interpreted.
    Bytes body;
    std::size_t total_bytes() const { return header_size + body.size(); }
};

class Parser {
    byte expected_direction_;
    std::size_t max_frame_;
    std::size_t max_frames_;
    std::size_t parsed_{};
    std::size_t target_{header_size};
    Bytes pending_;
    bool failed_{};
    [[noreturn]] void fail(const char* why) {
        failed_ = true;
        pending_.clear();
        throw std::runtime_error(why);
    }
public:
    explicit Parser(byte expected_direction = 0, std::size_t max_frame = 64, std::size_t max_frames = 32)
        : expected_direction_(expected_direction), max_frame_(max_frame), max_frames_(max_frames) {
        if (expected_direction > 1 || max_frame < header_size || max_frame > max_payload_bytes + header_size ||
            max_frames == 0 || max_frames > 256) throw std::runtime_error("parser bound invalid");
    }
    std::size_t buffered_bytes() const { return pending_.size(); }
    std::size_t frames_parsed() const { return parsed_; }
    std::vector<Frame> feed(std::span<const byte> incoming) {
        if (failed_) throw std::runtime_error("parser is poisoned");
        if (incoming.size() > max_payload_bytes + header_size) fail("input chunk too large");
        std::vector<Frame> frames;
        while (!incoming.empty()) {
            if (parsed_ >= max_frames_) fail("stream frame limit reached");
            const auto n = std::min(target_ - pending_.size(), incoming.size());
            pending_.insert(pending_.end(), incoming.begin(), incoming.begin() + static_cast<std::ptrdiff_t>(n));
            incoming = incoming.subspan(n);
            if (pending_.size() < target_) continue;
            if (target_ == header_size) {
                if (pending_[0] != expected_direction_ || pending_[10] != 1) fail("invalid channel header");
                const auto total = static_cast<std::size_t>(u32le(std::span<const byte>(pending_).subspan(2, 4)));
                if (total < header_size || total > max_frame_) fail("channel total outside bound");
                target_ = total;
                if (pending_.size() < target_) continue;
            }
            Frame f;
            f.direction = pending_[0];
            f.id = pending_[1];
            std::copy_n(pending_.begin() + 6, 4, f.reserved.begin());
            f.body.assign(pending_.begin() + static_cast<std::ptrdiff_t>(header_size), pending_.end());
            frames.push_back(std::move(f));
            ++parsed_;
            pending_.clear();
            target_ = header_size;
        }
        return frames;
    }
    void finish() {
        if (failed_) throw std::runtime_error("parser is poisoned");
        if (!pending_.empty()) fail("truncated channel stream");
    }
};

inline Bytes response(byte id, std::span<const byte> body) {
    if (body.size() > max_payload_bytes) throw std::runtime_error("response body too large");
    Bytes out(header_size, 0);
    out[0] = 1; out[1] = id; out[10] = 1;
    put_u32le(std::span<byte>(out).subspan(2, 4), static_cast<std::uint32_t>(header_size + body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

inline std::string key_text_from_seed(std::span<const byte> seed) {
    if (seed.size() != 16) throw std::runtime_error("key seed must be 16 bytes");
    constexpr std::string_view hex = "0123456789abcdef";
    std::string text;
    text.reserve(32);
    for (const byte b : seed) { text += hex[b >> 4]; text += hex[b & 15]; }
    return text;
}
inline std::string new_key_text() {
    std::array<byte, 16> seed{};
    if (BCryptGenRandom(nullptr, seed.data(), static_cast<ULONG>(seed.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
        throw std::runtime_error("CSPRNG failed");
    return key_text_from_seed(seed);
}
inline void validate_key_text(std::string_view text) {
    if (text.size() != 32 || !std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    })) throw std::runtime_error("key text must be 32 lowercase hex ASCII bytes");
}
inline Bytes key_reply(std::string_view ascii32) {
    validate_key_text(ascii32);
    Bytes body(4, 0);
    body.insert(body.end(), ascii32.begin(), ascii32.end());
    return response(12, body);
}

namespace detail {
struct AesProvider {
    BCRYPT_ALG_HANDLE handle{};
    AesProvider() {
        if (BCryptOpenAlgorithmProvider(&handle, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0)
            throw std::runtime_error("AES provider unavailable");
        if (BCryptSetProperty(handle, BCRYPT_CHAINING_MODE,
            reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_ECB)),
            static_cast<ULONG>(sizeof(BCRYPT_CHAIN_MODE_ECB)), 0) < 0) {
            BCryptCloseAlgorithmProvider(handle, 0); handle = nullptr;
            throw std::runtime_error("AES ECB mode unavailable");
        }
    }
    ~AesProvider() { if (handle) BCryptCloseAlgorithmProvider(handle, 0); }
    AesProvider(const AesProvider&) = delete;
    AesProvider& operator=(const AesProvider&) = delete;
};
struct AesKey {
    Bytes object;
    BCRYPT_KEY_HANDLE handle{};
    AesKey(BCRYPT_ALG_HANDLE provider, std::span<const byte> key) {
        ULONG size{}, got{};
        if (BCryptGetProperty(provider, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&size),
            sizeof(size), &got, 0) < 0 || got != sizeof(size) || size > max_payload_bytes)
            throw std::runtime_error("AES key object size unavailable");
        object.resize(size);
        if (BCryptGenerateSymmetricKey(provider, &handle, object.data(), size,
            const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), 0) < 0)
            throw std::runtime_error("AES key generation failed");
    }
    ~AesKey() { if (handle) BCryptDestroyKey(handle); }
    AesKey(const AesKey&) = delete;
    AesKey& operator=(const AesKey&) = delete;
};
}

// Exposed for the NIST known-answer test. No padding added by this primitive.
inline Bytes aes128_ecb_encrypt(std::span<const byte> plaintext, std::span<const byte> raw_key16) {
    if (raw_key16.size() != 16 || plaintext.size() % 16 != 0 || plaintext.size() > max_payload_bytes)
        throw std::runtime_error("AES ECB size invalid");
    if (plaintext.empty()) return {};
    detail::AesProvider provider;
    detail::AesKey key(provider.handle, raw_key16);
    Bytes output(plaintext.size());
    ULONG written{};
    if (BCryptEncrypt(key.handle, const_cast<PUCHAR>(plaintext.data()), static_cast<ULONG>(plaintext.size()),
        nullptr, nullptr, 0, output.data(), static_cast<ULONG>(output.size()), &written, 0) < 0 ||
        written != output.size()) throw std::runtime_error("AES ECB encryption failed");
    return output;
}

inline std::uint32_t adler32(std::span<const byte> bytes) {
    std::uint32_t a = 1, b = 0;
    for (const byte x : bytes) { a = (a + x) % 65521; b = (b + a) % 65521; }
    return (b << 16) | a;
}
// Standards-conforming zlib stream containing uncompressed DEFLATE blocks.
// This is deliberately not byte-identical to Go zlib's compression choices.
inline Bytes zlib_stored(std::span<const byte> bytes) {
    if (bytes.size() > max_payload_bytes) throw std::runtime_error("zlib input too large");
    Bytes out{0x78, 0x01};
    const auto checksum = adler32(bytes);
    do {
        const auto n = std::min<std::size_t>(bytes.size(), 65535);
        const auto length = static_cast<std::uint16_t>(n);
        const auto complement = static_cast<std::uint16_t>(length ^ 0xffff);
        out.push_back(bytes.size() == n ? 0x01 : 0x00); // BFINAL, BTYPE=stored, padding.
        out.push_back(static_cast<byte>(length)); out.push_back(static_cast<byte>(length >> 8));
        out.push_back(static_cast<byte>(complement)); out.push_back(static_cast<byte>(complement >> 8));
        out.insert(out.end(), bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(n));
        bytes = bytes.subspan(n);
    } while (!bytes.empty());
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(checksum >> (24 - 8 * i)));
    return out;
}
inline Bytes encoded_payload(std::span<const byte> plaintext, std::string_view ascii32) {
    validate_key_text(ascii32);
    if (plaintext.size() > max_payload_bytes) throw std::runtime_error("plain body too large");
    Bytes padded((plaintext.size() + 15) / 16 * 16, 0);
    std::copy(plaintext.begin(), plaintext.end(), padded.begin());
    const std::span<const byte> key(reinterpret_cast<const byte*>(ascii32.data()), 16);
    return zlib_stored(aes128_ecb_encrypt(padded, key));
}
inline Bytes encrypted_response(byte id, std::span<const byte> plaintext, std::string_view ascii32) {
    if (id != 10 && id != 3) throw std::runtime_error("not a candidate directory-data response id");
    return response(id, encoded_payload(plaintext, ascii32));
}
} // namespace dfo115::channel_wire
