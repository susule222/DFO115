#pragma once
#include "area_tables.hpp"
#include <array>
#include <span>
#include <stdexcept>
namespace dfo115::area {
using byte=std::uint8_t;using u32=std::uint32_t;using block=std::array<u32,4>;
using keys=std::array<block,13>;
inline byte lane(u32 x,unsigned j){return static_cast<byte>(x>>(24-8*j));}
inline block load(std::span<const byte> p){
 if(p.size()!=16)throw std::runtime_error("AREA requires 16 bytes");
 block b{};for(unsigned i=0;i<16;++i)b[i/4]=(b[i/4]<<8)|p[i];return b;
}
class Cipher{
 keys enc{},dec{};
 static void run(std::span<const byte> src,std::span<byte> dst,const keys& k){
  using namespace tables;
  auto b=load(src);if(dst.size()!=16)throw std::runtime_error("AREA output size");
  for(unsigned i=0;i<4;++i)b[i]^=k[0][i];
  for(unsigned r=1;r<=12;++r){block next{};
   for(unsigned j=0;j<4;++j){
    auto a=t0[lane(b[0],j)],c=t1[lane(b[1],j)],d=t2[lane(b[2],j)],e=t3[lane(b[3],j)];
    if(r==12){a&=0xff000000u;c&=0xff0000u;d&=0xff00u;e&=0xff;}
    next[j]=a^c^d^e^k[r][j];
   } b=next;
  }
  for(unsigned i=0;i<16;++i)dst[i]=lane(b[i/4],i%4);
 }
public:
 explicit Cipher(std::span<const byte> key){
  using namespace tables;auto k=load(key);
  for(unsigned r=0;r<=12;++r){
   for(unsigned j=0;j<4;++j){u32 v=t4[lane(k[3],j)];
    for(int i=2;i>=0;--i)v=t4[lane(k[i],j)]^(t5[lane(v,0)]&0xff000000u)^(t5[lane(v,1)]&0xff0000u)^(t5[lane(v,2)]&0xff00u)^(t5[lane(v,3)]&0xffu);
    enc[r][j]=v;
   }
   if(r<12){block next{};for(unsigned i=0;i<4;++i)next[i]=t0[lane(k[i],0)]^t1[lane(k[(i+3)%4],1)]^t2[lane(k[(i+2)%4],2)]^t3[lane(k[(i+1)%4],3)];
    next[0]^=t6[r];k=next;}
  }
  dec[0]=enc[12];dec[12]=enc[0];
  for(unsigned r=1;r<12;++r)for(unsigned j=0;j<4;++j){
   auto x=enc[12-r][j];dec[r][j]=t0[t4[lane(x,0)]&255]^t1[t4[lane(x,1)]&255]^t2[t4[lane(x,2)]&255]^t3[t4[lane(x,3)]&255];
  }
 }
 void encrypt(std::span<const byte> s,std::span<byte>d)const{run(s,d,enc);}
 void decrypt(std::span<const byte> s,std::span<byte>d)const{run(s,d,dec);}
};
}
