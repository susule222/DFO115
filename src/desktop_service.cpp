// Desktop QA only. No guest watcher or access to client internals.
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
constexpr unsigned short directory_port(){return 31165;}
constexpr unsigned short game_port(){return 31166;}
BOOL WINAPI control(DWORD type){if(type==CTRL_C_EVENT||type==CTRL_BREAK_EVENT||type==CTRL_CLOSE_EVENT){stopped=true;return TRUE;}return FALSE;}
struct Socket {SOCKET value;explicit Socket(SOCKET s):value(s){if(s==INVALID_SOCKET)throw std::runtime_error("socket failed");}~Socket(){closesocket(value);}Socket(const Socket&)=delete;operator SOCKET()const{return value;}};
void checked(int rc){if(rc==SOCKET_ERROR)throw std::runtime_error("socket operation failed: "+std::to_string(WSAGetLastError()));}
bool readable(SOCKET s,int ms=200){fd_set f;FD_ZERO(&f);FD_SET(s,&f);timeval t{ms/1000,(ms%1000)*1000};auto n=select(0,&f,nullptr,nullptr,&t);checked(n);return n!=0;}
void send_all(SOCKET s,std::span<const unsigned char> b){while(!b.empty()){auto n=send(s,reinterpret_cast<const char*>(b.data()),static_cast<int>(b.size()),0);if(n<=0)throw std::runtime_error("native send failed");b=b.subspan(static_cast<std::size_t>(n));}}
SOCKET listener(unsigned ip,unsigned short port){
 SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s==INVALID_SOCKET)throw std::runtime_error("listen socket");
 try{BOOL yes=TRUE;checked(setsockopt(s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&yes),sizeof(yes)));sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(ip);a.sin_port=htons(port);checked(bind(s,reinterpret_cast<const sockaddr*>(&a),sizeof(a)));checked(listen(s,4));return s;}catch(...){closesocket(s);throw;}
}
SOCKET accept_local(SOCKET listener){sockaddr_in peer{};int size=sizeof(peer);Socket s(accept(listener,reinterpret_cast<sockaddr*>(&peer),&size));if((ntohl(peer.sin_addr.s_addr)&0xff000000u)!=0x7f000000u)throw std::runtime_error("nonloopback peer");DWORD ms=3000;checked(setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&ms),sizeof(ms)));auto out=s.value;s.value=INVALID_SOCKET;return out;}
bool stop(){return stopped||std::filesystem::exists(L"desktop-stop.flag");}
void ready(bool running){
 const std::filesystem::path dest=L"ready.json";
 auto temp=dest;temp+=L".tmp";
 {std::ofstream f(temp);f.exceptions(std::ios::failbit|std::ios::badbit);f<<"{\"pid\":"<<GetCurrentProcessId()<<",\"running\":"<<(running?"true":"false")<<",\"directory_port\":"<<directory_port()<<",\"game_port\":"<<game_port()<<'}';f.close();}
 if(!MoveFileExW(temp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("ready receipt replace failed");
}
Bytes read_file(const wchar_t* path){std::ifstream f(path,std::ios::binary|std::ios::ate);if(!f||f.tellg()<=0||f.tellg()>65536)throw std::runtime_error("bounded fixture missing");Bytes b(static_cast<std::size_t>(f.tellg()));f.seekg(0);if(!f.read(reinterpret_cast<char*>(b.data()),static_cast<std::streamsize>(b.size())))throw std::runtime_error("fixture read failed");return b;}
struct ChannelInfo { unsigned id; std::string name; unsigned short port; };
struct ChannelListener { ChannelInfo info; std::unique_ptr<Socket> socket; };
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
    out.push_back({id,std::move(name),static_cast<unsigned short>(base_port+out.size())});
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
  if(argc!=2||std::wstring_view(argv[1])!=L"--local-r57")throw std::runtime_error("expected --local-r57");
  namespace fs=std::filesystem;
  const fs::path expected=LR"(D:\DNF project\service\115US服务端\build\R57\run)";
  if(fs::current_path()!=expected || fs::canonical(expected)!=expected || stop())
      throw std::runtime_error("wrong working directory or stopped");
  for(const auto& item:fs::directory_iterator(expected)){
      const auto attr=GetFileAttributesW(item.path().c_str());
      if(attr==INVALID_FILE_ATTRIBUTES||(attr&FILE_ATTRIBUTE_REPARSE_POINT)||!item.is_regular_file()||fs::hard_link_count(item.path())!=1)
          throw std::runtime_error("unexpected file or link in test run");
  }
  WSADATA ws{};if(WSAStartup(MAKEWORD(2,2),&ws)!=0)throw std::runtime_error("WSAStartup");SetConsoleCtrlHandler(control,TRUE);
  const auto db=expected/L"desktop.sqlite";
  if(!std::filesystem::is_regular_file(db))throw std::runtime_error("existing mode-specific local account DB required");
  dfo::Store store(db);store.enable_native_state();const auto script=read_file(L"channel-lab-script.txt");
  // Frozen independently PVF-checked scenario; not a generic world/quest engine.
  dfo115::native_session::Scenario scenario{38,0,561,234,{{10,196,2670,142},{1362,332,89,33},{2265,133,109,80},{1418,163,210,80},{2193,149,210,80},{571,172,210,80},{2573,191,109,80}}};scenario.validate();
  scenario.observe_slayer_prologue=true;
  scenario.replay_saved_slayer=true;
  scenario.r41_clock=[](){return std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::system_clock::now().time_since_epoch()).count();};
  const auto channels=parse_channels(script,game_port());
  const auto dir_bytes=directory(channels);
  const Socket dir(listener(0x7f000001u,directory_port()));
  std::vector<ChannelListener> game_listeners;
  game_listeners.reserve(channels.size());
  for(const auto& ch:channels)
   game_listeners.push_back({ch,std::make_unique<Socket>(listener(0x7f000002u,ch.port))});
  const auto journal=expected/L"desktop.jsonl";
  std::ofstream log(journal,std::ios::app);if(!log)throw std::runtime_error("native service journal unavailable");log.exceptions(std::ios::failbit|std::ios::badbit);
  std::atomic_uint session_id=0;std::mutex log_mutex;auto record=[&](std::string_view body){const std::scoped_lock lock(log_mutex);if(body.empty()||body.front()!='{')throw std::runtime_error("invalid journal object");log<<"{\"service_pid\":"<<GetCurrentProcessId()<<",\"session\":"<<session_id.load()<<",\"steady_ms\":"<<std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count()<<",\"utc_ms\":"<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()<<","<<body.substr(1)<<std::endl;};
  record("{\"event\":\"resident_ready\",\"directory_port\":"+std::to_string(directory_port())+",\"game_port\":"+std::to_string(game_port())+",\"channel_count\":"+std::to_string(channels.size())+R"(,"desktop_loopback":true,"client_process_control":false})");
  record(R"({"event":"prologue_saved_role_replay","expected_role":"LabSlayer9","copy_only":true})");
  // Keep the native growth record intact. It describes base stats, not
  // the post-modifier, in-dungeon rate for the isolated Lv.2 fixture.
  const auto stats=dfo115::native_baseline::slayer_unadvanced_stats(2);
  const auto mp=stats.regeneration[1];
  if(mp!=525||stats.regeneration[0]!=0)throw std::runtime_error("unexpected replay profile");
  scenario.replay_rates=dfo::ReplayRates{0,dfo115::room_events::coated_lv2_mp_per_min,0};
  scenario.battle_tick_log=true;
  scenario.sync_replay=true;
  scenario.map_health=true;scenario.fresh_actors=true;
  scenario.skill_tree_enabled=true;
  scenario.validate();
  record(R"({"event":"r55_sync","final_clock":true,"level_one_door":true,"growth_entry":true,"actor_start":true,"poll_budget":true,"recovery_deadlines":true,"town_reentry":true,"room_end_hp":true,"paired_result_reader":true,"hp_rate":0,"mp_tenths_per_min":420,"rate_source":"profile_details_and_tick","timing_observed":false,"cast_cost_source":"lv2_control","per_hit_from_client":false,"raw_logging":false})");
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
    const auto ready_idx=poll_listeners(game_listeners,100);
    if(!ready_idx)continue;
    const auto& chosen=game_listeners[*ready_idx];
    const Socket socket(accept_local(*chosen.socket));++session_id;auto seed=dfo115::game_preface::new_seed();
    auto session_scenario=scenario;
    session_scenario.channel_id=chosen.info.id;
    session_scenario.channel_name=chosen.info.name;
    record("{\"event\":\"channel_session_accepted\",\"channel_id\":"+std::to_string(chosen.info.id)+",\"channel_port\":"+std::to_string(chosen.info.port)+"}");
    dfo115::native_session::NativeSession session(store,seed,[&](auto data){send_all(socket,data);},record,session_scenario);SecureZeroMemory(seed.data(),seed.size());session.start();
    dfo115::game_request::Parser parser(65536,65536);const auto auth_deadline=Clock::now()+15s;auto last=Clock::now();
    std::optional<Clock::time_point> confirmed;
    while(!stop()&&!session.closed()){
     session.settle_due();
     // The delay alone must never enter a room. Require both committed
     // tutorial messages, then revalidate the same role and DB revision.
     if(const auto pending=session.desktop_room_ready()){
      if(!confirmed){confirmed=Clock::now();record(R"({"event":"desktop_intro_received"})");}
      if(Clock::now()-*confirmed>=1000ms){
       if(pending->role!=1||!session.release_checked_replay_room(pending->role,pending->revision))
        throw std::runtime_error("desktop role/revision changed");
       confirmed.reset();
      }
     }else confirmed.reset();
     if((!session.authenticated()&&Clock::now()>auth_deadline)||Clock::now()-last>10min){record(R"({"event":"connection_timeout"})");break;}
     if(poll_listeners(game_listeners,0)){record(R"({"event":"session_preempted_by_reconnect"})");break;}
     if(!readable(socket,session.idle_budget_ms()))continue;
     std::array<unsigned char,4096> b{};const auto n=recv(socket,reinterpret_cast<char*>(b.data()),static_cast<int>(b.size()),0);if(n<=0){parser.finish();break;}last=Clock::now();
     for(const auto& frame:parser.feed(std::span<const unsigned char>(b).first(static_cast<std::size_t>(n)))){
      if(!session.receive(frame))break;
      // Original115 NOTI124 clears OptionManager+0x36 save suppression.
      // Send only after this session's validated/committed entry batch. The
      // reusable NativeSession keeps completion explicit for offline A/B tests.
      if(session.entry_sent()&&!session.entry_complete_sent())session.complete_entry();
     }
    }
    record("{\"event\":\"replay_session_end\",\"phase\":\""+std::string(session.replay_phase())+"\"}");
    session.close();record(R"({"event":"session_closed","service_remains_running":true})");
   }catch(const std::exception&){record(R"({"event":"connection_failed_closed","service_remains_running":true})");}
  }
  directory_worker.request_stop();directory_worker.join();
  record(R"({"event":"resident_stopped","graceful":true})");
  ready(false);
  return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
