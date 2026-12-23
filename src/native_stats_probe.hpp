#pragma once
// Pure read-callback probe for original115 2.38.8.22 only.
// Never invokes a target getter, API, hook or write. Caller supplies bounded RPM.
// Preferred addresses are relocated from140000000. See native-stats115-reference.md.
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>

namespace dfo115::native_stats_probe {
using Address = std::uint64_t;
inline std::uint32_t decode32(std::uint32_t x) { return (x ^ 0x1f2a025cu) - 4u; }
inline std::uint64_t decode64(std::uint64_t x) { return (x ^ 0x1f2a015c4bfa2b1cULL) - 8u; }
struct Snapshot {
    Address actor{}, vtable{}, stats_block{};
    std::int64_t current_hp{}, max_hp{}, base_hp{};
    std::int32_t current_mp{}, max_mp{}, base_mp{}, selected_tree{};
    std::uint32_t raw_hp{}, raw_mp{};
};
// Read must satisfy bool(Address,std::span<uint8_t>); exact full read or false.
template<class Read> class Reader {
    Read& read_;
    Address base_;
public:
    Reader(Read& read, Address module_base) : read_(read), base_(module_base) {}
    Address va(Address preferred) const { return base_ + (preferred - 0x140000000ULL); }
    template<std::size_t N> std::array<std::uint8_t,N> bytes(Address a) {
        std::array<std::uint8_t,N> b{};
        if (!read_(a, std::span<std::uint8_t>(b))) throw std::runtime_error("stats probe short read");
        return b;
    }
    std::uint32_t u32(Address a) {
        auto b=bytes<4>(a); return b[0]|(std::uint32_t(b[1])<<8)|(std::uint32_t(b[2])<<16)|(std::uint32_t(b[3])<<24);
    }
    std::uint64_t u64(Address a) {
        auto b=bytes<8>(a); std::uint64_t v{};
        for(std::size_t i=0;i<8;++i) v|=std::uint64_t(b[i])<<(8*i);
        return v;
    }
    std::int32_t i32(Address a) { return std::bit_cast<std::int32_t>(u32(a)); }
    std::int32_t d32(Address a) { return std::bit_cast<std::int32_t>(decode32(u32(a))); }
    std::int64_t d64(Address a) { return std::bit_cast<std::int64_t>(decode64(u64(a))); }
    float f32(Address a) {
        auto f=std::bit_cast<float>(decode32(u32(a)));
        if(!std::isfinite(f)) throw std::runtime_error("stats probe nonfinite protected float");
        return f;
    }
    float product4(Address a) {
        float p=1.0f;
        for(int i=0;i<4;++i) p=static_cast<float>(p*f32(a+8*static_cast<Address>(i)));
        if(!std::isfinite(p)) throw std::runtime_error("stats probe multiplier overflow");
        return p;
    }
    Address local_actor() {
        for (Address g : {0x14f20e720ULL,0x14f20e708ULL}) {
            auto c=u64(va(g)); auto p=u64(va(g+8));
            if(c && i32(c+8)!=0 && p>=0x30) return p-0x30;
        }
        throw std::runtime_error("stats probe local actor unavailable");
    }
    Snapshot snapshot() {
        Snapshot s;s.actor=local_actor();s.vtable=u64(s.actor);
        constexpr std::array<std::array<Address,2>,6> expected{{
            {0x1320,0x145d08f40},{0xbc8,0x145d0e740},{0xca0,0x145d0f8e0},
            {0xbd0,0x145d0e7e0},{0xca8,0x145d0f950},{0x12d0,0x145dc6a30}}};
        for(auto e:expected) if(u64(s.vtable+e[0])!=va(e[1]))
            throw std::runtime_error("stats probe unverified actor vtable");
        s.stats_block=s.actor+(i32(va(0x14e8bda50))>0?0x12890:0x4850);
        const auto b=s.stats_block;
        s.current_hp=d64(s.actor+0x5488);s.current_mp=d32(s.actor+0x5498);
        s.base_hp=d64(s.actor+0x23a8);s.base_mp=d32(s.actor+0x23e8);
        s.raw_hp=decode32(u32(s.actor+0x10e50));s.raw_mp=decode32(u32(s.actor+0x10e58));
        s.selected_tree=i32(s.actor+0x10d60);
        double h=static_cast<double>(d64(b))*static_cast<double>(product4(b+0x10));
        h=(h+static_cast<double>(d64(b+0x48)))*(1.0+static_cast<double>(f32(b+0x60)));
        const auto cap=f32(b+0x30);
        if(h>1.0&&cap>0.0f) h=std::fmax(h*static_cast<double>(cap),1.0);
        float m=static_cast<float>(static_cast<float>(d32(b+0x40))*product4(b+0x70));
        m=static_cast<float>(m+static_cast<float>(d32(b+0x58)));
        m=static_cast<float>(m*static_cast<float>(1.0f+f32(b+0x68)));
        if(!std::isfinite(h)||h<0.0||h>=9223372036854775808.0||
           !std::isfinite(m)||m<0.0f||m>=2147483648.0f)
            throw std::runtime_error("stats probe invalid maximum");
        s.max_hp=static_cast<std::int64_t>(h);s.max_mp=static_cast<std::int32_t>(m);
        if(local_actor()!=s.actor||u64(s.actor)!=s.vtable)
            throw std::runtime_error("stats probe actor changed during snapshot");
        return s;
    }
};
// This checks actor identity at both ends, not atomic consistency of all stats.
// Caller should take repeated snapshots and retain raw/checksum bytes for evidence.
template<class Read> Snapshot snapshot(Read& read, Address module_base) {
    return Reader<Read>(read,module_base).snapshot();
}
} // namespace dfo115::native_stats_probe
