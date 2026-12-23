#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace dfo115::guest_marker {
// Exact controlled lab marker only, on the owned offline guest process.
// Retains counts and coverage, never neighboring bytes or arbitrary strings.
struct Result { std::uint64_t bytes{}; unsigned ascii{},wide{}; bool bounded{}; };
inline Result count(HANDLE process){
    constexpr std::uint64_t cap=512ull*1024*1024;
    constexpr std::size_t chunk=256*1024;
    const std::string marker="Local115 Lab";
    std::string wide;
    for(char c:marker){wide+=c;wide+='\0';}
    const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    Result result;
    std::uintptr_t address=0;
    MEMORY_BASIC_INFORMATION info{};
    while(VirtualQueryEx(process,reinterpret_cast<const void*>(address),&info,sizeof(info))==sizeof(info)){
        const auto begin=reinterpret_cast<std::uintptr_t>(info.BaseAddress);
        if(info.RegionSize==0 || begin+info.RegionSize<=address)break;
        const auto end=begin+info.RegionSize;
        if(info.State==MEM_COMMIT && info.Type==MEM_PRIVATE && !(info.Protect&(PAGE_GUARD|PAGE_NOACCESS))){
            std::vector<char> data(chunk+wide.size());
            std::size_t carry=0;
            for(auto at=begin;at<end;){
                if(result.bytes>=cap || std::chrono::steady_clock::now()>until){result.bounded=true;return result;}
                const auto amount=std::min<std::size_t>({chunk,end-at,static_cast<std::size_t>(cap-result.bytes)});
                SIZE_T got{};
                ReadProcessMemory(process,reinterpret_cast<const void*>(at),data.data()+carry,amount,&got);
                if(got){
                    result.bytes+=got;
                    const auto size=carry+got;
                    const auto stop=data.begin()+static_cast<std::ptrdiff_t>(size);
                    for(const auto* token:std::array<const std::string*,2>{&marker,&wide}){
                        auto pos=data.begin();
                        while((pos=std::search(pos,stop,token->begin(),token->end()))!=stop){
                            const auto offset=static_cast<std::size_t>(pos-data.begin());
                            if(offset+token->size()>carry){if(token==&marker)++result.ascii;else ++result.wide;}
                            ++pos;
                        }
                    }
                    carry=std::min(wide.size()-1,size);
                    std::copy(data.begin()+static_cast<std::ptrdiff_t>(size-carry),stop,data.begin());
                }else carry=0;
                at+=amount;
            }
        }
        address=end;
    }
    return result;
}
inline std::string json(const Result& r){
    return "{\"private_bytes_read\":"+std::to_string(r.bytes)+",\"ascii_hits\":"+std::to_string(r.ascii)+
        ",\"utf16_hits\":"+std::to_string(r.wide)+",\"coverage_bounded\":"+(r.bounded?"true":"false")+"}";
}
}
