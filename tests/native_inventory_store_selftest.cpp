// Only synthetic data in caller-supplied disposable test databases.
#include "../src/store.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
void check(bool ok){if(!ok)throw std::runtime_error("native inventory store assertion");}
template<class F>void rejects(F f){try{f();}catch(const std::runtime_error&){return;}throw std::runtime_error("invalid inventory operation accepted");}
int wmain(int argc,wchar_t** argv){try{
    if(argc!=3)throw std::runtime_error("usage: native_inventory_store_selftest disposable.sqlite mode");
    const std::wstring mode(argv[2]);const bool exists=std::filesystem::exists(argv[1]);
    if(mode==L"--fresh"){
        if(exists)throw std::runtime_error("fresh test database required");
        dfo::Store s(argv[1]);const auto a=s.register_account("A","test-local-password"),b=s.register_account("B","test-local-password");
        check(a==1&&b==2);check(s.create_role(a,"TestSlayer")==1);check(s.create_role(b,"OtherSlayer")==2);
    }else{
        if(!exists)throw std::runtime_error("existing disposable test database required");
        dfo::Store s(argv[1]);
        if(mode!=L"--open")s.enable_native_state();
        if(mode==L"--exercise"){
            check(s.native_inventory(1,1).empty()&&s.native_inventory(2,2).empty());
            check(s.put_native_inventory(1,1,20,1001,0,0).revision==1);
            check(s.put_native_inventory(1,1,1,4294967295LL,4294967295LL,65535).revision==1);
            check(s.put_native_inventory(1,1,32767,1002,42,17).revision==1);
            auto first=s.native_inventory(1,1);check(first.size()==3&&first[0].slot==1&&first[1].slot==20&&first[2].slot==32767);
            check(first[0].template_id==0xffffffffu&&first[0].data==0xffffffffu&&first[0].durability==65535);
            check(s.put_native_inventory(1,1,20,1001,0,0).revision==1);
            check(s.put_native_inventory(1,1,20,1003,0,0).revision==2);
            check(s.put_native_inventory(1,1,20,1003,1,0).revision==3);
            check(s.put_native_inventory(1,1,20,1003,1,9).revision==4);
            check(s.put_native_inventory(1,1,20,1003,1,9).revision==4);
            const auto before=s.native_inventory(1,1);
            for(const auto ids:std::array<std::array<std::int64_t,2>,7>{{{2,1},{1,2},{0,1},{-1,1},{999999,1},{1,0},{1,999999}}}){
                rejects([&]{s.native_inventory(ids[0],ids[1]);});
                rejects([&]{s.put_native_inventory(ids[0],ids[1],1,1001,0,0);});
            }
            for(const auto values:std::array<std::array<std::int64_t,4>,12>{{
                {0,1,0,0},{-1,1,0,0},{32768,1,0,0},{1,0,0,0},{1,-1,0,0},{1,4294967296LL,0,0},
                {1,1,-1,0},{1,1,4294967296LL,0},{1,1,0,-1},{1,1,0,65536},{9223372036854775807LL,1,0,0},{1,1,9223372036854775807LL,0}}})
                rejects([&]{s.put_native_inventory(1,1,values[0],values[1],values[2],values[3]);});
            check(before==s.native_inventory(1,1));check(s.native_inventory(2,2).empty());
            s.enable_native_state();check(before==s.native_inventory(1,1)); // no resets or grants
        }else if(mode==L"--read"){
            const auto rows=s.native_inventory(1,1);check(rows.size()==3&&rows[1].slot==20&&rows[1].template_id==1003&&rows[1].data==1&&rows[1].durability==9&&rows[1].revision==4);
            check(s.native_inventory(2,2).empty());
            check(s.authenticate("A","test-local-password")==1);
        }else if(mode==L"--write-failure"){
            const auto before=s.native_inventory(1,1);
            rejects([&]{s.put_native_inventory(1,1,20,1004,5,19);});
            check(s.native_inventory(1,1)==before);
        }else if(mode!=L"--enable"&&mode!=L"--open")throw std::runtime_error("unknown test mode");
    }
    std::cout<<"{\"success\":true,\"synthetic_only\":true}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what();return 1;}}
