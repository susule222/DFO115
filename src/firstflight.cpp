#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "native_launch_schema.hpp"
#include "channel_wire.hpp"
#include "guest_snapshot.hpp"
#include "guest_marker.hpp"
#include "game_preface.hpp"
#include "game_request.hpp"
#include "native_login_wire.hpp"
#include "native_auth.hpp"
#include "native_roster.hpp"
#include "native_character_layout.hpp"
#include "native_entry_layout.hpp"
#include "native_town_layout.hpp"
#include "store.hpp"

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
bool native_login_probe=false;
unsigned native_auth_case=0; // 0 schema only, 1 correct, 2 wrong password, 3 unknown user.
bool native_entry_probe=false;
bool native_resident_client=false;
bool prologue_resident_client=false;

class Socket {
    SOCKET s_;
public:
    explicit Socket(SOCKET s):s_(s) {}
    ~Socket(){if(s_!=INVALID_SOCKET)closesocket(s_);}
    Socket(const Socket&)=delete;
    Socket& operator=(const Socket&)=delete;
    operator SOCKET() const {return s_;}
};
class Network {
public:
    Network(){WSADATA w{}; if(WSAStartup(MAKEWORD(2,2),&w)!=0)throw std::runtime_error("WSAStartup");}
    ~Network(){WSACleanup();}
};
class Handle {
    HANDLE h_;
public:
    explicit Handle(HANDLE h):h_(h) {}
    ~Handle(){if(h_ && h_!=INVALID_HANDLE_VALUE)CloseHandle(h_);}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    operator HANDLE() const {return h_;}
};
void ws(int rc,const char* error){
    if(rc==SOCKET_ERROR)throw std::runtime_error(std::string(error)+": "+std::to_string(WSAGetLastError()));
}
bool wait_readable(SOCKET s,int ms){
    fd_set r;
    FD_ZERO(&r);
    FD_SET(s,&r);
    timeval t{ms/1000,(ms%1000)*1000};
    const auto rdy=select(0,&r,nullptr,nullptr,&t);
    ws(rdy,"select");
    return rdy>0;
}
std::string quote(std::string_view s){
    const std::string_view hex="0123456789abcdef";
    std::string o="\"";
    for(unsigned char c:s){
        if(c<32){o+="\\u00";o+=hex[c>>4];o+=hex[c&15];}
        else {if(c=='"'||c=='\\')o+='\\';o+=static_cast<char>(c);}
    }
    return o+'"';
}
std::string utf8(std::wstring_view text){
    if(text.empty())return {};
    const auto length=static_cast<int>(text.size());
    const auto n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),length,nullptr,0,nullptr,nullptr);
    if(n<=0)return {};
    std::string out(static_cast<std::size_t>(n),'\0');
    if(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),length,out.data(),n,nullptr,nullptr)!=n)return {};
    return out;
}
std::string sha(const unsigned char* b,int n){
    BCRYPT_ALG_HANDLE alg{};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)throw std::runtime_error("hash provider");
    std::array<unsigned char,32> digest{};
    const auto status=BCryptHash(alg,nullptr,0,const_cast<PUCHAR>(b),static_cast<ULONG>(n),
                                digest.data(),static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(alg,0);
    if(status<0)throw std::runtime_error("hash");
    const std::string_view hex="0123456789abcdef";
    std::string s;
    for(auto v:digest){s+=hex[v>>4];s+=hex[v&15];}
    return s;
}
DWORD tcp_owner(const sockaddr_in& peer,unsigned listen_port,DWORD listener_address){
    ULONG n=0;
    if(GetExtendedTcpTable(nullptr,&n,FALSE,AF_INET,TCP_TABLE_OWNER_PID_ALL,0)!=ERROR_INSUFFICIENT_BUFFER)
        return 0;
    std::vector<unsigned char> memory(n);
    if(GetExtendedTcpTable(memory.data(),&n,FALSE,AF_INET,TCP_TABLE_OWNER_PID_ALL,0)!=NO_ERROR)return 0;
    const auto* table=reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(memory.data());
    for(DWORD i=0;i<table->dwNumEntries;++i){
        const auto& r=table->table[i];
        if(r.dwLocalAddr==peer.sin_addr.s_addr && r.dwLocalPort==peer.sin_port &&
           r.dwRemoteAddr==listener_address && r.dwRemotePort==htons(static_cast<u_short>(listen_port)))
            return r.dwOwningPid;
    }
    return 0;
}
std::string hex_bytes(const unsigned char* b,int n){
    constexpr std::string_view hex="0123456789abcdef";
    std::string result;
    for(int i=0;i<n;++i){result+=hex[b[i]>>4];result+=hex[b[i]&15];}
    return result;
}
std::string json_array(const std::vector<std::string>& v){
    bool first=true;
    std::string r="[";
    for(const auto& s:v){if(!first)r+=',';first=false;r+=quote(s);}
    return r+"]";
}
int bounded_wint(std::wstring_view s,int min,int max){
    unsigned value=0;
    if(s.empty()||s.size()>5)throw std::runtime_error("bad timing/port");
    for(wchar_t c:s){
        if(c<L'0'||c>L'9')throw std::runtime_error("bad timing/port");
        value=value*10+static_cast<unsigned>(c-L'0');
    }
    if(value<static_cast<unsigned>(min)||value>static_cast<unsigned>(max))throw std::runtime_error("bad timing/port");
    return static_cast<int>(value);
}
class Observer {
    Socket listener_{socket(AF_INET,SOCK_STREAM,IPPROTO_TCP)};
    unsigned port_=0;
    DWORD address_=htonl(INADDR_LOOPBACK);
    bool alternate_=false;
public:
    explicit Observer(int port,bool alternate=false):address_(htonl(alternate?0x7f000002u:INADDR_LOOPBACK)),alternate_(alternate){
        if(listener_==INVALID_SOCKET)throw std::runtime_error("socket");
        BOOL on=TRUE;
        ws(setsockopt(listener_,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&on),sizeof(on)),"exclusive");
        sockaddr_in addr{};
        addr.sin_family=AF_INET;
        addr.sin_addr.s_addr=address_;
        addr.sin_port=htons(static_cast<u_short>(port));
        ws(bind(listener_,reinterpret_cast<const sockaddr*>(&addr),sizeof(addr)),"bind 127.0.0.1");
        ws(listen(listener_,1),"listen");
        int len=sizeof(addr);
        ws(getsockname(listener_,reinterpret_cast<sockaddr*>(&addr),&len),"socket name");
        port_=ntohs(addr.sin_port);
    }
    unsigned port() const {return port_;}
    std::string_view address_text() const {return alternate_?"127.0.0.2":"127.0.0.1";}
    bool ready(int ms) const {return wait_readable(listener_,ms);}
    std::string native_login_exchange(DWORD expected_pid) const {
        sockaddr_in peer{};int len=sizeof(peer);
        const Socket client(accept(listener_,reinterpret_cast<sockaddr*>(&peer),&len));
        if(client==INVALID_SOCKET || (peer.sin_addr.s_addr!=htonl(INADDR_LOOPBACK)&&peer.sin_addr.s_addr!=address_))
            throw std::runtime_error("invalid native login peer");
        const auto owner=tcp_owner(peer,port_,address_);
        if(!expected_pid || owner!=expected_pid)throw std::runtime_error("native login PID mismatch");
        const DWORD timeout=3000;
        ws(setsockopt(client,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout)),"login timeout");
        std::ofstream journal(L"C:\\dfo-evidence\\native-login.jsonl",std::ios::app);
        const auto session_started=Clock::now();
        auto log=[&](std::string_view item){journal<<"{\"pid\":"<<expected_pid
            <<",\"utc_ms\":"<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()
            <<",\"session_ms\":"<<std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-session_started).count()<<","<<item<<"}"<<std::endl;};
        auto send_all=[&](const auto& bytes){
            std::size_t offset=0;
            while(offset<bytes.size()){
                const auto n=send(client,reinterpret_cast<const char*>(bytes.data()+offset),static_cast<int>(bytes.size()-offset),0);
                if(n<=0)throw std::runtime_error("native response send failed");
                offset+=static_cast<std::size_t>(n);
            }
        };
        const auto seed=dfo115::game_preface::new_seed();
        send_all(dfo115::game_preface::build_banner(seed,"Local115 Lab",1,1));
        log(R"("event":"banner_sent","peer_owner_verified":true,"account_authenticated":false)");
        dfo115::game_request::Parser parser(65536,256);
        dfo115::native_login::Authentication authentication;
        std::unique_ptr<dfo::Store> accounts;
        if(native_auth_case){
            accounts=std::make_unique<dfo::Store>(L"C:\\dfo-evidence\\native-lab.sqlite");
            try{accounts->register_account("LAB115_ACCOUNT","Lab115-Only-Test-9");}catch(const dfo::Conflict&){}
            if(native_entry_probe)accounts->enable_native_state();
        }
        std::optional<std::int64_t> selected_role;
        std::optional<dfo::NativePosition> position;
        bool entry_complete_sent=false;
        unsigned stage=0;
        std::uint16_t next_sequence=0;
        const auto until=Clock::now()+600s;
        while(Clock::now()<until && (stage<2 || authentication.account())){
            if(std::filesystem::exists(L"C:\\dfo-evidence\\finish-preview.flag")){log(R"("event":"scoped_finish_requested")");break;}
            if(selected_role && !entry_complete_sent && std::filesystem::exists(L"C:\\dfo-evidence\\send-entry-complete.flag")){
                const std::array<unsigned char,4> zero{};
                send_all(dfo115::native_login::response(seed,124,zero,0));entry_complete_sent=true;
                log(R"("event":"entry_complete124_candidate_sent","ab_control":"explicit_flag","visual_acceptance":false)");
            }
            if(!wait_readable(client,200))continue;
            std::array<unsigned char,4096> buf{};
            const auto n=recv(client,reinterpret_cast<char*>(buf.data()),static_cast<int>(buf.size()),0);
            if(n<=0){parser.finish();break;}
            for(const auto& frame:parser.feed(std::span<const unsigned char>(buf.data(),static_cast<std::size_t>(n)))){
                if(frame.sequence!=next_sequence++)throw std::runtime_error("native sequence replay or gap");
                log(R"("event":"client_frame","id":)"+std::to_string(frame.id)+R"(,"sequence":)"+std::to_string(frame.sequence)+R"(,"bytes":)"+std::to_string(frame.raw.size()));
                if(stage>=2){
                    (void)authentication.verified_account();
                    if(!accounts)throw std::runtime_error("native account store missing");
                    if(frame.id==2 || frame.id==8 || frame.id==848 || frame.id==684 || frame.id==5 || frame.id==4 || frame.id==143 || frame.id==35 || frame.id==623){
                        const auto payload=dfo115::native_login::request(seed,frame);
                        log(R"("event":"post_login_verified","id":)"+std::to_string(frame.id)+R"(,"plain_hex":)"+quote(hex_bytes(payload.data(),static_cast<int>(payload.size()))));
                        if(frame.id==143 && selected_role){
                            const auto guide=dfo115::native_town::decode_tutorial_change(payload);
                            accounts->save_tutorial(*authentication.account(),*selected_role,guide.index,guide.completed);
                            send_all(dfo115::native_login::response(seed,143,dfo115::native_town::tutorial_saved_ack()));
                            log(R"("event":"tutorial_committed_and_acked","index":)"+std::to_string(guide.index)+R"(,"completed":)"+(guide.completed?"true":"false"));
                        }else if(frame.id==35 && selected_role && position){
                            const auto move=dfo115::native_town::decode_move(payload);
                            // Deliberately restrict this experiment to the verified town38/area0
                            // PVF virtual movable rectangles; this is not speed/collision authority.
                            constexpr int rects[][4]={{10,196,2670,142},{1362,332,89,33},{2265,133,109,80},{1418,163,210,80},{2193,149,210,80},{571,172,210,80},{2573,191,109,80}};
                            bool allowed=false;
                            for(const auto& r:rects)if(move.x>=r[0]&&move.y>=r[1]&&move.x<=r[0]+r[2]&&move.y<=r[1]+r[3])allowed=true;
                            if(position->town!=38||position->area!=0||!allowed){log(R"("event":"movement_rejected_map_bounds")");continue;}
                            position=accounts->save_native_position(*authentication.account(),*selected_role,position->town,position->area,move.x,move.y);
                            log(R"("event":"movement_committed","character_id":)"+std::to_string(*selected_role)+R"(,"x":)"+std::to_string(move.x)+R"(,"y":)"+std::to_string(move.y)+R"(,"motion":)"+std::to_string(move.motion)+R"(,"speed":)"+std::to_string(move.speed)+R"(,"revision":)"+std::to_string(position->revision)+R"(,"ack_sent":false)");
                        }else if(frame.id==623){
                            log(R"("event":"motion623_decode_only","business_response_sent":false)");
                        }else if(frame.id==8 && dfo115::native_login::requests_roster(payload)){
                            std::vector<dfo115::native_character::Row> rows;
                            for(const auto& role:accounts->roles(*authentication.account()))rows.push_back({static_cast<std::uint16_t>(rows.size()),role.name});
                            send_all(dfo115::native_login::response(seed,2,dfo115::native_character::roster(rows),0));
                            log(R"("event":"roster_sent","account_id":)"+std::to_string(*authentication.account())+R"(,"role_count":)"+std::to_string(rows.size()));
                            Sleep(500);
                            dfo115::guest_snapshot::capture(expected_pid,L"C:\\dfo-evidence\\native-auth-live.png");
                        }else if(frame.id==848){
                            dfo115::native_login::Bytes ack(24,0);ack[0]=1;
                            send_all(dfo115::native_login::response(seed,848,ack));
                        }else if(frame.id==684){
                            const auto name=dfo115::native_character::name_request(payload);
                            if(accounts->role_name_exists(name))throw std::runtime_error("character name occupied; refusal schema unverified");
                            const std::array<unsigned char,1> ack{1};
                            send_all(dfo115::native_login::response(seed,684,ack));
                            log(R"("event":"character_name_available","name":)"+quote(name));
                        }else if(frame.id==4){
                            if(payload.size()!=16 || !std::all_of(payload.begin()+4,payload.end(),[](auto b){return b==0;}))throw std::runtime_error("unverified select character schema");
                            const auto slot=dfo115::game_request::detail::u32le(payload);
                            const auto roles=accounts->roles(*authentication.account());
                            if(slot>=roles.size() || !accounts->role(*authentication.account(),roles[slot].id))throw std::runtime_error("character ownership or slot invalid");
                            log(R"("event":"owned_character_select_received","character_id":)"+std::to_string(roles[slot].id)+R"(,"slot":)"+std::to_string(slot)+R"(,"select_ack_sent":false,"town_entered":false)");
                            if(native_entry_probe){
                                if(roles[slot].id<=0 || roles[slot].id>=65535)throw std::runtime_error("native actor ID outside candidate bounds");
                                std::ifstream scenario(L"C:\\dfo-probe\\entry-lab-scenario.txt");
                                unsigned town=0,area=0,x=0,y=0;std::string extra;
                                if(!(scenario>>town>>area>>x>>y) || (scenario>>extra) || !town || town>65535 || area>65535 || x>4096 || y>4096)
                                    throw std::runtime_error("missing or invalid PVF-checked entry scenario");
                                position=accounts->native_position(*authentication.account(),roles[slot].id);
                                if(position){
                                    if(position->town!=static_cast<int>(town)||position->area!=static_cast<int>(area))throw std::runtime_error("saved map outside isolated scenario");
                                    x=static_cast<unsigned>(position->x);y=static_cast<unsigned>(position->y);
                                    log(R"("event":"persisted_position_loaded","character_id":)"+std::to_string(roles[slot].id)+R"(,"revision":)"+std::to_string(position->revision));
                                }
                                const dfo115::native_entry::State state{roles[slot].name,static_cast<std::uint16_t>(roles[slot].id),0,town,area,static_cast<std::uint16_t>(x),static_cast<std::uint16_t>(y)};
                                // Encode the entire candidate before any SELECT success is written.
                                const std::array<dfo115::native_login::Bytes,3> batch{
                                    dfo115::native_login::response(seed,4,dfo115::native_entry::select_success(state)),
                                    dfo115::native_login::response(seed,2,dfo115::native_entry::actor_basic(state),0),
                                    dfo115::native_login::response(seed,24,dfo115::native_entry::town_entry(state),0)};
                                for(const auto& raw:batch)send_all(raw);
                                selected_role=roles[slot].id;
                                if(!position)position=accounts->save_native_position(*authentication.account(),*selected_role,static_cast<int>(town),static_cast<int>(area),static_cast<int>(x),static_cast<int>(y));
                                log(R"("event":"entry_candidate_sent","actor":)"+std::to_string(state.actor)+R"(,"town":)"+std::to_string(town)+R"(,"area":)"+std::to_string(area)+R"(,"x":)"+std::to_string(x)+R"(,"y":)"+std::to_string(y)+R"(,"packet_ids":[4,2,24],"visual_acceptance":false)");
                                Sleep(2000);dfo115::guest_snapshot::capture(expected_pid,L"C:\\dfo-evidence\\native-entry-live.png");
                            }
                        }else if(frame.id==5){
                            const auto create=dfo115::native_character::create_request(payload);
                            if(!dfo115::native_character::observed_basic_options(create))throw std::runtime_error("nonbaseline creation options not supported");
                            auto roles=accounts->roles(*authentication.account());
                            auto found=std::find_if(roles.begin(),roles.end(),[&](const auto& role){return role.name==create.name;});
                            if(found==roles.end()){
                                if(roles.size()>=16 || accounts->role_name_exists(create.name))throw std::runtime_error("character capacity or name conflict");
                                const auto id=accounts->create_role(*authentication.account(),create.name);
                                log(R"("event":"character_committed","account_id":)"+std::to_string(*authentication.account())+R"(,"character_id":)"+std::to_string(id)+R"(,"name":)"+quote(create.name)+R"(,"profession":0,"level":1)");
                                roles=accounts->roles(*authentication.account());
                            }
                            std::vector<dfo115::native_character::Row> rows;
                            std::uint16_t slot=0;
                            for(const auto& role:roles){if(role.name==create.name)slot=static_cast<std::uint16_t>(rows.size());rows.push_back({static_cast<std::uint16_t>(rows.size()),role.name});}
                            const auto ack=dfo115::native_login::response(seed,5,dfo115::native_character::create_success(slot,create.name));
                            const auto roster=dfo115::native_login::response(seed,2,dfo115::native_character::roster(rows),0);
                            send_all(ack);send_all(roster);
                            log(R"("event":"create_ack_and_roster_sent","slot":)"+std::to_string(slot));
                            Sleep(1000);dfo115::guest_snapshot::capture(expected_pid,L"C:\\dfo-evidence\\native-character-live.png");
                        }
                    }else log(R"("event":"post_login_unhandled","id":)"+std::to_string(frame.id));
                    continue;
                }
                if((stage==0 && frame.id!=1554)||(stage==1 && frame.id!=1))throw std::runtime_error("unexpected login stage command");
                auto plain=dfo115::native_login::request(seed,frame);
                const dfo115::native_login::WipePlain wipe{plain};
                // Only this synthetic-invalid launch mode records plaintext for schema discovery.
                if(!native_auth_case)log(R"("event":"synthetic_decode","id":)"+std::to_string(frame.id)+R"(,"checksum_matches":true,"plain_hex":)"+quote(hex_bytes(plain.data(),static_cast<int>(plain.size()))));
                else log(R"("event":"verified_decode","id":)"+std::to_string(frame.id)+R"(,"checksum_matches":true,"plain_bytes":)"+std::to_string(plain.size()));
                if(stage==0){
                    authentication.precheck(frame,plain);
                    const std::array<unsigned char,4> pass{1,0,0,0};
                    send_all(dfo115::native_login::response(seed,1554,pass));
                    log(R"("event":"precheck_ack_sent","business_pass":true,"account_authenticated":false)");
                }else{
                    if(!native_auth_case){
                        log(R"("event":"login_schema_captured","account_authenticated":false,"login_ack_sent":false)");
                        return R"("connection":true,"peer_owner_verified":true,"experiment":"native-login-schema","account_authenticated":false,"login_ack_sent":false,"stages_observed":2)";
                    }
                    else{
                        const auto accepted=authentication.login(frame,plain,[&](auto name,auto password){return accounts->authenticate(name,password);});
                        SecureZeroMemory(plain.data(),plain.size());
                        if(!accepted){log(R"("event":"local_auth_rejected","account_authenticated":false,"login_ack_sent":false,"policy":"close_without_success")");return R"("connection":true,"peer_owner_verified":true,"account_authenticated":false,"login_ack_sent":false,"auth_rejected":true)";}
                        send_all(dfo115::native_login::response(seed,1,dfo115::native_login::login_success(static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()))));
                        log(R"("event":"local_auth_accepted","account_authenticated":true,"login_ack_sent":true,"account_id":)"+std::to_string(*authentication.account()));
                    }
                }
                ++stage;
            }
        }
        return R"("connection":true,"peer_owner_verified":true,"experiment":"native-login","account_authenticated":)"+std::string(authentication.account()?"true":"false")+R"(,"login_ack_sent":)"+(authentication.account()?"true":"false")+R"(,"stages_observed":)"+std::to_string(stage);
    }
    std::string game_preface_exchange(DWORD expected_pid) const {
        sockaddr_in peer{}; int len=sizeof(peer);
        const Socket client(accept(listener_,reinterpret_cast<sockaddr*>(&peer),&len));
        if(client==INVALID_SOCKET || (peer.sin_addr.s_addr!=htonl(INADDR_LOOPBACK)&&peer.sin_addr.s_addr!=address_))
            throw std::runtime_error("invalid game loopback peer");
        const auto owner=tcp_owner(peer,port_,address_);
        if(!expected_pid || owner!=expected_pid)throw std::runtime_error("game peer PID not verified");
        const DWORD send_timeout=3000;
        ws(setsockopt(client,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&send_timeout),sizeof(send_timeout)),"game send timeout");
        const auto seed=dfo115::game_preface::new_seed();
        const auto banner=dfo115::game_preface::build_banner(seed,"Local115 Lab",1,1);
        std::size_t sent=0;
        while(sent<banner.size()){
            const auto n=send(client,reinterpret_cast<const char*>(banner.data()+sent),static_cast<int>(banner.size()-sent),0);
            if(n<=0)throw std::runtime_error("candidate game preface send failed");
            sent+=static_cast<std::size_t>(n);
        }
        std::vector<unsigned char> raw;
        std::size_t expected=13;
        bool invalid=false,closed=false;
        const auto until=Clock::now()+8s;
        while(Clock::now()<until && raw.size()<expected){
            if(!wait_readable(client,200))continue;
            std::array<unsigned char,4096> buf{};
            const auto limit=std::min(buf.size(),expected-raw.size());
            const int n=recv(client,reinterpret_cast<char*>(buf.data()),static_cast<int>(limit),0);
            if(n<=0){closed=true;break;}
            raw.insert(raw.end(),buf.begin(),buf.begin()+n);
            if(raw.size()==13 && expected==13){
                expected=dfo115::channel_wire::u32le(std::span<const unsigned char>(raw).subspan(3,4));
                if(expected<13 || expected>65536){invalid=true;break;}
            }
        }
        const bool complete=!invalid && raw.size()>=13 && raw.size()==expected;
        const auto retained=static_cast<int>(std::min<std::size_t>(raw.size(),4096));
        std::string result=R"("connection":true,"peer_owner_verified":true,"expected_peer_pid":)"+std::to_string(expected_pid)+
            R"(,"observed_peer_pid":)"+std::to_string(owner)+R"(,"experiment":"legacy-derived-game-noti1","server_bytes_sent":)"+std::to_string(sent)+
            R"(,"banner_sha256":)"+quote(sha(banner.data(),static_cast<int>(banner.size())))+
            R"(,"first_frame_complete":)"+(complete?"true":"false")+R"(,"legacy_length_rejected":)"+(invalid?"true":"false")+
            R"(,"peer_closed_or_receive_error":)"+(closed?"true":"false")+R"(,"received_bytes":)"+std::to_string(raw.size())+
            R"(,"claimed_total":)"+std::to_string(expected)+R"(,"synthetic_frame_prefix_hex":)"+quote(hex_bytes(raw.data(),retained))+
            R"(,"prefix_truncated":)"+(raw.size()>4096?"true":"false")+R"(,"account_authenticated":false,"ack_sent":false)";
        if(raw.size()>=3)result+=R"(,"candidate_message_id":)"+std::to_string(static_cast<unsigned>(raw[1])|(static_cast<unsigned>(raw[2])<<8));
        if(complete){
            try{
                const auto decoded=dfo115::game_request::decode_precheck(seed,std::span<const unsigned char>(raw));
                result+=R"(,"precheck_decoder_supported":)"+std::string(decoded.supported?"true":"false")+
                    R"(,"precheck_checksum_matches":)"+(decoded.checksum_matches?"true":"false")+
                    R"(,"sequence":)"+std::to_string(decoded.sequence);
                if(decoded.supported){
                    result+=R"(,"header_checksum":)"+std::to_string(decoded.header_checksum)+
                        R"(,"calculated_checksum":)"+std::to_string(decoded.calculated_checksum)+
                        R"(,"synthetic_plain_prefix_hex":)"+quote(hex_bytes(decoded.plain.data(),static_cast<int>(std::min<std::size_t>(decoded.plain.size(),4096))))+
                        R"(,"plain_bytes":)"+std::to_string(decoded.plain.size());
                }
            }catch(const std::exception& error){result+=R"(,"precheck_decode_error":)"+quote(error.what());}
        }
        return result;
    }
    std::string channel_exchange(HANDLE process,DWORD expected_pid,unsigned game_port,std::string_view game_address) const {
        namespace wire=dfo115::channel_wire;
        sockaddr_in peer{};
        int len=sizeof(peer);
        const Socket client(accept(listener_,reinterpret_cast<sockaddr*>(&peer),&len));
        if(client==INVALID_SOCKET || peer.sin_addr.s_addr!=htonl(INADDR_LOOPBACK))
            throw std::runtime_error("invalid channel peer");
        const auto owner=tcp_owner(peer,port_,address_);
        if(!expected_pid || owner!=expected_pid)throw std::runtime_error("channel peer PID not verified");
        const DWORD send_timeout=3000;
        ws(setsockopt(client,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&send_timeout),sizeof(send_timeout)),"channel send timeout");
        std::ifstream input(L"C:\\dfo-probe\\channel-lab-script.txt",std::ios::binary|std::ios::ate);
        if(!input || input.tellg()<=0 || input.tellg()>65536)throw std::runtime_error("missing bounded lab channel script");
        std::vector<std::uint8_t> script(static_cast<std::size_t>(input.tellg()));
        input.seekg(0);
        if(!input.read(reinterpret_cast<char*>(script.data()),static_cast<std::streamsize>(script.size())))
            throw std::runtime_error("cannot read lab script");
        std::vector<std::uint8_t> directory;
        auto u32=[&](std::uint32_t v){for(unsigned i=0;i<4;++i)directory.push_back(static_cast<std::uint8_t>(v>>(i*8)));};
        auto fixed=[&](std::string_view v,std::size_t n){
            if(v.size()>=n)throw std::runtime_error("bad lab fixed field");
            directory.insert(directory.end(),v.begin(),v.end());directory.insert(directory.end(),n-v.size(),0);
        };
        // Legacy enum key, not a display label. US100 server_test.go:46-48.
        // Candidate only until stock 115US UI/second-hop evidence confirms it.
        u32(1);fixed("first",20);u32(1);
        fixed("#1",20);u32(100);u32(1);fixed(game_address,16);u32(game_port);
        wire::Parser parser;
        const auto key=wire::new_key_text();
        const auto marker_before=dfo115::guest_marker::count(process);
        unsigned stage=0,sent=0,received=0;
        std::vector<std::string> requests,replies;
        const auto until=Clock::now()+5s;
        while(stage<3 && Clock::now()<until){
            if(!wait_readable(client,200))continue;
            std::array<std::uint8_t,4096> buf{};
            const int n=recv(client,reinterpret_cast<char*>(buf.data()),static_cast<int>(buf.size()),0);
            if(n<=0)throw std::runtime_error("channel client closed before request sequence");
            received+=static_cast<unsigned>(n);
            for(const auto& f:parser.feed(std::span<const std::uint8_t>(buf.data(),static_cast<std::size_t>(n)))){
                const std::array<std::uint8_t,3> ids{11,9,1};
                if(stage>=3 || f.id!=ids[stage] || f.body.size()!=(stage==0?32u:0u))
                    throw std::runtime_error("unverified channel request sequence");
                requests.push_back(std::to_string(f.id)+":"+std::to_string(f.body.size()+11));
                auto reply=stage==0?wire::key_reply(key):
                    wire::encrypted_response(static_cast<std::uint8_t>(stage==1?10:3),stage==1?script:directory,key);
                replies.push_back(std::to_string(stage==0?12:stage==1?10:3)+":"+std::to_string(reply.size()));
                std::size_t pos=0;
                while(pos<reply.size()){
                    const int wrote=send(client,reinterpret_cast<const char*>(reply.data()+pos),static_cast<int>(reply.size()-pos),0);
                    if(wrote<=0)throw std::runtime_error("channel response send failed");
                    pos+=static_cast<std::size_t>(wrote);
                }
                sent+=static_cast<unsigned>(reply.size());
                ++stage;
            }
        }
        parser.finish();
        return R"("connection":true,"peer_owner_verified":true,"expected_peer_pid":)"+std::to_string(expected_pid)+
            R"(,"observed_peer_pid":)"+std::to_string(owner)+R"(,"request_frames":)"+json_array(requests)+
            R"(,"response_frames":)"+json_array(replies)+R"(,"client_bytes_received":)"+std::to_string(received)+
            R"(,"server_bytes_sent":)"+std::to_string(sent)+R"(,"channel_response_sequence_sent":)"+(stage==3?"true":"false")+
            R"(,"directory_server_key":"first","directory_game_ip":)"+quote(game_address)+
            R"(,"channel_script_sha256":)"+quote(sha(script.data(),static_cast<int>(script.size())))+
            R"(,"response_compatibility":"candidate_until_client_observed","account_authenticated":false,"controlled_marker_before":)"+
            dfo115::guest_marker::json(marker_before);
    }
    std::string read(int ms,DWORD expected_pid=0,bool synthetic_capture=false) const {
        sockaddr_in peer{};
        int len=sizeof(peer);
        const Socket client(accept(listener_,reinterpret_cast<sockaddr*>(&peer),&len));
        if(client==INVALID_SOCKET||(peer.sin_addr.s_addr!=htonl(INADDR_LOOPBACK)&&peer.sin_addr.s_addr!=address_))
            throw std::runtime_error("not an IPv4 loopback peer");
        const auto owner=expected_pid?tcp_owner(peer,port_,address_):0;
        const std::string attribution=expected_pid?
            R"(,"expected_peer_pid":)"+std::to_string(expected_pid)+
            R"(,"observed_peer_pid":)"+std::to_string(owner)+
            R"(,"peer_owner_verified":)"+(expected_pid==owner?"true":"false"):"";
        if(!wait_readable(client,ms))
            return R"("connection":true,"first_read":"idle","server_bytes_sent":0)"+attribution;
        std::array<unsigned char,4096> b{};
        const bool retain=synthetic_capture && expected_pid && expected_pid==owner;
        const int n=recv(client,reinterpret_cast<char*>(b.data()),retain?4096:128,0);
        if(n==0)return R"("connection":true,"first_read":"peer_closed","server_bytes_sent":0)"+attribution;
        if(n<0)return R"("connection":true,"first_read":"receive_error","server_bytes_sent":0)"+attribution;
        const std::string_view view(reinterpret_cast<const char*>(b.data()),static_cast<std::size_t>(n));
        const bool text_hint=view.starts_with("GET ")||view.starts_with("POST ")||view.starts_with("HEAD ");
        return R"("connection":true,"first_read":"bytes","prefix_bytes":)"+std::to_string(n)+
            R"(,"prefix_sha256":)"+quote(sha(b.data(),n))+
            R"(,"prefix_hint":)"+quote(text_hint?"http-like":"unclassified")+R"(,"server_bytes_sent":0)"+attribution+
            (retain?R"(,"capture_scope":"synthetic-guest-only","single_recv_not_message_boundary":true,"prefix_hex":)"+
                quote(hex_bytes(b.data(),n)):"");
    }
};

