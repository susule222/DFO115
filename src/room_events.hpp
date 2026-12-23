#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace dfo115::room_events {
// Static writer order for this exact 115US build: 1,2,2,2,1,2,1.
// The transport gives us a 16-byte checked block. Never reinterpret padding,
// derive an amount from overlapping bytes, or conflate command 38 with NOTI38.
struct CastFields {
    unsigned actor, skill, value3, value7, rank, flag;
};
inline std::optional<CastFields> cast(std::uint16_t id, std::size_t bytes,
                                      std::span<const std::uint8_t> b) noexcept {
    if(id!=38 || bytes!=29 || b.size()!=16) return {};
    const auto word=[&](std::size_t i) noexcept {
        return unsigned(b[i]) | (unsigned(b[i+1])<<8);
    };
    // No use of the time-dependent word at +5 or the unclassified tail.
    return CastFields{b[0],word(1),word(3),b[7],word(8),b[10]};
}
inline std::string describe(const CastFields& f) {
    if(f.actor>3 || (f.skill!=5 && f.skill!=46) || f.rank!=1 || f.flag>1)
        return R"("supported":false)";
    return std::string{R"("supported":true,"actor":)"}+std::to_string(f.actor)+
        ",\"skill\":"+std::to_string(f.skill)+",\"value3\":"+std::to_string(f.value3)+
        ",\"value7\":"+std::to_string(f.value7)+",\"rank\":"+std::to_string(f.rank)+
        ",\"flag\":"+std::to_string(f.flag);
}

// This is NOT a general level/gear formula. Values are selected exclusively
// by the server for the loaded 7115 Lv2 coated replay. Offsets 3/7/10 are
// profile discriminators, never client-supplied mana or damage.
enum class Action { Ignore, FreeUpper, Ghost };
inline Action classify(const CastFields& f) noexcept {
    if(f.actor!=0||f.rank!=1||f.value7!=0||f.flag!=0)return Action::Ignore;
    if(f.skill==46&&f.value3==2000)return Action::FreeUpper;
    if(f.skill==5&&f.value3==6000)return Action::Ghost;
    return Action::Ignore;
}
// 2.38.8.22, current HP getter + the CMD45 map-exit writer.
 // 2xU8, 2xU32, 1xU8, 1xU16, 8xU16, 8xU32, 1xU16, then
 // low 32 bits of current HP. Neither coordinate nor special is HP.
inline std::optional<unsigned> door_hp(std::span<const std::uint8_t> body) noexcept {
    constexpr std::size_t pos=2+2*4+1+2+8*2+8*4+2;
    static_assert(pos==63);
    if(body.size()!=160||body[0]<1||body[0]>3||body[1]!=0||
       body[10]!=0||body.back()!=0)return {};
    const auto hp=std::uint32_t(body[pos])|(std::uint32_t(body[pos+1])<<8)|
                  (std::uint32_t(body[pos+2])<<16)|(std::uint32_t(body[pos+3])<<24);
    if(!hp||hp>1532)return {};
    return hp;
}
// A solo CMD46 result has a variable member segment. Do not search
// for plausible health numbers in a different layout. The last DWORDs
// are the profile discriminator, not new client-selected caps.
struct SoloVitals {
    std::int64_t hp,mp;
};
inline std::optional<SoloVitals> solo_result(std::span<const std::uint8_t> b) noexcept {
    constexpr std::size_t prefix=1+2+1,member=2+4+1,positions=8*(4+4);
    constexpr std::size_t base=prefix+member+positions+1+3*4;
    static_assert(base==88 && base+16<=128);
    if(b.size()!=128 || b[0]!=0 || b[3]!=1)return {};
    const auto word=[&](std::size_t i){
        std::uint32_t v=0;
        for(unsigned j=0;j<4;++j)v|=std::uint32_t(b[i+j])<<(8*j);
        return v;
    };
    const auto hp=word(base),mp=word(base+4);
    if(word(base+8)!=1532||word(base+12)!=1319||!hp||hp>1532||mp>1319)return {};
    return SoloVitals{hp,mp};
}
// Only the observed Lv.2 Slayer with coat 10400. Packed .chr 525
// is not the effective rate. The normal Details path displays 3 * U;
// the in-room update accumulates U * 0.00005 * dt_ms (U=14 here).
inline constexpr std::int64_t coated_lv2_mp_per_min=42;
static_assert(coated_lv2_mp_per_min%3==0);
// Measured Lv.1 Ghost tooltip. Do not take a runtime cooldown from the frame.
inline constexpr std::int64_t ghost_cooldown_ms=6000;
inline constexpr std::int64_t ghost_cost=19; // measured 1319 -> 1300; this scope only
}
