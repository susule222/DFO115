#include "../src/rc6.hpp"
#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
namespace {
using byte=dfo115::rc6::byte;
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
    const auto key=unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f202122232425262728292a2b2c2d2e2f303132333435363738393a3b"), plain=unhex("00070e151c232a31383f464d545b6269"), expected=unhex("f1db0f094699184e083acaf2a63e372c");
    dfo115::rc6::Cipher cipher(key); Bytes e(16), d(16); cipher.encrypt(plain,e); require(e==expected,"native RC6 encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"native RC6 decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"RC6 in-place encryption"); cipher.decrypt(d,d); require(d==plain,"RC6 in-place decryption");
    }
    {
    const auto key=unhex("0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c"), plain=unhex("01080f161d242b323940474e555c636a"), expected=unhex("e850a19e090a3dcca490ffc3c3fc34d8");
    dfo115::rc6::Cipher cipher(key); Bytes e(16), d(16); cipher.encrypt(plain,e); require(e==expected,"native RC6 encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"native RC6 decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"RC6 in-place encryption"); cipher.decrypt(d,d); require(d==plain,"RC6 in-place decryption");
    }
    {
    const auto key=unhex("4748494a4b4c4d4e4f505152535455565758595a5b5c5d5e5f606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f808182"), plain=unhex("474e555c636a71787f868d949ba2a9b0"), expected=unhex("a435201c2b87911e18c119a8f06a8d92");
    dfo115::rc6::Cipher cipher(key); Bytes e(16), d(16); cipher.encrypt(plain,e); require(e==expected,"native RC6 encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"native RC6 decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"RC6 in-place encryption"); cipher.decrypt(d,d); require(d==plain,"RC6 in-place decryption");
    }
    Bytes key(60),plain(16),out(16);dfo115::rc6::Cipher c(key);
    rejects([&]{dfo115::rc6::Cipher bad(Bytes(59));});
    rejects([&]{dfo115::rc6::Cipher bad(Bytes(61));});
    rejects([&]{c.encrypt(std::span<const byte>(plain).first(15),out);});
    rejects([&]{c.decrypt(plain,std::span<byte>(out).first(15));});
    rejects([&]{c.encrypt(Bytes(17),out);});
    rejects([&]{Bytes bad(17);c.decrypt(plain,bad);});
    auto tail=key;for(std::size_t i=32;i<60;++i)tail[i]=0xff;
    dfo115::rc6::Cipher tailCipher(tail);Bytes e1(16),e2(16);c.encrypt(plain,e1);tailCipher.encrypt(plain,e2);require(e1==e2,"RC6 key tail unexpectedly used");
    const auto option=argc>1?std::string_view(argv[1]):std::string_view{};
    if(option=="--vectors"){
        std::cout<<"[";
        for(unsigned v=0;v<256;++v){
            std::array<byte,60> k{};std::array<byte,16> p{},e{},d{};
            for(unsigned i=0;i<60;++i)k[i]=static_cast<byte>((v*37+i*29+(v>>2))&255);
            for(unsigned i=0;i<16;++i)p[i]=static_cast<byte>((v*17+i*41+(v>>3))&255);
            dfo115::rc6::Cipher cipher(k);cipher.encrypt(p,e);cipher.decrypt(e,d);require(d==p,"vector inverse mismatch");
            if(v)std::cout<<",";
            std::cout<<"{\"key\":\""<<hex(k)<<"\",\"plain\":\""<<hex(p)<<"\",\"cipher\":\""<<hex(e)<<"\"}";
        }
        std::cout<<"]\n";return 0;
    }
    std::cout<<"{\"self_test\":true,\"native_vectors\":3,\"exact_spans_enforced\":true,\"in_place\":true,\"key_tail_ignored\":true}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

