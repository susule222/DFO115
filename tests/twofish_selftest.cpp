#include "../src/twofish.hpp"
#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
namespace {
using byte=dfo115::twofish::byte;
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
    const auto key=unhex("d43bb7556ea32e46f2a282b7d45b4e0d57ff739d4dc92c1bd7fc01700cc8216f"), plain=unhex("90afe91bb288544f2c32dc239b2635e6"), expected=unhex("6cb4561c40bf0a9705931cb6d408e7fa");
    const dfo115::twofish::Cipher cipher(key); Bytes e(16), d(16); cipher.encrypt(plain,e); require(e==expected,"standard encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"standard decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"in-place encrypt"); cipher.decrypt(d,d); require(d==plain,"in-place decrypt");
    Bytes iterate(16);for(unsigned i=0;i<1000;++i)cipher.encrypt(iterate,iterate);for(unsigned i=0;i<1000;++i)cipher.decrypt(iterate,iterate);require(iterate==Bytes(16),"1000 iteration inverse");
    }
    {
    const auto key=unhex("0123456789abcdeffedcba987654321000112233445566778899aabbccddeeff"), plain=unhex("00000000000000000000000000000000"), expected=unhex("37527be0052334b89f0cfccae87cfa20");
    const dfo115::twofish::Cipher cipher(key); Bytes e(16), d(16); cipher.encrypt(plain,e); require(e==expected,"standard encryption mismatch"); cipher.decrypt(expected,d); require(d==plain,"standard decryption mismatch"); cipher.encrypt(d,d); require(d==expected,"in-place encrypt"); cipher.decrypt(d,d); require(d==plain,"in-place decrypt");
    Bytes iterate(16);for(unsigned i=0;i<1000;++i)cipher.encrypt(iterate,iterate);for(unsigned i=0;i<1000;++i)cipher.decrypt(iterate,iterate);require(iterate==Bytes(16),"1000 iteration inverse");
    }
    Bytes key(32),plain(16),out(16);dfo115::twofish::Cipher c(key);
    rejects([&]{dfo115::twofish::Cipher bad(Bytes(31));});
    rejects([&]{dfo115::twofish::Cipher bad(Bytes(33));});
    rejects([&]{dfo115::twofish::Cipher bad(Bytes(16));});
    rejects([&]{dfo115::twofish::Cipher bad(Bytes(24));});
    rejects([&]{c.encrypt(std::span<const byte>(plain).first(15),out);});
    rejects([&]{c.decrypt(plain,std::span<byte>(out).first(15));});
    rejects([&]{c.encrypt(Bytes(17),out);});
    rejects([&]{Bytes bad(17);c.decrypt(plain,bad);});
    const auto option=argc>1?std::string_view(argv[1]):std::string_view{};
    if(option=="--vectors"){
        std::cout<<"[";
        for(unsigned v=0;v<256;++v){
            std::array<byte,32> k{};std::array<byte,16> p{},e{},d{};
            for(unsigned i=0;i<32;++i)k[i]=static_cast<byte>((v*37+i*29+(v>>2))&255);
            for(unsigned i=0;i<16;++i)p[i]=static_cast<byte>((v*17+i*41+(v>>3))&255);
            dfo115::twofish::Cipher cipher(k);cipher.encrypt(p,e);cipher.decrypt(e,d);require(d==p,"vector inverse mismatch");
            if(v)std::cout<<",";
            std::cout<<"{\"key\":\""<<hex(k)<<"\",\"plain\":\""<<hex(p)<<"\",\"cipher\":\""<<hex(e)<<"\"}";
        }
        std::cout<<"]\n";return 0;
    }
    std::cout<<"{\"self_test\":true,\"standard_vectors\":2,\"exact_spans_enforced\":true,\"in_place\":true}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

