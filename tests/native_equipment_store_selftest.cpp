#include "../src/store.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
void check(bool ok){if(!ok)throw std::runtime_error("equipment store assertion");}
template<class F>void rejects(F f){try{f();}catch(const dfo::NativeEquipmentRejected&){return;}throw std::runtime_error("equipment business rejection missing");}
template<class F>void faults(F f){try{f();}catch(const dfo::NativeEquipmentRejected&){throw;}catch(const std::runtime_error&){return;}throw std::runtime_error("equipment storage fault missing");}
int wmain(int argc,wchar_t** argv){try{
    if(argc!=3)throw std::runtime_error("disposable database and mode required");
    const std::wstring mode(argv[2]);const bool fresh=mode==L"--fresh";
    if(std::filesystem::exists(argv[1])==fresh)throw std::runtime_error("test database existence mismatch");
    dfo::Store s(argv[1]);
    if(fresh){
        check(s.register_account("A","test-local-password")==1);check(s.register_account("B","test-local-password")==2);
        check(s.create_role(1,"CoatRole")==1);check(s.create_role(2,"OtherRole")==2);
    }else if(mode==L"--setup"){
        s.enable_native_state();s.save_native_position(1,1,38,0,1094,234);s.save_tutorial(1,1,9,true);
        s.save_native_account_u16_options(1,{{198,1},{20,456}});
        s.put_native_inventory(1,1,9,10400,0,60);s.put_native_inventory(1,1,48,10400,0,1);s.put_native_inventory(1,1,20,10401,0,30);
        s.put_native_inventory(2,2,9,10400,0,30);check(s.equipment(1,1).empty());
    }else if(mode==L"--enable")s.enable_native_state();
    else if(mode==L"--open"){}
    else if(mode==L"--equip9"){const auto r=s.equip_native_coat(1,1,9);check(r.slot==14&&r.template_id==10400&&r.data==0&&r.durability==60&&r.revision==2);}
    else if(mode==L"--equip48")s.equip_native_coat(1,1,48);
    else if(mode==L"--unequip10")s.unequip_native_coat(1,1,10);
    else if(mode==L"--unequip11")s.unequip_native_coat(1,1,11);
    else if(mode==L"--readwear"){
        const auto rows=s.equipment(1,1);check(rows.size()==1&&rows[0].slot==14&&rows[0].durability==60&&rows[0].revision==2);
        check(s.equipment(2,2).empty());
        rejects([&]{s.equip_native_coat(1,1,48);});rejects([&]{s.unequip_native_coat(1,1,48);});
    }else if(mode==L"--readunwear"){
        check(s.equipment(1,1).empty());const auto rows=s.native_inventory(1,1);
        check(rows.size()==3&&rows[0].slot==10&&rows[0].durability==60&&rows[0].revision==3);
    }else if(mode==L"--reject-common"){
        const auto bag=s.native_inventory(1,1),eq=s.equipment(1,1);
        for(const auto slot:{-1LL,0LL,1LL,8LL,49LL,65LL,32767LL,9223372036854775807LL}){
            rejects([&]{s.equip_native_coat(1,1,slot);});rejects([&]{s.unequip_native_coat(1,1,slot);});
        }
        for(const auto ids:std::array<std::array<std::int64_t,2>,7>{{{2,1},{1,2},{0,1},{-1,1},{999999,1},{1,0},{1,999999}}}){
            rejects([&]{s.equipment(ids[0],ids[1]);});rejects([&]{s.equip_native_coat(ids[0],ids[1],9);});rejects([&]{s.unequip_native_coat(ids[0],ids[1],10);});
        }
        rejects([&]{s.equip_native_coat(1,1,30);});rejects([&]{s.equip_native_coat(1,1,20);});rejects([&]{s.unequip_native_coat(1,1,10);});
        check(s.native_inventory(1,1)==bag&&s.equipment(1,1)==eq);
    }else if(mode==L"--reject-source")rejects([&]{s.equip_native_coat(1,1,9);});
    else if(mode==L"--failwear")faults([&]{s.equip_native_coat(1,1,9);});
    else if(mode==L"--failunwear")faults([&]{s.unequip_native_coat(1,1,10);});
    else throw std::runtime_error("unknown equipment test mode");
    std::cout<<"{\"success\":true,\"synthetic_only\":true}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what();return 1;}}
