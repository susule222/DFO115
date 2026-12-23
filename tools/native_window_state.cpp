// Strictly read-only state probe for our original client in offline Sandbox.
#include <windows.h>
#include <tlhelp32.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <iostream>
#include <vector>
#include "../src/native_stats_probe.hpp"
struct Handle{HANDLE h;~Handle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}};
template<class T>T read(HANDLE p,std::uintptr_t address){T v{};SIZE_T n=0;if(!ReadProcessMemory(p,reinterpret_cast<const void*>(address),&v,sizeof(v),&n)||n!=sizeof(v))throw std::runtime_error("read-only probe address unavailable");return v;}
int wmain(int argc,wchar_t**argv){try{
 wchar_t user[260]{};DWORD n=260;if(!GetUserNameW(user,&n)||std::wstring_view(user)!=L"WDAGUtilityAccount"||(argc!=2&&argc!=3))throw std::runtime_error("guest PID required");
 const auto pid=static_cast<DWORD>(std::stoul(argv[1]));Handle p{OpenProcess(PROCESS_VM_READ|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid)};if(!p.h)throw std::runtime_error("open read-only process failed");
 wchar_t path[32768]{};n=32768;if(!QueryFullProcessImageNameW(p.h,0,path,&n))throw std::runtime_error("process image unavailable");
 const std::filesystem::path exe(path);if(exe.filename()!=L"DFO.exe"||!exe.wstring().starts_with(L"C:\\dfo-boot-native9-"))throw std::runtime_error("not owned lab client path");
 Handle snap{CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,pid)};MODULEENTRY32W m{};m.dwSize=sizeof(m);std::uintptr_t base=0;std::size_t image_size=0;
 if(Module32FirstW(snap.h,&m))do{if(std::wstring_view(m.szModule)==L"DFO.exe"){base=reinterpret_cast<std::uintptr_t>(m.modBaseAddr);image_size=m.modBaseSize;break;}}while(Module32NextW(snap.h,&m));
 if(!base)throw std::runtime_error("DFO module absent");
 const bool door=argc==3&&std::wstring_view(argv[2])==L"--prologue-door";
 if(door||(argc==3&&std::wstring_view(argv[2])==L"--prologue-stage")){
  // Stable original 115US table from 145a9d8a0. Never call through the
  // virtual slot; only read the member independently proved by its bytes.
  if(image_size<=0x0e8cfdd0+sizeof(std::uintptr_t))throw std::runtime_error("original prologue image range unavailable");
  const auto g=read<std::uintptr_t>(p.h,base+0x0e8cfdd0);
  if(!g)throw std::runtime_error("mode table uninitialized");
  const auto ui=read<std::uintptr_t>(p.h,g+0x120),ordinary=read<std::uintptr_t>(p.h,g+0x128);
  const auto kind=ui?read<std::int32_t>(p.h,ui+0x6e4):-1;
  const auto vtable=ordinary?read<std::uintptr_t>(p.h,ordinary):0;
  auto in_image=[&](std::uintptr_t ptr,std::size_t width){return ptr>=base&&width<=image_size&&ptr-base<=image_size-width;};
  const auto getter=in_image(vtable,0xe0)?read<std::uintptr_t>(p.h,vtable+0xd8):0;
  constexpr std::array<std::uint8_t,8> known_getter{0x48,0x8b,0x81,0x90,0,0,0,0xc3}; // mov rax,[rcx+90h]; ret
  const bool known_stage_member=in_image(getter,known_getter.size())&&getter-base==0x04fc7450&&
   vtable-base==0x0b331cf8&&read<std::array<std::uint8_t,8>>(p.h,getter)==known_getter;
  const auto stage=known_stage_member?read<std::uintptr_t>(p.h,ordinary+0x90):0;
  if(door){
   // After START_MAP, pending_kind returns to -1. Only inspect the active
   // ordinary module. Never call the in-game getters or modify game state.
   if(!stage||!ui||image_size<=0xe8e79c0+sizeof(std::uintptr_t)||
      read<std::uintptr_t>(p.h,base+0xe8e75a8)!=ordinary||read<std::uint32_t>(p.h,ui+0x5a8)!=7115)
    throw std::runtime_error("not active solo prologue");
   const auto dg=read<std::uintptr_t>(p.h,stage+0x118),map=read<std::uintptr_t>(p.h,stage+0xb0);
   const auto phase=read<std::uintptr_t>(p.h,base+0xe8bbd08);
   if(!dg||!map||!phase)throw std::runtime_error("missing live map");
   const auto x=read<int>(p.h,stage+0x120),y=read<int>(p.h,stage+0x124);
   const auto flags=read<unsigned char>(p.h,map+0x3bf8);
   const int pending=read<unsigned char>(p.h,map+0x3f00),blocked=read<unsigned char>(p.h,stage+0xaa4);
   const int state=read<int>(p.h,phase+0x58);
   // Only expose map dimensions if the dungeon has exactly one layout.
   const auto mb=read<std::uintptr_t>(p.h,dg+0x730),me=read<std::uintptr_t>(p.h,dg+0x738);
   const bool single=mb&&me>=mb&&me-mb==8;
   const int width=single?read<int>(p.h,mb):-1,height=single?read<int>(p.h,mb+4):-1;
   const auto users=read<std::uintptr_t>(p.h,base+0xe8e79c0);
   const auto entry=users?read<std::uintptr_t>(p.h,users+0x90):0;
   const auto profile=entry&&read<int>(p.h,entry+8)?read<std::uintptr_t>(p.h,users+0x98):0;
   const int member=profile?(read<int>(p.h,profile+0xac)!=0?1:0):-1;
   const int stage160=read<unsigned char>(p.h,stage+0x160);
   const int dg802=read<unsigned char>(p.h,dg+0x280+0x802);
   if(read<std::uintptr_t>(p.h,base+0xe8e75a8)!=ordinary||read<std::uintptr_t>(p.h,ordinary+0x90)!=stage||
      map!=read<std::uintptr_t>(p.h,stage+0xb0)||dg!=read<std::uintptr_t>(p.h,stage+0x118)||
      x!=read<int>(p.h,stage+0x120)||y!=read<int>(p.h,stage+0x124))
    throw std::runtime_error("map changed during snapshot");
   std::ofstream out(L"C:\\dfo-evidence\\prologue-door-probe.json");out.exceptions(std::ios::failbit|std::ios::badbit);
   out<<"{\"pid\":"<<pid<<",\"read_only\":true,\"active_ordinary\":true,\"x\":"<<x<<",\"y\":"<<y
      <<",\"right_link_bit\":"<<(flags&1)<<",\"map_3f00\":"<<pending<<",\"stage_aa4\":"<<blocked<<",\"state_58\":"<<state
      <<",\"width\":"<<width<<",\"height\":"<<height<<",\"profile_ac_nonzero\":"<<member
      <<",\"stage_160\":"<<stage160<<",\"dungeon_field_802\":"<<dg802<<"}\n";
   return 0;
  }
  const auto dungeon=stage&&kind==3?read<std::uintptr_t>(p.h,stage+0x118):0;
  const auto start=dungeon?read<std::uintptr_t>(p.h,dungeon+0x1a8):0;
  const auto end=dungeon?read<std::uintptr_t>(p.h,dungeon+0x1b0):0;
  const bool four_rooms=start&&end>=start&&end-start==4*64;
  const auto selected_dungeon=ui?read<std::uint32_t>(p.h,ui+0x5a8):0;
  const bool same_bind=dungeon&&stage==read<std::uintptr_t>(p.h,ordinary+0x90)&&dungeon==read<std::uintptr_t>(p.h,stage+0x118)
   &&kind==read<std::int32_t>(p.h,ui+0x6e4)&&start==read<std::uintptr_t>(p.h,dungeon+0x1a8)&&end==read<std::uintptr_t>(p.h,dungeon+0x1b0);
  if(read<std::uintptr_t>(p.h,base+0x0e8cfdd0)!=g||read<std::uintptr_t>(p.h,g+0x120)!=ui||read<std::uintptr_t>(p.h,g+0x128)!=ordinary)
   throw std::runtime_error("mode table changed during snapshot");
  std::ofstream f(L"C:\\dfo-evidence\\prologue-stage-probe.json");f.exceptions(std::ios::failbit|std::ios::badbit);
  f<<"{\"pid\":"<<pid<<",\"read_only\":true,\"pending_kind\":"<<kind<<",\"select_ui_present\":"<<(ui?"true":"false")
   <<",\"ordinary_module_present\":"<<(ordinary?"true":"false")<<",\"vtable_rva\":"<<(in_image(vtable,0xe0)?vtable-base:0)
   <<",\"stage_getter_rva\":"<<(in_image(getter,1)?getter-base:0)<<",\"stage_member_verified\":"<<(known_stage_member?"true":"false")
   <<",\"stage_pointer_present\":"<<(stage?"true":"false")<<",\"bound_dungeon_present\":"<<(dungeon?"true":"false")
   <<",\"four_room_slots_present\":"<<(four_rooms?"true":"false")<<",\"selected_dungeon\":"<<selected_dungeon
   <<",\"room_count\":"<<(start&&end>=start?(end-start)/64:0)<<",\"same_binding\":"<<(same_bind?"true":"false")<<"}\n";
  return 0;
 }
 auto manager=read<std::uintptr_t>(p.h,base+0xe8e7a30);
 if(argc==3&&std::wstring_view(argv[2])==L"--dump-options"){
  const auto o=read<std::uintptr_t>(p.h,base+0xe8953f0),d=read<std::uintptr_t>(p.h,o+0x60);
  char bytes[3648]{};SIZE_T got=0;
  if(!ReadProcessMemory(p.h,reinterpret_cast<const void*>(d+0x1ce0),bytes,sizeof(bytes),&got)||got!=sizeof(bytes))throw std::runtime_error("option constructor block unavailable");
  std::ofstream f(L"C:\\dfo-evidence\\native-options-constructor.bin",std::ios::binary);f.exceptions(std::ios::failbit|std::ios::badbit);f.write(bytes,sizeof(bytes));f.close();return 0;
 }
 if(argc==3&&!std::wstring_view(argv[2]).starts_with(L"--coat=")){
  if(std::wstring_view(argv[2])!=L"--watch")throw std::runtime_error("unknown probe mode");
  std::ofstream timeline(L"C:\\dfo-evidence\\native-guide-timeline-v4.jsonl",std::ios::app);timeline.exceptions(std::ios::failbit|std::ios::badbit);
  const auto began=GetTickCount64();std::string previous;
  while(GetTickCount64()-began<180000){
   const auto start=read<std::uintptr_t>(p.h,manager+0x1d8+3576*24),end=read<std::uintptr_t>(p.h,manager+0x1e0+3576*24);
   if(end<start||end-start>128)throw std::runtime_error("guide vector changed beyond bounds");
   std::string fields="\"count\":"+std::to_string((end-start)/8);
   const auto qcount=read<std::uint64_t>(p.h,manager+0x315a8);fields+=",\"close_queue_count\":"+std::to_string(qcount);
   if(qcount>0&&qcount<=64){const auto q=manager+0x31588;const auto map=read<std::uintptr_t>(p.h,q+8),size=read<std::uint64_t>(p.h,q+0x10),offset=read<std::uint64_t>(p.h,q+0x18);
    if(size&&size<=65536&&(size&(size-1))==0){auto block=read<std::uintptr_t>(p.h,map+(((offset>>1)&(size-1))*8));fields+=",\"close_queue_first\":"+std::to_string(read<std::uintptr_t>(p.h,block+(offset&1)*8));}}
   if(start!=end){const auto w=read<std::uintptr_t>(p.h,start);fields+=",\"instance\":"+std::to_string(w)+",\"state408\":"+std::to_string(read<unsigned>(p.h,w+0x408))+",\"byte3f9\":"+std::to_string(read<unsigned char>(p.h,w+0x3f9))+",\"byte404\":"+std::to_string(read<unsigned char>(p.h,w+0x404));}
   if(fields!=previous){timeline<<"{\"pid\":"<<pid<<",\"tick\":"<<GetTickCount64()<<",\"elapsed_ms\":"<<GetTickCount64()-began<<","<<fields<<"}"<<std::endl;previous=fields;}
   Sleep(10);
  }return 0;
 }
 std::ofstream out(L"C:\\dfo-evidence\\native-window-state.json");out.exceptions(std::ios::failbit|std::ios::badbit);
 const auto options=read<std::uintptr_t>(p.h,base+0xe8953f0);
 const auto data=options?read<std::uintptr_t>(p.h,options+0x60):0;
 out<<"{\"pid\":"<<pid<<",\"base\":"<<base<<",\"ui_manager\":"<<manager<<",\"read_only\":true,\"options\":"<<options<<",\"options_flag_c\":"<<(options?static_cast<unsigned>(read<unsigned char>(p.h,options+0xc)):0)<<",\"option_data\":"<<data<<",\"options_initialized\":"<<(data?static_cast<unsigned>(read<unsigned char>(p.h,data+0x6419)):0);
 if(data){out<<",\"option198_blocks\":[";bool comma=false;for(unsigned offset:{0x38f3u,8u,0x1ce0u}){if(comma)out<<',';comma=true;auto b=data+offset;out<<"{\"offset\":"<<offset<<",\"valid\":"<<static_cast<unsigned>(read<unsigned char>(p.h,b))<<",\"present\":"<<static_cast<unsigned>(read<unsigned char>(p.h,b+0x23e+198))<<",\"value\":"<<read<unsigned short>(p.h,b+2+198*2)<<"}";}out<<"]";}
 out<<",\"option_save_flag36\":"<<(options?static_cast<unsigned>(read<unsigned char>(p.h,options+0x36)):0)<<",\"network_options_save_ready449\":"<<static_cast<unsigned>(read<unsigned char>(p.h,base+0xf23d8f9));
 out<<",\"option_setter_safe_bool\":"<<static_cast<unsigned>(static_cast<unsigned char>((read<unsigned char>(p.h,base+0xe8e6650)^0x1a)-1));
 auto read_stats=[&](std::uint64_t address,std::span<std::uint8_t> bytes){SIZE_T got=0;return ReadProcessMemory(p.h,reinterpret_cast<const void*>(address),bytes.data(),bytes.size(),&got)&&got==bytes.size();};
 const auto stats=dfo115::native_stats_probe::snapshot(read_stats,base);
 out<<",\"actor_stats\":{\"actor\":"<<stats.actor<<",\"vtable_rva\":"<<stats.vtable-base<<",\"known_getters\":true,\"current_hp\":"<<stats.current_hp<<",\"current_mp\":"<<stats.current_mp<<",\"max_hp\":"<<stats.max_hp<<",\"max_mp\":"<<stats.max_mp<<",\"base_hp\":"<<stats.base_hp<<",\"base_mp\":"<<stats.base_mp<<",\"packed_hp\":"<<stats.raw_hp<<",\"packed_mp\":"<<stats.raw_mp<<",\"selected_tree\":"<<stats.selected_tree<<"}";
 const auto hex_read=[&](std::uintptr_t address,std::size_t count){
  std::vector<std::uint8_t> bytes(count);if(!read_stats(address,bytes))throw std::runtime_error("stats component short read");
  constexpr char digits[]="0123456789abcdef";std::string hex;hex.reserve(count*2);
  for(const auto value:bytes){hex+=digits[value>>4];hex+=digits[value&15];}return hex;
 };
 out<<",\"stats_components\":{\"stats_block\":"<<stats.stats_block<<",\"max_block_hex\":\""<<hex_read(stats.stats_block,0x180)<<"\",\"base_block_hex\":\""<<hex_read(stats.actor+0x23a8,0x180)<<"\",\"wire_block_hex\":\""<<hex_read(stats.actor+0x10e50,0x60)<<"\"}";
 out<<",\"hpmp_globals_hex\":\""<<hex_read(base+0xf2221e8,0x40)<<"\"";
 out<<",\"vitality_defense_factor_hex\":\""<<hex_read(base+0xf2221a0,8)<<"\"";
 out<<",\"spirit_defense_factor_hex\":\""<<hex_read(base+0xf2221a8,8)<<"\"";
 out<<",\"armor511_scale_hex\":\""<<hex_read(base+0xe8e89e8,8)<<"\"";
 const auto mastery=read<std::uintptr_t>(p.h,stats.actor+0x11900);
 out<<",\"armor511\":{\"weights_hex\":\""<<hex_read(base+0xf20fb40,40)<<"\"";
 if(mastery>=0x10000&&mastery<0x800000000000ull)
  out<<",\"vtable_rva\":"<<(read<std::uintptr_t>(p.h,mastery)-base)<<",\"coefficients_hex\":\""<<hex_read(mastery+0x500,0x98)<<"\",\"slot_factors_hex\":\""<<hex_read(mastery+0x5c8,0x28)<<"\",\"grow_state\":"<<read<std::uint32_t>(p.h,mastery+0x5f8);
 out<<'}';
 out<<",\"defense_components\":{\"base_values_hex\":\""<<hex_read(stats.stats_block+0x3a8,0x38)<<"\",\"multipliers7a8_hex\":\""<<hex_read(stats.stats_block+0x7a8,0x10)<<"\",\"multipliersc18_hex\":\""<<hex_read(stats.stats_block+0xc18,0x10)<<"\"}";
 out<<",\"cooldown_modifier_rva\":"<<(read<std::uintptr_t>(p.h,stats.vtable+0x20c0)-base);
 const auto network_manager=read<std::uintptr_t>(p.h,base+0xe8e7a20);
 const auto network_context=network_manager?read<std::uintptr_t>(p.h,network_manager+0x10a050):0;
 out<<",\"world_context\":{\"manager\":"<<network_manager<<",\"context\":"<<network_context;
 if(network_context){const auto weak=read<std::uintptr_t>(p.h,network_context+0x108);
  const bool valid=weak&&read<std::uint32_t>(p.h,weak+8)!=0;
  out<<",\"weak_valid\":"<<(valid?"true":"false")<<",\"world\":"<<(valid?read<std::uintptr_t>(p.h,network_context+0x110):0);
 }
 out<<",\"actor_key_a\":"<<read<std::uint16_t>(p.h,stats.actor+0x160)<<",\"actor_key_b\":"<<dfo115::native_stats_probe::decode32(read<std::uint32_t>(p.h,stats.actor+0x164))<<",\"key_b_check_raw\":"<<read<std::uint32_t>(p.h,stats.actor+0x168)<<"}";
 const auto transport=base+0xf5cefb0;
 const auto lower=read<std::uintptr_t>(p.h,transport+0x28);
 out<<",\"transport_liveness\":{\"callback_matches_manager\":"<<((network_manager&&read<std::uintptr_t>(p.h,transport+0x30)==network_manager)?"true":"false")<<",\"lower_present\":"<<(lower?"true":"false");
 if(lower>=0x10000&&lower<0x800000000000ull){
  out<<",\"enabled_hex\":\""<<hex_read(lower+0x890,10)<<"\",\"local_index\":"<<static_cast<unsigned>(read<std::uint8_t>(p.h,lower+0x8ac))<<",\"peer_socket_objects_present\":[";
  for(unsigned i=0;i<10;++i){if(i)out<<',';out<<(read<std::uintptr_t>(p.h,lower+0x840+i*8)?"true":"false");}
  out<<']'; // No peer keys or addresses are collected.
 }
 out<<'}';
 const auto timer_target=read<std::uintptr_t>(p.h,base+0x92d3180);
 out<<",\"timer_components\":{\"iat_target\":"<<timer_target<<",\"scale_hex\":\""<<hex_read(base+0xf4a2910,0x40)<<"\"}";
 const auto confirmed=dfo115::native_stats_probe::snapshot(read_stats,base);
 if(confirmed.actor!=stats.actor||confirmed.max_hp!=stats.max_hp||confirmed.max_mp!=stats.max_mp||confirmed.current_hp!=stats.current_hp||confirmed.current_mp!=stats.current_mp)throw std::runtime_error("stats changed during component snapshot");
 // Original 145dd272b..145dd274c reads two equipment pointers with a
 // 24-byte slot stride. Observe both; never invoke its context-dependent getter.
 out<<",\"worn_slot14\":[";
 for(const auto offset:{0x5bd8u,0x10fa0u}){
  if(offset!=0x5bd8)out<<',';
  const auto item=read<std::uintptr_t>(p.h,stats.actor+offset+14*24);
  out<<"{\"table_offset\":"<<offset<<",\"item\":"<<item;
  if(item>=0x10000&&item<0x800000000000ull){
   const auto vt=read<std::uintptr_t>(p.h,item);
   if(vt==base+0xaaf0028&&read<std::uintptr_t>(p.h,vt+0x98)==base+0x1ec1d0&&read<std::uint32_t>(p.h,item+0x70)==10400)
    out<<",\"template_raw\":10400,\"coat_stats958_hex\":\""<<hex_read(item+0x958,0xd0)<<"\",\"quality_seed15b0_hex\":\""<<hex_read(item+0x15b0,8)<<"\",\"coat185c_hex\":\""<<hex_read(item+0x185c,8)<<"\",\"rarity310\":"<<read<std::uint32_t>(p.h,item+0x310)<<",\"coat1670_hex\":\""<<hex_read(item+0x1670,8)<<"\"";
  }
  out<<'}';
 }
 out<<']';
 if(argc==3&&std::wstring_view(argv[2]).starts_with(L"--coat=")){
  const auto item=static_cast<std::uintptr_t>(std::stoull(std::wstring(argv[2]+7)));
  if(item<0x10000||item>=0x800000000000ull)throw std::runtime_error("coat probe address bounds");
  const auto vt=read<std::uintptr_t>(p.h,item);
  const bool known=vt==base+0xaaf0028&&read<std::uintptr_t>(p.h,vt+0x98)==base+0x1ec1d0&&read<std::uint32_t>(p.h,item+0x70)==10400;
  out<<",\"coat_object\":{\"address\":"<<item<<",\"verified_type\":"<<(known?"true":"false");
  if(known)out<<",\"coat185c_hex\":\""<<hex_read(item+0x185c,8)<<"\",\"coat18f0_hex\":\""<<hex_read(item+0x18f0,0x10)<<"\",\"coat_stats958_hex\":\""<<hex_read(item+0x958,0xd0)<<"\"";
  out<<"}";
 }
 const auto bag=read<std::uintptr_t>(p.h,base+0xe8e7a38);
 const auto capacity=read<std::int32_t>(p.h,bag+0x58);
 const auto slots=read<std::uintptr_t>(p.h,bag+0xa8);
 if(capacity!=380||!slots)throw std::runtime_error("ordinary inventory container bounds");
 out<<",\"ordinary_inventory\":{\"container\":"<<bag<<",\"capacity\":"<<capacity<<",\"slots\":[";
 for(unsigned slot:{9u,10u,65u,66u,67u}){
  if(slot!=9)out<<',';
  const auto handle=read<std::uintptr_t>(p.h,slots+slot*8);
  if(handle<0x10000)throw std::runtime_error("ordinary inventory slot handle unavailable");
  const auto item=read<std::uintptr_t>(p.h,handle-0x40);
  out<<"{\"slot\":"<<slot<<",\"item\":"<<item;
  if(item){const auto vt=read<std::uintptr_t>(p.h,item);
   const auto getter=read<std::uintptr_t>(p.h,vt+0x98);
   out<<",\"vtable_rva\":"<<vt-base<<",\"template_getter_rva\":"<<getter-base;
   if(getter==base+0x1ec1d0)out<<",\"template_raw\":"<<read<std::uint32_t>(p.h,item+0x70);
   if(vt==base+0xaaf0028&&getter==base+0x1ec1d0&&read<std::uint32_t>(p.h,item+0x70)==10400){
    out<<",\"coat185c_hex\":\""<<hex_read(item+0x185c,8)<<"\",\"coat18f0_hex\":\""<<hex_read(item+0x18f0,0x10)<<"\",\"coat_stats958_hex\":\""<<hex_read(item+0x958,0xd0)<<"\"";
   }
   if(vt==base+0xaaf3790&&getter==base+0x1ec1d0&&read<std::uint32_t>(p.h,item+0x70)==1000){
    out<<",\"item_info828_hex\":\""<<hex_read(item+0x828,0x40)<<"\"";
    out<<",\"cooldown2a0_hex\":\""<<hex_read(item+0x2a0,8)<<"\",\"item_mask50\":"<<read<std::uint32_t>(p.h,item+0x50);
    out<<",\"item_effects\":[";
    for(unsigned offset:{0x960u,0x968u}){
     if(offset!=0x960)out<<',';const auto effect=read<std::uintptr_t>(p.h,item+offset);
     out<<"{\"offset\":"<<offset<<",\"pointer\":"<<effect;
     if(effect>=0x10000&&effect<0x800000000000ull)out<<",\"raw16\":\""<<hex_read(effect,16)<<"\"";
     out<<"}";
    }out<<"]";
   }

  }out<<"}";
 }out<<"]}";
 out<<",\"windows\":[";
 bool first=true;for(unsigned id:{3576u,711u,3910u}){
  if(!first)out<<',';first=false;const auto start=read<std::uintptr_t>(p.h,manager+0x1d8+id*24),end=read<std::uintptr_t>(p.h,manager+0x1e0+id*24);
  if(end<start||(end-start)%8||(end-start)>16*8)throw std::runtime_error("window vector bounds");
  out<<"{\"id\":"<<id<<",\"count\":"<<(end-start)/8<<",\"instances\":[";
  for(auto at=start;at<end;at+=8){if(at!=start)out<<',';const auto w=read<std::uintptr_t>(p.h,at);
   out<<"{\"address\":"<<w<<",\"vtable_rva\":"<<(read<std::uintptr_t>(p.h,w)-base)<<",\"byte3f9\":"<<static_cast<unsigned>(read<unsigned char>(p.h,w+0x3f9))<<",\"byte404\":"<<static_cast<unsigned>(read<unsigned char>(p.h,w+0x404))<<",\"state408\":"<<read<unsigned>(p.h,w+0x408);
   const auto ctrl=read<std::uintptr_t>(p.h,w+0x108);out<<",\"close_control\":"<<ctrl;
   if(id==3576)out<<",\"initialization_5f8\":"<<static_cast<unsigned>(read<unsigned char>(p.h,w+0x5f8));
   if(ctrl){out<<",\"ctrl8c\":"<<static_cast<unsigned>(read<unsigned char>(p.h,ctrl+0x8c))<<",\"ctrl8d\":"<<static_cast<unsigned>(read<unsigned char>(p.h,ctrl+0x8d))<<",\"ctrl8e\":"<<static_cast<unsigned>(read<unsigned char>(p.h,ctrl+0x8e))<<",\"ctrl248\":"<<static_cast<unsigned>(read<unsigned char>(p.h,ctrl+0x248))<<",\"ctrl_mask\":"<<read<std::uintptr_t>(p.h,ctrl+0x2b8)<<",\"control_id\":"<<read<unsigned>(p.h,ctrl+0x1f0)<<",\"completed_click_id\":"<<read<unsigned>(p.h,base+0xde9a660)<<",\"exclusive_control_id\":"<<read<unsigned>(p.h,base+0xde9a670)<<",\"rect_values\":[";
    for(unsigned i=0;i<8;++i){if(i)out<<',';out<<read<int>(p.h,ctrl+0x19c+i*4);}out<<"]";
   }
   out<<"}";
  }out<<"]}";
 }out<<"]}";out.close();return 0;
}catch(const std::exception&e){std::cerr<<e.what();return 1;}}
