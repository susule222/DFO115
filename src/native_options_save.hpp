#pragma once
// Original115 2.38.8.22 account/group1 layout. Not other groups/scopes.
// Sender1404500a0: 19B struct (opaque13, scope,group,count) + u16 pairs.
// ACK dispatcher145a95930 consumes success byte, then140473140 reads12B.
// Group1 parser14045762a reads pair4B,14047326e consumes trailing2B.
// Group1 merge visitor140444640 does not examine header+2..5 or item tail.
// 140472ce0 examines group1 index263 only; ordinary indices skip that branch.
// For ordinary group1 indices these ignored fields are normalized to0, NOT asserted
// to encode a universal error/success meaning. Server must commit before ACK.
// See evidence/native-options-115-reference.md. No socket/store/runtime effects.
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace dfo115::native_options_save {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
inline constexpr bool independently_live_verified = false;
inline constexpr std::size_t cipher_block_bytes = 8; // Combat slot11 candidate
struct Entry { std::uint16_t index; std::uint16_t value; };
struct Request {
    std::array<byte,13> opaque_prefix{};
    std::vector<Entry> entries;
};
namespace detail {
inline std::uint16_t u16(std::span<const byte> p, std::size_t o) {
    return static_cast<std::uint16_t>(unsigned(p[o]) | (unsigned(p[o+1]) << 8));
}
inline std::uint32_t u32(std::span<const byte> p, std::size_t o) {
    return std::uint32_t(p[o]) | (std::uint32_t(p[o+1])<<8) |
        (std::uint32_t(p[o+2])<<16) | (std::uint32_t(p[o+3])<<24);
}
}

// Strict candidate parser for decrypted/still-zero-padded Combat plaintext.
// It preserves ALL group1 entries for inspection; decoding is NOT authorization
// to save unknown preferences or emit a success for them.
inline Request decode_request(std::span<const byte> p) {
    if (p.size()<24 || p.size()%cipher_block_bytes || p[13]!=1 || p[14]!=1)
        throw std::runtime_error("CMD2377 requires padded account/group1 native struct");
    const auto count=detail::u32(p,15);
    if (count==0 || count>286)
        throw std::runtime_error("CMD2377 group1 count outside native table");
    const std::size_t used=19+std::size_t(count)*4;
    const std::size_t padded=(used+7)&~std::size_t(7);
    if (p.size()!=padded || !std::all_of(p.begin()+used,p.end(),[](byte b){return b==0;}))
        throw std::runtime_error("CMD2377 length or zero padding invalid");
    Request r;
    std::copy_n(p.begin(),13,r.opaque_prefix.begin());
    std::array<bool,286> seen{};
    for (std::size_t i=0;i<count;++i) {
        Entry e{detail::u16(p,19+i*4),detail::u16(p,21+i*4)};
        if (e.index>=286 || seen[e.index])
            throw std::runtime_error("CMD2377 duplicate or out-of-range option index");
        seen[e.index]=true;
        r.entries.push_back(e);
    }
    return r;
}

// Only supported semantic transaction: exactly one persisted account option198.
inline std::uint16_t guide_value(const Request& r) {
    if (r.entries.size()!=1 || r.entries[0].index!=198 || r.entries[0].value>1)
        throw std::runtime_error("only a single boolean account option198 is supported");
    return r.entries[0].value;
}

// Ordinary account/group1 preferences are opaque u16 values, not permissions
// or authoritative game state. Index263 has special follow-up and is excluded.
// Validate even manually constructed Request objects, not just decoded input.
inline void validate_supported(const Request& r) {
    if (r.entries.empty() || r.entries.size()>286)
        throw std::runtime_error("account group1 entry count outside native table");
    std::array<bool,286> seen{};
    for (const auto& e:r.entries) {
        if (e.index>=286 || seen[e.index] || e.index==263)
            throw std::runtime_error("unsupported or duplicate account option index");
        if (e.index==198 && e.value>1)
            throw std::runtime_error("account option198 must be boolean");
        seen[e.index]=true;
    }
}

// Success1 +12-byte subheader +N*6-byte records. Exact13+6N, no padding.
// Persist the ENTIRE validated batch atomically before emitting this ACK.
// Unmentioned stored values must survive; this is a sparse update, not reset.
inline Bytes success_ack(const Request& committed_request) {
    validate_supported(committed_request);
    Bytes p(13+6*committed_request.entries.size(),0);
    p[0]=1; p[1]=1; p[2]=1; p[7]=1;
    const auto count=static_cast<std::uint32_t>(committed_request.entries.size());
    for (unsigned i=0;i<4;++i) p[9+i]=static_cast<byte>(count>>(8*i));
    std::size_t offset=13;
    for (const auto& e:committed_request.entries) {
        p[offset]=static_cast<byte>(e.index);
        p[offset+1]=static_cast<byte>(e.index>>8);
        p[offset+2]=static_cast<byte>(e.value);
        p[offset+3]=static_cast<byte>(e.value>>8);
        // offset+4..5 ignored item tail remains0, not a guessed result code.
        offset+=6;
    }
    return p;
}

// Body only, no transport header/cipher padding. Exactly19 bytes.
// Success1 + {scope1,group1,ignored_u32=0,accountValid1,charValid0,count1}
// + {index198,value,ignored_u16=0}. Invoke ONLY after durable successful commit.
inline Bytes guide_success(const Request& committed_request) {
    (void)guide_value(committed_request);
    return success_ack(committed_request);
}
} // namespace dfo115::native_options_save
