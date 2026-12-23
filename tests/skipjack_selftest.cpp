#include "../src/skipjack.hpp"
#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
namespace {
using byte=dfo115::skipjack::byte;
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
    const auto key=unhex("00010203040506070809"), plain=unhex("00070e151c232a31"), expected=unhex("23f15aa3f9a1bc03");
    dfo115::skipjack::Cipher cipher(key); Bytes e(8), d(8); cipher.encrypt(plain,e); require(e==expected,"native encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"native decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"in-place encrypt"); cipher.decrypt(d,d); require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("0102030405060708090a"), plain=unhex("01080f161d242b32"), expected=unhex("51b79f7e963a2dd5");
    dfo115::skipjack::Cipher cipher(key); Bytes e(8), d(8); cipher.encrypt(plain,e); require(e==expected,"native encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"native decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"in-place encrypt"); cipher.decrypt(d,d); require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("4748494a4b4c4d4e4f50"), plain=unhex("474e555c636a7178"), expected=unhex("7ac9cad77677bb3a");
    dfo115::skipjack::Cipher cipher(key); Bytes e(8), d(8); cipher.encrypt(plain,e); require(e==expected,"native encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"native decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"in-place encrypt"); cipher.decrypt(d,d); require(d==plain,"in-place decrypt");
    }
    { // Published standard Skipjack known-answer vector, separate from native fixtures.
        const auto k=unhex("00998877665544332211"), p=unhex("33221100ddccbbaa"), e=unhex("2587cae27a12d300");
        const dfo115::skipjack::Cipher cipher(k);Bytes out(8);cipher.encrypt(p,out);require(out==e,"standard Skipjack KAT");cipher.decrypt(e,out);require(out==p,"standard Skipjack inverse KAT");
    }
    Bytes key(10),plain(8),out(8);dfo115::skipjack::Cipher c(key);
    rejects([&]{dfo115::skipjack::Cipher bad(Bytes(9));});
    rejects([&]{dfo115::skipjack::Cipher bad(Bytes(11));});
    rejects([&]{c.encrypt(std::span<const byte>(plain).first(7),out);});
    rejects([&]{c.decrypt(plain,std::span<byte>(out).first(7));});
    rejects([&]{c.encrypt(Bytes(9),out);});
    rejects([&]{Bytes bad(9);c.decrypt(plain,bad);});
    const auto option=argc>1?std::string_view(argv[1]):std::string_view{};
    if(option=="--vectors"){
        std::cout<<"[";
        for(unsigned v=0;v<256;++v){
            std::array<byte,10> k{};std::array<byte,8> p{},e{},d{};
            for(unsigned i=0;i<10;++i)k[i]=static_cast<byte>((v*37+i*29+(v>>2))&255);
            for(unsigned i=0;i<8;++i)p[i]=static_cast<byte>((v*17+i*41+(v>>3))&255);
            dfo115::skipjack::Cipher cipher(k);cipher.encrypt(p,e);cipher.decrypt(e,d);require(d==p,"vector inverse mismatch");
            if(v)std::cout<<",";
            std::cout<<"{\"key\":\""<<hex(k)<<"\",\"plain\":\""<<hex(p)<<"\",\"cipher\":\""<<hex(e)<<"\"}";
        }
        std::cout<<"]\n";return 0;
    }
    std::cout<<"{\"self_test\":true,\"native_vectors\":3,\"exact_spans_enforced\":true,\"in_place\":true}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

