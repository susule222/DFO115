#include "../src/store.hpp"
#include <iostream>
#include <stdexcept>
void check(bool x){if(!x)throw std::runtime_error("native store assertion");}
template<class F> void rejects(F f){bool caught=false;try{f();}catch(const std::runtime_error&){caught=true;}check(caught);}
int wmain(int argc,wchar_t** argv){try{
    if(argc==3){
        const std::wstring mode(argv[2]);
        if(mode==L"--open"||mode==L"--enable"||mode==L"--migrate-schema2"||mode==L"--batch"||mode==L"--batch-fail"){
            if(!std::filesystem::exists(argv[1]))throw std::runtime_error("existing test DB required");
            dfo::Store s(argv[1]);
            if(mode!=L"--open")s.enable_native_state();
            if(mode==L"--batch"||mode==L"--batch-fail"){
                const auto a=s.authenticate("A","test-local-password"),b=s.authenticate("B","test-local-password");
                check(a&&b);const auto before=s.native_account_u16_options(*a),other=s.native_account_u16_options(*b);
                if(mode==L"--batch-fail"){
                    rejects([&]{s.save_native_account_u16_options(*a,{{198,0},{20,456}});});
                    check(s.native_account_u16_options(*a)==before);
                }else{
                    const std::vector<std::pair<unsigned,int>> batch{{198,0},{285,65535},{0,0},{20,456}};
                    const auto saved=s.save_native_account_u16_options(*a,batch);
                    check(saved.size()==4&&saved[0].index==0&&saved[1].index==20&&saved[2].index==198&&saved[3].index==285);
                    check(s.save_native_account_u16_options(*a,batch)==saved);
                    const std::vector<std::vector<std::pair<unsigned,int>>> bad{{},{{20,1},{20,2}},{{20,1},{263,1}},{{20,1},{286,1}},
                        {{20,1},{198,2}},{{20,-1}},{{20,65536}},{{static_cast<unsigned>(-1),0}}};
                    for(const auto& v:bad){rejects([&]{s.save_native_account_u16_options(*a,v);});check(s.native_account_u16_options(*a)==saved);}
                    for(const auto id:{std::int64_t(-1),std::int64_t(0),std::int64_t(999999)}){
                        rejects([&]{s.save_native_account_u16_options(id,{{20,1}});});
                        rejects([&]{s.native_account_u16_options(id);});
                    }
                    check(s.native_account_option198(*a)->value==0);
                    check(s.save_native_account_option198(*a,0).revision==saved[2].revision);
                }
                check(s.native_account_u16_options(*b)==other);
            }
            if(mode==L"--migrate-schema2"){
                s.enable_native_state();
                const auto a=s.authenticate("A","test-local-password");check(a.has_value());
                const auto b=s.authenticate("B","test-local-password");check(b.has_value());
                auto roles=s.roles(*a);check(roles.size()==1&&roles[0].name=="TestSlayer");
                const auto r=roles[0].id;
                const auto p=s.native_position(*a,r);check(p&&p->town==38&&p->area==0&&p->x==611&&p->y==234&&p->revision==2);
                check(s.completed_tutorials(*a,r)==std::vector<unsigned>{9});
                check(!s.native_account_option198(*a));check(!s.native_account_option198(*b));
                check(s.save_native_account_option198(*a,1).revision==1);
                check(s.save_native_account_option198(*a,1).revision==1);
                check(!s.native_account_option198(*b));
                check(s.save_native_account_option198(*b,0).revision==1);
                check(s.save_native_account_option198(*a,0).revision==2);
                check(s.save_native_account_option198(*a,0).revision==2);
                check(s.native_account_option198(*b)->revision==1);
                for(const int value:{-1,2,198,65535})rejects([&]{s.save_native_account_option198(*a,value);});
                for(const std::int64_t id:{std::int64_t(-1),std::int64_t(0),std::int64_t(999999)}){
                    rejects([&]{s.native_account_option198(id);});
                    rejects([&]{s.save_native_account_option198(id,1);});
                }
            }
            std::cout<<"{\"success\":true}\n";return 0;
        }
        if(mode!=L"--fresh-only")throw std::runtime_error("unknown native store selftest mode");
        if(std::filesystem::exists(argv[1]))throw std::runtime_error("fresh test DB path required");
        dfo::Store s(argv[1]);const auto a=s.register_account("A","test-local-password");
        s.register_account("B","test-local-password");s.create_role(a,"TestSlayer");
        std::cout<<"{\"success\":true}\n";return 0;
    }
    if(argc!=2||std::filesystem::exists(argv[1]))throw std::runtime_error("fresh test DB path required");
    std::int64_t a=0,b=0,r=0;
    {dfo::Store s(argv[1]);a=s.register_account("A","test-local-password");b=s.register_account("B","test-local-password");r=s.create_role(a,"TestSlayer");}
    {dfo::Store s(argv[1]);s.enable_native_state();s.enable_native_state();
     check(s.authenticate("A","test-local-password")==a);check(!s.native_position(a,r));
     check(s.save_native_position(a,r,38,0,561,234).revision==1);
     check(s.save_native_position(a,r,38,0,611,234).revision==2);
     rejects([&]{s.save_native_position(b,r,38,0,700,250);});
     rejects([&]{s.save_native_position(a,r,38,0,-1,250);});
     rejects([&]{s.save_native_position(a,r,38,0,500,4097);});
     check(!s.native_position(b,r));check(s.native_position(a,r)->x==611);
     s.save_tutorial(a,r,9,true);s.save_tutorial(a,r,9,true);s.save_tutorial(a,r,10,false);
     rejects([&]{s.save_tutorial(b,r,9,false);});rejects([&]{s.save_tutorial(a,r,101,true);});
     check(s.completed_tutorials(a,r)==std::vector<unsigned>{9});}
    {dfo::Store s(argv[1]);auto p=s.native_position(a,r);check(p&&p->town==38&&p->x==611&&p->revision==2);
     check(s.role(a,r)->x==611);check(s.completed_tutorials(a,r)==std::vector<unsigned>{9});
     check(!s.native_account_option198(a));check(s.save_native_account_option198(a,1).revision==1);
     check(s.save_native_account_option198(a,1).revision==1);check(!s.native_account_option198(b));
     rejects([&]{s.save_native_account_option198(a,2);});rejects([&]{s.save_native_account_option198(999999,1);});}
    {dfo::Store s(argv[1]);const auto option=s.native_account_option198(a);check(option&&option->value==1&&option->revision==1);}
    std::cout<<"{\"schema1_migration\":true,\"schema3_option\":true,\"restart_position\":true,\"restart_tutorial\":true,\"ownership_rejection\":true,\"bounds_rejection\":true,\"credentials_preserved\":true}\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what();return 1;}}
