from pathlib import Path
import re,json,hashlib
root=Path.cwd();source=Path(r'D:\DNF project\service\100服务端\100us\server-us100\internal\game\wire')
s=(source/'skipjack.go').read_text();table=s.split('var skipjackSbox = [256]byte',1)[1].split('func (c *skipjack) g',1)[0].strip()
assert len(re.findall('0x[0-9a-f]{2}',table))==256
prefix='''#pragma once
// Legacy Skipjack interoperability only; unsuitable for new secure protocols.
// Adapted from user-supplied US100 wire/skipjack.go referencing public-domain
// LibTomCrypt (Unlicense). See third_party/dfo-character-ciphers provenance.
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
namespace dfo115::skipjack {
using byte=std::uint8_t;
namespace detail {
inline constexpr byte sbox[256] = '''+table+''';
inline std::uint16_t be16(std::span<const byte> p){return static_cast<std::uint16_t>((std::uint16_t(p[0])<<8)|p[1]);}
inline void put16(std::span<byte> p,std::uint16_t v){p[0]=static_cast<byte>(v>>8);p[1]=static_cast<byte>(v);}
}
class Cipher final {
    std::array<byte,10> key_{};
    std::uint16_t g(std::uint16_t w,unsigned round,bool reverse) const {
        auto a=static_cast<byte>(w>>8),b=static_cast<byte>(w);
        const unsigned start=(round-1)*4;
        for(unsigned n=0;n<4;++n){
            const unsigned i=reverse?3-n:n;
            if(i%2==0)a^=detail::sbox[b^key_[(start+i)%10]];
            else b^=detail::sbox[a^key_[(start+i)%10]];
        }
        return static_cast<std::uint16_t>((std::uint16_t(a)<<8)|b);
    }
public:
    explicit Cipher(std::span<const byte> key){
        if(key.size()!=10)throw std::runtime_error("Skipjack key must be exactly10 bytes");
        std::copy(key.begin(),key.end(),key_.begin());
    }
    void encrypt(std::span<const byte> input,std::span<byte> output) const {
        if(input.size()!=8||output.size()!=8)throw std::runtime_error("Skipjack block must be exactly8 bytes");
        auto a=detail::be16(input.first(2)),b=detail::be16(input.subspan(2,2)),c=detail::be16(input.subspan(4,2)),d=detail::be16(input.subspan(6,2));
        for(unsigned r=1;r<=32;++r){
            const auto v=g(a,r,false);
            if((r-1)/8%2==0){const auto next=static_cast<std::uint16_t>(v^d^r);d=c;c=b;b=v;a=next;}
            else {const auto next=static_cast<std::uint16_t>(a^b^r);a=d;d=c;c=next;b=v;}
        }
        detail::put16(output.first(2),a);detail::put16(output.subspan(2,2),b);detail::put16(output.subspan(4,2),c);detail::put16(output.subspan(6,2),d);
    }
    void decrypt(std::span<const byte> input,std::span<byte> output) const {
        if(input.size()!=8||output.size()!=8)throw std::runtime_error("Skipjack block must be exactly8 bytes");
        auto a=detail::be16(input.first(2)),b=detail::be16(input.subspan(2,2)),c=detail::be16(input.subspan(4,2)),d=detail::be16(input.subspan(6,2));
        for(unsigned r=32;r>0;--r){
            const auto v=g(b,r,true);
            if((r-1)/8%2==0){const auto next=static_cast<std::uint16_t>(a^b^r);a=v;b=c;c=d;d=next;}
            else {const auto next=static_cast<std::uint16_t>(v^c^r);c=d;d=a;a=v;b=next;}
        }
        detail::put16(output.first(2),a);detail::put16(output.subspan(2,2),b);detail::put16(output.subspan(4,2),c);detail::put16(output.subspan(6,2),d);
    }
};
}
'''
(root/'src/skipjack.hpp').write_text(prefix)
vec=source/'testdata/native_cipher_vectors.json';vectors=json.loads(vec.read_text())
p=root/'third_party/dfo-character-ciphers';p.mkdir(exist_ok=True,parents=True)
for name in ['skipjack','noekeon']:
 subset=[v for v in vectors if v['algorithm']==name]
 (root/f'tests/fixtures/{name}_native_vectors.json').write_text(json.dumps(subset,indent=2)+'\n')
 original=source/f'{name}.go'
 (p/f'{name}-PROVENANCE.json').write_text(json.dumps({'source':str(original),'source_sha256':hashlib.sha256(original.read_bytes()).hexdigest(),'retained_native_vector_source':str(vec),'retained_native_vector_sha256':hashlib.sha256(vec.read_bytes()).hexdigest(),'retained_native_vectors':len(subset),'upstream_reference':f'https://github.com/libtom/libtomcrypt/blob/develop/src/ciphers/{name}.c','upstream_reference_license':'Unlicense/public domain per user source comments','network_operations':False,'not_verified':'115US runtime compatibility'},indent=2)+'\n')
