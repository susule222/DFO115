#include "../src/store.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
void check(bool ok){if(!ok)throw std::runtime_error("inventory move assertion");}
template<class F>void rejects(F f){try{f();}catch(const dfo::NativeInventoryMoveRejected&){return;}throw std::runtime_error("unsupported move accepted");}
template<class F>void faults(F f){try{f();}catch(const dfo::NativeInventoryMoveRejected&){throw;}catch(const std::runtime_error&){return;}throw std::runtime_error("storage fault not propagated");}
int wmain(int argc,wchar_t** argv){try{
    if(argc!=3)throw std::runtime_error("disposable DB and mode required");
    const std::wstring mode(argv[2]);const bool fresh=mode==L"--fresh";
    if(std::filesystem::exists(argv[1])==fresh)throw std::runtime_error("invalid disposable DB existence");
    dfo::Store s(argv[1]);
    if(fresh){
        const auto a=s.register_account("A","test-local-password"),b=s.register_account("B","test-local-password");check(a==1&&b==2);
        check(s.create_role(a,"MoveRole")==1);check(s.create_role(b,"OtherRole")==2);s.enable_native_state();
        s.save_native_position(a,1,38,0,1094,234);s.save_tutorial(a,1,9,true);
        s.save_native_account_u16_options(a,{{198,1},{20,456}});
        s.put_native_inventory(a,1,65,1000,30,0);s.put_native_inventory(a,1,70,1000,2,0);
        s.put_native_inventory(a,1,80,9999,5,0);s.put_native_inventory(a,1,9,10400,0,30);
        s.put_native_inventory(b,2,65,1000,90,0);
    }else if(mode==L"--move"){
        const auto a=s.move_native_inventory(1,1,65,66);check(a.slot==66&&a.template_id==1000&&a.data==30&&a.durability==0&&a.revision==2);
        const auto b=s.move_native_inventory(1,1,66,104);check(b.slot==104&&b.data==30&&b.revision==3);
    }else if(mode==L"--reject"){
        const auto before=s.native_inventory(1,1),other=s.native_inventory(2,2);
        for(const auto slots:std::array<std::array<std::int64_t,2>,11>{{{65,65},{64,66},{65,64},{65,105},{105,66},{0,66},{65,0},{9,66},{65,9},{65,70},{80,66}}})
            rejects([&]{s.move_native_inventory(1,1,slots[0],slots[1]);});
        rejects([&]{s.move_native_inventory(1,1,69,66);});
        for(const auto ids:std::array<std::array<std::int64_t,2>,7>{{{2,1},{1,2},{0,1},{-1,1},{999999,1},{1,0},{1,999999}}})
            rejects([&]{s.move_native_inventory(ids[0],ids[1],65,66);});
        check(s.native_inventory(1,1)==before&&s.native_inventory(2,2)==other);
    }else if(mode==L"--read"){
        const auto rows=s.native_inventory(1,1);check(rows.size()==4&&rows.back().slot==104&&rows.back().data==30&&rows.back().revision==3);
        const auto before=rows;rejects([&]{s.move_native_inventory(1,1,104,104);});rejects([&]{s.move_native_inventory(1,1,65,66);});check(s.native_inventory(1,1)==before);
        check(s.native_inventory(2,2)[0].data==90);
    }else if(mode==L"--fail"){
        const auto before=s.native_inventory(1,1);faults([&]{s.move_native_inventory(1,1,65,66);});check(s.native_inventory(1,1)==before);
    }else if(mode==L"--reject-baseline"){
        const auto before=s.native_inventory(1,1);rejects([&]{s.move_native_inventory(1,1,65,66);});check(s.native_inventory(1,1)==before);
    }else if(mode==L"--single66")s.move_native_inventory(1,1,65,66);
    else if(mode==L"--single67")s.move_native_inventory(1,1,65,67);
    else throw std::runtime_error("unknown inventory move test mode");
    std::cout<<"{\"success\":true,\"synthetic_only\":true}\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what();return 1;}}
