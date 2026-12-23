// Explicit offline-lab fixture, never called by login or character creation.
// One idempotent, transactional Store write; interruption is safe to retry.
#include <windows.h>
#include <tlhelp32.h>
#include "../src/store.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
int wmain(int argc,wchar_t** argv){try{
    wchar_t user[260]{};DWORD n=260;
    const bool coat=argc==2&&std::wstring_view(argv[1])==L"--apply-verified-coat-fixture";
    if(argc!=2||(!coat&&std::wstring_view(argv[1])!=L"--apply-verified-bag-fixture")||
       !GetUserNameW(user,&n)||std::wstring_view(user)!=L"WDAGUtilityAccount")
        throw std::runtime_error("explicit Windows Sandbox fixture only");
    const auto snap=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snap==INVALID_HANDLE_VALUE)throw std::runtime_error("process inventory unavailable");
    PROCESSENTRY32W p{};p.dwSize=sizeof(p);bool running=false;
    if(!Process32FirstW(snap,&p)){CloseHandle(snap);throw std::runtime_error("process inventory failed");}
    do{if(_wcsicmp(p.szExeFile,L"DFO.exe")==0)running=true;}while(Process32NextW(snap,&p));
    CloseHandle(snap);if(running)throw std::runtime_error("exit lab client before fixture");
    const std::filesystem::path path=L"C:\\dfo-evidence\\native-lab.sqlite";
    if(!std::filesystem::is_regular_file(path))throw std::runtime_error("existing lab DB required");
    dfo::Store store(path);const auto role=store.role(1,1);
    if(!role||role->name!="LabSlayer9"||role->level!=1)
        throw std::runtime_error("fixture role identity mismatch");
    const auto before=store.native_inventory(1,1);
    const std::array<dfo::NativeInventoryItem,1> desired{coat?dfo::NativeInventoryItem{9,10400,0,60,1}:dfo::NativeInventoryItem{65,1000,1,0,1}};
    if(coat)for(const auto& worn:store.equipment(1,1))if(worn.template_id==10400)throw std::runtime_error("coat already equipped; refusing duplicate grant");
    for(const auto& old:before)if(old.template_id==desired[0].template_id&&old.slot!=desired[0].slot)
        throw std::runtime_error("fixture already moved; refusing duplicate grant");
    for(const auto& wanted:desired)for(const auto& old:before)
        if(old.slot==wanted.slot&&(old.template_id!=wanted.template_id||old.data!=wanted.data||old.durability!=wanted.durability))
            throw std::runtime_error("fixture slot occupied; refusing overwrite");
    for(const auto& item:desired)store.put_native_inventory(1,1,item.slot,item.template_id,item.data,item.durability);
    const auto after=store.native_inventory(1,1);
    for(const auto& item:desired){bool found=false;for(const auto& old:after)
        if(old.slot==item.slot&&old.template_id==item.template_id&&old.data==item.data&&old.durability==item.durability)found=true;
        if(!found)throw std::runtime_error("fixture readback mismatch");}
    std::cout<<"{\"success\":true,\"lab_test_items_only\":true,\"automatic_starting_rewards\":false,\"template_id\":"<<desired[0].template_id<<",\"slot\":"<<desired[0].slot<<"}\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what();return 1;}}
