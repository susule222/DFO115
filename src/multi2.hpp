#pragma once
// DFO MULTI2 slot13: 40-byte key and fixed128 operations (32 four-step groups).
// Direction derives from upstream liveCMD433 evidence, not vtable order.
// Adapted from user-supplied US100 wire/multi2.go; provenance retained locally.
#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>
namespace dfo115::multi2 {
using byte=std::uint8_t;
namespace detail {
inline std::uint32_t be32(std::span<const byte> p){return (std::uint32_t(p[0])<<24)|(std::uint32_t(p[1])<<16)|(std::uint32_t(p[2])<<8)|p[3];}
inline void put32(std::span<byte> p,std::uint32_t v){for(unsigned i=0;i<4;++i)p[i]=static_cast<byte>(v>>(24-8*i));}
inline std::uint32_t p2(std::uint32_t x,std::uint32_t k){const auto y=x+k,z=std::rotl(y,1)+y-1;return std::rotl(z,4)^z;}
inline std::uint32_t p3(std::uint32_t x,std::uint32_t k1,std::uint32_t k2){const auto y=x+k1,z=std::rotl(y,2)+y+1,a=(std::rotl(z,8)^z)+k2,b=std::rotl(a,1)-a;return std::rotl(b,16)^(b|x);}
inline std::uint32_t p4(std::uint32_t x,std::uint32_t k){const auto y=x+k;return std::rotl(y,2)+y+1;}
}
class Cipher final {
    std::array<std::uint32_t,8> key_{};
public:
    explicit Cipher(std::span<const byte> raw){
        if(raw.size()!=40)throw std::runtime_error("DFO MULTI2 key must be exactly40 bytes");
        std::array<std::uint32_t,8> system{};
        for(std::size_t i=0;i<8;++i)system[i]=detail::be32(raw.subspan(i*4,4));
        auto left=detail::be32(raw.subspan(32,4)),right=detail::be32(raw.subspan(36,4));
        for(std::size_t i=0;i<8;i+=4){
            right^=left;left^=detail::p2(right,system[i]);key_[i]=left;
            right^=detail::p3(left,system[i+1],system[i+2]);key_[i+1]=right;
            left^=detail::p4(right,system[i+3]);key_[i+2]=left;key_[i+3]=left^right;
        }
    }
    void encrypt(std::span<const byte> input,std::span<byte> output) const {
        if(input.size()!=8||output.size()!=8)throw std::runtime_error("DFO MULTI2 block must be exactly8 bytes");
        auto left=detail::be32(input.first(4)),right=detail::be32(input.subspan(4,4));
        for(unsigned group=0;group<32;++group){
            const unsigned i=(group&1)*4;
            right^=left;left^=detail::p2(right,key_[i]);right^=detail::p3(left,key_[i+1],key_[i+2]);left^=detail::p4(right,key_[i+3]);
        }
        detail::put32(output.first(4),left);detail::put32(output.subspan(4,4),right);
    }
    void decrypt(std::span<const byte> input,std::span<byte> output) const {
        if(input.size()!=8||output.size()!=8)throw std::runtime_error("DFO MULTI2 block must be exactly8 bytes");
        auto left=detail::be32(input.first(4)),right=detail::be32(input.subspan(4,4));
        for(unsigned group=32;group>0;--group){
            const unsigned i=((group-1)&1)*4;
            left^=detail::p4(right,key_[i+3]);right^=detail::p3(left,key_[i+1],key_[i+2]);left^=detail::p2(right,key_[i]);right^=left;
        }
        detail::put32(output.first(4),left);detail::put32(output.subspan(4,4),right);
    }
};
}
