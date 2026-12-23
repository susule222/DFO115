#pragma once
// Bounded US100-derived codec candidates. Each opcode needs independent 115US
// runtime validation; cryptographic correctness alone is not business success.
#include "game_request.hpp"
#include "cast5.hpp"
#include "rc6.hpp"
#include "skipjack.hpp"
#include "noekeon.hpp"
#include "channel_wire.hpp"
#include "multi2.hpp"
#include "xor32.hpp"
#include "twofish.hpp"
#include "dfo_blowfish.hpp"
#include "combat.hpp"
#include "area.hpp"
#include <string>

namespace dfo115::native_login {
using game_request::Bytes;
using game_request::byte;
inline void xtea_encrypt(std::span<const byte> key, std::span<const byte> in, std::span<byte> out) {
    using namespace game_request::detail;
    if(key.size()!=16 || in.size()!=8 || out.size()!=8)throw std::runtime_error("XTEA sizes");
    std::array<std::uint32_t,4> k{};
    for(unsigned i=0;i<4;++i)k[i]=u32be(key.subspan(i*4,4));
    auto a=u32be(in.first(4)), b=u32be(in.subspan(4));
    std::uint32_t sum=0;
    for(unsigned i=0;i<32;++i){
        a+=(((b<<4)^(b>>5))+b)^(sum+k[sum&3]);
        sum+=0x9e3779b9u;
        b+=(((a<<4)^(a>>5))+a)^(sum+k[(sum>>11)&3]);
    }
    put_u32be(out.first(4),a);put_u32be(out.subspan(4),b);
}
inline Bytes crypt(std::span<const byte> seed,std::uint16_t id,std::span<const byte> input,bool encrypt){
    game_preface::validate_seed(seed);
    // Original 2.38.8.22 dispatch uses id % 14; CMD44 shares the previously
    // verified CMD2 slot, not a new key. Its ACK is not enabled in the session.
    const bool rc6_slot2=id==2 || id==16 || id==30 || id==44;
    // Admission is checked separately by NativeSession. No implicit support
    // for unrelated commands with the same remainder.
    const bool xor_slot10=id==24 || id==38;
    const bool combat_slot11=id==2377 || id==39;
    const bool twofish_slot3=id==143 || id==3 || id==45 || id==31;
    const bool cast5_slot1=id==1 || id==15 || id==29;
    const bool xtea_slot0=id==1554 || id==14 || id==28 || id==42;
    const bool aes_slot4=id==4 || id==46;
    const bool blowfish_slot7=id==7 || id==35 || id==623;
    const bool le_slot8=id==8 || id==848 || id==36;
    const bool multi2_slot13=id==433 || id==13 || id==27;
    if(!xtea_slot0 && !cast5_slot1 && !multi2_slot13 && !rc6_slot2 && !xor_slot10 && !combat_slot11 && !twofish_slot3 && id!=37 && !le_slot8 && !blowfish_slot7 && id!=5 && id!=684 && !aes_slot4 && id!=124 && id!=2826 && id!=19)throw std::runtime_error("unsupported native opcode");
    const std::size_t align=xtea_slot0 || rc6_slot2 || id==37 || id==684 || id==124 || id==2826 || aes_slot4 || twofish_slot3?16:xor_slot10?4:8;
    if(input.size()>65536 || (!encrypt && input.size()%align))
        throw std::runtime_error("native login payload bounds");
    Bytes plain(input.begin(),input.end());
    if(encrypt)plain.resize((plain.size()+align-1)/align*align,0);
    Bytes out(plain.size());
    if(aes_slot4 && !plain.empty()){
        channel_wire::detail::AesProvider provider;
        channel_wire::detail::AesKey key(provider.handle,seed.subspan(124,16));
        ULONG written=0;
        const auto status=encrypt?BCryptEncrypt(key.handle,plain.data(),static_cast<ULONG>(plain.size()),nullptr,nullptr,0,out.data(),static_cast<ULONG>(out.size()),&written,0):
            BCryptDecrypt(key.handle,plain.data(),static_cast<ULONG>(plain.size()),nullptr,nullptr,0,out.data(),static_cast<ULONG>(out.size()),&written,0);
        if(status<0 || written!=out.size())throw std::runtime_error("native AES operation failed");
        return out;
    }
    const std::size_t block=rc6_slot2 || id==37 || id==684 || id==124 || id==2826 || twofish_slot3?16:xor_slot10?4:8;
    for(std::size_t i=0;i<plain.size();i+=block){
        const auto src=std::span<const byte>(plain).subspan(i,block);
        const auto dst=std::span<byte>(out).subspan(i,block);
        if(xtea_slot0){
            if(encrypt)xtea_encrypt(seed.first(16),src,dst);
            else game_request::detail::xtea_be_decrypt(seed.first(16),src,dst);
        }else if(cast5_slot1){
            const cast5::Cipher c(seed.subspan(16,16));
            if(encrypt)c.encrypt(src,dst);else c.decrypt(src,dst);
        }else if(rc6_slot2){
            const rc6::Cipher c(seed.subspan(32,60));
            if(encrypt)c.encrypt(src,dst);else c.decrypt(src,dst);
        }else if(id==37){
            const area::Cipher c(seed.subspan(238,16));
            if(encrypt)c.encrypt(src,dst);else c.decrypt(src,dst);
        }else if(twofish_slot3){
            const twofish::Cipher c(seed.subspan(92,32));
            if(encrypt)c.encrypt(src,dst);else c.decrypt(src,dst);
        }else if(blowfish_slot7){
            const blowfish::Cipher c(seed.subspan(166,56));
            if(encrypt)c.encrypt(src,dst);else c.decrypt(src,dst);
        }else if(combat_slot11){
            const combat::Cipher c(seed.subspan(262,16));
            if(encrypt)c.encrypt(src,dst);else c.decrypt(src,dst);
        }else if(id==5 || id==19){
            const skipjack::Cipher c(seed.subspan(140,10));
            if(encrypt)c.encrypt(src,dst);else c.decrypt(src,dst);
        }else if(id==684 || id==124 || id==2826){
            const noekeon::Cipher c(seed.subspan(278,16));
            if(encrypt)c.encrypt(src,dst);else c.decrypt(src,dst);
        }else if(xor_slot10){
            const xor32::Cipher c(seed.subspan(254,8));
            if(encrypt)c.encrypt(src,dst);else c.decrypt(src,dst);
        }else if(multi2_slot13){
            const multi2::Cipher c(seed.subspan(294,40));
            if(encrypt)c.encrypt(src,dst);else c.decrypt(src,dst);
        }else{
            // slot8 XTEA-LE: translate key/block words to the tested BE primitive.
            std::array<byte,16> key{};std::array<byte,8> swapped{},result{};
            constexpr std::size_t offset=16+16+60+32+16+10+16+56;
            for(std::size_t j=0;j<16;++j)key[j]=seed[offset+(j/4)*4+3-j%4];
            for(std::size_t j=0;j<8;++j)swapped[j]=src[(j/4)*4+3-j%4];
            if(encrypt)xtea_encrypt(key,swapped,result);else game_request::detail::xtea_be_decrypt(key,swapped,result);
            for(std::size_t j=0;j<8;++j)dst[j]=result[(j/4)*4+3-j%4];
        }
    }
    return out;
}
inline Bytes response(std::span<const byte> seed,std::uint16_t id,std::span<const byte> plain,byte kind=1){
    if(kind>1)throw std::runtime_error("invalid server packet kind");
    const auto cipher=crypt(seed,id,plain,true);
    Bytes raw(16+cipher.size(),0);
    raw[0]=kind; raw[1]=static_cast<byte>(id);raw[2]=static_cast<byte>(id>>8);
    game_preface::detail::put_u32le(std::span<byte>(raw).subspan(3,4),static_cast<std::uint32_t>(raw.size()));
    raw[11]=game_preface::checksum(cipher);
    std::copy(cipher.begin(),cipher.end(),raw.begin()+16);
    return raw;
}
inline Bytes request(std::span<const byte> seed,const game_request::Frame& f){
    if(f.kind!=1)throw std::runtime_error("not a native command");
    // CMD475 has no cipher blocks. Verify the sequence checksum without
    // admitting a new codec, a nonempty body or an invented success ACK.
    if(f.id==475){
        game_preface::validate_seed(seed);
        if(f.raw.size()!=13 || game_preface::checksum(std::span<const byte>(f.raw).subspan(11,2))!=f.raw[7])
            throw std::runtime_error("invalid CMD475 header-only request");
        return {};
    }
    auto plain=crypt(seed,f.id,std::span<const byte>(f.raw).subspan(13),false);
    Bytes check{f.raw[11],f.raw[12]};check.insert(check.end(),plain.begin(),plain.end());
    if(game_preface::checksum(check)!=f.raw[7])throw std::runtime_error("native command checksum mismatch");
    return plain;
}
inline std::string precheck_name(std::span<const byte> plain){
    if(plain.size()<8)throw std::runtime_error("precheck too short");
    const auto len=game_request::detail::u32le(plain.first(4));
    if(!len || len>64 || len+5>plain.size() || plain[4+len]!=0)
        throw std::runtime_error("precheck name bounds or terminator");
    for(const auto c:plain.subspan(4,len))
        if(c<0x21 || c>0x7e)throw std::runtime_error("precheck lab name not ASCII");
    return {reinterpret_cast<const char*>(plain.data()+4),len};
}
}
