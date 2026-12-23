#pragma once
// Desktop QA only: same local logon. Fixed-size numeric exchange; no payloads,
// paths, user input, arbitrary selectors, or access to any other client.
#include <windows.h>
#include <string>
#include <stdexcept>
#include <cstdint>
namespace r42 {
struct Gate {
    std::int64_t attempt;
    unsigned room,session;
    bool operator==(const Gate&)const=default;
};
struct Observation {
    std::int64_t ms,hp,hp_max,mp,mp_max;
};
struct Data {Gate gate; ULONGLONG until; Observation sample;};
class Channel {
    HANDLE mapping_=nullptr,mutex_=nullptr;
    Data* view_=nullptr;
    void close() noexcept{
        if(view_)UnmapViewOfFile(view_);
        if(mutex_)CloseHandle(mutex_);
        if(mapping_)CloseHandle(mapping_);
    }
public:
    Channel(DWORD service,bool owner){
        const auto id=L"Local\\SlayerR42-"+std::to_wstring(service);
        const auto sync=id+L"-mutex";
        if(owner){
            mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Data),id.c_str());
            if(!mapping_||GetLastError()==ERROR_ALREADY_EXISTS){close();throw std::runtime_error("QA mapping busy");}
            mutex_=CreateMutexW(nullptr,FALSE,sync.c_str());
            if(!mutex_||GetLastError()==ERROR_ALREADY_EXISTS){close();throw std::runtime_error("QA mutex busy");}
        }else{
            mapping_=OpenFileMappingW(FILE_MAP_WRITE,FALSE,id.c_str());
            mutex_=OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,sync.c_str());
        }
        if(mapping_)view_=static_cast<Data*>(MapViewOfFile(mapping_,FILE_MAP_WRITE,0,0,sizeof(Data)));
        if(!view_||!mutex_){close();throw std::runtime_error("QA channel missing");}
    }
    Channel(const Channel&)=delete;Channel& operator=(const Channel&)=delete;
    ~Channel(){close();}
    template<class F>void access(F fn) noexcept{
        const auto wait=WaitForSingleObject(mutex_,10);
        if(wait!=WAIT_OBJECT_0&&wait!=WAIT_ABANDONED)return;
        if(wait==WAIT_ABANDONED)*view_={};
        fn(*view_);ReleaseMutex(mutex_);
    }
    void reset()noexcept{access([](Data& d){d={};});}
};
struct Reset{Channel& c;~Reset(){c.reset();}};
}
