#include "../src/cast5.hpp"
#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
namespace {
using byte=dfo115::cast5::byte;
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
    const auto key=unhex("0123456712345678234567893456789a");
    const auto plain=unhex("0123456789abcdef"), expected=unhex("238b4fe5847e44b2");
    dfo115::cast5::Cipher c(key);Bytes encrypted(8),decrypted(8);
    c.encrypt(plain,encrypted);require(encrypted==expected,"RFC2144 encryption mismatch");
    c.decrypt(expected,decrypted);require(decrypted==plain,"RFC2144 decryption mismatch");
    c.encrypt(decrypted,decrypted);require(decrypted==expected,"in-place encrypt mismatch");
    c.decrypt(decrypted,decrypted);require(decrypted==plain,"in-place decrypt mismatch");
    rejects([&]{dfo115::cast5::Cipher bad(std::span<const byte>(key).first(15));});
    rejects([&]{dfo115::cast5::Cipher bad(Bytes(17));});
    rejects([&]{c.encrypt(std::span<const byte>(plain).first(7),encrypted);});
    rejects([&]{c.decrypt(plain,std::span<byte>(encrypted).first(7));});
    rejects([&]{c.encrypt(Bytes(9),encrypted);});
    rejects([&]{Bytes out(9);c.decrypt(plain,out);});
    const auto option=argc>1?std::string_view(argv[1]):std::string_view{};
    if(option=="--vectors"){
        std::cout<<"[";
        for(unsigned v=0;v<256;++v){
            std::array<byte,16> k{};std::array<byte,8> p{},e{},d{};
            for(unsigned i=0;i<16;++i)k[i]=static_cast<byte>((v*37+i*29+(v>>2))&255);
            for(unsigned i=0;i<8;++i)p[i]=static_cast<byte>((v*17+i*41+(v>>3))&255);
            dfo115::cast5::Cipher cipher(k);cipher.encrypt(p,e);cipher.decrypt(e,d);require(d==p,"vector inverse mismatch");
            if(v)std::cout<<",";
            std::cout<<"{\"key\":\""<<hex(k)<<"\",\"plain\":\""<<hex(p)<<"\",\"cipher\":\""<<hex(e)<<"\"}";
        }
        std::cout<<"]\n";return 0;
    }
    auto a=key,b=key;const unsigned iterations=option=="--full"?1000000:1000;
    for(unsigned i=0;i<iterations;++i){
        dfo115::cast5::Cipher cb(b);cb.encrypt(std::span<const byte>(a).first(8),std::span<byte>(a).first(8));cb.encrypt(std::span<const byte>(a).subspan(8),std::span<byte>(a).subspan(8));
        dfo115::cast5::Cipher ca(a);ca.encrypt(std::span<const byte>(b).first(8),std::span<byte>(b).first(8));ca.encrypt(std::span<const byte>(b).subspan(8),std::span<byte>(b).subspan(8));
    }
    require(hex(a)==(iterations==1000?"23f73b14b02a2ad7dfb9f2c35644798d":"eea9d0a249fd3ba6b3436fb89d6dca92"),"iterated A mismatch");
    require(hex(b)==(iterations==1000?"e5bf37eff14c456a40b21ce369370a9f":"b2c95eb00c31ad7180ac05b8e83d696e"),"iterated B mismatch");
    std::cout<<"{\"self_test\":true,\"rfc2144_128bit\":true,\"exact_spans_enforced\":true,\"in_place\":true,\"iterations\":"<<iterations<<"}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

