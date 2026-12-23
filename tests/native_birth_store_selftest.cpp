#include "../src/store.hpp"
#include <iostream>
#include <string>
void print(const dfo::NativeBirth& b){std::cout<<"{\"route\":"<<b.route<<",\"stage\":"<<static_cast<int>(b.stage)<<",\"attempts\":"<<b.attempts<<",\"revision\":"<<b.revision<<",\"attempt\":\""<<b.attempt_id<<"\",\"clear\":\""<<b.clear_event_id<<"\"}\n";}
int wmain(int argc,wchar_t** argv){try{
    if(argc<3)throw std::runtime_error("synthetic path and mode required");
    const std::wstring mode=argv[2];const bool fresh=mode==L"fresh";
    if(std::filesystem::exists(argv[1])==fresh)throw std::runtime_error("test DB existence mismatch");
    dfo::Store s(argv[1]);
    auto n=[&](int at,std::int64_t def)->std::int64_t{return argc>at?std::stoll(argv[at]):def;};
    auto text=[&](int at,const char* def){std::string out;if(argc<=at)return std::string(def);for(const wchar_t c:std::wstring(argv[at])){if(c>127)throw std::runtime_error("ASCII test arg");out.push_back(static_cast<char>(c));}return out;};
    if(fresh){s.register_account("A","test-local-password");s.register_account("B","test-local-password");s.create_role(1,"LabSlayer9");s.create_role(2,"OtherRole");}
    else if(mode==L"open"){}
    else if(mode==L"enable")s.enable_native_state();
    else if(mode==L"setup"){
        s.enable_native_state();s.save_native_position(1,1,38,0,1094,234);s.save_tutorial(1,1,9,true);s.save_native_account_u16_options(1,{{198,1},{20,456}});
        s.put_native_inventory(1,1,9,10400,0,37);s.equip_native_coat(1,1,9);s.put_native_inventory(1,1,65,1000,2,0);
        s.initialize_native_vitals_if_missing(1,1,{1000,1310,1179,1179,"synthetic-baseline"});
        s.consume_native_strawberry(1,1,"synthetic-session",1,65,{true,60,1000,3000,"synthetic-drug",false},10000);
    }else if(mode==L"create"){
        const auto id=s.create_native_prologue_role(n(5,1),text(3,"PrologueRole"),n(4,7115));std::cout<<"{\"id\":"<<id<<"}\n";return 0;
    }else if(mode==L"legacy"){
        const auto id=s.create_role(1,text(3,"AnotherLegacy"));std::cout<<"{\"id\":"<<id<<"}\n";return 0;
    }else if(mode==L"get"){
        const auto b=s.native_birth(n(4,1),n(3,3));if(b)print(*b);else std::cout<<"{\"untracked\":true}\n";return 0;
    }else if(mode==L"begin"){
        print(s.begin_native_birth(n(6,1),n(3,3),text(4,"attempt-A"),n(5,1)));return 0;
    }else if(mode==L"complete"){
        print(s.complete_native_birth(n(8,1),n(3,3),{n(7,7115),text(4,"attempt-A"),text(5,"clear-A"),n(6,1)!=0}));return 0;
    }else if(mode==L"move")s.save_native_position(1,n(3,3),38,0,1800,250);
    else throw std::runtime_error("unknown mode");
    std::cout<<"{\"success\":true}\n";return 0;
}catch(const dfo::NativeBirthRejected& e){std::cerr<<"business:"<<e.what();return 2;}
catch(const dfo::Conflict&){std::cerr<<"conflict";return 3;}
catch(const std::exception& e){std::cerr<<"fault:"<<e.what();return 1;}}