struct Captions {DWORD pid;std::vector<std::string> seen;};
void add_caption(Captions& c,const wchar_t* buf,std::size_t len){
    if(!len||c.seen.size()>=48)return;
    auto s=utf8(std::wstring_view(buf,len));
    if(!s.empty()&&std::find(c.seen.begin(),c.seen.end(),s)==c.seen.end())c.seen.push_back(std::move(s));
}
BOOL CALLBACK label(HWND hwnd,LPARAM prm){
    auto& c=*reinterpret_cast<Captions*>(prm);
    DWORD pid=0;
    GetWindowThreadProcessId(hwnd,&pid);
    if(c.pid!=pid||c.seen.size()>=48)return TRUE;
    wchar_t kind[48]{}, buf[480]{};
    GetClassNameW(hwnd,kind,static_cast<int>(std::size(kind)));
    if(std::wstring_view(kind)!=L"Static")return TRUE;
    DWORD_PTR n=0;
    if(SendMessageTimeoutW(hwnd,WM_GETTEXT,std::size(buf),reinterpret_cast<LPARAM>(buf),
                          SMTO_ABORTIFHUNG|SMTO_BLOCK,80,&n)&&n<std::size(buf))
        add_caption(c,buf,static_cast<std::size_t>(n));
    return TRUE;
}
BOOL CALLBACK caption(HWND hwnd,LPARAM prm){
    auto& c=*reinterpret_cast<Captions*>(prm);
    DWORD pid=0;
    GetWindowThreadProcessId(hwnd,&pid);
    if(c.pid!=pid||!IsWindowVisible(hwnd)||c.seen.size()>=48)return TRUE;
    wchar_t buf[400]{};
    const auto n=GetWindowTextW(hwnd,buf,static_cast<int>(std::size(buf)));
    if(n>0)add_caption(c,buf,static_cast<std::size_t>(n));
    EnumChildWindows(hwnd,label,prm);
    return TRUE;
}
std::string run_guest_case(std::wstring_view mode,const std::filesystem::path& cwd,bool detailed,
                          bool schema=false,bool wire=false,bool channel=false,bool preview=false,bool alternate=false,bool game_handshake=false){
    Observer probe(0);
    Observer game_probe(0,alternate);
    const bool launcher=mode==L"launcher";
    const auto child=cwd/(launcher?L"NeopleLauncher.exe":L"DFO.exe");
    std::wstring command=L"\""+child.wstring()+L"\"";
    if(schema){
        auto args=dfo115::launch::synthetic_loopback(native_resident_client?(prologue_resident_client?31165:31155):probe.port(),mode,L"2");
        if(native_auth_case){
            const auto name=args.find(L"LAB_NO_ACCOUNT");args.replace(name,14,native_auth_case==3?L"LAB115_UNKNOWN":L"LAB115_ACCOUNT");
            const auto password=args.find(L"LAB_INVALID_AUTH");args.replace(password,16,native_auth_case==2?L"Lab115-Wrong-Test9":L"Lab115-Only-Test-9");
        }
        command+=L" "+args;
    }
    else if(!mode.empty()&&!launcher)command+=L" "+std::wstring(mode)+L"?127.0.0.1?"+std::to_wstring(probe.port());
    STARTUPINFOW start{};
    start.cb=sizeof(start);
    PROCESS_INFORMATION out{};
    const Handle job(CreateJobObjectW(nullptr,nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!job || !SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
        throw std::runtime_error("cannot contain own guest client");
    const std::string name=channel?"stock-native9-channel-response-candidate":schema?"stock-schema-config-mode-"+utf8(mode):
        launcher?"official-launcher-no-args":mode.empty()?"stock-no-args":"route-only-mode-"+utf8(mode);
    std::string r="{\"case\":"+quote(name)+",\"receiving_port\":"+std::to_string(probe.port())+",";
    if(!CreateProcessW(child.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED,nullptr,cwd.c_str(),&start,&out))
        return r+R"("client_started":false,"connection":false,"create_error":)"+std::to_string(GetLastError())+"}";
    const Handle proc(out.hProcess),thread(out.hThread);
    if(!AssignProcessToJobObject(job,proc) || ResumeThread(thread)==static_cast<DWORD>(-1)){
        TerminateProcess(proc,125);
        throw std::runtime_error("cannot start own contained guest client");
    }
    if(native_resident_client){
        const std::filesystem::path journal=prologue_resident_client?L"C:\\dfo-evidence\\prologue-resident-client.jsonl":L"C:\\dfo-evidence\\native-resident-client.jsonl";
        const auto finish=prologue_resident_client?L"C:\\dfo-evidence\\finish-prologue-client.flag":L"C:\\dfo-evidence\\finish-resident-client.flag";
        std::ofstream receipt(journal,std::ios::app);
        receipt<<"{\"event\":\"client_started\",\"pid\":"<<out.dwProcessId<<",\"service_directory_port\":"<<(prologue_resident_client?31165:31155)<<'}'<<std::endl;
        const auto deadline=Clock::now()+600s;
        while(Clock::now()<deadline&&WaitForSingleObject(proc,200)==WAIT_TIMEOUT&&!std::filesystem::exists(finish)){}
        bool terminated=false;
        if(WaitForSingleObject(proc,0)==WAIT_TIMEOUT){terminated=TerminateProcess(proc,125)!=0;WaitForSingleObject(proc,2500);}
        receipt<<"{\"event\":\"client_finished\",\"pid\":"<<out.dwProcessId<<",\"scoped_termination\":"<<(terminated?"true":"false")<<",\"service_untouched\":true}"<<std::endl;
        return R"({"case":"resident-service-client-only","server_sockets_owned":false,"service_untouched":true})";
    }
    Captions captions{out.dwProcessId,{}};
    auto progress=[&](std::string_view event,std::string_view detail){
        if(!preview)return;
        std::ofstream log(L"C:\\dfo-evidence\\native-preview-progress.jsonl",std::ios::app);
        if(!log)throw std::runtime_error("preview progress receipt unavailable");
        log<<"{\"event\":"<<quote(event)<<",\"client_pid\":"<<out.dwProcessId
           <<",\"channel_port\":"<<probe.port()<<",\"game_port\":"<<game_probe.port()
           <<",\"game_ip\":"<<quote(game_probe.address_text())
           <<",\"detail\":"<<quote(detail)<<"}"<<std::endl;
    };
    progress("client_started","owned offline guest client; waiting at most 120 seconds for channel connection");
    bool detected=false, exited=false;
    const auto until=Clock::now()+(schema?120s:detailed?15s:8s);
    const auto began=Clock::now();
    r+=R"("client_started":true,)";
    if(schema)r+=R"("parameter_count":21,"auth":)"+quote(native_auth_case?"isolated-local-fixture":"synthetic-invalid-not-official")+R"(,"build_info":"2-bundled-config","service_id":"0-lab-selected","observation_limit_ms":120000,)";
    while(Clock::now()<until){
        if(probe.ready(150)){
            r+=channel?probe.channel_exchange(proc,out.dwProcessId,game_probe.port(),game_probe.address_text()):probe.read(1000,out.dwProcessId,wire);
            detected=true;
            break;
        }
        EnumWindows(caption,reinterpret_cast<LPARAM>(&captions));
        if(WaitForSingleObject(proc,0)==WAIT_OBJECT_0){exited=true;break;}
    }
    if(!detected)r+=R"("connection":false,"first_read":"not_observed","server_bytes_sent":0)";
    if(channel && detected){
        bool game_connected=false;
        std::string game_result="{\"connection\":false}";
        const auto after=Clock::now()+(preview?600s:20s);
        progress("channel_replies_sent","manual preview window, at most 600 seconds; security prompts are never automated");
        while(Clock::now()<after){
            if(preview && std::filesystem::exists(L"C:\\dfo-evidence\\finish-preview.flag")){
                progress("preview_finish_requested","scoped control file observed");
                break;
            }
            EnumWindows(caption,reinterpret_cast<LPARAM>(&captions));
            if(!game_connected && game_probe.ready(100)){
                try{
                    game_result="{"+(native_login_probe?game_probe.native_login_exchange(out.dwProcessId):game_handshake?game_probe.game_preface_exchange(out.dwProcessId):game_probe.read(1000,out.dwProcessId,true))+"}";
                }catch(const std::exception& error){
                    game_result=R"({"connection":true,"exchange_failed":true,"error":)"+quote(error.what())+R"(,"note":"endpoint failed closed; account outcome is recorded in native-login journal"})";
                    progress("game_exchange_failed",game_result);
                    Sleep(1000);
                }
                if(WaitForSingleObject(proc,0)==WAIT_OBJECT_0)exited=true;
                game_connected=true;
                progress("game_connection_observed",game_result);
                if(preview)break;
            }else Sleep(100);
            if(WaitForSingleObject(proc,0)==WAIT_OBJECT_0){exited=true;break;}
        }
        r+=R"(,"game_endpoint":)"+game_result;
        r+=R"(,"manual_preview":)"+std::string(preview?"true":"false");
        r+=R"(,"controlled_marker_after":)"+dfo115::guest_marker::json(dfo115::guest_marker::count(proc));
        const bool captured=dfo115::guest_snapshot::capture(out.dwProcessId,L"C:\\dfo-evidence\\channel-handshake-client.png");
        r+=R"(,"client_screenshot_saved":)"+std::string(captured?"true":"false");
    }
    r+=R"(,"elapsed_ms":)"+std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-began).count());
    r+=R"(,"captions":)"+json_array(captions.seen);
    if(exited){
        DWORD code=0;
        GetExitCodeProcess(proc,&code);
        r+=R"(,"client_exited":true,"exit_code":)"+std::to_string(code);
    } else {
        r+=R"(,"client_exited":false)";
        // Own disposable guest dry-run process only; never touches a host client or any protection.
        const bool stopped=TerminateProcess(proc,125)!=0 && WaitForSingleObject(proc,2500)==WAIT_OBJECT_0;
        r+=std::string(R"(,"own_guest_process_stopped":)")+(stopped?"true":"false")+R"(,"termination_reason":"bounded isolated experiment ended","requested_exit_code":125)";
    }
    progress("case_finished","owned guest process exited or stopped; final receipt follows");
    return r+"}";
}
int guest(bool detailed,bool schema=false,bool wire=false,bool channel=false,bool preview=false,bool alternate=false,bool game_handshake=false){
    wchar_t user[260]{};
    DWORD count=static_cast<DWORD>(std::size(user));
    if(!GetUserNameW(user,&count)||std::wstring_view(user)!=L"WDAGUtilityAccount")
        throw std::runtime_error("guest launch denied outside Windows Sandbox");
    const std::filesystem::path mapped=L"C:\\dfo-original";
    const std::filesystem::path loc=schema?L"C:\\dfo-boot-native9-"+std::to_wstring(GetTickCount64()):
        detailed?L"C:\\dfo-boot-detail":L"C:\\dfo-boot-copy";
    const std::filesystem::path output=prologue_resident_client?L"C:\\dfo-evidence\\prologue-guest-launch.jsonl":preview?L"C:\\dfo-evidence\\native-guest-preview.jsonl":
        channel?L"C:\\dfo-evidence\\native-guest-channel.jsonl":
        wire?L"C:\\dfo-evidence\\native-guest-wire.jsonl":
        schema?L"C:\\dfo-evidence\\native-guest-native9.jsonl":
        detailed?L"C:\\dfo-evidence\\native-guest-detail.jsonl":
                                                    L"C:\\dfo-evidence\\native-guest.jsonl";
    std::ofstream f(output,std::ios::app);
    if(!f)throw std::runtime_error("guest receipt unavailable");
    try{
        ULONG bytes=16*1024;
        std::vector<unsigned char> memory(bytes);
        auto* adapters=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
        ULONG rc=GetAdaptersAddresses(AF_UNSPEC,0,nullptr,adapters,&bytes);
        if(rc==ERROR_BUFFER_OVERFLOW){
            memory.resize(bytes);
            adapters=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
            rc=GetAdaptersAddresses(AF_UNSPEC,0,nullptr,adapters,&bytes);
        }
        if(rc!=NO_ERROR && rc!=ERROR_NO_DATA)throw std::runtime_error("cannot attest guest adapters");
        if(rc==NO_ERROR)for(auto* a=adapters;a;a=a->Next)
            if(a->IfType!=IF_TYPE_SOFTWARE_LOOPBACK && a->OperStatus==IfOperStatusUp && a->FirstUnicastAddress)
                throw std::runtime_error("guest has an active non-loopback adapter; will not launch");
        f << R"({"kind":"guest_begin","account_credentials":)"<<quote(native_auth_case?"local-test-fixture-only":"none")<<R"(,"network":"disabled_in_wsb"})" << std::endl;
        std::filesystem::create_directories(loc);
        // Write only in the guest. Subdirectory links point to the read-only mapping.
        // If not supported this remains a partial boot probe, not a full play test.
        std::vector<std::string> linked, not_linked;
        for(const auto& e:std::filesystem::directory_iterator(mapped)){
            const auto dest=loc/e.path().filename();
            if(e.is_regular_file())std::filesystem::copy_file(e,dest,std::filesystem::copy_options::skip_existing);
            else if(e.is_directory()){
                const auto name=e.path().filename().wstring();
                if(name==L"Replay" || name==L"ScreenShot" || name==L"DFOWebImg"){
                    std::filesystem::create_directories(dest);
                    continue;
                }
                std::error_code err;
                std::filesystem::create_directory_symlink(e.path(),dest,err);
                (err?not_linked:linked).push_back(utf8(name));
            }
        }
        f << R"({"kind":"guest_prepared","linked_assets":)"<<json_array(linked)
          <<R"(,"unlinked_assets":)"<<json_array(not_linked)<<"}"<<std::endl;
        if(schema){
            f<<run_guest_case(L"9",loc,true,true,wire,channel,preview,alternate,game_handshake)<<std::endl;
        }else{
            for(const std::wstring_view m:{L"",L"3",L"13"})f<<run_guest_case(m,loc,detailed)<<std::endl;
            if(detailed)f<<run_guest_case(L"launcher",loc,true)<<std::endl;
        }
        f << R"({"kind":"guest_end"})" << std::endl;
        return 0;
    }catch(const std::exception& e){
        f<<R"({"kind":"guest_error","reason":)"<<quote(e.what())<<"}"<<std::endl;
        return 1;
    }
}
}
int wmain(int argc,wchar_t** argv){
    try{
        Network net;
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-boot")return guest(false);
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-detail")return guest(true);
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-schema")return guest(true,true);
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-wire")return guest(true,true,true);
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-channel")return guest(true,true,true,true);
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-channel-preview")return guest(true,true,true,true,true);
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-channel-preview-altip")return guest(true,true,true,true,true,true);
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-game-preface")return guest(true,true,true,true,true,true,true);
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-native-login"){native_login_probe=true;return guest(true,true,true,true,true,true,true);}
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-native-entry"){native_login_probe=true;native_auth_case=1;native_entry_probe=true;return guest(true,true,true,true,true,true,true);}
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-native-service-client"){native_resident_client=true;native_auth_case=1;return guest(true,true,true,true,true,true,true);}
        if(argc==2&&std::wstring_view(argv[1])==L"--guest-native-prologue-client"){native_resident_client=true;prologue_resident_client=true;native_auth_case=1;return guest(true,true,true,true,true,true,true);}
        if(argc==2&&(std::wstring_view(argv[1])==L"--guest-native-auth" || std::wstring_view(argv[1])==L"--guest-native-auth-bad" || std::wstring_view(argv[1])==L"--guest-native-auth-missing")){
            native_login_probe=true;native_auth_case=std::wstring_view(argv[1])==L"--guest-native-auth"?1:std::wstring_view(argv[1])==L"--guest-native-auth-bad"?2:3;
            return guest(true,true,true,true,true,true,true);
        }
        if(argc==2&&std::wstring_view(argv[1])==L"--describe-template"){
            std::vector<std::string> fields;
            for(auto name:dfo115::launch::field_names)fields.push_back(utf8(name));
            std::cout<<R"({"provenance":"static-launcher-0x423220","fields":)"<<json_array(fields)
                     <<R"(,"synthetic_example":)"<<quote(utf8(dfo115::launch::synthetic_loopback(12345,L"9",L"2")))
                     <<R"(,"authentication_implemented":false})"<<std::endl;
            return 0;
        }
        if(argc!=1&&argc!=4)
            throw std::runtime_error("usage: dfo115_firstflight [port accept_ms first_read_ms]");
        const int port=argc==4?bounded_wint(argv[1],0,65535):0;
        const int wait=argc==4?bounded_wint(argv[2],100,30000):8000;
        const int idle=argc==4?bounded_wint(argv[3],100,10000):1500;
        Observer probe(port);
        std::cout<<R"({"ready":true,"bind":"127.0.0.1","port":)"<<probe.port()<<"}"<<std::endl;
        if(!probe.ready(wait)){
            std::cout<<R"({"connection":false,"first_read":"not_observed","server_bytes_sent":0})"<<std::endl;
        }else std::cout<<"{"<<probe.read(idle)<<"}"<<std::endl;
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
