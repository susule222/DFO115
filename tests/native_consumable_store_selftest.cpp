#include "../src/store.hpp"
#include <iostream>
#include <string>
#include <limits>
void print_v(const dfo::NativeVitals& v){std::cout<<"\"hp\":"<<v.hp<<",\"hp_max\":"<<v.hp_max<<",\"mp\":"<<v.mp<<",\"mp_max\":"<<v.mp_max<<",\"revision\":"<<v.revision;}
int wmain(int argc,wchar_t** argv){try{
    if(argc<3)throw std::runtime_error("synthetic database path and mode required");
    const std::wstring mode=argv[2];const bool fresh=mode==L"fresh";
    if(std::filesystem::exists(argv[1])==fresh)throw std::runtime_error("test database existence mismatch");
    dfo::Store s(argv[1]);
    auto n=[&](int index,std::int64_t fallback)->std::int64_t{return argc>index?std::stoll(argv[index]):fallback;};
    auto text=[&](int index,const char* fallback){if(argc<=index)return std::string(fallback);const std::wstring w=argv[index];std::string out;for(wchar_t c:w){if(c>127)throw std::runtime_error("ASCII test argument required");out.push_back(static_cast<char>(c));}return out;};
    if(fresh){s.register_account("A","test-local-password");s.register_account("B","test-local-password");s.create_role(1,"HealingRole");s.create_role(2,"OtherRole");}
    else if(mode==L"enable")s.enable_native_state();
    else if(mode==L"open"){}
    else if(mode==L"setup"){
        s.enable_native_state();s.save_native_position(1,1,38,0,1094,234);s.save_tutorial(1,1,9,true);s.save_native_account_u16_options(1,{{198,1},{20,456}});
        s.put_native_inventory(1,1,65,1000,n(3,2),0);s.put_native_inventory(2,2,65,1000,3,0);
        s.put_native_inventory(1,1,9,10400,0,37);s.equip_native_coat(1,1,9);
    }else if(mode==L"init"){
        const auto v=s.initialize_native_vitals_if_missing(n(8,1),n(9,1),{n(3,1000),n(4,1310),n(5,1179),n(6,1179),text(7,"synthetic-baseline")});
        std::cout<<"{";print_v(v);std::cout<<"}\n";return 0;
    }else if(mode==L"refresh"){
        const auto v=s.refresh_native_recovery(n(4,1),n(5,1),n(3,1000));std::cout<<"{";print_v(v);std::cout<<"}\n";return 0;
    }else if(mode==L"get"){
        const auto v=s.native_vitals(n(3,1),n(4,1));std::cout<<"{\"exists\":"<<(v?"true":"false");if(v){std::cout<<",";print_v(*v);}std::cout<<"}\n";return 0;
    }else if(mode==L"consume"){
        const auto token=n(5,1);if(token<0||token>4294967295LL)throw std::runtime_error("test token bounds");
        const dfo::TrustedStrawberryProfile profile{n(9,1)!=0,n(6,60),n(7,1000),n(8,3000),text(14,"synthetic-strawberry"),n(10,0)!=0};
        const auto r=s.consume_native_strawberry(n(12,1),n(13,1),text(11,"session-A"),static_cast<std::uint32_t>(token),n(3,65),profile,n(4,10000));
        std::cout<<"{\"state\":"<<static_cast<int>(r.state)<<",\"reason\":\""<<r.reason<<"\",";print_v(r.vitals);
        std::cout<<",\"remaining\":"<<(r.remaining?static_cast<std::int64_t>(r.remaining->data):-1)<<",\"applied\":"<<(r.recovery?r.recovery->applied:-1)<<",\"ready\":"<<r.cooldown_ready_utc_ms<<"}\n";return 0;
    }else throw std::runtime_error("unknown mode");
    std::cout<<"{\"success\":true}\n";return 0;
}catch(const dfo::NativeConsumableRejected& e){std::cerr<<"business:"<<e.what();return 2;}
catch(const std::exception& e){std::cerr<<"fault:"<<e.what();return 1;}}
