#pragma once
// 115 original DFO.exe 2.38.8.22, SHA256 4cc903fe720a702580b7e10a87bf097278046727e181016e3b0784e56ad57ca0.
// NOTI2826 registered at 140456ba5; handler 140458930 reads exactly 0xe40 bytes,
// sets OptionManager+0xc ready, and merges account groups with native defaults.
// Baseline below is independently transcribed from constructor 1476b3a20's final
// reset 1476b4120, helpers 14045ce50/14045cdc0/1476a5b20/1472bde80, then compared
// byte-for-byte with READ-ONLY pristine constructor block data+0x1ce0 in PID6744.
// Fixture SHA256 16b1bc6e83badf5339202b24c78416fd5b67f146c59409f0fb4a3b927730fb2d.
// No 100US config, PVF, DB, target patching or runtime calls are used.
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <stdexcept>
#include <vector>

namespace dfo115::native_options {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
inline constexpr std::size_t account_size = 0xe40;
inline constexpr std::uint16_t account_notification = 2826;
inline constexpr std::uint16_t save_command = 2377;
inline constexpr std::size_t guide_value_offset = 2 + 198 * 2;
inline constexpr std::size_t guide_present_offset = 0x23e + 198;

inline constexpr std::array<byte, account_size> constructor_defaults() {
    std::array<byte, account_size> p{};
    auto ff = [&](std::size_t start, std::size_t size) {
        std::fill(p.begin() + start, p.begin() + start + size, byte{0xff});
    };
    // Group1: 286 u16 -1 values, validity/presence all zero. 1476b413a..4178.
    ff(2, 286 * 2);
    // Group2: 83 four-byte values 0x0000ffff. 14045ce50 ->1476a5b20.
    for (std::size_t i = 0; i < 83; ++i) ff(0x35e + i * 4, 2);
    // Groups3/4: 157 u16 -1 values each. 14045cdc0.
    ff(0x4ff, 157 * 2);
    ff(0x6d8, 157 * 2);
    // Remaining native reset fields 1476b4233..444c. Other bytes remain zero.
    ff(0xd3f, 4);
    for (std::size_t i = 0; i < 10; ++i) ff(0xd4b + i * 12, 4);
    ff(0xdcb, 6); ff(0xdd6, 6); ff(0xde1, 14); ff(0xdf8, 14);
    ff(0xe0f, 12); ff(0xe23, 2); ff(0xe30, 4); ff(0xe38, 2); ff(0xe3d, 2);
    return p;
}

// Sparse account/group1 values from the authenticated account database.
// These are configuration u16 values, not character/gameplay authority.
inline Bytes account_options(std::span<const std::pair<unsigned,unsigned>> values) {
    constexpr auto defaults=constructor_defaults();
    Bytes p(defaults.begin(),defaults.end());std::array<bool,286> seen{};
    for(const auto& [index,value]:values){
        if(index>=286||index==263||value>65535||seen[index]||(index==198&&value>1))
            throw std::runtime_error("unsupported or duplicate account u16 option");
        seen[index]=true;p[0]=1;p[2+index*2]=static_cast<byte>(value);
        p[3+index*2]=static_cast<byte>(value>>8);p[0x23e+index]=1;
    }
    return p;
}

// nullopt leaves option198 absent: original client defaults and original guide
// initialization decide it. Optional 0/1 is ONLY for a genuinely stored account
// preference, not an unconditional UI-disable workaround. No packet header/cipher.
inline Bytes account_options(std::optional<std::uint16_t> guide198 = std::nullopt) {
    if (guide198 && *guide198 > 1)
        throw std::runtime_error("guide option198 must be absent or boolean 0/1");
    constexpr auto defaults = constructor_defaults();
    Bytes p(defaults.begin(), defaults.end());
    if (guide198) {
        p[0] = 1;
        p[guide_value_offset] = static_cast<byte>(*guide198);
        p[guide_value_offset + 1] = 0;
        p[guide_present_offset] = 1;
    }
    return p;
}
} // namespace dfo115::native_options
