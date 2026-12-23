#include "../src/xor32.hpp"
#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
namespace {
using byte=dfo115::xor32::byte;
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
    const auto key=unhex("0001020304050607"), plain=unhex("00070e15"), expected=unhex("04020812");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("0001020304050607"), plain=unhex("00070e151c232a31383f464d545b626970777e85"), expected=unhex("0402081218262c363c3a404a505e646e74727882");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("0001020304050607"), plain=unhex("00070e151c232a31383f464d545b626970777e858c939aa1a8afb6bdc4cbd2d9e0e7eef5fc030a11181f262d343b424950575e656c737a81888f969da4abb2b9"), expected=unhex("0402081218262c363c3a404a505e646e7472788288969ca6acaab0bac0ced4dee4e2e8f2f8060c161c1a202a303e444e5452586268767c868c8a909aa0aeb4be");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("0001020304050607"), plain=unhex("00070e151c232a31383f464d545b626970777e858c939aa1a8afb6bdc4cbd2d9e0e7eef5fc030a11181f262d343b424950575e656c737a81888f969da4abb2b9c0c7ced5"), expected=unhex("0402081218262c363c3a404a505e646e7472788288969ca6acaab0bac0ced4dee4e2e8f2f8060c161c1a202a303e444e5452586268767c868c8a909aa0aeb4bec4c2c8d2");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("0102030405060708"), plain=unhex("01080f16"), expected=unhex("040e081e");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("0102030405060708"), plain=unhex("01080f161d242b323940474e555c636a71787f86"), expected=unhex("040e081e18222c3a3c464046505a6462747e788e");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("0102030405060708"), plain=unhex("01080f161d242b323940474e555c636a71787f868d949ba2a9b0b7bec5ccd3dae1e8eff6fd040b121920272e353c434a51585f666d747b828990979ea5acb3ba"), expected=unhex("040e081e18222c3a3c464046505a6462747e788e88929caaacb6b0b6c0cad4d2e4eee8fef8020c1a1c262026303a4442545e586e68727c8a8c969096a0aab4b2");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("0102030405060708"), plain=unhex("01080f161d242b323940474e555c636a71787f868d949ba2a9b0b7bec5ccd3dae1e8eff6fd040b121920272e353c434a51585f666d747b828990979ea5acb3bac1c8cfd6"), expected=unhex("040e081e18222c3a3c464046505a6462747e788e88929caaacb6b0b6c0cad4d2e4eee8fef8020c1a1c262026303a4442545e586e68727c8a8c969096a0aab4b2c4cec8de");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("4748494a4b4c4d4e"), plain=unhex("474e555c"), expected=unhex("0c021812");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("4748494a4b4c4d4e"), plain=unhex("474e555c636a71787f868d949ba2a9b0b7bec5cc"), expected=unhex("0c02181228263c3634cac0dad0eee4fefcf28882");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("4748494a4b4c4d4e"), plain=unhex("474e555c636a71787f868d949ba2a9b0b7bec5ccd3dae1e8eff6fd040b121920272e353c434a51585f666d747b828990979ea5acb3bac1c8cfd6dde4ebf2f900"), expected=unhex("0c02181228263c3634cac0dad0eee4fefcf288829896aca6a4bab04a405e546e6c62787208061c16142a203a30cec4dedcd2e8e2f8f68c86849a90aaa0beb44e");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("4748494a4b4c4d4e"), plain=unhex("474e555c636a71787f868d949ba2a9b0b7bec5ccd3dae1e8eff6fd040b121920272e353c434a51585f666d747b828990979ea5acb3bac1c8cfd6dde4ebf2f900070e151c"), expected=unhex("0c02181228263c3634cac0dad0eee4fefcf288829896aca6a4bab04a405e546e6c62787208061c16142a203a30cec4dedcd2e8e2f8f68c86849a90aaa0beb44e4c425852");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("ff00010203040506"), plain=unhex("ff060d14"), expected=unhex("fc020812");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("ff00010203040506"), plain=unhex("ff060d141b222930373e454c535a61686f767d84"), expected=unhex("fc02081218262c36343a404a505e646e6c727882");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("ff00010203040506"), plain=unhex("ff060d141b222930373e454c535a61686f767d848b9299a0a7aeb5bcc3cad1d8dfe6edf4fb020910171e252c333a41484f565d646b727980878e959ca3aab1b8"), expected=unhex("fc02081218262c36343a404a505e646e6c72788288969ca6a4aab0bac0ced4dedce2e8f2f8060c16141a202a303e444e4c52586268767c86848a909aa0aeb4be");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    {
    const auto key=unhex("ff00010203040506"), plain=unhex("ff060d141b222930373e454c535a61686f767d848b9299a0a7aeb5bcc3cad1d8dfe6edf4fb020910171e252c333a41484f565d646b727980878e959ca3aab1b8bfc6cdd4"), expected=unhex("fc02081218262c36343a404a505e646e6c72788288969ca6a4aab0bac0ced4dedce2e8f2f8060c16141a202a303e444e4c52586268767c86848a909aa0aeb4bebcc2c8d2");
    const dfo115::xor32::Cipher cipher(key); Bytes e(plain.size()), d(plain.size());
    for(std::size_t i=0;i<plain.size();i+=4){
        cipher.encrypt(std::span<const byte>(plain).subspan(i,4),std::span<byte>(e).subspan(i,4));
        cipher.decrypt(std::span<const byte>(expected).subspan(i,4),std::span<byte>(d).subspan(i,4));
    }
    require(e==expected,"native encryption mismatch");require(d==plain,"native decryption mismatch");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.encrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==expected,"in-place encrypt");
    for(std::size_t i=0;i<plain.size();i+=4)cipher.decrypt(std::span<const byte>(d).subspan(i,4),std::span<byte>(d).subspan(i,4));
    require(d==plain,"in-place decrypt");
    }
    Bytes key(8),plain(4),out(4);dfo115::xor32::Cipher c(key);
    rejects([&]{dfo115::xor32::Cipher bad(Bytes(7));});
    rejects([&]{dfo115::xor32::Cipher bad(Bytes(9));});
    rejects([&]{c.encrypt(std::span<const byte>(plain).first(3),out);});
    rejects([&]{c.decrypt(plain,std::span<byte>(out).first(3));});
    rejects([&]{c.encrypt(Bytes(5),out);});
    rejects([&]{Bytes bad(5);c.decrypt(plain,bad);});
    auto altered=key;for(std::size_t i=0;i<4;++i)altered[i]=0xff;const dfo115::xor32::Cipher alteredCipher(altered);Bytes e1(4),e2(4);c.encrypt(plain,e1);alteredCipher.encrypt(plain,e2);require(e1==e2,"XOR32 first4 should be ignored");
    const auto option=argc>1?std::string_view(argv[1]):std::string_view{};
    if(option=="--vectors"){
        std::cout<<"[";
        for(unsigned v=0;v<256;++v){
            std::array<byte,8> k{};std::array<byte,4> p{},e{},d{};
            for(unsigned i=0;i<8;++i)k[i]=static_cast<byte>((v*37+i*29+(v>>2))&255);
            for(unsigned i=0;i<4;++i)p[i]=static_cast<byte>((v*17+i*41+(v>>3))&255);
            dfo115::xor32::Cipher cipher(k);cipher.encrypt(p,e);cipher.decrypt(e,d);require(d==p,"vector inverse mismatch");
            if(v)std::cout<<",";
            std::cout<<"{\"key\":\""<<hex(k)<<"\",\"plain\":\""<<hex(p)<<"\",\"cipher\":\""<<hex(e)<<"\"}";
        }
        std::cout<<"]\n";return 0;
    }
    std::cout<<"{\"self_test\":true,\"native_vectors\":16,\"exact_spans_enforced\":true,\"in_place\":true}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

