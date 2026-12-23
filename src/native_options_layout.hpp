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
inline constexpr std::size_t character_size = 0xdd3;
inline constexpr std::uint16_t character_notification = 2827;
inline constexpr std::uint16_t buff_icon_option_index = 149; // 0x95 (Groups 5/6)
inline constexpr std::uint16_t save_command = 2377;
inline constexpr std::size_t guide_value_offset = 2 + 198 * 2;
inline constexpr std::size_t guide_present_offset = 0x23e + 198;

struct CharacterU16GroupSpec {
    std::uint8_t group{};
    std::size_t base{};
    std::uint16_t count{};
};

struct CharacterU16Value {
    std::uint8_t group{};
    std::uint16_t index{};
    std::uint16_t value{};
};

inline constexpr std::optional<CharacterU16GroupSpec> character_u16_group_spec(std::uint8_t group) {
    switch (group) {
        case 3:  return CharacterU16GroupSpec{3,  0x000, 157};
        case 4:  return CharacterU16GroupSpec{4,  0x1d9, 157};
        case 5:  return CharacterU16GroupSpec{5,  0x3b2, 173};
        case 6:  return CharacterU16GroupSpec{6,  0x5bb, 173};
        case 12: return CharacterU16GroupSpec{12, 0xa2d, 10};
        case 13: return CharacterU16GroupSpec{13, 0xa4d, 3};
        case 14: return CharacterU16GroupSpec{14, 0xa58, 3};
        case 15: return CharacterU16GroupSpec{15, 0xa63, 3};
        case 16: return CharacterU16GroupSpec{16, 0xa6e, 7};
        case 17: return CharacterU16GroupSpec{17, 0xa85, 7};
        case 18: return CharacterU16GroupSpec{18, 0xa9c, 6};
        case 19: return CharacterU16GroupSpec{19, 0xab0, 128};
        case 20: return CharacterU16GroupSpec{20, 0xc32, 128};
        case 24: return CharacterU16GroupSpec{24, 0xdc9, 1};
        case 25: return CharacterU16GroupSpec{25, 0xdce, 1};
        default: return std::nullopt;
    }
}

// Verified from DFO.exe 2.38.8.22 1476b3b80 / 1476b4450 / 14045cdc0 / 14045ced0.
inline constexpr std::array<byte, character_size> character_constructor_defaults() {
    std::array<byte, character_size> p{};
    auto ff = [&](std::size_t start, std::size_t size) {
        std::fill(p.begin() + start, p.begin() + start + size, byte{0xff});
    };
    ff(0x002, 157 * 2); // Group 3
    ff(0x1db, 157 * 2); // Group 4
    ff(0x3b4, 173 * 2); // Group 5
    ff(0x5bd, 173 * 2); // Group 6
    // Group 7 (0x7c4..0xa27) remains zero.
    ff(0xa2a, 2);       // Group 10
    ff(0xa2f, 10 * 2);  // Group 12
    ff(0xa4f, 3 * 2);   // Group 13
    ff(0xa5a, 3 * 2);   // Group 14
    ff(0xa65, 3 * 2);   // Group 15
    ff(0xa70, 7 * 2);   // Group 16
    ff(0xa87, 7 * 2);   // Group 17
    ff(0xa9e, 6 * 2);   // Group 18
    ff(0xab2, 128 * 2); // Group 19
    ff(0xc34, 128 * 2); // Group 20
    ff(0xdb6, 2);       // Group 22 (first 2 bytes of 10B record)
    ff(0xdc3, 2 * 2);   // Group 23
    ff(0xdcb, 2);       // Group 24
    ff(0xdd0, 2);       // Group 25
    return p;
}

inline Bytes character_options(std::span<const CharacterU16Value> values = {},
                               bool default_buff_icons_visible = false) {
    constexpr auto defaults = character_constructor_defaults();
    Bytes p(defaults.begin(), defaults.end());
    auto write_entry = [&](const CharacterU16GroupSpec& spec, std::uint16_t index, std::uint16_t value) {
        p[spec.base] = 1;
        const std::size_t val_off = spec.base + 2 + std::size_t(index) * 2;
        p[val_off] = static_cast<byte>(value);
        p[val_off + 1] = static_cast<byte>(value >> 8);
        p[spec.base + 2 + std::size_t(spec.count) * 2 + index] = 1;
    };
    if (default_buff_icons_visible) {
        if (const auto g5 = character_u16_group_spec(5)) write_entry(*g5, buff_icon_option_index, 0);
        if (const auto g6 = character_u16_group_spec(6)) write_entry(*g6, buff_icon_option_index, 0);
    }
    std::array<std::array<bool, 173>, 26> seen{};
    for (const auto& v : values) {
        const auto spec = character_u16_group_spec(v.group);
        if (!spec || v.index >= spec->count || seen[v.group][v.index])
            throw std::runtime_error("unsupported or duplicate character u16 option");
        seen[v.group][v.index] = true;
        write_entry(*spec, v.index, v.value);
    }
    return p;
}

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
