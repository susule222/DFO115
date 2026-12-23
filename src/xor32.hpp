#pragma once
// DFO slot10 XOR32 interoperability transform, NOT a security primitive.
// The 8-byte slot contributes only key[4:8]; first4 are ignored by transforms.
// Adapted from user-supplied US100 wire/xor32.go; provenance retained locally.
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
namespace dfo115::xor32 {
using byte=std::uint8_t;
class Cipher final {
    std::array<byte,4> key_{};
public:
    explicit Cipher(std::span<const byte> key){
        if(key.size()!=8)throw std::runtime_error("DFO XOR32 key must be exactly8 bytes");
        for(std::size_t i=0;i<4;++i)key_[i]=key[i+4];
    }
    void encrypt(std::span<const byte> input,std::span<byte> output) const {
        if(input.size()!=4||output.size()!=4)throw std::runtime_error("DFO XOR32 block must be exactly4 bytes");
        // Read fully before writing, including exact in-place use.
        const std::array<byte,4> result{static_cast<byte>(input[0]^key_[0]),static_cast<byte>(input[1]^key_[1]),static_cast<byte>(input[2]^key_[2]),static_cast<byte>(input[3]^key_[3])};
        for(std::size_t i=0;i<4;++i)output[i]=result[i];
    }
    void decrypt(std::span<const byte> input,std::span<byte> output) const {encrypt(input,output);}
};
}
