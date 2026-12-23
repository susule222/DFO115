#include "../src/multi2.hpp"
#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
namespace {
using byte=dfo115::multi2::byte;
using Bytes=std::vector<byte>;
Bytes unhex(std::string_view s){
    if(s.size()%2)throw std::runtime_error("odd hex");
    const auto n=[](char c)->unsigned{if(c>='0'&&c<='9')return static_cast<unsigned>(c-'0');if(c>='a'&&c<='f')return static_cast<unsigned>(c-'a'+10);throw std::runtime_error("bad hex");};
    Bytes out;for(std::size_t i=0;i<s.size();i+=2)out.push_back(static_cast<byte>((n(s[i])<<4)|n(s[i+1])));return out;
}
std::string hex(std::span<const byte> b){constexpr auto c="0123456789abcdef";std::string out;for(const auto v:b){out+=c[v>>4];out+=c[v&15];}return out;}
void require(bool b,const char* msg){if(!b)throw std::runtime_error(msg);}
template<class F> void rejects(F fn){try{fn();}catch(const std::runtime_error&){return;}throw std::runtime_error("invalid span accepted");}
}
int main(int argc,char** argv){try{
    {
    const auto key=unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f2021222324252627"), plain=unhex("00070e151c232a31383f464d545b6269"), expected=unhex("0b4329859c382409efc8b0c4261fb1b6");
    const dfo115::multi2::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=8){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,8),std::span<byte>(e).subspan(i,8));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,8),std::span<byte>(d).subspan(i,8));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=8)cipher.encrypt(std::span<const byte>(d).subspan(i,8),std::span<byte>(d).subspan(i,8));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=8)cipher.decrypt(std::span<const byte>(d).subspan(i,8),std::span<byte>(d).subspan(i,8));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f202122232425262728"), plain=unhex("01080f161d242b323940474e555c636a"), expected=unhex("022af423a6d88de0bf3350778e5aaf83");
    const dfo115::multi2::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=8){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,8),std::span<byte>(e).subspan(i,8));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,8),std::span<byte>(d).subspan(i,8));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=8)cipher.encrypt(std::span<const byte>(d).subspan(i,8),std::span<byte>(d).subspan(i,8));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=8)cipher.decrypt(std::span<const byte>(d).subspan(i,8),std::span<byte>(d).subspan(i,8));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("4748494a4b4c4d4e4f505152535455565758595a5b5c5d5e5f606162636465666768696a6b6c6d6e"), plain=unhex("474e555c636a71787f868d949ba2a9b0"), expected=unhex("6a22b1266d2710f7afb118a27b2702db");
    const dfo115::multi2::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=8){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,8),std::span<byte>(e).subspan(i,8));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,8),std::span<byte>(d).subspan(i,8));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=8)cipher.encrypt(std::span<const byte>(d).subspan(i,8),std::span<byte>(d).subspan(i,8));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=8)cipher.decrypt(std::span<const byte>(d).subspan(i,8),std::span<byte>(d).subspan(i,8));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("ff000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20212223242526"), plain=unhex("ff060d141b222930373e454c535a6168"), expected=unhex("4d08285f0655b55a6bb29ab23c0bd9d9");
    const dfo115::multi2::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=8){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,8),std::span<byte>(e).subspan(i,8));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,8),std::span<byte>(d).subspan(i,8));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=8)cipher.encrypt(std::span<const byte>(d).subspan(i,8),std::span<byte>(d).subspan(i,8));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=8)cipher.decrypt(std::span<const byte>(d).subspan(i,8),std::span<byte>(d).subspan(i,8));
    require(d==plain,"in-place decrypt");
    }
    { // Retained upstream CMD433 direction evidence, not a115 runtime claim.
        std::array<byte,40> key{};for(std::size_t i=0;i<40;++i)key[i]=static_cast<byte>((294+i)%127+1);
        const dfo115::multi2::Cipher cipher(key);const auto plain=unhex("0601020304050600"),encrypted=unhex("d80f6d97c25b9550");Bytes out(8);
        cipher.encrypt(plain,out);require(out==encrypted,"CMD433 encryption direction");cipher.decrypt(encrypted,out);require(out==plain,"CMD433 decryption direction");
    }
    Bytes key(40),plain(8),out(8);dfo115::multi2::Cipher c(key);
    rejects([&]{dfo115::multi2::Cipher bad(Bytes(39));});
    rejects([&]{dfo115::multi2::Cipher bad(Bytes(41));});
    rejects([&]{c.encrypt(std::span<const byte>(plain).first(7),out);});
    rejects([&]{c.decrypt(plain,std::span<byte>(out).first(7));});
    rejects([&]{c.encrypt(Bytes(9),out);});
    rejects([&]{Bytes bad(9);c.decrypt(plain,bad);});
    const auto option=argc>1?std::string_view(argv[1]):std::string_view{};
    if(option=="--vectors"){
        std::cout<<"[";
        for(unsigned v=0;v<256;++v){
            std::array<byte,40> k{};std::array<byte,8> p{},e{},d{};
            for(unsigned i=0;i<40;++i)k[i]=static_cast<byte>((v*37+i*29+(v>>2))&255);
            for(unsigned i=0;i<8;++i)p[i]=static_cast<byte>((v*17+i*41+(v>>3))&255);
            dfo115::multi2::Cipher cipher(k);cipher.encrypt(p,e);cipher.decrypt(e,d);require(d==p,"vector inverse mismatch");
            if(v)std::cout<<",";
            std::cout<<"{\"key\":\""<<hex(k)<<"\",\"plain\":\""<<hex(p)<<"\",\"cipher\":\""<<hex(e)<<"\"}";
        }
        std::cout<<"]\n";return 0;
    }
    std::cout<<"{\"self_test\":true,\"native_vectors\":4,\"exact_spans_enforced\":true,\"in_place\":true}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

