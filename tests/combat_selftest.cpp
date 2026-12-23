#include "../src/combat.hpp"
#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace cb = dfo115::combat;
namespace {
using Bytes = std::vector<cb::byte>;
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
template<class F> void reject(F f) {
    try { f(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("invalid Combat input accepted");
}
Bytes unhex(std::string_view text) {
    require(text.size()%2 == 0,"bad hex size");
    const auto nibble = [](char c) -> unsigned {
        if (c >= '0' && c <= '9') return static_cast<unsigned>(c-'0');
        if (c >= 'a' && c <= 'f') return static_cast<unsigned>(c-'a'+10);
        throw std::runtime_error("bad hex");
    };
    Bytes out;
    for (std::size_t i=0;i<text.size();i+=2) out.push_back(static_cast<cb::byte>((nibble(text[i])<<4)|nibble(text[i+1])));
    return out;
}
std::string hex(std::span<const cb::byte> data) {
    constexpr std::string_view chars="0123456789abcdef";
    std::string out;
    for (auto b:data) { out+=chars[b>>4]; out+=chars[b&15]; }
    return out;
}
struct Vector { std::string_view key,plain,cipher; };
constexpr std::array<Vector,4> native{{
    {"000102030405060708090a0b0c0d0e0f","00070e151c232a31383f464d545b626970777e858c939aa1","dfb8a7dc7bf4cb76265dc87f6e499ca64ff829d1065a1baa"},
    {"0102030405060708090a0b0c0d0e0f10","01080f161d242b323940474e555c636a71787f868d949ba2","ce7d0756716c0ade4bc02ed9fbd0096cc8e28f2f1d4e9641"},
    {"4748494a4b4c4d4e4f50515253545556","474e555c636a71787f868d949ba2a9b0b7bec5ccd3dae1e8","1161bb31284ca49b5dd151bf332b369ecd690c217b5a0309"},
    {"eeeff0f1f2f3f4f5f6f7f8f9fafbfcfd","eef5fc030a11181f262d343b424950575e656c737a81888f","fed5fc89a176f3573872526f9c96b58cdcaf87fb59be346b"}
}};
}
int main(int argc,char** argv) {
    try {
        const auto option=argc>1?std::string_view(argv[1]):std::string_view{};
        require(argc<=2 && (option.empty() || option=="--self-test" || option=="--vectors"),"usage: combat_selftest [--self-test|--vectors]");
        for (const auto& v:native) {
            const auto key=unhex(v.key), plain=unhex(v.plain), expected=unhex(v.cipher);
            cb::Cipher cipher(key);
            Bytes encoded(24),decoded(24);
            for (std::size_t i=0;i<24;i+=8) {
                cipher.encrypt(std::span<const cb::byte>(plain).subspan(i,8),std::span<cb::byte>(encoded).subspan(i,8));
                cipher.decrypt(std::span<const cb::byte>(expected).subspan(i,8),std::span<cb::byte>(decoded).subspan(i,8));
            }
            require(encoded==expected,"native encryption mismatch");
            require(decoded==plain,"native decryption direction mismatch");
            auto block=std::span<cb::byte>(decoded).first(8);
            cipher.encrypt(block,block); cipher.decrypt(block,block);
            require(decoded==plain,"in-place mismatch");
            std::array<cb::byte,9> overlap{};
            std::copy_n(plain.begin(),8,overlap.begin());
            cipher.encrypt(std::span<const cb::byte>(overlap).first(8),std::span<cb::byte>(overlap).subspan(1,8));
            require(std::equal(expected.begin(),expected.begin()+8,overlap.begin()+1),"overlap encryption mismatch");
            cipher.decrypt(std::span<const cb::byte>(overlap).subspan(1,8),std::span<cb::byte>(overlap).first(8));
            require(std::equal(plain.begin(),plain.begin()+8,overlap.begin()),"overlap decryption mismatch");
        }
        std::array<cb::byte,16> key{};
        std::array<cb::byte,8> block{},out{};
        cb::Cipher zero(key);
        for (std::size_t n:{0u,1u,15u,17u,32u}) reject([&]{cb::Cipher bad{Bytes(n)};(void)bad;});
        for (std::size_t n:{0u,1u,7u,9u,16u}) {
            reject([&]{zero.encrypt(Bytes(n),out);}); reject([&]{zero.decrypt(Bytes(n),out);});
            Bytes bad(n);
            reject([&]{zero.encrypt(block,bad);}); reject([&]{zero.decrypt(block,bad);});
        }
        zero.encrypt(block,out);
        for (std::size_t i=0;i<16;++i) {
            auto changed=key;changed[i]=1;
            std::array<cb::byte,8> changed_out{};
            cb::Cipher(changed).encrypt(block,changed_out);
            require(changed_out!=out,"key byte ignored");
        }
        std::cout << "{\"success\":true,\"legacy_candidate\":true,\"slot\":11,\"key_offset\":262,\"key_bytes\":16,\"block_bytes\":8,\"alignment\":8,\"native_blocks\":12,\"vectors\":[";
        if (option=="--vectors") for (unsigned n=0;n<64;++n) {
            for (unsigned j=0;j<16;++j) key[j]=static_cast<cb::byte>(n*37+j*19);
            for (unsigned j=0;j<8;++j) block[j]=static_cast<cb::byte>(n*11+j*29);
            cb::Cipher c(key); c.encrypt(block,out);
            std::array<cb::byte,8> recovered{};c.decrypt(out,recovered);
            require(recovered==block,"differential vector roundtrip mismatch");
            if(n)std::cout<<',';
            std::cout<<"{\"key\":\""<<hex(key)<<"\",\"plain\":\""<<hex(block)<<"\",\"cipher\":\""<<hex(out)<<"\"}";
        }
        std::cout<<"]}\n";
        return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
}
