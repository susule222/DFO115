#pragma once
// Legacy DFO Noekeon variant, NOT standard Noekeon: pi rotates word0 not word1.
// Adapted from user-supplied US100 wire/noekeon.go, whose operations reference
// public-domain LibTomCrypt (Unlicense). See third_party/dfo-character-ciphers.
#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>
namespace dfo115::noekeon {
using byte=std::uint8_t;
namespace detail {
using Words=std::array<std::uint32_t,4>;
inline constexpr std::array<std::uint32_t,17> rc{0x80,0x1b,0x36,0x6c,0xd8,0xab,0x4d,0x9a,0x2f,0x5e,0xbc,0x63,0xc6,0x97,0x35,0x6a,0xd4};
inline void theta(Words& a,const Words& key){
    auto t=a[0]^a[2];t^=std::rotl(t,8)^std::rotr(t,8);
    a[1]^=t^key[1];a[3]^=t^key[3];
    t=a[1]^a[3];t^=std::rotl(t,8)^std::rotr(t,8);
    a[0]^=t^key[0];a[2]^=t^key[2];
}
inline void round(Words& a){
    a[0]=std::rotl(a[0],1);a[2]=std::rotl(a[2],5);a[3]=std::rotl(a[3],2);
    a[1]^=~(a[3]|a[2]);a[0]^=a[2]&a[1];
    const auto saved=a[0];a[0]=a[3];a[3]=saved;
    a[2]^=a[0]^a[1]^a[3];a[1]^=~(a[3]|a[2]);a[0]^=a[2]&a[1];
    a[0]=std::rotr(a[0],1);a[2]=std::rotr(a[2],5);a[3]=std::rotr(a[3],2);
}
inline Words load(std::span<const byte> p){
    Words a{};for(std::size_t i=0;i<4;++i){const auto off=i*4;a[i]=(std::uint32_t(p[off])<<24)|(std::uint32_t(p[off+1])<<16)|(std::uint32_t(p[off+2])<<8)|std::uint32_t(p[off+3]);}return a;
}
inline void store(const Words& a,std::span<byte> p){for(std::size_t i=0;i<4;++i)for(unsigned j=0;j<4;++j)p[i*4+j]=static_cast<byte>(a[i]>>(24-8*j));}
}
class Cipher final {
    detail::Words key_{},inverse_{};
public:
    explicit Cipher(std::span<const byte> key){
        if(key.size()!=16)throw std::runtime_error("DFO Noekeon key must be exactly16 bytes");
        key_=detail::load(key);inverse_=key_;detail::theta(inverse_,detail::Words{});
    }
    void encrypt(std::span<const byte> input,std::span<byte> output) const {
        if(input.size()!=16||output.size()!=16)throw std::runtime_error("DFO Noekeon block must be exactly16 bytes");
        auto a=detail::load(input);
        for(std::size_t r=0;r<16;++r){a[0]^=detail::rc[r];detail::theta(a,key_);detail::round(a);}
        a[0]^=detail::rc[16];detail::theta(a,key_);detail::store(a,output);
    }
    void decrypt(std::span<const byte> input,std::span<byte> output) const {
        if(input.size()!=16||output.size()!=16)throw std::runtime_error("DFO Noekeon block must be exactly16 bytes");
        auto a=detail::load(input);
        for(std::size_t r=16;r>0;--r){detail::theta(a,inverse_);a[0]^=detail::rc[r];detail::round(a);}
        detail::theta(a,inverse_);a[0]^=detail::rc[0];detail::store(a,output);
    }
};
}
