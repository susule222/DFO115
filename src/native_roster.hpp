#pragma once
#include "native_login_wire.hpp"
namespace dfo115::native_login {
inline bool requests_roster(std::span<const byte> plain){
    if(plain.size()!=8 || plain[0]!=255 || plain[1]!=255 || plain[2]!=2)return false;
    return std::all_of(plain.begin()+3,plain.end(),[](byte b){return b==0;});
}
inline Bytes empty_roster(){
    // Source-derived 2.38 candidate, zero characters, 16 available slots.
    Bytes result(25,0);result[0]=2;result[1]=1;result[2]=1;result[3]=16;result[15]=1;
    return result;
}
}
