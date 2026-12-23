from pathlib import Path
import re,hashlib,json
root=Path.cwd()
go=Path(r'C:\Users\Li_P\go\pkg\mod\golang.org\x\crypto@v0.42.0')
src=(go/'cast5/cast5.go').read_text()
sboxes=src.split('var sBox = [8][256]uint32',1)[1].strip()
assert sboxes.startswith('{') and sboxes.endswith('}')
nums=re.findall(r'0x[0-9a-f]{8}',sboxes);assert len(nums)==2048
sched=src.split('var schedule = []struct',1)[1].split('func (c *Cipher) keySchedule',1)[0]
As=re.findall(r'keyScheduleA\{(.*?)\n\t\t\}',sched,re.S)
Bs=re.findall(r'keyScheduleB\{(.*?)\n\t\t\}',sched,re.S)
assert len(As)==len(Bs)==4
def rows(s):
 return [[eval(x.strip(),{'__builtins__':{}},{}) for x in row.split(',') if x.strip()] for row in re.findall(r'\{([^{}]+)\}',s)]
a=[rows(x) for x in As];b=[rows(x) for x in Bs]
assert all(len(x)==4 and all(len(y)==7 for y in x) for x in a)
assert all(len(x)==4 and all(len(y)==5 for y in x) for x in b)
def brace(v):return '{'+','.join(brace(x) if isinstance(x,list) else str(x) for x in v)+'}'
header='''#pragma once
// Copyright 2010 The Go Authors. All rights reserved.
// C++20 adaptation of golang.org/x/crypto v0.42.0 cast5/cast5.go.
// BSD license: ../third_party/go-cast5/LICENSE.
// CAST5 is ONLY for legacy protocol compatibility, not new cryptographic designs.
#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>
namespace dfo115::cast5 {
using byte = std::uint8_t;
namespace detail {
inline constexpr std::uint32_t sbox[8][256] = '''+sboxes+''';
inline constexpr byte schedule_a[4][4][7] = '''+brace(a)+''';
inline constexpr byte schedule_b[4][4][5] = '''+brace(b)+''';
inline std::uint32_t be32(std::span<const byte> p) {
    return (std::uint32_t(p[0])<<24)|(std::uint32_t(p[1])<<16)|
           (std::uint32_t(p[2])<<8)|std::uint32_t(p[3]);
}
inline void put32(std::span<byte> p, std::uint32_t v) {
    for(unsigned i=0;i<4;++i) p[i]=static_cast<byte>(v>>(24-8*i));
}
inline std::uint32_t f(unsigned round, std::uint32_t d, std::uint32_t m, byte r) {
    const unsigned type=round%3;
    const auto t=std::rotl(type==0?m+d:type==1?m^d:m-d,static_cast<int>(r));
    const auto a=sbox[0][t>>24], b=sbox[1][(t>>16)&255], c=sbox[2][(t>>8)&255], e=sbox[3][t&255];
    if(type==0) return ((a^b)-c)+e;
    if(type==1) return ((a-b)+c)^e;
    return ((a+b)^c)-e;
}
}
class Cipher final {
    std::array<std::uint32_t,16> masking_{};
    std::array<byte,16> rotate_{};
    void crypt(std::span<const byte> input, std::span<byte> output, bool reverse) const {
        if(input.size()!=8 || output.size()!=8) throw std::runtime_error("CAST5 block must be exactly 8 bytes");
        auto l=detail::be32(input.first(4)), r=detail::be32(input.subspan(4));
        for(unsigned i=0;i<16;++i){
            const auto index=reverse?15-i:i;
            const auto next=l^detail::f(index,r,masking_[index],rotate_[index]);
            l=r;r=next;
        }
        detail::put32(output.first(4),r);detail::put32(output.subspan(4),l);
    }
public:
    explicit Cipher(std::span<const byte> key) {
        if(key.size()!=16) throw std::runtime_error("CAST5 key must be exactly 16 bytes");
        std::array<std::uint32_t,8> t{};
        std::array<std::uint32_t,32> k{};
        for(std::size_t i=0;i<4;++i)t[i]=detail::be32(key.subspan(i*4,4));
        constexpr unsigned x[4]={6,7,4,5};
        const auto at=[&](byte index){return (t[index>>2]>>(24-8*(index&3)))&255;};
        std::size_t ki=0;
        for(unsigned half=0;half<2;++half){
            for(unsigned round=0;round<4;++round){
                for(unsigned j=0;j<4;++j){
                    const auto& a=detail::schedule_a[round][j];
                    t[a[0]]=t[a[1]]^detail::sbox[4][at(a[2])]^detail::sbox[5][at(a[3])]^detail::sbox[6][at(a[4])]^detail::sbox[7][at(a[5])]^detail::sbox[x[j]][at(a[6])];
                }
                for(unsigned j=0;j<4;++j){
                    const auto& b=detail::schedule_b[round][j];
                    k[ki++]=detail::sbox[4][at(b[0])]^detail::sbox[5][at(b[1])]^detail::sbox[6][at(b[2])]^detail::sbox[7][at(b[3])]^detail::sbox[4+j][at(b[4])];
                }
            }
        }
        for(std::size_t i=0;i<16;++i){masking_[i]=k[i];rotate_[i]=static_cast<byte>(k[16+i]&31);}
    }
    // Reads both input words before writes; exact in-place use is supported.
    void encrypt(std::span<const byte> input,std::span<byte> output) const {crypt(input,output,false);}
    void decrypt(std::span<const byte> input,std::span<byte> output) const {crypt(input,output,true);}
};
}
'''
(root/'src/cast5.hpp').write_text(header,encoding='utf-8')
third=root/'third_party/go-cast5';third.mkdir(parents=True,exist_ok=True)
(third/'LICENSE').write_bytes((go/'LICENSE').read_bytes())
(third/'PROVENANCE.json').write_text(json.dumps({'source':'golang.org/x/crypto@v0.42.0/cast5/cast5.go','source_sha256':hashlib.sha256((go/'cast5/cast5.go').read_bytes()).hexdigest(),'adaptation':'C++20 128-bit-only CAST5 with extracted unmodified S-boxes and key schedule constants','license':'BSD-3-Clause','upstream_copyright':'Copyright 2010 The Go Authors. All rights reserved.','scope':'Legacy protocol interoperability; no upstream code execution'},indent=2)+'\n')
