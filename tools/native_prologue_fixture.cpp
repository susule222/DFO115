#include "../src/native_prologue_layout.hpp"
#include "../src/store.hpp"
#include <iostream>

// Create one disposable local-only role. No reads from an existing DB and no
// automatic activation. The prefixed sandbox mode uses a distinct DB name.
int wmain(int argc,wchar_t** argv){try{
    if(argc==3&&std::wstring_view(argv[1])==L"--migrate-replay-copy"){
        const auto p=std::filesystem::absolute(argv[2]).lexically_normal();
        if(p.filename()!=L"prologue-replay.sqlite"||!std::filesystem::is_regular_file(p)||std::filesystem::hard_link_count(p)!=1)
            throw std::runtime_error("separate replay copy required");
        dfo::Store store(p);store.enable_native_state();return 0;
    }
    if(argc!=2)throw std::runtime_error("usage: dfo115_native_prologue_fixture NEW_PATH/prologue-lab.sqlite");
    const auto path=std::filesystem::absolute(argv[1]).lexically_normal();
    if(path.filename()!=L"prologue-lab.sqlite"||std::filesystem::exists(path)||!std::filesystem::is_directory(path.parent_path()))
        throw std::runtime_error("fresh prologue-lab.sqlite in an existing test folder required");
    const auto staged=path.parent_path()/L"prologue-lab.sqlite.creating";
    if(std::filesystem::exists(staged))throw std::runtime_error("prologue staging file already exists");
    {
        dfo::Store store(staged);store.enable_native_state();
        // Public synthetic fixture identity; matches the guest-only launcher.
        const auto account=store.register_account("LAB115_ACCOUNT","Lab115-Only-Test-9");
        const auto role=store.create_native_prologue_role(account,"TrialSlayer7115",dfo115::native_prologue::slayer_route);
        const auto born=store.native_birth(account,role);
        if(!born||born->stage!=dfo::NativeBirth::Stage::Pending||store.native_position(account,role))
            throw std::runtime_error("prologue fixture postcondition");
    }
    std::filesystem::rename(staged,path);
    std::cout<<"{\"role\":\"TrialSlayer7115\",\"route\":7115,\"pending\":true,\"town_checkpoint\":false}\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
