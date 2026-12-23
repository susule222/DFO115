#pragma once
// DFO-specific RC6 variant for legacy protocol interoperability ONLY.
// Adapted from read-only US100 internal/game/wire/rc6.go; provenance in
// ../third_party/dfo-rc6/PROVENANCE.json. This is NOT standard RC6.
// Schedule consists of 44 bytes. Slot occupies 60 bytes; only first32 feed it.
#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>
namespace dfo115::rc6 {
using byte=std::uint8_t;
namespace detail {
inline std::uint32_t le32(std::span<const byte> p){return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);}
inline void put32(std::span<byte> p,std::uint32_t v){for(unsigned i=0;i<4;++i)p[i]=static_cast<byte>(v>>(8*i));}
}
class Cipher final {
    std::array<byte,44> schedule_{};
public:
    explicit Cipher(std::span<const byte> key){
        if(key.size()!=60)throw std::runtime_error("DFO RC6 key must be exactly 60 bytes");
        std::array<std::uint32_t,8> l{};
        for(std::size_t i=0;i<8;++i)l[i]=detail::le32(key.subspan(i*4,4));
        schedule_[0]=0x63;
        for(std::size_t i=1;i<44;++i)schedule_[i]=static_cast<byte>(schedule_[i-1]+0xb9);
        std::uint32_t a=0,b=0;
        for(unsigned k=0;k<132;++k){
            const unsigned i=k%44,j=k%8;
            a=static_cast<byte>(std::rotl(std::uint32_t(schedule_[i])+a+b,3));
            schedule_[i]=static_cast<byte>(a);
            b=std::rotl(l[j]+a+b,static_cast<int>((a+b)&31));l[j]=b;
        }
    }
    void encrypt(std::span<const byte> input,std::span<byte> output) const {
        if(input.size()!=16 || output.size()!=16)throw std::runtime_error("DFO RC6 block must be exactly 16 bytes");
        auto a=detail::le32(input.first(4)),b=detail::le32(input.subspan(4,4)),c=detail::le32(input.subspan(8,4)),d=detail::le32(input.subspan(12,4));
        b+=schedule_[0];d+=schedule_[1];
        for(unsigned i=1;i<=20;++i){
            const auto t=std::rotl(b*(2*b+1),5),u=std::rotl(d*(2*d+1),5);
            a=std::rotl(a^t,static_cast<int>(u&31))+schedule_[2*i];
            c=std::rotl(c^u,static_cast<int>(t&31))+schedule_[2*i+1];
            const auto saved=a;a=b;b=c;c=d;d=saved;
        }
        a+=schedule_[42];c+=schedule_[43];
        detail::put32(output.first(4),a);detail::put32(output.subspan(4,4),b);detail::put32(output.subspan(8,4),c);detail::put32(output.subspan(12,4),d);
    }
    void decrypt(std::span<const byte> input,std::span<byte> output) const {
        if(input.size()!=16 || output.size()!=16)throw std::runtime_error("DFO RC6 block must be exactly 16 bytes");
        auto a=detail::le32(input.first(4)),b=detail::le32(input.subspan(4,4)),c=detail::le32(input.subspan(8,4)),d=detail::le32(input.subspan(12,4));
        a-=schedule_[42];c-=schedule_[43];
        for(unsigned i=20;i>0;--i){
            const auto saved=d;d=c;c=b;b=a;a=saved;
            const auto t=std::rotl(b*(2*b+1),5),u=std::rotl(d*(2*d+1),5);
            c=std::rotr(c-schedule_[2*i+1],static_cast<int>(t&31))^u;
            a=std::rotr(a-schedule_[2*i],static_cast<int>(u&31))^t;
        }
        b-=schedule_[0];d-=schedule_[1];
        detail::put32(output.first(4),a);detail::put32(output.subspan(4,4),b);detail::put32(output.subspan(8,4),c);detail::put32(output.subspan(12,4),d);
    }
};
}
