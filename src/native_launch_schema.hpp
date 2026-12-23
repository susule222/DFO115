#pragma once
#include <array>
#include <string>
#include <string_view>
#include <stdexcept>

namespace dfo115::launch {
// Static stock-launcher evidence: NeopleLauncher 2.1.1.35, FUN_00423220.
// Describes the normal builder only. This is NOT an authentication implementation.
inline constexpr std::array<std::wstring_view,21> field_names{
    L"ApplicataionUniqueId",L"ChannelServerIp0_<ServiceId>",L"ChannelServerPort0_<ServiceId>",
    L"UserId",L"UserPassword",L"ScreenMode",L"SiteType",L"UserAge",L"UserSex",
    L"isUseMouseSecurity",L"BuildInfo",L"reserved0",L"reserved1",L"reserved2",
    L"reserved3",L"reserved4",L"reserved5",L"ServiceId",L"ChannelingCode",L"VarArg1",L"VarArg2"
};
inline std::wstring join(const std::array<std::wstring,21>& fields){
    std::wstring result;
    for(const auto& field:fields){
        if(field.empty() || field.find_first_of(L"?\"\r\n\t ")!=std::wstring::npos)
            throw std::runtime_error("invalid synthetic argument field");
        if(!result.empty())result+=L'?';
        result+=field;
    }
    return result;
}
inline std::wstring synthetic_loopback(unsigned port, std::wstring_view app_id,
                                       std::wstring_view build_info){
    if(!port||port>65535||(app_id!=L"3"&&app_id!=L"13"&&app_id!=L"9"))
        throw std::runtime_error("invalid loopback template");
    return join({std::wstring(app_id),L"127.0.0.1",std::to_wstring(port),
                 L"LAB_NO_ACCOUNT",L"LAB_INVALID_AUTH",L"0",L"0",L"0",L"0",L"0",
                 std::wstring(build_info),L"0",L"0",L"0",L"0",L"0",L"0",L"0",L"0",L"0",L"0"});
}
}
