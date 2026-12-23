#include "../src/native_skills_layout.hpp"
#include <iostream>
#include <string>
namespace sk=dfo115::native_skills;
void check(bool ok){if(!ok)throw std::runtime_error("native skills layout assertion");}
template<class F>void rejects(F f){try{f();}catch(const std::runtime_error&){return;}throw std::runtime_error("invalid skill layout accepted");}
std::string hex(std::span<const sk::byte> p){constexpr char c[]="0123456789abcdef";std::string out;for(auto b:p){out+=c[b>>4];out+=c[b&15];}return out;}
int main(){try{
    const std::array<std::int32_t,24> cells{179,7,1,174,1,1,169,1,1,46,1,1,190,1,1,5,1,1,511,1,1,452,1,1};
    const auto initial=sk::initial_skill_rows(cells);check(initial.size()==8&&initial[0].rank==7);
    for(const auto& s:initial)check(s.slot==65535);
    std::array<sk::Tree,2> trees{};trees[0].skills=initial;trees[1].skills=initial;
    const auto out=sk::skill_info(1,trees);
    check(out.size()==194&&out[0]==190&&out[1]==0&&out[4]==8&&out[5]==1);
    const auto empty=sk::skill_info(1,{});
    check(hex(empty)=="12000000080112060800100020001206080010002000");
    rejects([&]{sk::skill_info(0,trees);});rejects([&]{sk::skill_info(116,trees);});
    auto bad=trees;bad[0].skills.push_back(initial[0]);rejects([&]{sk::skill_info(1,bad);});
    bad=trees;bad[0].skills[0].rank=0;rejects([&]{sk::skill_info(1,bad);});
    bad=trees;bad[0].skills[0].slot=256;rejects([&]{sk::skill_info(1,bad);});
    bad=trees;bad[0].skills[0].slot=0;bad[0].skills[1].slot=0;rejects([&]{sk::skill_info(1,bad);});
    bad=trees;bad[0].flag=1;rejects([&]{sk::skill_info(1,bad);});
    bad=trees;bad[0].sp=65536;rejects([&]{sk::skill_info(1,bad);});
    auto bad_cells=cells;bad_cells[2]=2;rejects([&]{sk::initial_skill_rows(bad_cells);});
    bad_cells=cells;bad_cells[1]=256;rejects([&]{sk::initial_skill_rows(bad_cells);});
    rejects([&]{sk::initial_skill_rows(std::span<const std::int32_t>(cells).first(23));});
    std::cout<<"{\"success\":true,\"static115_layout\":true,\"live_verified\":false,\"tree_count\":2,\"skills_per_tree\":8,\"all_unslotted\":true,\"body_hex\":\""<<hex(out)<<"\"}\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what();return 1;}}
