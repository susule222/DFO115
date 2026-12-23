#include "../src/noekeon.hpp"
#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
namespace {
using byte=dfo115::noekeon::byte;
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
    const auto key=unhex("000102030405060708090a0b0c0d0e0f"), plain=unhex("00070e151c232a31383f464d545b6269"), expected=unhex("a701aa34a5c58045f6bf31c7d03cfe74");
    dfo115::noekeon::Cipher cipher(key); Bytes e(16), d(16); cipher.encrypt(plain,e); require(e==expected,"native encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"native decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"in-place encrypt"); cipher.decrypt(d,d); require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("0102030405060708090a0b0c0d0e0f10"), plain=unhex("01080f161d242b323940474e555c636a"), expected=unhex("6d281eda0ea0c3c6a0e6d821192fda3e");
    dfo115::noekeon::Cipher cipher(key); Bytes e(16), d(16); cipher.encrypt(plain,e); require(e==expected,"native encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"native decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"in-place encrypt"); cipher.decrypt(d,d); require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("4748494a4b4c4d4e4f50515253545556"), plain=unhex("474e555c636a71787f868d949ba2a9b0"), expected=unhex("ae449937db76a17dfa9597a07f6643ad");
    dfo115::noekeon::Cipher cipher(key); Bytes e(16), d(16); cipher.encrypt(plain,e); require(e==expected,"native encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"native decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"in-place encrypt"); cipher.decrypt(d,d); require(d==plain,"in-place decrypt");
    }
    Bytes key(16),plain(16),out(16);dfo115::noekeon::Cipher c(key);
    rejects([&]{dfo115::noekeon::Cipher bad(Bytes(15));});
    rejects([&]{dfo115::noekeon::Cipher bad(Bytes(17));});
    rejects([&]{c.encrypt(std::span<const byte>(plain).first(15),out);});
    rejects([&]{c.decrypt(plain,std::span<byte>(out).first(15));});
    rejects([&]{c.encrypt(Bytes(17),out);});
    rejects([&]{Bytes bad(17);c.decrypt(plain,bad);});
    const auto option=argc>1?std::string_view(argv[1]):std::string_view{};
    if(option=="--vectors"){
        std::cout<<"[";
        for(unsigned v=0;v<256;++v){
            std::array<byte,16> k{};std::array<byte,16> p{},e{},d{};
            for(unsigned i=0;i<16;++i)k[i]=static_cast<byte>((v*37+i*29+(v>>2))&255);
            for(unsigned i=0;i<16;++i)p[i]=static_cast<byte>((v*17+i*41+(v>>3))&255);
            dfo115::noekeon::Cipher cipher(k);cipher.encrypt(p,e);cipher.decrypt(e,d);require(d==p,"vector inverse mismatch");
            if(v)std::cout<<",";
            std::cout<<"{\"key\":\""<<hex(k)<<"\",\"plain\":\""<<hex(p)<<"\",\"cipher\":\""<<hex(e)<<"\"}";
        }
        std::cout<<"]\n";return 0;
    }
    std::cout<<"{\"self_test\":true,\"native_vectors\":3,\"exact_spans_enforced\":true,\"in_place\":true}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

