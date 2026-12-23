#include "../src/native_baseline.hpp"
#include <iostream>
int main(){try{
 const auto p=dfo115::native_stats::packed(dfo115::native_baseline::slayer_level1_stats());
 constexpr char digits[]="0123456789abcdef";std::string hex;
 for(auto b:p){hex+=digits[b>>4];hex+=digits[b&15];}
 std::cout<<"{\"source_sha256\":\""<<dfo115::native_baseline::source_sha256<<"\",\"packed_hex\":\""<<hex<<"\",\"skills\":[";
 bool comma=false;for(const auto& s:dfo115::native_baseline::slayer_level1_skills()){if(comma)std::cout<<',';comma=true;std::cout<<'['<<s.id<<','<<s.rank<<','<<s.slot<<']';}
 std::cout<<"]}\n";return 0;
}catch(const std::exception&e){std::cerr<<e.what();return 1;}}
