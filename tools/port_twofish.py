from pathlib import Path
import re,json,hashlib
src=Path(r'C:\Users\Li_P\go\pkg\mod\golang.org\x\crypto@v0.42.0\twofish\twofish.go');s=src.read_text()
rs=s.split('var rs = [4][8]byte',1)[1].split('// sbox tables',1)[0].strip()
box=s.split('var sbox = [2][256]byte',1)[1].split('// gfMult',1)[0].strip()
assert len(re.findall(r'0x[0-9a-fA-F]{2}',rs))==32
assert len(re.findall(r'0x[0-9a-fA-F]{2}',box))==512
header='''#pragma once
// Copyright 2011 The Go Authors. All rights reserved.
// C++20 256-bit-only adaptation of golang.org/x/crypto@v0.42.0/twofish.
// BSD-3-Clause; see ../third_party/go-twofish/LICENSE and PROVENANCE.json.
// Legacy protocol compatibility only; use modern AEAD for new protocols.
#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>
namespace dfo115::twofish {
using byte=std::uint8_t;
namespace detail {
inline constexpr byte rs[4][8] = '''+rs+''';
inline constexpr byte q[2][256] = '''+box+''';
inline byte gf(byte a,byte b,std::uint32_t polynomial){
    std::uint32_t result=0,v=b;
    for(unsigned i=0;i<8;++i){if((a>>i)&1)result^=v;v=(v<<1)^((v&0x80)?polynomial:0);}
    return static_cast<byte>(result);
}
inline std::uint32_t mds(byte value,unsigned column){
    const std::uint32_t a=value,b=gf(value,0x5b,0x169),c=gf(value,0xef,0x169);
    switch(column){
        case 0:return a|(b<<8)|(c<<16)|(c<<24);
        case 1:return c|(c<<8)|(b<<16)|(a<<24);
        case 2:return b|(c<<8)|(a<<16)|(c<<24);
        case 3:return b|(a<<8)|(c<<16)|(b<<24);
        default:throw std::runtime_error("Twofish invalid column");
    }
}
inline std::uint32_t h(byte input,std::span<const byte> key,unsigned offset){
    std::array<byte,4> y{input,input,input,input};
    y[0]=q[1][y[0]]^key[4*(6+offset)+0];y[1]=q[0][y[1]]^key[4*(6+offset)+1];
    y[2]=q[0][y[2]]^key[4*(6+offset)+2];y[3]=q[1][y[3]]^key[4*(6+offset)+3];
    y[0]=q[1][y[0]]^key[4*(4+offset)+0];y[1]=q[1][y[1]]^key[4*(4+offset)+1];
    y[2]=q[0][y[2]]^key[4*(4+offset)+2];y[3]=q[0][y[3]]^key[4*(4+offset)+3];
    y[0]=q[1][q[0][q[0][y[0]]^key[4*(2+offset)+0]]^key[4*offset+0]];
    y[1]=q[0][q[0][q[1][y[1]]^key[4*(2+offset)+1]]^key[4*offset+1]];
    y[2]=q[1][q[1][q[0][y[2]]^key[4*(2+offset)+2]]^key[4*offset+2]];
    y[3]=q[0][q[1][q[1][y[3]]^key[4*(2+offset)+3]]^key[4*offset+3]];
    return mds(y[0],0)^mds(y[1],1)^mds(y[2],2)^mds(y[3],3);
}
inline std::uint32_t le32(std::span<const byte> p){return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);}
inline void put32(std::span<byte> p,std::uint32_t v){for(unsigned i=0;i<4;++i)p[i]=static_cast<byte>(v>>(8*i));}
}
class Cipher final {
    std::array<std::array<std::uint32_t,256>,4> s_{};
    std::array<std::uint32_t,40> k_{};
    std::uint32_t g0(std::uint32_t x) const{return s_[0][x&255]^s_[1][(x>>8)&255]^s_[2][(x>>16)&255]^s_[3][x>>24];}
    std::uint32_t g1(std::uint32_t x) const{return s_[1][x&255]^s_[2][(x>>8)&255]^s_[3][(x>>16)&255]^s_[0][x>>24];}
public:
    explicit Cipher(std::span<const byte> key){
        if(key.size()!=32)throw std::runtime_error("Twofish slot3 key must be exactly32 bytes");
        std::array<byte,16> S{};
        for(std::size_t i=0;i<4;++i)for(std::size_t j=0;j<4;++j)for(std::size_t n=0;n<8;++n)
            S[4*i+j]^=detail::gf(key[8*i+n],detail::rs[j][n],0x14d);
        for(unsigned i=0;i<20;++i){
            const auto A=detail::h(static_cast<byte>(2*i),key,0),B=std::rotl(detail::h(static_cast<byte>(2*i+1),key,1),8);
            k_[2*i]=A+B;k_[2*i+1]=std::rotl(A+2*B,9);
        }
        const auto& q=detail::q;
        for(std::size_t i=0;i<256;++i){
            s_[0][i]=detail::mds(q[1][q[0][q[0][q[1][q[1][i]^S[0]]^S[4]]^S[8]]^S[12]],0);
            s_[1][i]=detail::mds(q[0][q[0][q[1][q[1][q[0][i]^S[1]]^S[5]]^S[9]]^S[13]],1);
            s_[2][i]=detail::mds(q[1][q[1][q[0][q[0][q[0][i]^S[2]]^S[6]]^S[10]]^S[14]],2);
            s_[3][i]=detail::mds(q[0][q[1][q[1][q[0][q[1][i]^S[3]]^S[7]]^S[11]]^S[15]],3);
        }
    }
    void encrypt(std::span<const byte> input,std::span<byte> output) const{
        if(input.size()!=16||output.size()!=16)throw std::runtime_error("Twofish block must be exactly16 bytes");
        auto a=detail::le32(input.first(4))^k_[0],b=detail::le32(input.subspan(4,4))^k_[1],c=detail::le32(input.subspan(8,4))^k_[2],d=detail::le32(input.subspan(12,4))^k_[3];
        for(unsigned i=0;i<8;++i){
            const auto off=8+i*4;auto t2=g1(b),t1=g0(a)+t2;
            c=std::rotr(c^(t1+k_[off]),1);d=std::rotl(d,1)^(t2+t1+k_[off+1]);
            t2=g1(d);t1=g0(c)+t2;
            a=std::rotr(a^(t1+k_[off+2]),1);b=std::rotl(b,1)^(t2+t1+k_[off+3]);
        }
        detail::put32(output.first(4),c^k_[4]);detail::put32(output.subspan(4,4),d^k_[5]);detail::put32(output.subspan(8,4),a^k_[6]);detail::put32(output.subspan(12,4),b^k_[7]);
    }
    void decrypt(std::span<const byte> input,std::span<byte> output) const{
        if(input.size()!=16||output.size()!=16)throw std::runtime_error("Twofish block must be exactly16 bytes");
        auto a=detail::le32(input.subspan(8,4))^k_[6],b=detail::le32(input.subspan(12,4))^k_[7],c=detail::le32(input.first(4))^k_[4],d=detail::le32(input.subspan(4,4))^k_[5];
        for(unsigned i=8;i>0;--i){
            const auto off=4+i*4;auto t2=g1(d),t1=g0(c)+t2;
            a=std::rotl(a,1)^(t1+k_[off+2]);b=std::rotr(b^(t2+t1+k_[off+3]),1);
            t2=g1(b);t1=g0(a)+t2;
            c=std::rotl(c,1)^(t1+k_[off]);d=std::rotr(d^(t2+t1+k_[off+1]),1);
        }
        detail::put32(output.first(4),a^k_[0]);detail::put32(output.subspan(4,4),b^k_[1]);detail::put32(output.subspan(8,4),c^k_[2]);detail::put32(output.subspan(12,4),d^k_[3]);
    }
};
}
'''
Path('src/twofish.hpp').write_text(header)
p=Path('third_party/go-twofish');p.mkdir(exist_ok=True,parents=True)
(p/'LICENSE').write_bytes((src.parent.parent/'LICENSE').read_bytes())
(p/'PROVENANCE.json').write_text(json.dumps({'source':str(src),'source_sha256':hashlib.sha256(src.read_bytes()).hexdigest(),'upstream':'golang.org/x/crypto@v0.42.0/twofish','copyright':'Copyright 2011 The Go Authors. All rights reserved.','license':'BSD-3-Clause','adaptation':'Strict32-byte key Twofish C++20; no network/no target execution'},indent=2)+'\n')
