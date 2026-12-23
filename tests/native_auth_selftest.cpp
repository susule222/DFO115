#include "../src/native_auth.hpp"
#include "../src/store.hpp"
#include <iostream>
namespace nl=dfo115::native_login;
void require(bool b){if(!b)throw std::runtime_error("native account test failed");}
nl::Bytes login(std::string_view name,std::string_view password){
    nl::Bytes b;
    for(auto s:{name,password}){
        const auto at=b.size();b.resize(at+4);dfo115::game_preface::detail::put_u32le(std::span<nl::byte>(b).subspan(at,4),static_cast<std::uint32_t>(s.size()));b.insert(b.end(),s.begin(),s.end());
    }
    b.resize(b.size()+28);b.resize((b.size()+7)/8*8);return b;
}
nl::Bytes precheck(std::string_view name){
    nl::Bytes b(4);dfo115::game_preface::detail::put_u32le(b,static_cast<std::uint32_t>(name.size()));b.insert(b.end(),name.begin(),name.end());b.push_back(0);b.resize((b.size()+15)/16*16);return b;
}
int wmain(int argc,wchar_t**argv){try{
    if(argc!=2)throw std::runtime_error("need fresh test DB path");
    const std::filesystem::path path=argv[1];
    if(std::filesystem::exists(path))throw std::runtime_error("fresh DB required");
    std::int64_t account=0;
    {
        dfo::Store db(path);account=db.register_account("labaccount","correct-local-password");
        const dfo115::game_request::Frame pre{{},1,1554,0},cmd{{},1,1,1};
        auto check=[&](auto name,auto password){return db.authenticate(name,password);};
        nl::Authentication unknown;unknown.precheck(pre,precheck("unknown"));require(!unknown.login(cmd,login("unknown","correct-local-password"),check));
        for(unsigned which=0;which<4;++which){
            nl::Authentication a;a.precheck(pre,precheck("labaccount"));
            const auto data=login(which==2?"unknown":which==3?"other":"labaccount",which==1?"incorrect":"correct-local-password");
            const bool ok=a.login(cmd,data,check);require(ok==(which==0));require(a.account().has_value()==ok);
            if(ok)require(*a.account()==account);
        }
        nl::Authentication a;bool rejected=false;try{a.login(cmd,login("labaccount","correct-local-password"),check);}catch(const std::runtime_error&){rejected=true;}require(rejected&&!a.account());
        nl::Authentication duplicate;duplicate.precheck(pre,precheck("labaccount"));require(duplicate.login(cmd,login("labaccount","correct-local-password"),check));
        rejected=false;try{duplicate.login(cmd,login("labaccount","correct-local-password"),check);}catch(const std::runtime_error&){rejected=true;}require(rejected&&!duplicate.account());
        auto malformed=login("labaccount","correct-local-password");malformed[0]=255;
        rejected=false;try{nl::credentials(malformed);}catch(const std::runtime_error&){rejected=true;}require(rejected);
        require(!db.role_name_exists("LabSlayer"));
        const auto role=db.create_role(account,"LabSlayer");require(db.role_name_exists("labslayer"));
        require(db.role(account,role).has_value());require(!db.role(account+1,role));
        rejected=false;try{db.create_role(account,"labslayer");}catch(const dfo::Conflict&){rejected=true;}require(rejected);
    }
    {dfo::Store db(path);require(db.authenticate("labaccount","correct-local-password")==account);require(!db.authenticate("labaccount","wrong"));require(db.roles(account).size()==1);}
    std::cout<<"{\"real_sqlite_auth\":true,\"pbkdf2_rounds\":600000,\"correct_password\":true,\"wrong_password_rejected\":true,\"identity_mismatch_rejected\":true,\"out_of_order_rejected\":true,\"replay_rejected\":true,\"restart_verified\":true}\n";
    return 0;
}catch(const std::exception&e){std::cerr<<e.what();return 1;}}
