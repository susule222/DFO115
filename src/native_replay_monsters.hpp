#pragma once
#include "native_prologue_layout.hpp"
#include <array>
#include <optional>
#include <span>

namespace dfo115::native_prologue {
// Only the solo 53127 profile observed on 2.38.8.22. The leading DWORD is
// the runtime object ID, not a template ID. The sender writes a 31-byte
// prefix (including count), count * 14 bytes, 11 more bytes, 8 pairs of
// DWORDs, and a flag. R27 wire observation on all three UIDs: bytes
// [121,125) are NOT zero padding. Keep these four bytes opaque; they
// are never an authority for XP, item awards or dungeon progression.
struct SoloReport {
    std::uint32_t object;
    byte rows;
    unsigned trailing_mask;
    std::optional<std::uint16_t> uid() const {
        if(rows!=1 || object>0xffffu || trailing_mask)return std::nullopt;
        return static_cast<std::uint16_t>(object);
    }
};
inline std::optional<SoloReport> solo_report(std::span<const byte> body){
    constexpr std::size_t prefix=31, row=14, tail=11+8*8+1;
    constexpr std::size_t opaque=4, fields=prefix+row+tail+opaque, block=8;
    static_assert(fields==125);
    if(body.size()!=(fields+block-1)/block*block)return std::nullopt;
    std::uint32_t object=0;
    for(unsigned i=0;i<4;++i)object|=std::uint32_t{body[i]}<<(8*i);
    unsigned mask=0;
    for(std::size_t i=fields;i<body.size();++i)if(body[i])mask|=1u<<(i-fields);
    return SoloReport{object,body[30],mask};
}
// NOTI38 normal branch: uid, zero item count, no optional word, mode 0,
// signed sentinel -1 and no extra pair. No rewards, drops or clear state.
inline std::array<byte,8> no_drop_death(std::uint16_t uid){
    return {static_cast<byte>(uid),static_cast<byte>(uid>>8),0,0,0,0,0xff,0};
}
}
