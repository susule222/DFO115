// First persistent native service stage: offline Windows Sandbox only, one
// authenticated game session at a time. Owns sockets/DB, never game processes.
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include "native_session.hpp"
namespace {
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;
using Bytes=dfo115::game_request::Bytes;
std::atomic_bool stopped=false;
bool prologue_mode=false;
bool replay_mode=false;
bool local_loopback_mode=false;
unsigned short configured_dir_port=31155;
unsigned short configured_game_port=31156;
std::filesystem::path custom_stop_flag;
std::filesystem::path custom_ready_file;
std::filesystem::path custom_gm_cmd_file;
std::filesystem::path custom_gm_ack_file;
unsigned short directory_port(){return local_loopback_mode?configured_dir_port:(prologue_mode?31165:31155);}
unsigned short game_port(){return local_loopback_mode?configured_game_port:(prologue_mode?31166:31156);}
BOOL WINAPI control(DWORD type){if(type==CTRL_C_EVENT||type==CTRL_BREAK_EVENT||type==CTRL_CLOSE_EVENT){stopped=true;return TRUE;}return FALSE;}
struct Socket {SOCKET value;explicit Socket(SOCKET s):value(s){if(s==INVALID_SOCKET)throw std::runtime_error("socket failed");}~Socket(){closesocket(value);}Socket(const Socket&)=delete;operator SOCKET()const{return value;}};
void checked(int rc){if(rc==SOCKET_ERROR)throw std::runtime_error("socket operation failed: "+std::to_string(WSAGetLastError()));}
bool readable(SOCKET s,int ms=200){fd_set f;FD_ZERO(&f);FD_SET(s,&f);timeval t{ms/1000,(ms%1000)*1000};auto n=select(0,&f,nullptr,nullptr,&t);checked(n);return n!=0;}
void send_all(SOCKET s,std::span<const unsigned char> b){while(!b.empty()){auto n=send(s,reinterpret_cast<const char*>(b.data()),static_cast<int>(b.size()),0);if(n<=0)throw std::runtime_error("native send failed");b=b.subspan(static_cast<std::size_t>(n));}}
void offline_guard(){
 wchar_t user[260]{};DWORD n=260;if(!GetUserNameW(user,&n)||std::wstring_view(user)!=L"WDAGUtilityAccount")throw std::runtime_error("resident stage denied outside Windows Sandbox");
 ULONG size=16384;std::vector<unsigned char> data(size);auto* a=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(data.data());auto rc=GetAdaptersAddresses(AF_UNSPEC,0,nullptr,a,&size);
 if(rc==ERROR_BUFFER_OVERFLOW){data.resize(size);a=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(data.data());rc=GetAdaptersAddresses(AF_UNSPEC,0,nullptr,a,&size);}
 if(rc!=NO_ERROR&&rc!=ERROR_NO_DATA)throw std::runtime_error("adapter audit failed");
 if(rc==NO_ERROR)for(;a;a=a->Next)if(a->IfType!=IF_TYPE_SOFTWARE_LOOPBACK&&a->OperStatus==IfOperStatusUp&&a->FirstUnicastAddress)throw std::runtime_error("nonloopback adapter active");
}
SOCKET listener(unsigned ip,unsigned short port){
 SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s==INVALID_SOCKET)throw std::runtime_error("listen socket");
 try{BOOL yes=TRUE;checked(setsockopt(s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&yes),sizeof(yes)));sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(ip);a.sin_port=htons(port);checked(bind(s,reinterpret_cast<const sockaddr*>(&a),sizeof(a)));checked(listen(s,4));return s;}catch(...){closesocket(s);throw;}
}
SOCKET accept_local(SOCKET listener){sockaddr_in peer{};int size=sizeof(peer);Socket s(accept(listener,reinterpret_cast<sockaddr*>(&peer),&size));if((ntohl(peer.sin_addr.s_addr)&0xff000000u)!=0x7f000000u)throw std::runtime_error("nonloopback peer");DWORD ms=3000;checked(setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&ms),sizeof(ms)));auto out=s.value;s.value=INVALID_SOCKET;return out;}
bool stop(){return stopped||std::filesystem::exists(local_loopback_mode?custom_stop_flag:replay_mode?std::filesystem::path(L"C:\\dfo-evidence\\stop-prologue-replay.flag"):prologue_mode?std::filesystem::path(L"C:\\dfo-evidence\\stop-prologue-observe.flag"):std::filesystem::path(L"C:\\dfo-evidence\\stop-native-service.flag"));}
// One connection owns one binding request. A ticket delayed across a disconnect
// cannot block the next request, even if the old watcher finishes late.
class ReplayRoomCheck {
 const std::filesystem::path pending_=L"C:\\dfo-evidence\\prologue-room-pending.json";
 std::filesystem::path ticket_;
 unsigned session_;
 bool published_=false;
 void withdraw() noexcept {
  if(published_)DeleteFileW(pending_.c_str());
  published_=false;
 }
public:
 explicit ReplayRoomCheck(unsigned session):session_(session){}
 ~ReplayRoomCheck(){withdraw();}
 void poll(dfo115::native_session::NativeSession& s){
  const auto request=s.pending_replay_room();
  if(!request){withdraw();return;}
  const auto pid=GetCurrentProcessId();
  if(!published_){
   ticket_=pending_.parent_path()/("release-53127-"+std::to_string(pid)+"-"+std::to_string(session_)+"-"+
     std::to_string(request->role)+"-"+std::to_string(request->revision)+".flag");
   auto temp=pending_;temp+=L".tmp";
   {std::ofstream f(temp);f.exceptions(std::ios::failbit|std::ios::badbit);
    f<<"{\"service_pid\":"<<pid<<",\"session\":"<<session_<<",\"role\":"<<request->role
     <<",\"revision\":"<<request->revision<<",\"route\":7115,\"map\":53127,\"name\":\"LabSlayer9\"}";
    f.close();}
   if(!MoveFileExW(temp.c_str(),pending_.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
    throw std::runtime_error("could not publish replay check");
   published_=true;
  }
  if(!std::filesystem::exists(ticket_))return;
  unsigned from=0,sn=0;std::int64_t role=0,rev=0;std::string extra;
  {std::ifstream in(ticket_);if(!(in>>from>>sn>>role>>rev)||(in>>extra)||from!=pid||sn!=session_||
      role!=request->role||rev!=request->revision)throw std::runtime_error("invalid replay check");}
  auto consumed=ticket_;consumed+=L".consumed";std::filesystem::rename(ticket_,consumed);
  withdraw();
  if(!s.release_checked_replay_room(role,rev))throw std::runtime_error("expired replay binding");
 }
};
bool consume_entry_control(unsigned session,std::int64_t role){
 const std::filesystem::path flag=L"C:\\dfo-evidence\\send-entry-complete.flag";
 unsigned pid=0,which=0;std::int64_t actor=0;std::string extra;
 {std::ifstream in(flag);if(!(in>>pid>>which>>actor)||(in>>extra)||pid!=GetCurrentProcessId()||which!=session||actor!=role)return false;}
 // Consume only an explicitly current service/session/role request. Old plain
 // flags from firstflight experiments intentionally do not authorize this.
 auto consumed=flag;consumed+=L"."+std::to_wstring(pid)+L"."+std::to_wstring(session)+L"."+std::to_wstring(GetTickCount64())+L".applied";
 std::filesystem::rename(flag,consumed);return true;
}
void ready(bool running){
 const std::filesystem::path dest=local_loopback_mode?custom_ready_file:replay_mode?std::filesystem::path(L"C:\\dfo-evidence\\prologue-replay-ready.json"):prologue_mode?std::filesystem::path(L"C:\\dfo-evidence\\prologue-observe-ready.json"):std::filesystem::path(L"C:\\dfo-evidence\\native-service-ready.json");
 auto temp=dest;temp+=L".tmp";
 {std::ofstream f(temp);f.exceptions(std::ios::failbit|std::ios::badbit);f<<"{\"pid\":"<<GetCurrentProcessId()<<",\"running\":"<<(running?"true":"false")<<",\"directory_port\":"<<directory_port()<<",\"game_port\":"<<game_port()<<'}';f.close();}
 if(!MoveFileExW(temp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("ready receipt replace failed");
}
std::string json_escape(std::string_view s){
 std::string out;out.reserve(s.size()+8);
 for(unsigned char c:s){
  if(c=='"'||c=='\\'){out.push_back('\\');out.push_back(static_cast<char>(c));}
  else if(c=='\n')out+="\\n";
  else if(c=='\r')out+="\\r";
  else if(c=='\t')out+="\\t";
  else if(c>=0x20)out.push_back(static_cast<char>(c));
 }
 return out;
}
void write_gm_ack(std::uint64_t seq,bool ok,bool online,std::int64_t active_role,std::string_view scope,
                  std::string_view reason,const std::vector<std::string>& packets,std::string_view note){
 auto temp=custom_gm_ack_file;temp+=L".tmp";
 {
  std::ofstream f(temp,std::ios::binary|std::ios::trunc);
  f.exceptions(std::ios::failbit|std::ios::badbit);
  f<<"{\"seq\":"<<seq
   <<",\"ok\":"<<(ok?"true":"false")
   <<",\"online\":"<<(online?"true":"false")
   <<",\"active_role\":"<<active_role
   <<",\"scope\":\""<<json_escape(scope)<<"\""
   <<",\"reason\":\""<<json_escape(reason)<<"\""
   <<",\"packets\":[";
  for(std::size_t i=0;i<packets.size();++i){if(i)f<<',';f<<'"'<<json_escape(packets[i])<<'"';}
  f<<"],\"note\":\""<<json_escape(note)<<"\"}";
  f.close();
 }
 MoveFileExW(temp.c_str(),custom_gm_ack_file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
}
std::optional<std::int64_t> parse_json_i64(std::string_view text,std::string_view key){
 const auto pos=text.find(key);if(pos==std::string_view::npos)return std::nullopt;
 auto i=pos+key.size();
 while(i<text.size()&&(text[i]==' '||text[i]=='\t'||text[i]==':'))++i;
 bool neg=false;if(i<text.size()&&text[i]=='-'){neg=true;++i;}
 std::size_t start=i;while(i<text.size()&&text[i]>='0'&&text[i]<='9')++i;
 if(i==start)return std::nullopt;
 try{auto v=std::stoll(std::string(text.substr(start,i-start)));return neg?-v:v;}catch(...){return std::nullopt;}
}
std::string parse_json_str(std::string_view text,std::string_view key){
 const auto pos=text.find(key);if(pos==std::string_view::npos)return {};
 auto i=pos+key.size();
 while(i<text.size()&&(text[i]==' '||text[i]=='\t'||text[i]==':'))++i;
 if(i>=text.size()||text[i]!='"')return {};
 ++i;const auto start=i;
 while(i<text.size()&&text[i]!='"')++i;
 if(i>=text.size())return {};
 return std::string(text.substr(start,i-start));
}
template<class RecordFn>
void poll_local_gm_sync(dfo115::native_session::NativeSession* session,RecordFn& record){
 if(!local_loopback_mode||custom_gm_cmd_file.empty())return;
 std::error_code ec;
 if(!std::filesystem::is_regular_file(custom_gm_cmd_file,ec))return;
 std::string body;
 {
  std::ifstream in(custom_gm_cmd_file,std::ios::binary|std::ios::ate);
  if(!in)return;
  const auto sz=in.tellg();
  if(sz<=0||sz>4096){std::filesystem::remove(custom_gm_cmd_file,ec);return;}
  body.resize(static_cast<std::size_t>(sz));
  in.seekg(0);
  if(!in.read(body.data(),static_cast<std::streamsize>(body.size())))return;
 }
 std::filesystem::remove(custom_gm_cmd_file,ec);
 const auto seq_opt=parse_json_i64(body,"\"seq\"");
 const auto role_opt=parse_json_i64(body,"\"role\"");
 auto scope=parse_json_str(body,"\"scope\"");
 if(scope.empty())scope="all";
 for(char c:scope){if(!((c>='a'&&c<='z')||c=='_')){scope="all";break;}}
 const auto seq=static_cast<std::uint64_t>(seq_opt&&*seq_opt>0?*seq_opt:0);
 const auto want_role=role_opt?*role_opt:0;
 if(!session||!session->authenticated()||!session->entry_complete_sent()||!session->selected_role()){
  write_gm_ack(seq,true,false,0,scope,"no_active_session",{},"");
  return;
 }
 const auto active_role=*session->selected_role();
 if(want_role>0&&active_role!=want_role){
  write_gm_ack(seq,true,false,active_role,scope,"different_role_online",{},"");
  return;
 }
 try{
  const auto res=session->apply_live_gm_sync(scope);
  if(!res.ok){
   write_gm_ack(seq,true,false,active_role,scope,res.note,{},"");
   return;
  }
  write_gm_ack(seq,true,true,res.role_id,scope,"ok",res.pushed,res.note);
 }catch(const std::exception& ex){
  record("{\"event\":\"gm_live_sync_error\",\"reason\":\""+json_escape(ex.what())+"\"}");
  write_gm_ack(seq,false,false,active_role,scope,"sync_error",{},ex.what());
 }
}
Bytes read_file(const std::filesystem::path& path){std::ifstream f(path,std::ios::binary|std::ios::ate);if(!f||f.tellg()<=0||f.tellg()>65536)throw std::runtime_error("bounded fixture missing");Bytes b(static_cast<std::size_t>(f.tellg()));f.seekg(0);if(!f.read(reinterpret_cast<char*>(b.data()),static_cast<std::streamsize>(b.size())))throw std::runtime_error("fixture read failed");return b;}
struct ChannelInfo {
 unsigned id;
 std::string name;
 unsigned short port;
};
struct ChannelListener {
 ChannelInfo info;
 std::unique_ptr<Socket> socket;
};
std::vector<ChannelInfo> parse_channels(const Bytes& script,unsigned short base_port){
 std::vector<ChannelInfo> out;
 std::string text(reinterpret_cast<const char*>(script.data()),script.size());
 std::istringstream in(text);
 std::string line;
 bool in_server=false,seen_server_id=false;
 while(std::getline(in,line)){
  if(!line.empty()&&line.back()=='\r')line.pop_back();
  const auto first=line.find_first_not_of(" \t");
  if(first==std::string::npos)continue;
  const auto trimmed=line.substr(first);
  if(trimmed=="[server]"){in_server=true;seen_server_id=false;continue;}
  if(trimmed=="[/server]"){in_server=false;continue;}
  if(!in_server)continue;
  if(!seen_server_id){seen_server_id=true;continue;}
  const auto q1=trimmed.find('`');
  if(q1==std::string::npos)continue;
  const auto q2=trimmed.find('`',q1+1);
  if(q2==std::string::npos||q2<=q1+1)continue;
  try{
   const auto id=static_cast<unsigned>(std::stoul(trimmed));
   auto name=trimmed.substr(q1+1,q2-q1-1);
   if(name.size()>64)name.resize(64);
   const bool dup=std::any_of(out.begin(),out.end(),[&](const ChannelInfo& c){return c.id==id;});
   if(id>0&&id<=65535&&!dup){
    const auto port=static_cast<unsigned short>(base_port+out.size());
    out.push_back({id,std::move(name),port});
   }
  }catch(...){}
 }
 if(out.empty())out.push_back({1,"Local115 Lab",base_port});
 return out;
}
Bytes directory(const std::vector<ChannelInfo>& channels){
 Bytes b;
 auto u32=[&](unsigned v){for(unsigned i=0;i<4;++i)b.push_back(static_cast<unsigned char>(v>>(8*i)));};
 auto field=[&](std::string_view s,std::size_t n){b.insert(b.end(),s.begin(),s.end());b.resize(b.size()+n-s.size(),0);};
 u32(1);field("first",20);u32(static_cast<unsigned>(channels.size()));
 for(const auto& ch:channels){
  field("#"+std::to_string(ch.id),20);
  u32(300);u32(1);field("127.0.0.2",16);u32(ch.port);
 }
 return b;
}
void channel(SOCKET socket,const Bytes& script,const Bytes& dir){
 namespace w=dfo115::channel_wire;w::Parser parser;const auto key=w::new_key_text();
 bool authed=false,served_directory=false;unsigned handled=0;const auto deadline=Clock::now()+10s;
 while(!stop()&&handled<16&&Clock::now()<deadline){
  if(!readable(socket))continue;
  std::array<unsigned char,4096> b{};
  const auto n=recv(socket,reinterpret_cast<char*>(b.data()),static_cast<int>(b.size()),0);
  if(n==0){if(served_directory)break;throw std::runtime_error("directory connection ended early");}
  if(n<0)throw std::runtime_error("directory recv failed");
  for(const auto& f:parser.feed(std::span<const unsigned char>(b).first(static_cast<std::size_t>(n)))){
   if(f.id==11){
    if(authed||f.body.size()!=32u)throw std::runtime_error("invalid directory preface");
    authed=true;send_all(socket,w::key_reply(key));
   }else if(f.id==9){
    if(!authed||!f.body.empty())throw std::runtime_error("invalid directory script request");
    send_all(socket,w::encrypted_response(10,script,key));
   }else if(f.id==1){
    if(!authed||!f.body.empty())throw std::runtime_error("invalid directory list request");
    send_all(socket,w::encrypted_response(3,dir,key));
    served_directory=true;
   }else{
    throw std::runtime_error("unsupported directory request");
   }
   ++handled;
  }
  if(served_directory)break;
 }
 parser.finish();
 if(!served_directory)throw std::runtime_error("directory timeout");
}
std::optional<std::size_t> poll_listeners(const std::vector<ChannelListener>& listeners,int ms){
 fd_set f;FD_ZERO(&f);
 for(const auto& ln:listeners)FD_SET(static_cast<SOCKET>(*ln.socket),&f);
 timeval t{ms/1000,(ms%1000)*1000};
 const auto n=select(0,&f,nullptr,nullptr,&t);checked(n);
 if(n==0)return std::nullopt;
 for(std::size_t i=0;i<listeners.size();++i)
  if(FD_ISSET(static_cast<SOCKET>(*listeners[i].socket),&f))return i;
 return std::nullopt;
}
}
int wmain(int argc,wchar_t** argv){
 try{
  if(argc<2)throw std::runtime_error("usage: dfo115_native_service --offline-sandbox | --offline-sandbox-prologue-observe | --offline-sandbox-prologue-replay | --local-loopback <db> <script> <journal> [dir_port] [game_port]");
  const auto mode=std::wstring_view(argv[1]);
  local_loopback_mode=mode==L"--local-loopback";
  replay_mode=mode==L"--offline-sandbox-prologue-replay";
  const bool prologue_observe=replay_mode||mode==L"--offline-sandbox-prologue-observe";
  if(!local_loopback_mode&&!prologue_observe&&mode!=L"--offline-sandbox")throw std::runtime_error("unrecognized native service mode");
  if(!local_loopback_mode&&argc!=2)throw std::runtime_error("sandbox modes take exactly one mode argument");
  if(local_loopback_mode&&(argc<5||argc>7))throw std::runtime_error("usage: dfo115_native_service --local-loopback <db> <script> <journal> [dir_port] [game_port]");
  prologue_mode=prologue_observe;
  std::filesystem::path db,script_path,journal;
  if(local_loopback_mode){
   db=argv[2];script_path=argv[3];journal=argv[4];
   if(argc>=6){const auto p=std::stoul(argv[5]);if(p<1||p>65535)throw std::runtime_error("invalid dir_port");configured_dir_port=static_cast<unsigned short>(p);}
   if(argc>=7){const auto p=std::stoul(argv[6]);if(p<1||p>65535)throw std::runtime_error("invalid game_port");configured_game_port=static_cast<unsigned short>(p);}
   const auto dir=journal.parent_path();if(!dir.empty())std::filesystem::create_directories(dir);
   custom_stop_flag=dir/L"stop-local-native.flag";
   custom_ready_file=dir/L"native-local-ready.json";
   custom_gm_cmd_file=dir/L"gm-live-cmd.json";
   custom_gm_ack_file=dir/L"gm-live-ack.json";
   std::error_code ec;
   if(std::filesystem::exists(custom_stop_flag,ec))std::filesystem::remove(custom_stop_flag,ec);
   if(std::filesystem::exists(custom_gm_cmd_file,ec))std::filesystem::remove(custom_gm_cmd_file,ec);
   if(std::filesystem::exists(custom_gm_ack_file,ec))std::filesystem::remove(custom_gm_ack_file,ec);
  }else{
   offline_guard();
   db=replay_mode?L"C:\\dfo-evidence\\prologue-replay.sqlite":prologue_observe?L"C:\\dfo-evidence\\prologue-lab.sqlite":L"C:\\dfo-evidence\\native-lab.sqlite";
   script_path=L"C:\\dfo-probe\\channel-lab-script.txt";
   journal=replay_mode?L"C:\\dfo-evidence\\prologue-replay-service.jsonl":prologue_observe?L"C:\\dfo-evidence\\prologue-observe-service.jsonl":L"C:\\dfo-evidence\\native-service.jsonl";
  }
  WSADATA ws{};if(WSAStartup(MAKEWORD(2,2),&ws)!=0)throw std::runtime_error("WSAStartup");SetConsoleCtrlHandler(control,TRUE);
  if(!std::filesystem::is_regular_file(db))throw std::runtime_error("existing mode-specific local account DB required");
  dfo::Store store(db);store.enable_native_state();const auto script=read_file(script_path);
  // Frozen independently PVF-checked scenario; not a generic world/quest engine.
  dfo115::native_session::Scenario scenario{38,0,561,234,{{10,196,2670,142},{1362,332,89,33},{2265,133,109,80},{1418,163,210,80},{2193,149,210,80},{571,172,210,80},{2573,191,109,80}}};scenario.validate();
  scenario.observe_slayer_prologue=prologue_observe;
  scenario.replay_saved_slayer=replay_mode;
  if(local_loopback_mode){
   scenario.skill_tree_enabled=true;
   scenario.full_systems_enabled=true;
   auto catalog=std::make_shared<dfo115::native_dungeon::Catalog>();
   auto dgn_path=db.parent_path()/L"dungeons_115us.tsv";
   if(!std::filesystem::is_regular_file(dgn_path))dgn_path=std::filesystem::path(L"runtime/native/dungeons_115us.tsv");
   if(catalog->load_from_file(dgn_path)){
    scenario.dungeon_catalog=catalog;
    std::cout<<"[NATIVE] {\"event\":\"dungeon_catalog_loaded\",\"dungeons\":"<<catalog->dungeon_count()<<",\"maps\":"<<catalog->map_count()<<"}"<<std::endl;
   }else{
    catalog->add_builtin_7115_fallback();
    scenario.dungeon_catalog=catalog;
    std::cout<<"[NATIVE] {\"event\":\"dungeon_catalog_fallback\",\"dungeons\":"<<catalog->dungeon_count()<<"}"<<std::endl;
   }
   auto qcatalog=std::make_shared<dfo115::native_quest::Catalog>();
   auto qst_path=db.parent_path()/L"quests_115us.tsv";
   if(!std::filesystem::is_regular_file(qst_path))qst_path=std::filesystem::path(L"runtime/native/quests_115us.tsv");
   if(qcatalog->load_from_file(qst_path)){
    scenario.quest_catalog=qcatalog;
    std::cout<<"[NATIVE] {\"event\":\"quest_catalog_loaded\",\"quests\":"<<qcatalog->size()<<"}"<<std::endl;
   }else{
    std::cout<<"[NATIVE] {\"event\":\"quest_catalog_missing\"}"<<std::endl;
   }
   auto icatalog=std::make_shared<dfo115::native_item::Catalog>();
   auto item_path=db.parent_path()/L"items_115us.tsv";
   if(!std::filesystem::is_regular_file(item_path))item_path=std::filesystem::path(L"runtime/native/items_115us.tsv");
   if(icatalog->load_from_file(item_path)){
    scenario.item_catalog=icatalog;
    std::cout<<"[NATIVE] {\"event\":\"item_catalog_loaded\",\"items\":"<<icatalog->size()<<"}"<<std::endl;
   }else{
    std::cout<<"[NATIVE] {\"event\":\"item_catalog_missing\"}"<<std::endl;
   }
   auto scatalog=std::make_shared<dfo115::native_shop::Catalog>();
   auto resolve_native=[&](const wchar_t* name){
    auto p=db.parent_path()/name;
    if(!std::filesystem::is_regular_file(p))p=std::filesystem::path(L"runtime/native")/name;
    return p;
   };
   const bool cash_ok=scatalog->load_cashshop(resolve_native(L"cashshop_115us.tsv"));
   const bool npc_ok=scatalog->load_npcshops(resolve_native(L"npcshops_115us.tsv"));
   const bool bst_ok=scatalog->load_boosters(resolve_native(L"boosters_115us.tsv"));
   const bool ctr_ok=scatalog->load_contracts(resolve_native(L"contracts_115us.tsv"));
   if(cash_ok||npc_ok||bst_ok||ctr_ok){
    scenario.shop_catalog=scatalog;
    std::cout<<"[NATIVE] {\"event\":\"shop_catalog_loaded\",\"cash\":"<<scatalog->cash_count()<<",\"npc\":"<<scatalog->npc_count()<<",\"boosters\":"<<scatalog->booster_count()<<",\"contracts\":"<<scatalog->contract_count()<<"}"<<std::endl;
   }else{
    std::cout<<"[NATIVE] {\"event\":\"shop_catalog_missing\"}"<<std::endl;
   }
   auto acatalog=std::make_shared<dfo115::native_adventure::Catalog>();
   const bool adv_lv=acatalog->load_levels(resolve_native(L"adventure_levels_115us.tsv"));
   const bool adv_sh=acatalog->load_shop(resolve_native(L"adventure_shop_115us.tsv"));
   const bool adv_ac=acatalog->load_achievements(resolve_native(L"adventure_achievements_115us.tsv"));
   const bool adv_rp=acatalog->load_reputations(resolve_native(L"adventure_reputations_115us.tsv"));
   scenario.adventure_catalog=acatalog;
   std::cout<<"[NATIVE] {\"event\":\"adventure_catalog_loaded\",\"levels\":"<<acatalog->level_count()<<",\"shop\":"<<acatalog->shop_count()<<",\"achievements\":"<<acatalog->achievement_count()<<",\"reputations\":"<<acatalog->reputation_count()<<",\"from_tsv\":"<<((adv_lv||adv_sh||adv_ac||adv_rp)?"true":"false")<<"}"<<std::endl;
  }
  const auto channels=parse_channels(script,game_port());
  const auto dir_bytes=directory(channels);
  const Socket dir(listener(0x7f000001u,directory_port()));
  std::vector<ChannelListener> game_listeners;
  game_listeners.reserve(channels.size());
  for(const auto& ch:channels)
   game_listeners.push_back({ch,std::make_unique<Socket>(listener(0x7f000002u,ch.port))});
  std::ofstream log(journal,std::ios::app);if(!log)throw std::runtime_error("native service journal unavailable");log.exceptions(std::ios::failbit|std::ios::badbit);
  std::atomic_uint session_id=0;std::mutex log_mutex;auto record=[&](std::string_view body){const std::scoped_lock lock(log_mutex);if(body.empty()||body.front()!='{')throw std::runtime_error("invalid journal object");log<<"{\"service_pid\":"<<GetCurrentProcessId()<<",\"session\":"<<session_id.load()<<",\"utc_ms\":"<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()<<","<<body.substr(1)<<std::endl;if(local_loopback_mode){std::cout<<"[NATIVE] "<<body<<std::endl;}};
  record("{\"event\":\"resident_ready\",\"directory_port\":"+std::to_string(directory_port())+",\"game_port\":"+std::to_string(game_port())+",\"channel_count\":"+std::to_string(channels.size())+",\"guest_only\":"+(local_loopback_mode?"false":"true")+",\"client_process_control\":false}");
  if(replay_mode)record(R"({"event":"prologue_saved_role_replay","expected_role":"LabSlayer9","copy_only":true})");
  else if(prologue_observe)record(R"({"event":"prologue_observation_mode","fixture_db":true,"native_dungeon_admission":false})");
  ready(true);
  // Directory refresh remains available while the one game actor is online.
  // Bounded ten-second exchanges; the worker never touches the account store.
  std::jthread directory_worker([&](std::stop_token token){
   try{while(!token.stop_requested()&&!stop()){
    try{if(!readable(dir))continue;const Socket s(accept_local(dir));channel(s,script,dir_bytes);record(R"({"event":"directory_completed"})");}
    catch(const std::exception&){record(R"({"event":"directory_failed_closed"})");}
   }}catch(...){stopped=true;}
  });
  while(!stop()){
   try{
    poll_local_gm_sync(nullptr,record);
    const auto ready_idx=poll_listeners(game_listeners,local_loopback_mode?50:100);
    if(!ready_idx)continue;
    const auto& chosen=game_listeners[*ready_idx];
    const Socket socket(accept_local(*chosen.socket));++session_id;auto seed=dfo115::game_preface::new_seed();
    auto session_scenario=scenario;
    session_scenario.channel_id=chosen.info.id;
    session_scenario.channel_name=chosen.info.name;
    record("{\"event\":\"channel_session_accepted\",\"channel_id\":"+std::to_string(chosen.info.id)+",\"channel_port\":"+std::to_string(chosen.info.port)+"}");
    dfo115::native_session::NativeSession session(store,seed,[&](auto data){send_all(socket,data);},record,session_scenario);SecureZeroMemory(seed.data(),seed.size());session.start();
    dfo115::game_request::Parser parser(65536,65536);const auto auth_deadline=Clock::now()+15s;auto last=Clock::now();
    ReplayRoomCheck room_check(session_id.load());
    while(!stop()&&!session.closed()){
     if(local_loopback_mode)poll_local_gm_sync(&session,record);
     if(replay_mode)room_check.poll(session);
     if((!session.authenticated()&&Clock::now()>auth_deadline)||Clock::now()-last>10min){record(R"({"event":"connection_timeout"})");break;}
     if(!prologue_observe&&session.entry_sent()&&!session.entry_complete_sent()&&consume_entry_control(session_id.load(),*session.selected_role()))session.complete_entry();
     if(poll_listeners(game_listeners,0)){record(R"({"event":"session_preempted_by_reconnect"})");break;}
     if(!readable(socket,local_loopback_mode?50:200))continue;
     std::array<unsigned char,4096> b{};const auto n=recv(socket,reinterpret_cast<char*>(b.data()),static_cast<int>(b.size()),0);if(n<=0){parser.finish();break;}last=Clock::now();
     for(const auto& frame:parser.feed(std::span<const unsigned char>(b).first(static_cast<std::size_t>(n)))){
      if(!session.receive(frame))break;
      // Original115 NOTI124 clears OptionManager+0x36 save suppression.
      // Send only after this session's validated/committed entry batch. The
      // reusable NativeSession keeps completion explicit for offline A/B tests.
      if(session.entry_sent()&&!session.entry_complete_sent())session.complete_entry();
     }
    }
    if(replay_mode)record("{\"event\":\"replay_session_end\",\"phase\":\""+std::string(session.replay_phase())+"\"}");
    session.close();record(R"({"event":"session_closed","service_remains_running":true})");
   }catch(const std::exception&){record(R"({"event":"connection_failed_closed","service_remains_running":true})");}
  }
  directory_worker.request_stop();directory_worker.join();
  record(R"({"event":"resident_stopped","graceful":true})");
  ready(false);
  return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
