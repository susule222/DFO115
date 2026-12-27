#include "../src/native_session.hpp"
#include <iostream>
#include <winsqlite/winsqlite3.h>
namespace ns=dfo115::native_session;
namespace nl=dfo115::native_login;
namespace gr=dfo115::game_request;
using Bytes=nl::Bytes;
using byte=nl::byte;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F>void rejects(F f){try{f();}catch(const std::runtime_error&){return;}throw std::runtime_error("expected rejection");}
void u32(Bytes& p,std::uint32_t x){for(unsigned i=0;i<4;++i)p.push_back(static_cast<byte>(x>>(8*i)));}
void name(Bytes& p,std::string_view s){u32(p,static_cast<std::uint32_t>(s.size()));p.insert(p.end(),s.begin(),s.end());}
Bytes login(std::string_view n,std::string_view password){Bytes p;name(p,n);name(p,password);p.resize(p.size()+28);return p;}
Bytes precheck(std::string_view n){Bytes p;name(p,n);p.push_back(0);return p;}
gr::Frame request(std::span<const byte> seed,std::uint16_t id,std::uint16_t seq,std::span<const byte> plain){
    const auto encrypted=nl::crypt(seed,id,plain,true);const auto padded=nl::crypt(seed,id,encrypted,false);
    Bytes raw(13+encrypted.size());raw[0]=1;raw[1]=static_cast<byte>(id);raw[2]=static_cast<byte>(id>>8);
    dfo115::game_preface::detail::put_u32le(std::span<byte>(raw).subspan(3,4),static_cast<std::uint32_t>(raw.size()));
    raw[11]=static_cast<byte>(seq);raw[12]=static_cast<byte>(seq>>8);Bytes check{raw[11],raw[12]};check.insert(check.end(),padded.begin(),padded.end());
    raw[7]=dfo115::game_preface::checksum(check);std::copy(encrypted.begin(),encrypted.end(),raw.begin()+13);return gr::parse_frame(raw);
}
Bytes server_plain(std::span<const byte> seed,const Bytes& raw){
    require(raw.size()>=16,"short server frame");require(gr::detail::u32le(std::span<const byte>(raw).subspan(3))==raw.size(),"server size");
    require(raw[11]==dfo115::game_preface::checksum(std::span<const byte>(raw).subspan(16)),"server checksum");
    return nl::crypt(seed,gr::detail::u16le(std::span<const byte>(raw).subspan(1,2)),std::span<const byte>(raw).subspan(16),false);
}
std::uint16_t packet_id(const Bytes& raw){return gr::detail::u16le(std::span<const byte>(raw).subspan(1,2));}
using Bar=dfo::Store::ReplayBar;
using Bars=dfo::Store::ReplaySlots;
void verify_skills(std::span<const byte> seed,const Bytes& raw,bool replay,Bars slots={},unsigned level=1){
    require(packet_id(raw)==19&&raw[0]==0,"skill notification not inventory ACK");
    std::array<dfo115::native_skills::Tree,2> banks{};
    for(std::size_t b=0;b<banks.size();++b){
        banks[b].skills={{179,7},{174,1},{169,1},{46,1,replay?slots[b].upper:65535u},
                         {190,1},{5,1,replay?slots[b].hard:65535u},{511,1},{452,1}};
    }
    const auto expected=dfo115::native_skills::skill_info(level,banks);
    const auto actual=server_plain(seed,raw);
    require(actual.size()>=expected.size()&&std::equal(expected.begin(),expected.end(),actual.begin()),
            "preserve all ranks, both banks and ordinary slots");
}
void bar_fixture_sql(const std::filesystem::path& test_path,const char* sql){
    sqlite3* handle=nullptr;
    const auto filename=test_path.u8string();
    require(sqlite3_open_v2(reinterpret_cast<const char*>(filename.c_str()),&handle,
                            SQLITE_OPEN_READWRITE,nullptr)==SQLITE_OK,"open bar fixture");
    const int result=sqlite3_exec(handle,sql,nullptr,nullptr,nullptr);
    sqlite3_close(handle);
    require(result==SQLITE_OK,"bar fixture SQL");
}
void verify_selection(std::span<const byte> seed,const Bytes& raw,std::int64_t role,unsigned total){
    require(packet_id(raw)==2&&raw[0]==0,"XP uses the actor addition notification");
    const auto p=server_plain(seed,raw);
    require(p.size()==512&&p[0]==1&&gr::detail::u16le(std::span(p).subspan(255,2))==role&&
            gr::detail::u32le(std::span(p).subspan(257,4))==total&&
            gr::detail::u32le(std::span(p).subspan(261,4))==0&&
            gr::detail::u32le(std::span(p).subspan(269,4))==(total<1000?5200u:5750u),"actor, 64-bit XP and health");
    if(total==1020||total==1080){
        auto expected=dfo115::native_baseline::slayer_level1_stats();
        expected.hp=5750;expected.mp=5150;expected.core={1073,1073,1037,1037};
        expected.inventory=483000;expected.regeneration[1]=525;expected.recovery_jump[0]=6015;
        const auto bytes=dfo115::native_stats::packed(expected);
        require(bytes.size()==91&&std::equal(bytes.begin(),bytes.end(),p.begin()+269),"Lv2 wire without equipment duplication");
    }
}
void verify_xp(std::span<const byte> seed,const Bytes& raw,unsigned total,byte level=1){
    require(packet_id(raw)==37&&raw[0]==0,"NOTI37, not command ACK37 or actor reinitialization");
    const auto p=server_plain(seed,raw);
    require(p.size()==96&&p[0]==level&&gr::detail::u32le(std::span(p).subspan(1,4))==total&&
            std::all_of(p.begin()+5,p.end(),[](byte b){return !b;}),"absolute XP only; no bonus rows");
}
struct Captured {std::vector<Bytes> emitted;std::vector<std::string> journal;};
ns::Scenario scenario(){return {38,0,700,220,{{10,196,2670,142},{1362,332,89,33},{2265,133,109,80},{1418,163,210,80},{2193,149,210,80},{571,172,210,80},{2573,191,109,80}}};}
ns::NativeSession::Emit sink(Captured& c){return [&](auto frame){c.emitted.emplace_back(frame.begin(),frame.end());};}
ns::NativeSession::Journal log(Captured& c){return [&](auto event){c.journal.emplace_back(event);};}
void authenticate(ns::NativeSession& s,std::span<const byte> seed,std::string_view user="alice",std::string_view pass="local-Test-password9"){
    s.start();require(s.receive(request(seed,1554,0,precheck(user))),"precheck alive");require(s.receive(request(seed,1,1,login(user,pass))),"login alive");require(s.authenticated(),"login authenticated");
}
Bytes select_slot(unsigned slot){Bytes p;u32(p,slot);return p;}
Bytes stored_options(std::uint16_t guide){const std::vector<std::pair<unsigned,unsigned>> values{{147,65535},{198,guide},{230,1}};return dfo115::native_options::account_options(values);}
Bytes move_item(unsigned source,unsigned destination,bool reversed=false){
    Bytes p(32,0);p[1]=static_cast<byte>(source);p[2]=static_cast<byte>(source>>8);
    p[3]=0xe8;p[4]=3;p[12]=static_cast<byte>(destination);p[13]=static_cast<byte>(destination>>8);
    for(unsigned i=22;i<26;++i)p[i]=255;
    if(reversed){std::swap(p[1],p[12]);std::swap(p[2],p[13]);for(unsigned i=0;i<4;++i)std::swap(p[3+i],p[14+i]);}
    return p;
}
Bytes coat_request(bool wearing,unsigned bag=9){
    Bytes p(32,0);p[1]=static_cast<byte>(bag);p[2]=static_cast<byte>(bag>>8);
    if(wearing){p[3]=0xa0;p[4]=0x28;}else{p[14]=0xa0;p[15]=0x28;}
    p[7]=1;p[11]=3;p[12]=14;for(unsigned i=22;i<26;++i)p[i]=255;return p;
}
Bytes move(unsigned x,unsigned y){return {static_cast<byte>(x),static_cast<byte>(x>>8),static_cast<byte>(y),static_cast<byte>(y>>8),5,100,0,0};}
}
int wmain(int argc,wchar_t** argv){try{
    if(argc!=2)throw std::runtime_error("need fresh isolated DB path");const std::filesystem::path path=argv[1];
    if(std::filesystem::exists(path))throw std::runtime_error("session selftest requires fresh DB");
    dfo115::game_preface::Seed seed{};for(std::size_t i=0;i<seed.size();++i)seed[i]=static_cast<byte>(i%127+1);
    std::int64_t alice=0,bob=0,alice_role=0,bob_role=0;
    std::vector<std::string> all_journals;
    {
        dfo::Store db(path);db.enable_native_state();alice=db.register_account("alice","local-Test-password9");bob=db.register_account("bob","bob-Test-password9");
        alice_role=db.create_role(alice,"AliceSlayer");bob_role=db.create_role(bob,"BobSlayer");
        Captured capture;
        auto audited_emit=[&](std::span<const byte> frame){
            const auto id=gr::detail::u16le(frame.subspan(1,2));
            if(id==2377)require(db.native_account_option198(alice)->value==1,"option198 durable before ACK emit");
            if(id==143)require(db.completed_tutorials(alice,alice_role)==std::vector<unsigned>{2},"tutorial commit must precede emit callback");
            if(id==4)require(db.native_position(alice,alice_role).has_value(),"fresh position commit must precede select ACK");
            capture.emitted.emplace_back(frame.begin(),frame.end());
        };
        ns::NativeSession s(db,seed,audited_emit,log(capture),scenario());authenticate(s,seed);
        require(s.account()==alice&&s.login_ack_sent(),"correct local account binding");
        require(capture.emitted.size()==3&&packet_id(capture.emitted[1])==1554&&packet_id(capture.emitted[2])==1,"banner/precheck/login sequence");
        require(s.receive(request(seed,8,2,Bytes{255,255,2})),"roster request");
        const auto roster=server_plain(seed,capture.emitted.back());
        const std::string roster_text(roster.begin(),roster.end());require(roster_text.find("AliceSlayer")!=std::string::npos&&roster_text.find("BobSlayer")==std::string::npos,"roster ownership isolation");
        auto count=capture.emitted.size();require(s.receive(request(seed,4,3,select_slot(0))),"select owned role");
        require(capture.emitted.size()==count+7,"entry exactly7 packets");
        require(packet_id(capture.emitted[count])==4&&packet_id(capture.emitted[count+1])==2826&&packet_id(capture.emitted[count+2])==2&&packet_id(capture.emitted[count+3])==2&&packet_id(capture.emitted[count+4])==13&&packet_id(capture.emitted[count+5])==19&&packet_id(capture.emitted[count+6])==24,"entry order 4/2826/2basic/2stats/13/19/24");
        require(server_plain(seed,capture.emitted[count+1])==dfo115::native_options::account_options(),"original defaults before actor entry, not force-hide");
        verify_skills(seed,capture.emitted.at(count+5),false);
        const auto addition=server_plain(seed,capture.emitted[count+3]);
        require(addition.size()==512&&addition[0]==1&&gr::detail::u32le(std::span<const byte>(addition).subspan(265))==91&&gr::detail::u32le(std::span<const byte>(addition).subspan(269))==5200,"stats body and source HP units");
        require(server_plain(seed,capture.emitted[count+4])==Bytes(8,0),"empty persisted inventory baseline, not fabricated item grants");
        require(s.selected_role()==alice_role&&s.position()->x==700&&s.entry_sent()&&!s.entry_complete_sent(),"selected state and no automatic124");
        const auto before_move=s.position()->revision;count=capture.emitted.size();require(s.receive(request(seed,35,4,move(900,250))),"movement accepted");
        require(s.position()->x==900&&s.position()->y==250&&s.position()->revision==before_move+1&&capture.emitted.size()==count,"movement durable no ACK");
        require(s.receive(request(seed,35,5,move(0,0))),"bad bounds connection survives");require(s.position()->revision==before_move+1&&db.native_position(alice,alice_role)->x==900,"bad bounds not persisted");
        require(!db.native_position(bob,bob_role),"other account position untouched");
        require(s.receive(request(seed,143,6,Bytes{0,2,0,0,0,1})),"tutorial request");
        require(packet_id(capture.emitted.back())==143&&db.completed_tutorials(alice,alice_role)==std::vector<unsigned>{2},"tutorial committed before ack");
        const auto ack=server_plain(seed,capture.emitted.back());require(ack[0]==1&&ack[1]==0,"tutorial ack body");
        count=capture.emitted.size();const auto revision=s.position()->revision;require(s.receive(request(seed,623,7,Bytes(8))),"623 decode only");require(capture.emitted.size()==count&&s.position()->revision==revision,"623 not persisted or acked");
        require(s.complete_entry()&&!s.complete_entry()&&s.entry_complete_sent(),"explicit124 idempotent");require(packet_id(capture.emitted.back())==124,"NOTI124 explicit only");
        Bytes pref(24,0);pref[13]=1;pref[14]=1;pref[15]=1;pref[19]=198;pref[21]=1;
        require(s.receive(request(seed,2377,8,pref)),"save option198");
        require(packet_id(capture.emitted.back())==2377&&db.native_account_option198(alice)->value==1&&!db.native_account_option198(bob),"account-scoped preference save");
        auto expected=dfo115::native_options_save::guide_success(dfo115::native_options_save::decode_request(pref));expected.resize(24);
        require(server_plain(seed,capture.emitted.back())==expected,"ACK2377 exact wire body");
        require(s.receive(request(seed,2377,9,pref))&&db.native_account_option198(alice)->revision==1,"same value idempotent");
        pref[19]=7;pref[20]=1;count=capture.emitted.size();require(s.receive(request(seed,2377,10,pref))&&capture.emitted.size()==count,"unsupported option no fake ACK");
        Bytes batch(32,0);batch[13]=1;batch[14]=1;batch[15]=3;
        batch[19]=147;batch[21]=255;batch[22]=255;batch[23]=198;batch[25]=1;batch[27]=230;batch[29]=1;
        require(s.receive(request(seed,2377,11,batch)),"atomic multi-option save");
        require(db.native_account_u16_options(alice).size()==3&&db.native_account_option198(alice)->revision==1,"batch preserves existing revision");
        auto multiack=dfo115::native_options_save::success_ack(dfo115::native_options_save::decode_request(batch));multiack.resize(32);
        require(server_plain(seed,capture.emitted.back())==multiack,"multi-option ACK exact layout");
        pref[19]=198;pref[20]=0;pref[21]=0;
        auto corrupt=request(seed,2377,12,pref);corrupt.raw[7]^=1;count=capture.emitted.size();rejects([&]{s.receive(corrupt);});
        require(s.closed()&&!s.authenticated()&&!s.receive(request(seed,35,8,move(950,250)))&&capture.emitted.size()==count,"bad checksum poisons session");
        require(db.native_position(alice,alice_role)->x==900&&db.native_account_option198(alice)->value==1,"bad checksum no mutation");
        db.put_native_inventory(alice,alice_role,65,1000,1,0);
        all_journals=capture.journal;
    }
    { // New Store/new session: restore committed coordinates rather than spawn.
        dfo::Store db(path);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());authenticate(s,seed);
        require(s.receive(request(seed,4,2,select_slot(0))),"restart select");require(s.position()->x==900&&s.position()->y==250,"restart restores persistent coordinates");
        require(server_plain(seed,c.emitted[c.emitted.size()-6])==stored_options(1),"persisted option198 restored via2826");
        const auto bag=server_plain(seed,c.emitted[c.emitted.size()-3]);
        auto expected_bag=dfo115::native_inventory::normal_bag(std::array{dfo115::native_inventory::OrdinaryItem{65,1000,1,0}});expected_bag.resize(192);
        require(bag==expected_bag,"persisted item reload exact encrypted NOTI13 body");
        require(db.native_inventory(alice,alice_role).size()==1&&db.native_inventory(bob,bob_role).empty(),"persisted inventory ownership isolation");
        const auto entered=server_plain(seed,c.emitted.back());require(packet_id(c.emitted.back())==24&&gr::detail::u16le(std::span<const byte>(entered).subspan(12,2))==900&&gr::detail::u16le(std::span<const byte>(entered).subspan(14,2))==250,"restored coordinate wire bytes");
        const auto count=c.emitted.size();rejects([&]{s.receive(request(seed,4,3,select_slot(1)));});require(s.closed()&&c.emitted.size()==count,"foreign slot unavailable");
    }
    {
        dfo::Store db(path);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());s.start();s.receive(request(seed,1554,0,precheck("alice")));
        require(!s.receive(request(seed,1,1,login("alice","wrong-password")))&&!s.authenticated()&&!s.account()&&!s.login_ack_sent()&&s.closed()&&c.emitted.size()==2,"bad password closes without success");
        require(!s.receive(request(seed,4,2,select_slot(0))),"no reuse after bad password");
    }
    {
        dfo::Store db(path);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());s.start();
        rejects([&]{s.receive(request(seed,4,0,select_slot(0)));});require(s.closed()&&c.emitted.size()==1,"unauth select closes without response");
    }
    {
        dfo::Store db(path);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());authenticate(s,seed);
        const auto count=c.emitted.size();rejects([&]{s.receive(request(seed,8,1,Bytes{255,255,2}));});require(s.closed()&&c.emitted.size()==count,"duplicate sequence rejected");
    }
    { // Exercise names/create using the observed baseline options, no session fixtures.
        dfo::Store db(path);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());authenticate(s,seed);
        Bytes check;name(check,"AliceNew");require(s.receive(request(seed,684,2,check)),"name check");require(packet_id(c.emitted.back())==684,"name ack");
        Bytes create{0};name(create,"AliceNew");const std::array<byte,12> options{0,0,0,0,0,0,255,0,1,0,0,0};create.insert(create.end(),options.begin(),options.end());
        require(s.receive(request(seed,5,3,create)),"create new role");require(db.roles(alice).size()==2&&db.roles(bob).size()==1,"create ownership");require(packet_id(c.emitted[c.emitted.size()-2])==5&&packet_id(c.emitted.back())==2,"create ack then roster");
        require(s.receive(request(seed,5,4,create))&&db.roles(alice).size()==2,"same-name request does not duplicate");
    }
    { // A dropped ACK never rolls back an already durable preference.
        dfo::Store db(path);Captured c;
        auto emit=[&](std::span<const byte> frame){if(gr::detail::u16le(frame.subspan(1,2))==2377)throw std::runtime_error("simulated ACK send failure");c.emitted.emplace_back(frame.begin(),frame.end());};
        ns::NativeSession s(db,seed,emit,log(c),scenario());authenticate(s,seed);
        Bytes pref(24,0);pref[13]=1;pref[14]=1;pref[15]=1;pref[19]=198;
        rejects([&]{s.receive(request(seed,2377,2,pref));});
        require(s.closed()&&db.native_account_option198(alice)->value==0&&db.native_account_option198(alice)->revision==2,"failed ACK remains durable and poisons connection");
    }
    { // Explicit zero is different from absent; recover it after failed ACK.
        dfo::Store db(path);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());authenticate(s,seed);
        require(s.receive(request(seed,4,2,select_slot(0))),"zero preference reselect");
        require(server_plain(seed,c.emitted[c.emitted.size()-6])==stored_options(0),"restore explicit zero after failed ACK");
        require(s.position()->x==900&&s.position()->y==250,"preference change does not reset coordinates");
    }
    { // Real Store commit precedes the exactly-once native swap ACK.
        dfo::Store db(path);Captured c;
        auto emit=[&](std::span<const byte> frame){
            if(frame[0]==1&&gr::detail::u16le(frame.subspan(1,2))==19){
                const auto items=db.native_inventory(alice,alice_role);
                require(items.size()==1&&items[0].slot==66&&items[0].revision==2,"inventory commit before ACK");
            }
            c.emitted.emplace_back(frame.begin(),frame.end());
        };
        ns::NativeSession s(db,seed,emit,log(c),scenario());authenticate(s,seed);
        s.receive(request(seed,4,2,select_slot(0)));s.complete_entry();
        const auto before=c.emitted.size();s.receive(request(seed,19,3,move_item(65,66,true)));
        require(c.emitted.size()==before+1&&packet_id(c.emitted.back())==19&&c.emitted.back()[0]==1,"one move ACK no bulk append");
        auto expected=dfo115::native_inventory_move::success_ack(dfo115::native_inventory_move::decode_request(move_item(65,66,true)));
        Bytes padded(expected.begin(),expected.end());padded.resize(16);
        require(server_plain(seed,c.emitted.back())==padded,"native move ACK exact payload");
        const auto saved=db.native_inventory(alice,alice_role);const auto count=c.emitted.size();
        rejects([&]{s.receive(request(seed,19,4,move_item(65,67)));});
        require(s.closed()&&c.emitted.size()==count&&db.native_inventory(alice,alice_role)==saved,"missing source no mutation no fake ACK");
        require(db.native_inventory(bob,bob_role).empty(),"move never crosses account");
    }
    { // If ACK transport fails, do not swap DB back or retry a native swap ACK.
        dfo::Store db(path);Captured c;
        auto emit=[&](std::span<const byte> frame){if(frame[0]==1&&gr::detail::u16le(frame.subspan(1,2))==19)throw std::runtime_error("lost move ACK");c.emitted.emplace_back(frame.begin(),frame.end());};
        ns::NativeSession s(db,seed,emit,log(c),scenario());authenticate(s,seed);
        s.receive(request(seed,4,2,select_slot(0)));s.complete_entry();
        rejects([&]{s.receive(request(seed,19,3,move_item(66,67)));});
        const auto items=db.native_inventory(alice,alice_role);
        require(s.closed()&&items.size()==1&&items[0].slot==67&&items[0].revision==3,"lost move ACK leaves durable target");
    }
    { // Reconnect restores the committed destination, not stale client slots.
        dfo::Store db(path);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());authenticate(s,seed);
        s.receive(request(seed,4,2,select_slot(0)));s.complete_entry();
        const auto rows=db.native_inventory(alice,alice_role);
        auto body=dfo115::native_inventory::normal_bag(std::array{dfo115::native_inventory::OrdinaryItem{67,1000,1,0}});body.resize(192);
        require(rows.size()==1&&rows[0].slot==67&&server_plain(seed,c.emitted[c.emitted.size()-4])==body,"move restored via NOTI13 after dropped ACK");
        const auto count=c.emitted.size();auto unsupported=move_item(67,68);unsupported[26]=1;
        rejects([&]{s.receive(request(seed,19,3,unsupported));});
        require(s.closed()&&db.native_inventory(alice,alice_role)==rows&&c.emitted.size()==count,"nonbaseline flag rejected before mutation");
        require(db.native_position(alice,alice_role)->x==900&&db.native_account_u16_options(alice).size()==3,"move preserves position and settings");
    }
    { // Authoritative bag->equipment transaction precedes native ACK19.
        dfo::Store db(path);db.put_native_inventory(alice,alice_role,9,10400,0,60);Captured c;
        auto emit=[&](std::span<const byte> frame){
            if(frame[0]==1&&gr::detail::u16le(frame.subspan(1,2))==19){
                const auto worn=db.equipment(alice,alice_role);
                require(worn.size()==1&&worn[0].slot==14&&worn[0].revision==2,"equipment durable before ACK");
                require(db.native_inventory(alice,alice_role).size()==1,"wear removed bag gear once, kept strawberry");
            }
            c.emitted.emplace_back(frame.begin(),frame.end());
        };
        ns::NativeSession s(db,seed,emit,log(c),scenario());authenticate(s,seed);
        s.receive(request(seed,4,2,select_slot(0)));s.complete_entry();
        s.receive(request(seed,19,3,coat_request(true)));
        require(c.journal.back().find("\"physical_defense\":547")!=std::string::npos&&c.journal.back().find("\"hp_max\":1321")!=std::string::npos,"wear computes bounded fixture projection");
        auto ack=dfo115::native_equipment::success_ack(dfo115::native_equipment::decode_request(coat_request(true)));
        Bytes padded(ack.begin(),ack.end());padded.resize(16);
        require(server_plain(seed,c.emitted.back())==padded,"coat wear exact native ACK");
        const auto count=c.emitted.size();rejects([&]{s.receive(request(seed,19,4,coat_request(true)));});
        require(s.closed()&&c.emitted.size()==count&&db.equipment(alice,alice_role)[0].revision==2,"duplicate wear no mutation no second ACK");
    }
    { // Fresh login restores worn record via14, then unwear keeps original item.
        dfo::Store db(path);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());authenticate(s,seed);
        s.receive(request(seed,4,2,select_slot(0)));
        const auto row=dfo115::native_inventory::ordinary_record({14,10400,0,60});
        auto expected=dfo115::native_inventory_use::worn_coat10400_update(row);expected.resize(192);
        require(packet_id(c.emitted.back())==14&&server_plain(seed,c.emitted.back())==expected,"equipment restore exact NOTI14");
        s.complete_entry();s.receive(request(seed,19,3,coat_request(false,10)));
        require(c.journal.back().find("\"physical_defense\":505")!=std::string::npos&&c.journal.back().find("\"hp_max\":1310")!=std::string::npos,"unwear restores fixture projection");
        require(db.equipment(alice,alice_role).empty(),"unwear removes worn row");
        const auto items=db.native_inventory(alice,alice_role);
        require(items.size()==2&&items[0].slot==10&&items[0].template_id==10400&&items[0].durability==60&&items[0].revision==3,"unwear preserves original gear and strawberry");
        require(db.native_position(alice,alice_role)->x==900&&db.native_account_u16_options(alice).size()==3,"equipment leaves coordinate and settings intact");
    }
    { // Invalid saved geometry must not be emitted even though DB generic bounds allow it.
        dfo::Store db(path);db.save_native_position(alice,alice_role,38,0,0,0);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());authenticate(s,seed);
        const auto count=c.emitted.size();rejects([&]{s.receive(request(seed,4,2,select_slot(0)));});require(c.emitted.size()==count&&s.closed(),"saved position map bounds checked");
    }
    { // Authenticated CMD44 observation is explicitly read-only.
        dfo::Store db(path);db.save_native_position(alice,alice_role,38,0,900,250);
        Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());authenticate(s,seed);
        Bytes use{67,0,0,0x12,0x34,0x56,0x78,0xe8,3,0,0,0,0,0,0};
        require(nl::crypt(seed,44,use,true)==nl::crypt(seed,2,use,true),"CMD44 uses original RC6 slot2 and pad16");
        const auto stored=db.native_inventory(alice,alice_role);
        auto count=c.emitted.size();
        require(s.receive(request(seed,44,2,use))&&c.emitted.size()==count&&c.journal.back().find("entry_incomplete")!=std::string::npos,"pre-entry CMD44 ignored");
        require(s.receive(request(seed,4,3,select_slot(0)))&&s.complete_entry(),"CMD44 probe must be in town");
        count=c.emitted.size();
        require(s.receive(request(seed,44,4,use))&&c.journal.back().find("\"owned_match\":true")!=std::string::npos,"valid owned use observed");
        require(c.journal.back().find("token")==std::string::npos,"opaque token not logged");
        auto missing=use;missing[0]=68;
        require(s.receive(request(seed,44,5,missing))&&c.journal.back().find("\"owned_match\":false")!=std::string::npos,"no fabricated ownership");
        auto wrong=use;wrong[11]=1;
        require(s.receive(request(seed,44,6,wrong))&&c.journal.back().find("unsupported_shape")!=std::string::npos,"unsupported use not accepted");
        require(c.emitted.size()==count&&db.native_inventory(alice,alice_role)==stored&&!db.native_vitals(alice,alice_role),"observation never emits ACK or mutates bag/vitals");
        auto bad=request(seed,44,7,use);bad.raw[7]^=1;
        rejects([&]{s.receive(bad);});require(s.closed()&&c.emitted.size()==count&&db.native_inventory(alice,alice_role)==stored,"invalid checksum closes without use");
    }
    { // A valid original tutorial gate must not admit a legacy town character.
        dfo::Store db(path);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());authenticate(s,seed);
        require(s.receive(request(seed,4,2,select_slot(0)))&&s.complete_entry(),"normal town login unchanged");
        Bytes gate{0xcb,0x1b,0,0};
        require(nl::crypt(seed,15,gate,true)==nl::crypt(seed,1,gate,true),"CMD15 CAST5 slot1 with pad8");
        const auto count=c.emitted.size();
        require(s.receive(request(seed,15,3,gate))&&c.journal.back().find("\"dungeon_id\":7115")!=std::string::npos,"source route observed");
        require(c.emitted.size()==count&&!db.native_birth(alice,alice_role)&&s.position()->x==900,"no admission, migration-created flag or town reset");
        auto corrupt=request(seed,15,4,gate);corrupt.raw[7]^=1;
        rejects([&]{s.receive(corrupt);});require(s.closed()&&c.emitted.size()==count,"bad gate checksum never acknowledged");
    }
    { // Original actor bootstrap with a pending prologue never saves a town spawn.
        dfo::Store db(path);const auto id=db.create_native_prologue_role(bob,"TrialSlayer7115",7115);
        Captured c;auto trial=scenario();trial.observe_slayer_prologue=true;
        ns::NativeSession s(db,seed,sink(c),log(c),trial);authenticate(s,seed,"bob","bob-Test-password9");
        require(s.receive(request(seed,4,2,select_slot(1)))&&s.complete_entry(),"pending actor bootstrap");
        require(s.selected_role()==id&&!s.position(),"pending prologue is not a committed town entry");
        const auto count=c.emitted.size();
        require(s.receive(request(seed,15,3,Bytes{0xcb,0x1b,0,0})),"pending owned gate accepted for observation");
        require(c.journal.back().find("\"pending_prologue_match\":true")!=std::string::npos,"trusted pending matched to source route");
        Bytes chosen(26,0);chosen[0]=0xcb;chosen[1]=0x1b;
        require(s.receive(request(seed,16,4,chosen))&&c.journal.back().find("\"source_route_match\":true")!=std::string::npos,"authenticated native route selection observed");
        require(s.receive(request(seed,35,5,move(900,250)))&&!db.native_position(bob,id),"staging movement never saves a position");
        require(c.emitted.size()==count&&db.native_birth(bob,id)->stage==dfo::NativeBirth::Stage::Pending,"no fake admission or completion");
    }
    {
        dfo::Store db(path);Captured c;ns::NativeSession s(db,seed,sink(c),log(c),scenario());s.start();
        auto forged=request(seed,1554,0,precheck("alice"));forged.id=1;
        rejects([&]{s.receive(forged);});require(s.closed()&&c.emitted.size()==1,"public Frame metadata cannot override raw");
    }
    {
        dfo::Store db(path);Captured c;auto failed_emit=[](std::span<const byte>){throw std::runtime_error("simulated transport failure");};
        ns::NativeSession s(db,seed,failed_emit,log(c),scenario());rejects([&]{s.start();});require(s.closed()&&!s.login_ack_sent(),"transport failure poisons session");
    }
    { // Only the separate known save, with the original checkpoint still intact.
        dfo::Store db(path);auto account=db.register_account("replay22","Replay-Test-password9");
        auto role=db.create_native_prologue_role(account,"LabSlayer9",7115);
        db.save_native_position(account,role,38,0,1096,207);
        auto r=scenario();r.observe_slayer_prologue=true;r.replay_saved_slayer=true;Captured c;
        ns::NativeSession s(db,seed,sink(c),log(c),r);authenticate(s,seed,"replay22","Replay-Test-password9");
        require(s.receive(request(seed,4,2,select_slot(0)))&&s.complete_entry()&&!s.position(),"replay actor staged only");
        Bytes gate{0xcb,0x1b,0,0},chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
        auto n=c.emitted.size();s.receive(request(seed,16,3,chosen));require(c.emitted.size()==n,"select alone never starts");
        s.receive(request(seed,15,4,gate));require(c.emitted.size()==n+1&&packet_id(c.emitted.back())==15,"replay gate ack");
        chosen[4]=3;s.receive(request(seed,16,5,chosen));require(c.emitted.size()==n+1,"foreign difficulty denied");
        chosen[4]=0;s.receive(request(seed,16,6,chosen));
        require(c.emitted.size()==n+4&&packet_id(c.emitted[n+1])==27&&packet_id(c.emitted[n+2])==16&&packet_id(c.emitted[n+3])==28,"ordered replay binding");
        require(c.emitted[n+1][0]==0&&c.emitted[n+2][0]==1&&c.emitted[n+3][0]==0,"notification vs ack");
        auto birth=db.native_birth(account,role);require(birth&&birth->stage==dfo::NativeBirth::Stage::Begun,"binding does not mark clear");
        require(!s.release_checked_replay_room(role+1,birth->revision)&&!s.release_checked_replay_room(role,birth->revision+1),"room release identity");
        require(s.release_checked_replay_room(role,birth->revision)&&packet_id(c.emitted.back())==29&&!s.release_checked_replay_room(role,birth->revision),"room release only once");
        s.receive(request(seed,35,7,move(900,250)));s.receive(request(seed,16,8,chosen));
        require(c.emitted.size()==n+5&&db.native_position(account,role)->x==1096&&db.native_position(account,role)->y==207&&db.native_birth(account,role)==birth,"replay protects checkpoint and attempt");
        s.receive(request(seed,37,9,Bytes{1}));require(c.emitted.size()==n+5,"wrong loading receipt ignored");
        s.receive(request(seed,37,10,Bytes(8)));
        require(c.emitted.size()==n+8&&packet_id(c.emitted[n+5])==37&&c.emitted[n+5][0]==1&&
            packet_id(c.emitted[n+6])==30&&c.emitted[n+6][0]==0,"ACK37 followed by NOTI30");
        require(server_plain(seed,c.emitted[n+6])==Bytes(16,0)&&dfo115::native_prologue::solo_loading_finished.size()==5,"NOTI30 five-byte layout and slot2 padding");
        const auto state=server_plain(seed,c.emitted[n+7]);
        require(packet_id(c.emitted[n+7])==3&&c.emitted[n+7][0]==0&&state.size()==16&&state[0]==1&&
                gr::detail::u16le(std::span(state).subspan(1,2))==role&&state[3]==4,"NOTI3 scene actor not roster index");
        s.receive(request(seed,37,11,Bytes(8)));require(c.emitted.size()==n+8&&db.native_birth(account,role)==birth,"loading does not finish tutorial or double-ack");
        require(s.replay_phase()=="noti30_sent"&&!s.pending_replay_room(),"loaded attempt cannot be released twice");
        s.close();
        // A disconnected read-back or failed NOTI30 must leave a fresh attempt
        // possible without changing the town checkpoint or granting completion.
        auto previous=birth->revision;
        for(int pass=0;pass<3;++pass){
            Captured next;
            ns::NativeSession again(db,seed,[&](auto frame){
                if(pass==1&&frame[0]==0&&frame[1]==30)throw std::runtime_error("simulated NOTI30 write failure");
                next.emitted.emplace_back(frame.begin(),frame.end());
            },log(next),r);
            authenticate(again,seed,"replay22","Replay-Test-password9");
            again.receive(request(seed,4,2,select_slot(0)));again.complete_entry();
            again.receive(request(seed,15,3,gate));again.receive(request(seed,16,4,chosen));
            const auto fresh=again.pending_replay_room();
            require(fresh&&fresh->revision==previous+1&&fresh->role==role,"one fresh scope per reconnect");
            const auto before=next.emitted.size();
            again.receive(request(seed,4,5,select_slot(0)));again.receive(request(seed,37,6,Bytes(8)));
            require(next.emitted.size()==before&&again.replay_phase()=="awaiting_binding","duplicate select and early load do not reset or release");
            require(!again.release_checked_replay_room(role,previous),"late ticket from disconnected client denied");
            previous=fresh->revision;
            require(!again.desktop_room_ready(),"no intro on reconnect");
            if(pass==0){
                again.receive(request(seed,143,7,Bytes{0,1,0,0,0,1}));
                again.receive(request(seed,143,8,Bytes{0,30,0,0,0,1}));
                require(!again.desktop_room_ready(),"out of order tutorial ack");
                again.receive(request(seed,143,9,Bytes{0,1,0,0,0,1}));
                const auto allowed=again.desktop_room_ready();
                require(allowed&&allowed->role==role&&allowed->revision==previous,"desktop progress for this revision");
                again.close();require(!again.pending_replay_room()&&!again.desktop_room_ready(),"closed connection loses pending scope");continue;
            }
            require(again.release_checked_replay_room(role,previous)&&again.replay_phase()=="awaiting_cmd37","new binding accepted");
            if(pass==1){
                rejects([&]{again.receive(request(seed,37,7,Bytes(8)));});
                require(again.closed()&&again.replay_phase()!="noti30_sent"&&packet_id(next.emitted.back())==37,"failed second write is not finish");
            }else{
                again.receive(request(seed,37,7,Bytes(8)));
                require(again.replay_phase()=="noti30_sent"&&next.emitted.size()==before+4&&packet_id(next.emitted.back())==3,"reconnect after partial write");
            }
        }
        const auto check=db.native_birth(account,role);
        require(check&&check->attempts==4&&check->stage==dfo::NativeBirth::Stage::Begun&&check->clear_event_id.empty()&&
                db.native_position(account,role)->x==1096&&db.native_position(account,role)->y==207,"recovery preserves checkpoint and no fake clear");
        Captured fight;
        ns::NativeSession room(db,seed,sink(fight),log(fight),r);
        authenticate(room,seed,"replay22","Replay-Test-password9");
        room.receive(request(seed,4,2,select_slot(0)));room.complete_entry();
        room.receive(request(seed,15,3,gate));room.receive(request(seed,16,4,chosen));
        const auto active=db.native_birth(account,role);
        require(active&&room.release_checked_replay_room(role,active->revision),"new combat attempt");
        rejects([&]{db.credit_replay_spawn(account,role,*check,0,0);});
        rejects([&]{db.credit_replay_spawn(alice,role,*active,0,0);});
        rejects([&]{db.credit_replay_spawn(account,role,*active,0,3);});
        rejects([&]{db.credit_replay_spawn(account,role,*active,3,16);});
        rejects([&]{db.credit_replay_spawn(account,role,*active,4,11);});
        require(db.replay_experience(account,role)==0,"invalid XP requests leave balance alone");
        // Stand-in values reproduce the measured R27 tail mask (0x0f),
        // without embedding raw user traffic or interpreting the four bytes.
        Bytes report(125);report[30]=1;
        for(std::size_t i=121;i<125;++i)report[i]=static_cast<byte>(i);
        auto count=fight.emitted.size();room.receive(request(seed,39,5,report));
        require(fight.emitted.size()==count,"no death before finish");
        room.receive(request(seed,37,6,Bytes(8)));count=fight.emitted.size();
        report[0]=3;room.receive(request(seed,39,7,report));
        report[0]=1;report[2]=1;room.receive(request(seed,39,8,report));
        require(fight.journal.back().find("\"object\":65537")!=std::string::npos,"preserve high half of report for diagnosis");
        report[2]=0;report[30]=2;room.receive(request(seed,39,9,report));
        report[30]=1;report.push_back(1);room.receive(request(seed,39,10,report));report.pop_back();
        require(fight.journal.back().find("\"trailing_mask\":1")!=std::string::npos,"inspect padding locations without logging raw body");
        require(!dfo115::native_prologue::solo_report(Bytes(120))&&!dfo115::native_prologue::solo_report(Bytes(136)),"reject adjacent block sizes");
        for(unsigned mask=0;mask<128;++mask){
            Bytes sample(128);sample[30]=1;sample[0]=2;
            for(unsigned i=0;i<7;++i)sample[121+i]=static_cast<byte>((mask>>i)&1u);
            auto parsed=dfo115::native_prologue::solo_report(sample);
            require(parsed&&parsed->uid().has_value()==(mask<16),"only bytes 125..127 must be zero");
        }
        require(fight.emitted.size()==count,"foreign runtime ID, high bits, count and padding rejected");
        std::uint16_t seq=11;
        Bytes step(160);step[0]=1;
        room.receive(request(seed,45,seq++,step));
        require(fight.emitted.size()==count,"no door before all three reports");
        namespace replay=dfo115::native_prologue::bootstrap;
        rejects([]{(void)replay::solo_experience(-30);});
        rejects([]{(void)replay::solo_experience(31);});
        rejects([]{(void)replay::solo_experience(510);});
        unsigned expected_xp=0;
        for(byte uid:{byte{2},byte{0},byte{1}}){
            report[0]=uid;room.receive(request(seed,39,seq++,report));
            const auto& ack=fight.emitted.at(count);const auto& notice=fight.emitted.at(count+1);
            require(ack[0]==1&&packet_id(ack)==39&&server_plain(seed,ack)==Bytes({1,0,0,0,0,0,0,0}),"ACK39");
            require(notice[0]==0&&packet_id(notice)==38&&server_plain(seed,notice)==Bytes({uid,0,0,0,0,0,255,0}),"NOTI38 uid; no items");
            expected_xp+=30;
            verify_xp(seed,fight.emitted.at(count+2),expected_xp);
            room.receive(request(seed,39,seq++,report));count+=4;
            require(fight.emitted.size()==count&&packet_id(fight.emitted.back())==39,"no repeated death or reward");
        }
        require(db.native_birth(account,role)==active&&db.native_inventory(account,role).empty(),"reports cannot grant loot or clear");
        for(auto pos:{0,1,10,159}){
            auto bad=step;bad[pos]=2;
            room.receive(request(seed,45,seq++,bad));
        }
        room.receive(request(seed,45,seq++,Bytes(144)));
        require(fight.emitted.size()==count,"invalid door cannot switch maps");
        room.receive(request(seed,45,seq++,step));
        require(fight.emitted.size()==count+2&&packet_id(fight.emitted[count])==45&&fight.emitted[count][0]==1&&
            packet_id(fight.emitted.back())==29&&fight.emitted.back()[0]==0,"ACK45 then START_MAP");
        const auto map=server_plain(seed,fight.emitted.back());
        require(map.size()==112&&map[0]==1&&!map[1]&&gr::detail::u32le(std::span(map).subspan(32,4))==53128&&map[36]==3,"second room identity");
        for(unsigned i=0;i<3;++i){
            const auto row=std::span(map).subspan(37+22*i,22);
            require(gr::detail::u32le(row.subspan(2,4))==i&&gr::detail::u16le(row.subspan(6,2))==3+i&&
                    gr::detail::u32le(row.subspan(8,4))==(i==2?62970u:62965u),"second room PVF order + unique IDs");
        }
        count+=2;
        room.receive(request(seed,45,seq++,step));
        room.receive(request(seed,39,seq++,report));
        require(fight.emitted.size()==count,"no duplicate transition or premature report");
        room.receive(request(seed,37,seq++,Bytes(16)));
        require(fight.emitted.size()==count+2&&packet_id(fight.emitted.back())==30,"second room load completed without repeated NOTI3");
        count+=2;
        room.receive(request(seed,39,seq++,report));
        require(fight.emitted.size()==count,"previous room ID does not exist in next room");
        report[0]=3;room.receive(request(seed,39,seq++,report));
        count+=3;expected_xp+=30;
        require(fight.emitted.size()==count&&packet_id(fight.emitted[count-2])==38&&db.native_birth(account,role)==active,"second room combat does not clear dungeon");
        verify_xp(seed,fight.emitted.back(),expected_xp);
        const auto finish_one=[&](byte id){
            report[0]=id;room.receive(request(seed,39,seq++,report));count+=3;
            require(fight.emitted.size()==count&&packet_id(fight.emitted[count-2])==38&&
                server_plain(seed,fight.emitted[count-2]).at(0)==id,"death matches active UID");
            expected_xp+=30;
            verify_xp(seed,fight.emitted.back(),expected_xp);
        };
        const auto request_clear=[&](std::uint16_t sequence){
            Bytes raw(13);
            raw[0]=1;raw[1]=0xdb;raw[2]=1;raw[3]=13;
            raw[11]=static_cast<byte>(sequence);raw[12]=static_cast<byte>(sequence>>8);
            raw[7]=dfo115::game_preface::checksum(std::span<const byte>(raw).subspan(11,2));
            return gr::parse_frame(raw);
        };
        auto bad_header=request_clear(seq);bad_header.raw[7]^=1;
        rejects([&]{nl::request(seed,bad_header);});
        auto extra=request_clear(seq);extra.raw.resize(21);extra.raw[3]=21;
        rejects([&]{nl::request(seed,gr::parse_frame(extra.raw));});
        finish_one(5);finish_one(4);
        room.receive(request_clear(seq++));
        require(fight.emitted.size()==count,"not in the boss room");
        step[0]=3;room.receive(request(seed,45,seq++,step));
        require(count==fight.emitted.size(),"cannot skip a room");
        constexpr std::array<std::array<unsigned,5>,2> templates{{
            {62969,62969,62969,62972,62972},{62971,62965,62966,62967,62968}
        }};
        for(byte x:{byte{2},byte{3}}){
            step[0]=x;room.receive(request(seed,45,seq++,step));count+=2;
            require(fight.emitted.size()==count&&packet_id(fight.emitted[count-2])==45&&
                    packet_id(fight.emitted.back())==29,"legal right exit");
            const auto nextmap=server_plain(seed,fight.emitted.back());
            require(nextmap.size()==152&&nextmap[0]==x&&nextmap[1]==0&&nextmap[36]==5&&
                    gr::detail::u32le(std::span(nextmap).subspan(32,4))==53127u+x,"five-monster map");
            const byte first=x==2?6:11;
            for(unsigned i=0;i<5;++i){
                const auto row=std::span(nextmap).subspan(37+22*i,22);
                require(gr::detail::u32le(row.subspan(2,4))==i&&gr::detail::u16le(row.subspan(6,2))==first+i&&
                        gr::detail::u32le(row.subspan(8,4))==templates[x-2][i],"five rows in PVF order");
            }
            room.receive(request(seed,37,seq++,Bytes(16)));count+=2;
            room.receive(request(seed,39,seq++,report));
            require(fight.emitted.size()==count&&packet_id(fight.emitted.back())==30,"reject late prior-room UID");
            for(unsigned i=0;i<4;++i)finish_one(static_cast<byte>(first+i));
            room.receive(request_clear(seq++));
            require(fight.emitted.size()==count,"premature CMD475 ignored");
            step[0]=static_cast<byte>(x+1);room.receive(request(seed,45,seq++,step));
            require(fight.emitted.size()==count,"four deaths do not finish a five-spawn room");
            finish_one(static_cast<byte>(first+4));
        }
        step[0]=4;room.receive(request(seed,45,seq++,step));
        require(fight.emitted.size()==count&&room.replay_phase()=="noti30_sent","no implicit clear");
        room.receive(request_clear(seq++));++count;
        require(fight.emitted.size()==count&&fight.emitted.back()[0]==0&&packet_id(fight.emitted.back())==31&&
                server_plain(seed,fight.emitted.back())==Bytes(16)&&room.replay_phase()=="noti31_sent","single NOTI31");
        room.receive(request_clear(seq++));
        Bytes destination(21);destination[0]=38;destination[8]=1;destination[10]=2;
        room.receive(request(seed,36,seq++,destination));
        room.receive(request(seed,42,seq++,Bytes{}));
        room.receive(request(seed,46,seq++,Bytes(112)));
        require(fight.emitted.size()==count&&room.replay_phase()=="noti31_sent"&&
                db.native_birth(account,role)==active&&db.native_position(account,role)->x==1096,
                "no early town or short result");
        room.receive(request(seed,46,seq++,Bytes(128)));
        const auto done=db.native_birth(account,role);
        require(done&&done->stage==dfo::NativeBirth::Stage::Completed&&done->revision==active->revision+1&&
                done->clear_event_id=="clear-7115-"+active->attempt_id,"verified instance committed before return");
        const auto saved_revision=db.native_position(account,role)->revision;
        {
            // Reopen before ACK42/ACK36. Losing the return connection cannot
            // strand a committed role in the tutorial or grant a second clear.
            dfo::Store viewer(path);
            require(viewer.native_birth(account,role)==done&&viewer.native_position(account,role)->x==1677&&
                    viewer.native_position(account,role)->y==222,"atomic commit before return packets");
            Captured after;ns::NativeSession retry(viewer,seed,sink(after),log(after),r);
            authenticate(retry,seed,"replay22","Replay-Test-password9");
            retry.receive(request(seed,4,2,select_slot(0)));retry.complete_entry();
            const auto n_after=after.emitted.size();
            retry.receive(request(seed,15,3,gate));retry.receive(request(seed,16,4,chosen));
            require(!retry.pending_replay_room()&&retry.replay_phase()=="noti24_sent"&&
                    after.emitted.size()==n_after&&viewer.native_birth(account,role)==done,"no dungeon after clear");
        }
        room.receive(request(seed,46,seq++,Bytes(128)));
        room.receive(request(seed,42,seq++,Bytes{1}));
        require(fight.emitted.size()==count&&room.replay_phase()=="cmd46_received","no result ack or long return");
        room.receive(request(seed,42,seq++,Bytes{}));count+=2;
        room.receive(request(seed,42,seq++,Bytes{}));
        require(fight.emitted.size()==count&&
                packet_id(fight.emitted[count-2])==42&&fight.emitted[count-2][0]==1&&
                server_plain(seed,fight.emitted[count-2])[0]==1&&
                packet_id(fight.emitted.back())==3&&fight.emitted.back()[0]==0,"ACK42 followed by town NOTI3");
        {
            const auto town_state=server_plain(seed,fight.emitted.back());
            require(town_state[0]==1&&gr::detail::u16le(std::span(town_state).subspan(1,2))==role&&
                    town_state[3]==0,"NOTI3 resets CharacterInfo+0x2c to town state 0");
        }
        destination[4]=1;room.receive(request(seed,36,seq++,destination));destination[4]=0;
        destination[0]=39;room.receive(request(seed,36,seq++,destination));destination[0]=38;
        destination.push_back(1);room.receive(request(seed,36,seq++,destination));destination.pop_back();
        require(fight.emitted.size()==count,"wrong return location or trailing data");
        room.receive(request(seed,36,seq++,destination));count+=3;
        room.receive(request(seed,36,seq++,destination));
        require(fight.emitted.size()==count&&room.replay_phase()=="noti24_sent"&&
                packet_id(fight.emitted[count-3])==36&&fight.emitted[count-3][0]==1&&
                server_plain(seed,fight.emitted[count-3])[0]==1&&
                packet_id(fight.emitted[count-2])==23&&fight.emitted[count-2][0]==0&&
                packet_id(fight.emitted.back())==24&&fight.emitted.back()[0]==0,"single ACK36, NOTI23 and NOTI24");
        {
            const auto ua=server_plain(seed,fight.emitted[count-2]);
            require(ua.size()==16&&gr::detail::u16le(std::span(ua).subspan(0,2))==role&&
                    ua[2]==38&&ua[6]==0&&gr::detail::u16le(std::span(ua).subspan(10,2))==1677&&
                    gr::detail::u16le(std::span(ua).subspan(12,2))==222&&ua[14]==0&&ua[15]==1,
                    "NOTI23 user_area matches server-owned destination");
        }
        const auto town=server_plain(seed,fight.emitted.back());
        require(town.size()==20&&town[0]==38&&town[4]==0&&
                gr::detail::u16le(std::span(town).subspan(10,2))==role&&
                gr::detail::u16le(std::span(town).subspan(12,2))==1677&&
                gr::detail::u16le(std::span(town).subspan(14,2))==222,"server-owned destination");
        require(fight.emitted.size()==count&&db.native_birth(account,role)==done&&
                db.native_position(account,role)->x==1677&&db.native_position(account,role)->y==222&&
                db.native_position(account,role)->revision==saved_revision&&
                db.native_inventory(account,role).empty(),"duplicate result and return do not grant loot or teleport");
        require(expected_xp==480&&db.replay_experience(account,role)==480,"16 base awards");
        rejects([&]{db.begin_native_birth(account,role,"test-newer-attempt",done->revision);});
        rejects([&]{db.credit_replay_spawn(account,role,*active,0,1);});
        room.receive(request(seed,39,seq++,report));
        require(fight.emitted.size()==count,"stale room denied");
        auto invalid=request(seed,39,seq,report);invalid.raw[7]^=1;
        rejects([&]{room.receive(invalid);});
        require(room.closed()&&fight.emitted.size()==count,"bad CMD39 checksum closes without reply");
    }
    { // Reopen the DB through a new Store and inspect the actual roster selection frame.
        dfo::Store db(path);Captured c;auto r=scenario();r.observe_slayer_prologue=true;r.replay_saved_slayer=true;
        ns::NativeSession restored(db,seed,sink(c),log(c),r);
        authenticate(restored,seed,"replay22","Replay-Test-password9");
        const auto before=c.emitted.size();
        restored.receive(request(seed,4,2,select_slot(0)));
        verify_selection(seed,c.emitted.at(before+3),*restored.selected_role(),480);
        verify_skills(seed,c.emitted.at(before+5),true);
        const auto home=server_plain(seed,c.emitted.at(before+6));
        require(packet_id(c.emitted.at(before+6))==24&&restored.replay_phase()=="noti24_sent"&&
                gr::detail::u16le(std::span(home).subspan(12,2))==1677&&gr::detail::u16le(std::span(home).subspan(14,2))==222,
                "completed connection restored town");

    }
    { // R56: mid-tutorial abandon (CMD42 + CMD36 during FinishSent) resets NOTI3
      // state=0 and sends NOTI23+NOTI24 to the saved town point without marking clear.
        auto abandon_path=path;abandon_path+=L".r56-abandon";
        if(std::filesystem::exists(abandon_path))throw std::runtime_error("need a fresh abandon database");
        {
            dfo::Store db(abandon_path);db.enable_native_state();
            const auto account=db.register_account("replay22","Replay-Test-password9");
            const auto role=db.create_native_prologue_role(account,"LabSlayer9",7115);
            db.save_native_position(account,role,38,0,1096,207);
            auto r=scenario();r.observe_slayer_prologue=true;r.replay_saved_slayer=true;
            Captured c;ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            std::uint16_t seq=2;
            conn.receive(request(seed,4,seq++,select_slot(0)));conn.complete_entry();
            Bytes gate{0xcb,0x1b,0,0};
            Bytes chosen(26,0);chosen[0]=0xcb;chosen[1]=0x1b;chosen[8]=0xff;chosen[9]=0xff;
            conn.receive(request(seed,15,seq++,gate));
            conn.receive(request(seed,16,seq++,chosen));
            const auto active=db.native_birth(account,role);
            require(active&&conn.release_checked_replay_room(role,active->revision),"R56 release room 0");
            conn.receive(request(seed,37,seq++,Bytes(16,0)));
            require(conn.replay_phase()=="noti30_sent","R56 in room 0");
            const auto before42=c.emitted.size();
            conn.receive(request(seed,42,seq++,Bytes{}));
            require(c.emitted.size()==before42+2&&conn.replay_phase()=="ack42_abandon_sent"&&
                    packet_id(c.emitted[before42])==42&&c.emitted[before42][0]==1&&
                    packet_id(c.emitted[before42+1])==3&&c.emitted[before42+1][0]==0&&
                    server_plain(seed,c.emitted[before42+1])[3]==0,"R56 abandon emits ACK42 and town NOTI3(0)");
            Bytes dest(21);dest[0]=38;
            const auto before36=c.emitted.size();
            conn.receive(request(seed,36,seq++,dest));
            require(c.emitted.size()==before36+3&&conn.replay_phase()=="noti24_sent"&&
                    packet_id(c.emitted[before36])==36&&c.emitted[before36][0]==1&&
                    packet_id(c.emitted[before36+1])==23&&c.emitted[before36+1][0]==0&&
                    packet_id(c.emitted[before36+2])==24&&c.emitted[before36+2][0]==0,"R56 abandon emits ACK36+NOTI23+NOTI24");
            const auto ua=server_plain(seed,c.emitted[before36+1]);
            require(ua.size()==16&&gr::detail::u16le(std::span(ua).subspan(10,2))==1096&&
                    gr::detail::u16le(std::span(ua).subspan(12,2))==207,"R56 abandon NOTI23 uses saved town coords");
            const auto still=db.native_birth(account,role);
            require(still&&still->stage==dfo::NativeBirth::Stage::Begun,"R56 abandon does not forge prologue clear");
        }
        std::filesystem::remove(abandon_path);
    }
    { // Failure delivering the XP snapshot must not strand or duplicate a committed receipt.
        auto fault_path=path;fault_path+=L".xp-fault";
        if(std::filesystem::exists(fault_path))throw std::runtime_error("need a fresh XP fault database");
        dfo::Store db(fault_path);db.enable_native_state();
        const auto account=db.register_account("replay22","Replay-Test-password9");
        const auto role=db.create_native_prologue_role(account,"LabSlayer9",7115);
        db.save_native_position(account,role,38,0,1096,207);
        auto r=scenario();r.observe_slayer_prologue=true;r.replay_saved_slayer=true;
        dfo::Store observer(fault_path);
        for(int pass=0;pass<2;++pass){
            Captured c;bool during_death=false,committed_before_ack=false,failed_xp=false;
            ns::NativeSession conn(db,seed,[&](auto frame){
                if(during_death&&frame[0]==1&&frame[1]==39)
                    committed_before_ack=observer.replay_experience(account,role)==30;
                if(during_death&&pass==0&&frame[0]==0&&frame[1]==37){
                    failed_xp=true;throw std::runtime_error("simulated XP write failure");
                }
                c.emitted.emplace_back(frame.begin(),frame.end());
            },log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            const auto before=c.emitted.size();
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            verify_selection(seed,c.emitted.at(before+3),role,pass==0?0u:30u);
            verify_skills(seed,c.emitted.at(before+5),true,Bars{Bar{static_cast<unsigned>(pass),2},Bar{}});
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,3,Bytes{0xcb,0x1b,0,0}));conn.receive(request(seed,16,4,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(role,pending->revision),"XP test binding");
            conn.receive(request(seed,37,5,Bytes(16)));
            if(pass==1)verify_xp(seed,c.emitted.back(),30);
            const auto initial=c.emitted.size();
            const Bytes change{0,0,1,255,255,255,255,1,2,3,4,0,0,0,0,0}; // synthetic nonzero suffix
            if(pass==0){
                Bytes invalid=change;invalid[3]=0;
                conn.receive(request(seed,28,6,invalid));
                require(c.emitted.size()==initial&&observer.replay_slots(account,role)==Bars{},"invalid marker");
                conn.receive(request(seed,28,7,change));
                require(c.emitted.size()==initial+1&&observer.replay_slots(account,role)==Bars{Bar{1,2},Bar{}},"S slot saved separately");
                Bytes ok{1,0,0,1};ok.resize(16);
                require(c.emitted.back()[0]==1&&packet_id(c.emitted.back())==28&&server_plain(seed,c.emitted.back())==ok,"ACK28 body");
                conn.receive(request(seed,28,8,change));
                require(c.emitted.size()==initial+1,"stale source");
                auto active=*db.native_birth(account,role);
                require(!db.move_replay_skill(account,role,active,2,1,0,Bar{1,2}),"unknown bank");
                require(!db.move_replay_skill(account,role,active,0,1,14,Bar{1,2}),"unknown slot");
                require(!db.move_replay_skill(account,role,active,0,1,1,Bar{1,2}),"no-op");
                ++active.revision;
                require(!db.move_replay_skill(account,role,active,0,1,0,Bar{1,2}),"stale attempt");
            }else{
                conn.receive(request(seed,28,6,Bytes{0,1,0,255,255,255,255}));
                require(c.emitted.size()==initial+1&&observer.replay_slots(account,role)==Bars{},"reverse S to A");
            }
            Bytes report(125);report[30]=1;during_death=true;
            const auto n=c.emitted.size();
            if(pass==0){
                rejects([&]{conn.receive(request(seed,39,9,report));});
                require(failed_xp&&conn.closed(),"XP transport failure closes session");
            }else conn.receive(request(seed,39,7,report));
            require(committed_before_ack&&c.emitted.size()==n+2&&packet_id(c.emitted.back())==38&&
                    observer.replay_experience(account,role)==30,"reconnect: visible death, no repeated XP");
        }
    }
    // Independent expected permutation, including empties and both directions.
    for(unsigned i=0;i<14;++i)for(unsigned j=0;j<14;++j)if(i!=j){
        for(unsigned a=0;a<=14;++a)for(unsigned b=0;b<=14;++b){
            Bar before{i,j},after=before;
            const bool ok=a<14&&b<14&&a!=b&&(a==i||a==j);
            require(after.move(a,b)==ok,"14-slot acceptance");
            if(!ok){require(after==before,"no rejected mutation");continue;}
            for(unsigned k=0;k<14;++k){
                const unsigned origin=k==a?b:k==b?a:k;
                const unsigned id=origin==i?46u:origin==j?5u:0u;
                require(after.skill(k)==id,"14-slot layout");
            }
            require(after.move(b,a)&&after==before,"reverse movement");
        }
    }
    {
        auto p=path;p+=L".bar";
        if(std::filesystem::exists(p))throw std::runtime_error("bar test requires fresh path");
        std::int64_t owner=0,actor=0;
        {
            dfo::Store db(p);db.enable_native_state();
            owner=db.register_account("replay22","Replay-Test-password9");
            actor=db.create_native_prologue_role(owner,"LabSlayer9",7115);
            db.save_native_position(owner,actor,38,0,1096,207);
        }
        bar_fixture_sql(p,"CREATE TABLE replay_7115_upper(role INTEGER,bank INTEGER,slot INTEGER,PRIMARY KEY(role,bank));"
                          "INSERT INTO replay_7115_upper SELECT id,0,1 FROM characters WHERE name='LabSlayer9';");
        auto r=scenario();r.observe_slayer_prologue=true;r.replay_saved_slayer=true;
        const Bars legacy{Bar{1,2},Bar{}},swapped{Bar{2,1},Bar{}};
        const Bars final_layout{Bar{2,7},Bar{13,2}};
        {
            dfo::Store db(p),observer(p);
            require(observer.replay_slots(owner,actor)==legacy,"R36b legacy S, new D");
            rejects([&]{observer.replay_slots(owner+1,actor);});
            Captured c;unsigned acks=0;
            ns::NativeSession conn(db,seed,[&](auto frame){
                if(frame[0]==1&&frame[1]==28){
                    ++acks;
                    const auto saved=observer.replay_slots(owner,actor);
                    if(acks==1)require(saved==swapped,"swap persisted before ACK");
                    if(acks==3){
                        require(saved==final_layout,"both trees committed before third ACK");
                        throw std::runtime_error("simulated shortcut ACK failure");
                    }
                }
                c.emitted.emplace_back(frame.begin(),frame.end());
            },log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            const auto before=c.emitted.size();
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            verify_skills(seed,c.emitted.at(before+5),true,legacy);
            const Bytes swap{0,1,2,255,255,255,255,1,2,3,4};
            conn.receive(request(seed,28,3,swap));
            require(acks==0&&observer.replay_slots(owner,actor)==legacy,"unloaded room rejected");
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,4,Bytes{0xcb,0x1b,0,0}));conn.receive(request(seed,16,5,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"bar room binding");
            conn.receive(request(seed,37,6,Bytes(16)));
            conn.receive(request(seed,28,7,swap));
            Bytes ok{1,0,1,2};ok.resize(16);
            require(acks==1&&server_plain(seed,c.emitted.back())==ok,"occupied swap ACK28");
            const auto birth=*db.native_birth(owner,actor);
            require(!db.move_replay_skill(owner,actor,birth,0,1,2,legacy[0]),"outdated bar is stale");
            conn.receive(request(seed,28,8,Bytes{0,1,7,255,255,255,255}));
            require(acks==2&&observer.replay_slots(owner,actor)[0]==Bar{2,7},"upper-row move");
            conn.receive(request(seed,28,9,Bytes{0,1,2,255,255,255,255}));
            conn.receive(request(seed,28,10,Bytes{0,2,14,255,255,255,255}));
            require(acks==2,"empty source and out-of-range slot rejected");
            rejects([&]{conn.receive(request(seed,28,11,Bytes{1,0,13,255,255,255,255}));});
            require(acks==3&&conn.closed()&&observer.replay_slots(owner,actor)==final_layout,"lost ACK recovery");
        }
        {
            dfo::Store db(p);Captured c;
            ns::NativeSession restored(db,seed,sink(c),log(c),r);
            authenticate(restored,seed,"replay22","Replay-Test-password9");
            const auto before=c.emitted.size();
            restored.receive(request(seed,4,2,select_slot(0)));
            verify_skills(seed,c.emitted.at(before+5),true,final_layout);
            bar_fixture_sql(p,"CREATE TRIGGER abort_swap AFTER UPDATE ON replay_7115_bar "
                              "BEGIN SELECT RAISE(ABORT,'simulated bar write failure'); END;");
            const auto birth=*db.native_birth(owner,actor);
            rejects([&]{db.move_replay_skill(owner,actor,birth,0,2,7,final_layout[0]);});
            require(db.replay_slots(owner,actor)==final_layout,"failed swap rolled back");
        }
    }
    for(const bool initially_worn:{false,true}){
        namespace lv=dfo115::native_prologue::bootstrap;
        static_assert(lv::replay_level(999)==1 && lv::replay_level(1000)==2 && lv::replay_level(2034)==2);
        namespace prog=dfo115::native_progression;
        namespace base=dfo115::native_baseline;
        static_assert(lv::replay_level(2035)==3&&lv::replay_level(3315)==4);
        static_assert(prog::from_total(1080).within==80&&prog::from_total(1080).required==1035);
        static_assert(prog::from_total(19472548).level==40);
        rejects([]{(void)lv::replay_level(-1);});
        rejects([]{(void)lv::replay_level(19472549);});
        rejects([]{(void)base::slayer_unadvanced_stats(0);});
        rejects([]{(void)base::slayer_unadvanced_stats(116);});
        for(unsigned i=0;i<prog::thresholds.size();++i){
            const auto t=prog::thresholds[i];
            require(lv::replay_level(t-1)==i+1,"threshold just below");
            if(i+1<prog::thresholds.size())require(lv::replay_level(t)==i+2,"threshold exact");
        }
        require(dfo115::native_stats::packed(base::slayer_unadvanced_stats(1))==
                dfo115::native_stats::packed(base::slayer_level1_stats()),"Lv1 unchanged");
        const auto third=base::slayer_unadvanced_stats(3);
        require(third.hp==6300&&third.mp==5500&&third.core[0]==1131&&third.core[3]==1089,"no per-level rounding");
        const auto naked=dfo115::native_item_effects::slayer_town_fixture(2,false);
        const auto coat=dfo115::native_item_effects::slayer_town_fixture(2,true);
        require(naked.vitality==107&&naked.physical_defense==535&&naked.maxima.hp==1520&&
                coat.vitality==108&&coat.physical_defense==577&&coat.maxima.hp==1532&&
                coat.spirit==103&&coat.magical_defense==515&&coat.maxima.mp==1319,"Lv2 coat projection");
        rejects([]{(void)lv::solo_experience(1410);});
        require(lv::solo_experience(1380)[0]==2,"max QA balance");
        auto p=path;p+=(initially_worn?L".level-worn":L".level");
        if(std::filesystem::exists(p))throw std::runtime_error("level test requires fresh copy");
        std::int64_t owner=0,actor=0;
        {
            dfo::Store db(p);db.enable_native_state();
            owner=db.register_account("replay22","Replay-Test-password9");
            actor=db.create_native_prologue_role(owner,"LabSlayer9",7115);
            db.save_native_position(owner,actor,38,0,1096,207);
        }
        bar_fixture_sql(p,
            "CREATE TABLE replay_7115_bar(role INTEGER,bank INTEGER,upper_slot INTEGER,hard_slot INTEGER,PRIMARY KEY(role,bank));"
            "INSERT INTO replay_7115_bar VALUES(1,0,2,7);"
            "CREATE TABLE replay_7115_xp(role INTEGER,slot INTEGER,revision INTEGER,amount INTEGER,PRIMARY KEY(role,slot));"
            "INSERT INTO replay_7115_xp VALUES(1,0,1,30),(1,1,1,30),(1,2,1,30);"
            "CREATE TABLE replay_7115_seed(role INTEGER PRIMARY KEY,amount INTEGER,label TEXT);"
            "INSERT INTO replay_7115_seed VALUES(1,901,'r38-level-test');");
        {
            dfo::Store db(p);
            rejects([&]{(void)db.replay_experience(owner,actor);});
        }
        bar_fixture_sql(p,"UPDATE replay_7115_seed SET amount=900;");
        if(initially_worn){
            dfo::Store db(p);
            db.put_native_inventory(owner,actor,9,10400,0,60);
            db.equip_native_coat(owner,actor,9);
        }
        auto r=scenario();r.observe_slayer_prologue=true;r.replay_saved_slayer=true;
        // R53: Lv.1 first room, real threshold crossed *after* a room transition.
        if(initially_worn){
            auto copy=p;copy+=L".growth53";
            require(!std::filesystem::exists(p.wstring()+L"-wal")&&
                    !std::filesystem::exists(p.wstring()+L"-journal")&&
                    std::filesystem::copy_file(p,copy),"R53 closed 990 fixture");
            auto live=r;
            std::int64_t at=100000;
            live.r41_clock=[&](){return at;};
            live.replay_rates=dfo::ReplayRates{0,dfo115::room_events::coated_lv2_mp_per_min,0};
            live.sync_replay=live.map_health=live.battle_tick_log=live.fresh_actors=true;
            dfo::Store db(copy),observer(copy);
            auto read=[&](){return observer.native_vitals(owner,actor);};
            Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),live);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            std::uint16_t seq=3;
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,seq++,Bytes{0xcb,0x1b,0,0}));
            conn.receive(request(seed,16,seq++,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"R53 first room");
            auto load=[&](){conn.receive(request(seed,37,seq++,Bytes(16)));};
            auto defeat=[&](byte uid){
                Bytes report(125);report[0]=uid;report[30]=1;
                conn.receive(request(seed,39,seq++,report));
            };
            auto door=[&](byte x,unsigned hp){
                Bytes step(160);step[0]=x;step[63]=static_cast<byte>(hp);step[64]=static_cast<byte>(hp>>8);
                conn.receive(request(seed,45,seq++,step));
                at+=45000;load();
            };
            load();defeat(0);defeat(1);defeat(2);door(1,1309);
            auto logged54=[&](std::string_view what){
                return std::count_if(c.journal.begin(),c.journal.end(),[&](const auto& line){
                    return line.find(what)!=std::string::npos;
                });
            };
            require(logged54("r54_l1_door_hp")==1&&logged54("r54_l1_carry_hp")==1,
                    "R54 missing Lv1 door HP or room carry");
            require(logged54("r45b_resolved_hit")==0&&logged54("r46_map_hp")==0,
                    "R54 checkpoint is neither hit nor Lv2");
            require(!read()&&observer.replay_experience(owner,actor)==990,"R53 no early Lv2 clock");
            defeat(3);
            require(observer.replay_experience(owner,actor)==1020,"R53 threshold");
            const auto entered=read();
            defeat(3);require(entered==read(),"R53 duplicate death touched vitals");
            Bytes ghost{0,5,0,112,23,0x33,0x44,0,1,0,0,5,3,9,0x44,3};
            conn.receive(request(seed,38,seq++,ghost));
            const auto paid=read();
            at+=400;
            defeat(4);defeat(5);
            at+=600;door(2,1516);
            require(entered&&entered->revision==1&&entered->hp==1532&&entered->mp==1319,"R53 missing level actor");
            require(paid&&paid->hp==1532&&paid->mp==1300,"R53 no immediate skill debit");
            auto v=read().value();
            require(v.hp==1516&&v.mp==1300&&v.revision==3,"R53 no heal or free MP on entry");
            at+=428;conn.settle_due();require(read()==v,"R53 no early point");
            ++at;conn.settle_due();
            require(read()->hp==1516&&read()->mp==1301,"R53 fractional recovery across loaded rooms");
        }
        for(unsigned pass=0;pass<2;++pass){
            const unsigned balance=pass?1020u:990u;
            const byte expected_level=pass?byte{2}:byte{1};
            dfo::Store db(p),observer(p);
            require(db.replay_experience(owner,actor)==static_cast<int>(balance),"derived replay balance on open");
            rejects([&]{(void)db.replay_experience(owner+1,actor);});
            Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,8,2,Bytes{255,255,2}));
            const auto list=server_plain(seed,c.emitted.back());
            constexpr auto name_size=sizeof("LabSlayer9")-1;
            require(list.at(15+2+4+name_size+3)==expected_level,"Lv on roster");
            const auto before=c.emitted.size();
            conn.receive(request(seed,4,3,select_slot(0)));conn.complete_entry();
            require(server_plain(seed,c.emitted.at(before+2)).at(173+name_size)==expected_level,"Lv on actor");
            verify_selection(seed,c.emitted.at(before+3),actor,balance);
            verify_skills(seed,c.emitted.at(before+5),true,Bars{Bar{2,7},Bar{}},expected_level);
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,4,Bytes{0xcb,0x1b,0,0}));conn.receive(request(seed,16,5,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"level room binding");
            conn.receive(request(seed,37,6,Bytes(16)));
            verify_xp(seed,c.emitted.back(),balance,expected_level);
            std::uint16_t seq=7;
            Bytes report(125);report[30]=1;
            for(byte uid=0;uid<3;++uid){
                const auto size=c.emitted.size();
                report[0]=uid;conn.receive(request(seed,39,seq++,report));
                require(c.emitted.size()==size+2&&packet_id(c.emitted.back())==38,"prior credit never pays twice");
            }
            Bytes step(160);step[0]=1;
            conn.receive(request(seed,45,seq++,step));
            conn.receive(request(seed,37,seq++,Bytes(16)));
            report[0]=3;
            const auto gearBefore=observer.equipment(owner,actor);
            const auto bagBefore=observer.native_inventory(owner,actor);
            const auto effectStart=c.emitted.size();
            conn.receive(request(seed,39,seq++,report));
            require(observer.replay_experience(owner,actor)==1020,"one effective award across restarts");
            if(!pass){
                require(c.emitted.size()==effectStart+(initially_worn?6u:5u),"growth refresh missing or extra worn slot update");
                require(packet_id(c.emitted.at(effectStart))==39&&packet_id(c.emitted.at(effectStart+1))==38,"death frames precede growth");
                verify_xp(seed,c.emitted.at(effectStart+2),1020,2);
                verify_selection(seed,c.emitted.at(effectStart+3),actor,1020);
                verify_skills(seed,c.emitted.at(effectStart+4),true,Bars{Bar{2,7},Bar{}},2);
                if(initially_worn){
                    const auto& login=c.emitted.at(before+7);
                    const auto& last=c.emitted.back();
                    require(packet_id(login)==14&&packet_id(last)==14&&
                        server_plain(seed,last)==server_plain(seed,login),"same worn slot as login; no bag grant");
                }
            }
            else require(packet_id(c.emitted.back())==38,"restored award not repeated");
            conn.receive(request(seed,39,seq++,report));
            require(packet_id(c.emitted.back())==39&&observer.replay_experience(owner,actor)==1020,"duplicate ignored");
            require(observer.equipment(owner,actor)==gearBefore&&observer.native_inventory(owner,actor)==bagBefore,
                    "no write to gear or bag on crossing or duplicate");
            unsigned refresh=0;
            for(const auto& event:c.journal)if(event.find("replay_growth_sent")!=std::string::npos)++refresh;
            require(refresh==(pass?0u:1u),"no duplicate level-up sheet or skill refresh");
            unsigned crossed=0;
            for(const auto& event:c.journal)if(event.find("replay_level_up")!=std::string::npos)++crossed;
            require(crossed==(pass?0u:1u),"threshold once");
        }
        // Independent DB only: match all six earned rows in the R38 snapshot.
        bar_fixture_sql(p,"INSERT INTO replay_7115_xp VALUES(1,4,2,30),(1,5,2,30);");
        if(!initially_worn){
            dfo::Store db(p);
            db.put_native_inventory(owner,actor,9,10400,0,60);
            db.equip_native_coat(owner,actor,9);
        }
        for(int pass=0;pass<2;++pass){
            dfo::Store db(p);Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            const auto before=c.emitted.size();
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            verify_selection(seed,c.emitted.at(before+3),actor,1080);
            verify_skills(seed,c.emitted.at(before+5),true,Bars{Bar{2,7},Bar{}},2);
            require(packet_id(c.emitted.at(before+7))==14,"restore one worn coat");
            if(!pass){
                conn.receive(request(seed,19,3,coat_request(false,9)));
                require(c.journal.back().find("\"hp_max\":1520")!=std::string::npos,"Lv2 unwear baseline");
                conn.receive(request(seed,19,4,coat_request(true)));
                require(c.journal.back().find("\"hp_max\":1532")!=std::string::npos,"Lv2 wear once");
            }
            require(db.replay_experience(owner,actor)==1080&&db.equipment(owner,actor).size()==1,"no replay grant or gear duplication");
        }
        if(!initially_worn)continue;
        // Separate level-worn DB, deterministic time and no real client.
        std::int64_t now=10000;
        r.r41_clock=[&](){return now;};
        {dfo::Store db(p);db.put_native_inventory(owner,actor,67,1000,2,0);}
        for(int round=0;round<2;++round){
            dfo::Store db(p),observer(p);
            Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            std::uint16_t seq=3;
            auto use=[&](byte marker,bool accepted){
                Bytes req{67,0,0,marker,0,0,0,0xe8,3,0,0,0,0,0,0};
                const auto count=c.emitted.size();
                require(conn.receive(request(seed,44,seq++,req)),"berry request kept connection");
                if(!accepted){require(c.emitted.size()==count,"no ACK on refusal");return;}
                auto expected=dfo115::native_inventory_use::success_ack(
                    dfo115::native_inventory_use::decode_exact(req));
                expected.resize(16);
                require(c.emitted.size()==count+1&&packet_id(c.emitted.back())==44&&
                    server_plain(seed,c.emitted.back())==expected,"berry ACK body");
            };
            use(1,false);
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,seq++,Bytes{0xcb,0x1b,0,0}));conn.receive(request(seed,16,seq++,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"berry room");
            use(2,false);
            conn.receive(request(seed,37,seq++,Bytes(16)));
            auto hp=[&](){return observer.native_vitals(owner,actor).value();};
            auto items=[&](){return observer.native_inventory(owner,actor);};
            const auto birth=db.native_birth(owner,actor).value();
            require(hp().hp_max==1532&&hp().mp_max==1319,"init using Lv2 gear projection");
            if(round==0){
                now=11000;conn.settle_due();
                use(3,false);
                require(c.journal.back().find("full_hp")!=std::string::npos&&items().front().data==2,"full HP");
                auto rev=hp().revision;
                require(!conn.observe_qa_hp(actor,pending->revision+1,0,rev,1440,1532)&&
                    !conn.observe_qa_hp(actor,pending->revision,0,rev,1440,1520),"wrong attempt and max");
                require(conn.observe_qa_hp(actor,pending->revision,0,rev,1440,1532)&&hp().hp==1440,"checked observed loss");
                rejects([&]{(void)db.damage_replay_actor(owner,actor,birth,rev,92,now);});
                rejects([&]{(void)db.damage_replay_actor(owner+1,actor,birth,hp().revision,3,now);});
                require(hp().hp==1440,"stale or foreign damage ignored");
                use(4,true);
                require(items().size()==1&&items().front().data==1&&hp().hp==1440,"committed once before heal");
                use(4,false);require(c.journal.back().find("duplicate")!=std::string::npos,"duplicate without second ACK");
                now=11500;
                require(db.refresh_native_recovery(owner,actor,now).hp==1470,"half of 60");
                use(5,false);
                now=12100; // leave first recovery unfinished on disconnect
            }else{
                require(hp().hp==1500&&items().size()==1&&items().front().data==1,"reopen recovers once");
                now=20999;conn.settle_due();use(6,false);
                require(c.journal.back().find("cooldown_active")!=std::string::npos,"one ms before expiry");
                now=21000;use(7,true);
                require(items().empty(),"last berry removed");
                now=22000;conn.settle_due();conn.settle_due();
                require(hp().hp==1532&&hp().mp==1319,"recovery capped without affecting MP");
                require(db.damage_replay_actor(owner,actor,birth,hp().revision,12,now).hp==1520,"second hit");
                require(db.refresh_native_recovery(owner,actor,now+50).hp==1520,"wasted HP never credited later");
            }
            require(db.replay_experience(owner,actor)==1080&&db.equipment(owner,actor).size()==1,"berry no XP or gear side effect");
        }
        // QA observations must not mutate health, inventory, skills or progression.
        {
            now=30000;
            r.observe_desktop_vitals=true;
            dfo::Store db(p),observer(p);
            Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            std::uint16_t seq=3;
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,seq++,Bytes{0xcb,0x1b,0,0}));conn.receive(request(seed,16,seq++,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"QA room");
            require(!conn.qa_scope(),"no telemetry during room entry");
            conn.receive(request(seed,37,seq++,Bytes(16)));
            require(!conn.qa_scope(),"no samples during initial recovery");
            now+=1100;conn.settle_due();
            const auto scope=conn.qa_scope();
            require(scope.has_value()&&scope->room==0,"QA confined to loaded first room");
            const auto before=observer.native_vitals(owner,actor).value();
            const auto out=c.emitted.size(),entries=c.journal.size();
            auto sample=[&](int h,int m){now+=90;return conn.sample_qa(*scope,now,h,1532,m,1319);};
            auto other=*scope;++other.attempt;
            require(!conn.sample_qa(other,now,1520,1532,1319,1319),"reject stale attempt");
            other=*scope;++other.room;
            require(!conn.sample_qa(other,now,1520,1532,1319,1319),"reject unrelated room");
            require(!conn.sample_qa(*scope,now-501,1520,1532,1319,1319)&&
                !conn.sample_qa(*scope,now+1,1520,1532,1319,1319),"reject delayed/future");
            require(!conn.sample_qa(*scope,now,1520,1520,1319,1319),"reject incorrect maxima");
            require(!sample(0,1319)&&!sample(1550,1319)&&!sample(1520,1320)&&!sample(1520,-1),"invalid readings");
            require(!sample(1520,1319)&&!conn.sample_qa(*scope,now,1520,1532,1319,1319)&&sample(1520,1319),
                "two distinct samples required");
            require(c.journal.back().find("r42_vitals_baseline")!=std::string::npos,"QA initial pair");
            require(!sample(1520,1319)&&!sample(1510,1319)&&!sample(1520,1319),"dedup and transient filtering");
            require(!sample(1520,1300)&&sample(1520,1300)&&
                c.journal.back().find("\"delta_mp\":-19")!=std::string::npos,"MP only");
            require(!sample(1513,1300)&&sample(1513,1300)&&
                c.journal.back().find("\"delta_hp\":-7")!=std::string::npos,"HP only");
            require(!sample(1520,1319)&&sample(1520,1319)&&!sample(1520,1319),"recovery and duplicate");
            require(c.journal.size()==entries+4&&c.emitted.size()==out,"only four log records; no network messages");
            require(!conn.observe_qa_hp(actor,scope->attempt,0,before.revision,1440,1532),"manual change disabled");
            const auto after=observer.native_vitals(owner,actor).value();
            require(before.hp==after.hp&&before.mp==after.mp&&before.revision==after.revision&&
                observer.replay_experience(owner,actor)==1080&&observer.equipment(owner,actor).size()==1&&
                observer.native_inventory(owner,actor).empty(),"read-only comparison");
        }
        // Explicit synthetic values: exercise the authoritative path without
        // inferring costs, packet semantics or regeneration rates from the UI.
        {
            r.observe_desktop_vitals=false;
            r.replay_rates=dfo::ReplayRates{60,120};
            r.battle_tick_log=true;
            now=60000;
            dfo::Store db(p),observer(p);
            Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            std::uint16_t seq=3;
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,seq++,Bytes{0xcb,0x1b,0,0}));conn.receive(request(seed,16,seq++,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"QA room");
            require(!conn.qa_scope(),"no telemetry during room entry");
            conn.receive(request(seed,37,seq++,Bytes(16)));
            using K=dfo::ReplayBattle::Kind;
            const auto packets=c.emitted.size();
            auto hp=[&](){return observer.native_vitals(owner,actor).value();};
            const auto baseline=hp();
            require(baseline.hp==1520&&baseline.mp==1319,"battle initial HP/MP");
            auto apply=[&](K kind,std::int64_t seq,std::int64_t amount){
                return conn.resolve_battle(pending->revision,0,{kind,seq,amount});
            };
            auto invalid=[&](auto&& f){
                try{f();}catch(const dfo::BattleRejected&){return;}
                throw std::runtime_error("unexpected battle acceptance");
            };
            invalid([&]{conn.resolve_battle(pending->revision,1,{K::Hit,1,2});});
            invalid([&]{conn.resolve_battle(pending->revision-1,0,{K::Hit,1,2});});
            invalid([&]{apply(K::Enter,0,0);});
            invalid([&]{apply(K::Cast,1,0);});
            require(!conn.observe_qa_hp(actor,pending->revision,0,baseline.revision,1400,1532),"manual disabled");
            require(apply(K::Cast,1,31).vitals.mp==1288,"trusted cost");
            invalid([&]{apply(K::Cast,1,31);});
            invalid([&]{apply(K::Hit,3,16);});
            require(apply(K::Hit,2,16).vitals.hp==1504,"trusted hit");
            now+=1000;conn.settle_due();
            require(hp().hp==1505&&hp().mp==1290,"timer updates both");
            const auto entry=c.journal.back();
            require(entry.find("r43b_db_tick")!=std::string::npos&&
                    entry.find("\"hp\":1505")!=std::string::npos&&
                    entry.find("\"mp\":1290")!=std::string::npos&&
                    entry.find("\"room\":0")!=std::string::npos,"battle log reflects stored values");
            const auto rows_before=c.journal.size();
            conn.settle_due();
            require(c.journal.size()==rows_before,"same clock no second tick");
            const auto denied=apply(K::Cast,3,1319);
            require(denied.state==dfo::BattleResult::State::InsufficientMP&&hp().mp==1290,"insufficient MP");
            invalid([&]{apply(K::Cast,3,1);});
            require(c.emitted.size()==packets,"no unverified notifications");
            conn.close();
            now+=2000;conn.settle_due();
            invalid([&]{apply(K::Hit,4,50);});
            require(hp().hp==1505&&hp().mp==1290,"no offline ticks");
        }
        {
            now+=90000;
            dfo::Store db(p),observer(p);
            Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            std::uint16_t seq=3;
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,seq++,Bytes{0xcb,0x1b,0,0}));conn.receive(request(seed,16,seq++,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"QA room");
            require(!conn.qa_scope(),"no telemetry during room entry");
            conn.receive(request(seed,37,seq++,Bytes(16)));
            const auto saved=observer.native_vitals(owner,actor).value();
            require(saved.hp==1505&&saved.mp==1290,"relogin no free heal or mana");
            require(observer.replay_experience(owner,actor)==1080&&observer.equipment(owner,actor).size()==1,"relogin profile");
        }
        {
            namespace bo=dfo115::battle_observation;
            {
            namespace re=dfo115::room_events;
            Bytes fields{0,5,0,17,0,0x55,0x11,0,1,0,0,0,0,0,0,18};
            const auto parsed45=re::cast(38,29,fields);
            require(parsed45&&parsed45->skill==5&&parsed45->value3==17&&parsed45->rank==1&&parsed45->actor==0,"unaligned word, not 1280");
            fields[1]=46;fields[3]=0;fields[15]=0xff;
            require(re::cast(38,29,fields)->skill==46&&re::cast(38,29,fields)->value3==0,"free upper");
            require(!re::cast(39,29,fields)&&!re::cast(48,29,fields)&&!re::cast(585,29,fields)&&
                !re::cast(38,21,fields)&&!re::cast(38,29,Bytes(15)),"no alternate field shape");
            fields[2]=1;
            require(re::describe(*re::cast(38,29,fields))==R"("supported":false)","unsupported skill");
            }
            require(bo::shape(38,29)&&!bo::shape(48,21)&&!bo::shape(38,21)&&!bo::shape(39,29),"only approved shape");
            require(bo::numeric_candidates(Bytes(16)).compare("[]")==0,"no zero leakage");
            bool bad_size=false;
            try{(void)bo::numeric_candidates(Bytes(8));}catch(const std::invalid_argument&){bad_size=true;}
            require(bad_size,"reject unexpected sample shape");
            r.battle_control=true;
            bool bad_rates=false;
            try{r.validate();}catch(const std::runtime_error&){bad_rates=true;}
            require(bad_rates,"no synthetic regen during control");
            r.replay_rates=dfo::ReplayRates{};
            now+=90000;
            dfo::Store db(p),observer(p);
            Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            std::uint16_t seq=3;
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,seq++,Bytes{0xcb,0x1b,0,0}));conn.receive(request(seed,16,seq++,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"QA room");
            require(!conn.qa_scope(),"no telemetry during room entry");
            const Bytes sample{0,0,0,0,0,0,0x15,5,0xff,0xff,0,0,0,0,0,0};
            conn.receive(request(seed,38,seq++,sample));
            require(c.journal.back().find("post_login_unhandled")!=std::string::npos,"before room load");
            conn.receive(request(seed,37,seq++,Bytes(16)));
            const auto initial=observer.native_vitals(owner,actor).value();
            const auto outgoing=c.emitted.size();
            conn.receive(request(seed,38,seq++,sample));
            require(c.journal.back().find("r44_checked")!=std::string::npos&&
                c.journal.back().find("\"position\":6,\"number\":1301")!=std::string::npos&&
                c.journal.back().find("65535")==std::string::npos,"numeric control only");
            conn.receive(request(seed,38,seq++,sample));
            conn.receive(request(seed,38,seq++,Bytes(8)));
            require(c.journal.back().find("r44_metadata")!=std::string::npos,"unexpected size metadata only");
            now+=30000;conn.settle_due();
            require(observer.native_vitals(owner,actor).value()==initial&&c.emitted.size()==outgoing,
                    "no control-triggered writes, recovery, or output");
        }

        // Same rate as the isolated model. Verify fractional carry, no
        // banked time at full MP, exact cap, and no false damage.
        {
            r.battle_control=false;
            r.sync_replay=true;
            r.map_health=true;
            r.battle_tick_log=true;
            static_assert(dfo115::room_events::coated_lv2_mp_per_min==42);
            r.replay_rates=dfo::ReplayRates{0,dfo115::room_events::coated_lv2_mp_per_min};
            now+=200000;
            dfo::Store db(p),observer(p);
            Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            std::uint16_t seq=3;
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,seq++,Bytes{0xcb,0x1b,0,0}));conn.receive(request(seed,16,seq++,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"sync scope");
            auto readback=[&](){return observer.native_vitals(owner,actor).value();};
            Bytes ghost{0,5,0,112,23,0x33,0x44,0,1,0,0,5,3,9,0x44,3};
            Bytes upper45{0,46,0,208,7,0x77,0x44,0,1,0,0,0,0,0,0,0};
            const auto start45=readback();
            conn.receive(request(seed,38,seq++,ghost));
            require(readback()==start45,"cast before load is not a debit");
            conn.receive(request(seed,37,seq++,Bytes(16)));
            const auto initial=readback();
            const auto outgoing=c.emitted.size();
            require(initial.mp>19&&initial.hp>20,"live fixture");
            for(const auto ix: {0u,1u,2u,3u,4u,7u,8u,9u,10u}){
                Bytes bad=ghost; bad[ix]^=1;
                conn.receive(request(seed,38,seq++,bad));
                require(readback()==initial,"invalid cast shape");
            }
            // Unsupported encodings stay unsupported. Check the same routing
            // predicate without asking the synthetic encoder to invent a wire form.
            require(!dfo115::room_events::cast(48,21,Bytes(8))&&
                    !dfo115::room_events::cast(585,53,Bytes(40)),"metadata never a cast");
            conn.receive(request(seed,38,seq++,upper45));
            require(readback()==initial&&c.emitted.size()==outgoing,"no debit for upper or metadata");
            conn.receive(request(seed,38,seq++,ghost));
            const auto paid=readback();
            require(paid.mp==initial.mp-19&&paid.hp==initial.hp&&paid.revision==initial.revision+1,
                    "checked Ghost debited once");
            // A second report is not necessarily a second legal skill use.
            conn.receive(request(seed,38,seq++,ghost));
            require(readback()==paid,"R48: second Ghost report before cooldown charged again");
            Bytes defeat(125);defeat[30]=1;
            conn.receive(request(seed,39,seq++,defeat));
            require(readback()==paid&&c.emitted.size()>outgoing,"monster death never damages player");
            conn.receive(request(seed,39,seq++,defeat));
            require(readback()==paid,"repeated kill never changes vitals");
            using Hit=ns::NativeSession::ResolvedHit;
            const auto ver=pending->revision;
            auto denied=[&](Hit event){
                const auto was=readback();bool rejected=false;
                try{(void)conn.resolve_monster_hit(event);}
                catch(const dfo::BattleRejected&){rejected=true;}
                require(rejected&&readback()==was,"reject unproven or stale hit without mutation");
            };
            denied({ver,actor,0,0,1,7}); // already dead
            denied({ver,actor,0,99,1,7}); // never spawned
            denied({ver+1,actor,0,1,1,7});
            denied({ver,actor+1,0,1,1,7});
            denied({ver,actor,1,1,1,7});
            denied({ver,actor,0,1,2,7});
            denied({ver,actor,0,1,1,0});
            denied({ver,actor,0,1,1,9000});
            const auto hit45=conn.resolve_monster_hit({ver,actor,0,1,1,7});
            require(hit45.vitals.hp==initial.hp-7&&hit45.vitals.mp==paid.mp,"resolved hit distinct from kill");
            denied({ver,actor,0,1,1,7}); // duplicate ordinal
            now+=1000;conn.settle_due();
            require(readback()==hit45.vitals,"fraction carried instead of rounded up");
            now+=428;conn.settle_due();
            require(readback()==hit45.vitals,"no premature point at 1428 ms");
            ++now;conn.settle_due();
            require(readback().mp==paid.mp+1&&readback().hp==hit45.vitals.hp,"deadline at 1429 ms after cast");
            now+=571;conn.settle_due();
            require(readback().mp==paid.mp+1&&readback().hp==hit45.vitals.hp,"passive tick separate from hit");
            // The previous session deliberately left the character below full.
            const auto gap45=paid.mp_max-paid.mp;
            require(gap45>3,"room has a mana deficit");
            const auto until_cap=(gap45*60000+41)/42;
            now+=until_cap-2001;conn.settle_due();
            require(readback().mp==paid.mp_max-1,"one millisecond before cap");
            ++now;conn.settle_due();
            const auto restored45=readback();
            require(restored45.mp==restored45.mp_max&&restored45.hp==hit45.vitals.hp,"cap and zero HP rate");
            conn.receive(request(seed,38,seq++,ghost));
            require(readback().mp==restored45.mp-19,"second ghost after recovery");
            // The original untrusted body is reached only after the normal
            // integrity and room transitions. Marker bytes are not health.
            Bytes cross(160);cross[0]=1;cross[62]=0x99;cross[67]=0x66;
            cross[63]=0xc4;cross[64]=5; // synthetic net HP 1476
            require(dfo115::room_events::door_hp(cross)==1476u,"checked map exit field");
            for(const auto ix:{0u,1u,10u,65u,66u,159u}){
                Bytes invalid=cross;invalid[ix]=0xff;
                require(!dfo115::room_events::door_hp(invalid),"invalid checkpoint layout or range");
            }
            for(const auto n:{0u,11u,63u,64u,66u,67u,159u,161u}){
                Bytes malformed=cross;malformed.resize(n);
                require(!dfo115::room_events::door_hp(malformed),"checkpoint extent");
            }
            const auto left=readback();
            conn.receive(request(seed,45,seq++,cross));
            require(readback()==left,"no HP from early door");
            for(byte uid=1;uid<3;++uid){
                defeat[0]=uid;conn.receive(request(seed,39,seq++,defeat));
                require(readback()==left,"kill is not a player damage source");
            }
            conn.receive(request(seed,45,seq++,cross));
            const auto door=readback();
            require(door.hp==1476&&door.mp==left.mp&&door.revision==left.revision+1,
                    "first authorized room HP checkpoint");
            cross[63]=2;cross[64]=0;
            conn.receive(request(seed,45,seq++,cross));
            require(readback()==door,"stale map cannot rewrite HP");
            conn.receive(request(seed,37,seq++,Bytes(16)));
            require(readback()==door,"next room retains the corrected current value");
            conn.receive(request(seed,38,seq++,upper45));
            require(readback()==door,"upper after map load");
            conn.receive(request(seed,38,seq++,ghost));
            require(readback()==door,"door must not clear Ghost cooldown");
            bool blocked45=false;
            try{conn.receive(request(seed,38,static_cast<std::uint16_t>(seq-1),ghost));}
            catch(const std::exception&){blocked45=true;}
            require(blocked45&&conn.closed()&&readback()==door,"duplicate sequence cannot debit");
        }

        // R52: another actor, not a door within the same run.
        {
            now+=100000;
            // Other offline suites consume the uncompleted 1080 XP fixture.
            // All earlier Stores are closed before cloning its clean main file.
            auto solo=p;solo+=L".fresh52";
            require(!std::filesystem::exists(p.wstring()+L"-wal")&&
                    !std::filesystem::exists(p.wstring()+L"-journal")&&
                    std::filesystem::copy_file(p,solo),"R52 closed fixture copy");
            dfo::Store db(solo),observer(solo);
            Captured c;
            auto active=r;active.fresh_actors=true;
            ns::NativeSession conn(db,seed,sink(c),log(c),active);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            std::uint16_t seq=3;
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,seq++,Bytes{0xcb,0x1b,0,0}));
            conn.receive(request(seed,16,seq++,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"R52 release");
            auto readback=[&](){return observer.native_vitals(owner,actor).value();};
            const auto prior=readback();
            require(prior.hp==1476&&prior.mp==1300,"R52 selection must not restore prior actor");
            conn.receive(request(seed,37,seq++,Bytes(16)));
            const auto base=readback();
            require(base.hp==1532&&base.mp==1319,"R52 loaded new actor retained obsolete resources");
            require(base.revision==prior.revision+1,"R52 exactly one actor revision");
            Bytes ghost{0,5,0,112,23,0x33,0x44,0,1,0,0,5,3,9,0x44,3};
            conn.receive(request(seed,38,seq++,ghost));
            require(readback().mp==1300,"R52 first skill spends 19");
            now+=400;
            (void)conn.resolve_monster_hit({pending->revision,actor,0,0,1,16});
            const auto hurt=readback();
            require(hurt.hp==1516&&hurt.mp==1300,"R52 controlled contact only");
            Bytes defeat(125);defeat[30]=1;
            for(byte uid=0;uid<3;++uid){
                defeat[0]=uid;conn.receive(request(seed,39,seq++,defeat));
            }
            require(readback()==hurt,"R52 monster defeats are not contact");
            Bytes cross(160);cross[0]=1;cross[63]=236;cross[64]=5; // 1516, an absolute, NOT a second loss
            now+=600;conn.receive(request(seed,45,seq++,cross));
            now+=45000;conn.receive(request(seed,37,seq++,Bytes(16)));
            require(readback()==hurt,"R52 door or load must not create a new actor");
            now+=428;conn.settle_due();require(readback()==hurt,"R52 early MP");
            ++now;conn.settle_due();require(readback().hp==1516&&readback().mp==1301,"R52 fractional MP across door");
        }
        // Check clocks across normal or ignored door readings, without idle ticks.
        for(int variant=0;variant<3;++variant){
            now+=100000;
            // Other offline suites consume the uncompleted 1080 XP fixture.
            // All earlier Stores are closed before cloning its clean main file.
            auto solo=p;solo+=L".pulse"+std::to_wstring(variant);
            require(!std::filesystem::exists(p.wstring()+L"-wal")&&
                    !std::filesystem::exists(p.wstring()+L"-journal")&&
                    std::filesystem::copy_file(p,solo),"R51 closed fixture copy");
            dfo::Store db(solo),observer(solo);
            db.put_native_inventory(owner,actor,67,1000,1,0);
            Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            std::uint16_t seq=3;
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,seq++,Bytes{0xcb,0x1b,0,0}));
            conn.receive(request(seed,16,seq++,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"R51 release");
            auto readback=[&](){return observer.native_vitals(owner,actor).value();};
            conn.receive(request(seed,37,seq++,Bytes(16)));
            const auto base=readback();const auto t0=now;
            Bytes ghost{0,5,0,112,23,0x33,0x44,0,1,0,0,5,3,9,0x44,3};
            conn.receive(request(seed,38,seq++,ghost));
            now+=429;
            (void)conn.resolve_monster_hit({pending->revision,actor,0,0,1,80});
            Bytes req{67,0,0,8,0,0,0,0xe8,3,0,0,0,0,0,0};
            conn.receive(request(seed,44,seq++,req));
            require(packet_id(c.emitted.back())==44&&db.native_inventory(owner,actor).empty(),"R51 consume");
            require(conn.idle_budget_ms()==17,"R51b first item deadline");
            now+=16;require(conn.idle_budget_ms()==1,"R51b due next millisecond");
            conn.settle_due();require(readback().hp==base.hp-80,"R51 no early HP");
            ++now;conn.settle_due();require(readback().hp==base.hp-79,"R51 first pulse HP");
            require(conn.idle_budget_ms()==17,"R51b next item deadline");
            Bytes defeat(125);defeat[30]=1;
            for(byte uid=0;uid<3;++uid){
                defeat[0]=uid;conn.receive(request(seed,39,seq++,defeat));
            }
            require(readback().hp==base.hp-79,"R51 defeats never damage actor");
            // Same tick: (0) valid, (1) 1ms too soon, (2) impossible increase.
            now=t0+(variant==1?1428:1429);Bytes cross(160);cross[0]=1;
            const auto observed=variant==2?base.hp_max:base.hp-27;
            cross[63]=static_cast<byte>(observed);cross[64]=static_cast<byte>(observed>>8);
            conn.receive(request(seed,45,seq++,cross));
            const auto expected_mp=base.mp-19+(variant==1?0:1);
            require(readback().hp==base.hp-(variant==0?27:variant==1?21:20),"R51 checkpoint guard");
            require(readback().mp==expected_mp,"R51 concurrent MP");
            require(conn.idle_budget_ms()==50,"R51b no combat wake while loading");
            now+=9000;conn.receive(request(seed,37,seq++,Bytes(16)));
            require(readback().hp==base.hp-(variant==0?27:20),"R51 load HP");
            require(readback().mp==expected_mp,"R51 no MP for loading");
        }
        // R49: no door leaves the boss room. A result may reconcile the
        // two current values, but it cannot kill, reward or clear by itself.
        // The final slice of active time belongs to the server. Test both
        // sides of a fractional tick boundary and a delayed result.
        for(int timing=0;timing!=4;++timing){
            now+=100000;
            // Other offline suites consume the uncompleted 1080 XP fixture.
            // All earlier Stores are closed before cloning its clean main file.
            auto solo=p;solo+=L".result";
            if(timing)solo+=std::to_wstring(timing);
            require(!std::filesystem::exists(p.wstring()+L"-wal")&&
                    !std::filesystem::exists(p.wstring()+L"-journal")&&
                    std::filesystem::copy_file(p,solo),"R49 closed fixture copy");
            dfo::Store db(solo),observer(solo);
            Captured c;
            ns::NativeSession conn(db,seed,sink(c),log(c),r);
            authenticate(conn,seed,"replay22","Replay-Test-password9");
            conn.receive(request(seed,4,2,select_slot(0)));conn.complete_entry();
            std::uint16_t seq=3;
            Bytes chosen(26);chosen[0]=0xcb;chosen[1]=0x1b;
            conn.receive(request(seed,15,seq++,Bytes{0xcb,0x1b,0,0}));
            conn.receive(request(seed,16,seq++,chosen));
            const auto pending=conn.pending_replay_room();
            require(pending&&conn.release_checked_replay_room(actor,pending->revision),"R49 release");
            auto readback=[&](){return observer.native_vitals(owner,actor).value();};
            Bytes step(160),defeat(125),end(128);
            const auto put=[&](Bytes& body,unsigned i,std::int64_t value){
                for(unsigned j=0;j<4;++j)body.at(i+j)=static_cast<byte>((value>>(8*j))&255);
            };
            defeat[30]=1;
            for(byte x=0;x<4;++x){
                if(x){
                    step[0]=x;put(step,63,readback().hp);
                    conn.receive(request(seed,45,seq++,step));
                }
                conn.receive(request(seed,37,seq++,Bytes(16)));
                const auto before=readback();
                for(byte uid=std::array<byte,4>{0,3,6,11}[x];uid<std::array<byte,4>{3,6,11,16}[x];++uid){
                    defeat[0]=uid;conn.receive(request(seed,39,seq++,defeat));
                }
                require(readback()==before,"R49 kill stream altered player vitals");
            }
            const auto before=readback();
            require(before.hp>8&&before.mp>20,"R49 baseline");
            const auto observed_hp=before.hp-8,observed_mp=before.mp-3;
            end[3]=1;end[87]=0x7f;end[104]=0x55;
            put(end,88,observed_hp);put(end,92,observed_mp);
            put(end,96,before.hp_max);put(end,100,before.mp_max);
            namespace result_reader=dfo115::room_events;
            auto decoded=result_reader::solo_result(end);
            require(decoded&&decoded->hp==observed_hp&&decoded->mp==observed_mp,"R49 field pairing");
            for(auto n:{0u,3u,88u,101u,104u,127u,129u}){
                auto other=end;other.resize(n);
                require(!result_reader::solo_result(other),"R49 wrong extent");
            }
            for(auto i:{0u,3u,90u,95u,96u,99u,100u,103u}){
                auto other=end;other[i]=0xff;
                require(!result_reader::solo_result(other),"R49 malformed result");
            }
            auto empty=end;put(empty,88,0);
            require(!result_reader::solo_result(empty),"R49 unsupported dead state");
            put(empty,88,1);put(empty,92,0);
            require(result_reader::solo_result(empty).has_value(),"R49 valid empty mana");

            conn.receive(request(seed,46,seq++,end));
            require(readback()==before&&conn.replay_phase()=="noti30_sent","R49 premature result");
            if(timing){
                require(before.mp==1300,"R55 expected existing deficit");
                now+=timing==2?1428:1429;
                // Cases 1 and 2 carry plausible but unusable measurements;
                // case 3 carries maxima and cannot increase either resource.
                if(timing<3)end[3]=0;
                else{put(end,88,before.hp_max);put(end,92,before.mp_max);}
            }
            {
                Bytes raw(13);
                raw[0]=1;raw[1]=0xdb;raw[2]=1;raw[3]=13;
                raw[11]=static_cast<byte>(seq);raw[12]=static_cast<byte>(seq>>8);++seq;
                raw[7]=dfo115::game_preface::checksum(std::span<const byte>(raw).subspan(11,2));
                conn.receive(gr::parse_frame(raw));
            }
            require(conn.replay_phase()=="noti31_sent","R49 clear eligibility");
            if(timing){
                require(readback()==before,"R55 clear notification mutated vitals");
                now+=9000;conn.settle_due();
                require(readback()==before,"R55 result wait leaked into combat");
            }
            conn.receive(request(seed,46,seq++,end));
            const auto cleared=observer.native_birth(owner,actor);
            require(cleared&&cleared->stage==dfo::NativeBirth::Stage::Completed,"R49 clear missing");
            const auto after=readback();
            if(timing){
                auto want=before;
                if(timing!=2){++want.mp;++want.revision;}
                require(after==want,"R55 final active time lost or result wait credited");
            }else{
                require(after.hp==observed_hp&&after.mp==observed_mp&&after.revision==before.revision+1,
                        "R49: verified solo clear lost final HP and MP");
            }
            put(end,88,1);put(end,92,0);
            conn.receive(request(seed,46,seq++,end));
            require(readback()==after,"R49 duplicate result");
            dfo::Store reopened(solo);
            require(reopened.native_vitals(owner,actor)==after&&reopened.native_birth(owner,actor)==cleared,
                    "R49 reopen after result");
            conn.receive(request(seed,42,seq++,Bytes{}));
            Bytes destination(21);destination[0]=38;
            conn.receive(request(seed,36,seq++,destination));
            require(readback()==after&&observer.native_position(owner,actor)->x==1677&&
                    observer.native_position(owner,actor)->y==222,"R49 town return");
            // A same-session return does not reinitialize the actor. Only the
            // subsequent login batch followed by successful entry is in scope.
            const auto final_position=observer.native_position(owner,actor);
            const auto final_bar=observer.replay_slots(owner,actor);
            const auto final_xp=observer.replay_experience(owner,actor);
            for(int pass=0;pass<2;++pass){
                dfo::Store cold(solo);
                Captured rejoin;
                ns::NativeSession next(cold,seed,sink(rejoin),log(rejoin),r);
                authenticate(next,seed,"replay22","Replay-Test-password9");
                const auto at_select=readback();
                require(next.receive(request(seed,4,2,select_slot(0)))&&next.position()&&
                        readback()==at_select,"R50 no mutation on select alone");
                require(next.complete_entry()&&!next.complete_entry(),"R50 completion idempotent");
                auto expected=after;
                // A clock-only clear is not a sealed measurement. It cannot
                // satisfy the separate eligibility check for a town refill.
                if(timing==0||timing==3){
                    expected.hp=after.hp_max;expected.mp=after.mp_max;++expected.revision;
                }
                require(readback()==expected,"R55 town refill eligibility");
                require(observer.native_birth(owner,actor)==cleared&&
                        observer.native_position(owner,actor).value().revision==final_position.value().revision&&
                        observer.replay_experience(owner,actor)==final_xp&&
                        observer.replay_slots(owner,actor)==final_bar,"R50 unrelated progress changed");
            }

        }
    }
    { // Full-systems session: NOTI 2827 character options & CMD 2377 scope=0 (groups 5 & 12).
        const auto char_opt_db = path.parent_path() / (path.stem().wstring() + L"-charopts.sqlite");
        std::filesystem::remove(char_opt_db);
        std::int64_t opt_acc = 0, opt_role = 0;
        {
            dfo::Store db(char_opt_db);
            db.enable_native_state();
            opt_acc = db.register_account("charopt", "local-Test-password9");
            opt_role = db.create_role(opt_acc, "CharOptSlayer");
            auto sc = scenario();
            sc.full_systems_enabled = true;
            Captured c;
            ns::NativeSession s(db, seed, sink(c), log(c), sc);
            authenticate(s, seed, "charopt", "local-Test-password9");
            const auto start_n = c.emitted.size();
            require(s.receive(request(seed, 4, 2, select_slot(0))), "full_systems select");
            std::size_t idx_2827 = c.emitted.size(), idx_24 = c.emitted.size();
            for (std::size_t i = start_n; i < c.emitted.size(); ++i) {
                const auto pid = packet_id(c.emitted[i]);
                if (pid == 2827) idx_2827 = i;
                if (pid == 24) idx_24 = i;
            }
            require(idx_2827 < idx_24 && idx_24 < c.emitted.size(), "NOTI 2827 emitted before NOTI 24");
            auto n2827 = server_plain(seed, c.emitted[idx_2827]);
            auto expected_2827 = dfo115::native_options::character_options({}, true);
            expected_2827.resize((expected_2827.size() + 7) & ~std::size_t(7), 0);
            require(n2827 == expected_2827, "NOTI 2827 defaults buff icons visible (g5/g6 idx149=0)");
            require(n2827[0x3b2] == 1 && n2827[0x4de] == 0 && n2827[0x4df] == 0 && n2827[0x5a3] == 1,
                    "NOTI 2827 group5 idx149=0 present");

            Bytes g5_req(24, 0);
            g5_req[13] = 0; g5_req[14] = 5; g5_req[15] = 1; g5_req[19] = 149; g5_req[21] = 3;
            require(s.receive(request(seed, 2377, 3, g5_req)), "CMD 2377 scope=0 group=5");
            require(packet_id(c.emitted.back()) == 2377, "CMD 2377 group=5 ACK sent");
            auto g5_ack = dfo115::native_options_save::character_success_ack(
                dfo115::native_options_save::decode_character_request(g5_req));
            g5_ack.resize(24, 0);
            require(server_plain(seed, c.emitted.back()) == g5_ack, "CMD 2377 group=5 exact ACK");

            Bytes g12_req(24, 0);
            g12_req[13] = 0; g12_req[14] = 12; g12_req[15] = 1; g12_req[19] = 0; g12_req[21] = 1;
            require(s.receive(request(seed, 2377, 4, g12_req)), "CMD 2377 scope=0 group=12");
            require(packet_id(c.emitted.back()) == 2377, "CMD 2377 group=12 ACK sent");
            auto g12_ack = dfo115::native_options_save::character_success_ack(
                dfo115::native_options_save::decode_character_request(g12_req));
            g12_ack.resize(24, 0);
            require(server_plain(seed, c.emitted.back()) == g12_ack, "CMD 2377 group=12 exact ACK");

            const auto saved = db.native_character_u16_options(opt_acc, opt_role);
            require(saved.size() == 2 && saved[0].group == 5 && saved[0].index == 149 && saved[0].value == 3 &&
                    saved[1].group == 12 && saved[1].index == 0 && saved[1].value == 1,
                    "character u16 options persisted");
        }
        {
            dfo::Store db(char_opt_db);
            auto sc = scenario();
            sc.full_systems_enabled = true;
            Captured c;
            ns::NativeSession s(db, seed, sink(c), log(c), sc);
            authenticate(s, seed, "charopt", "local-Test-password9");
            const auto start_n = c.emitted.size();
            require(s.receive(request(seed, 4, 2, select_slot(0))), "full_systems re-select");
            std::optional<Bytes> got_2827;
            for (std::size_t i = start_n; i < c.emitted.size(); ++i) {
                if (packet_id(c.emitted[i]) == 2827) { got_2827 = server_plain(seed, c.emitted[i]); break; }
            }
            require(got_2827.has_value(), "NOTI 2827 emitted on re-select");
            const std::vector<dfo115::native_options::CharacterU16Value> expected_vals{{5, 149, 3}, {12, 0, 1}};
            auto expected_2827 = dfo115::native_options::character_options(expected_vals, true);
            expected_2827.resize((expected_2827.size() + 7) & ~std::size_t(7), 0);
            require(*got_2827 == expected_2827, "NOTI 2827 restored persisted group5/group12 values");
        }
        std::filesystem::remove(char_opt_db);
    }
    { // Quest CMD 31 guard: reject already-active and already-completed non-repeatable quests silently (code 18).
        const auto q_db = path.parent_path() / (path.stem().wstring() + L"-quests.sqlite");
        const auto q_tsv = path.parent_path() / (path.stem().wstring() + L"-quests.tsv");
        std::filesystem::remove(q_db);
        std::filesystem::remove(q_tsv);
        {
            std::ofstream out(q_tsv);
            out << "Q\t3145\t[epic]\t[clear map]\t-1\t1\t10000\t0\t0\t0\t[all]\t\t76126\t\n"
                << "Q\t4873\t[epic]\t[meet npc]\t-1\t5\t10000\t0\t0\t0\t[all]\t3145\t1\t\n";
        }
        auto qcat = std::make_shared<dfo115::native_quest::Catalog>();
        require(qcat->load_from_file(q_tsv), "load quest regression catalog");
        auto find_last_plain = [&](const Captured& c, std::size_t from, std::uint16_t want_id) -> std::optional<Bytes> {
            for (std::size_t i = c.emitted.size(); i > from; --i) {
                if (packet_id(c.emitted[i - 1]) == want_id) return server_plain(seed, c.emitted[i - 1]);
            }
            return std::nullopt;
        };
        std::int64_t q_acc = 0, q_role = 0;
        const Bytes accept_3145{31, 0, 0x49, 0x0c, 0, 0, 0, 0};
        const Bytes submit_3145{34, 0, 0x49, 0x0c, 0, 0, 0, 0};
        {
            dfo::Store db(q_db);
            db.enable_native_state();
            q_acc = db.register_account("qguard", "local-Test-password9");
            q_role = db.create_role(q_acc, "QGuardSlayer");
            auto sc = scenario();
            sc.full_systems_enabled = true;
            sc.quest_catalog = qcat;
            Captured c;
            ns::NativeSession s(db, seed, sink(c), log(c), sc);
            authenticate(s, seed, "qguard", "local-Test-password9");
            require(s.receive(request(seed, 4, 2, select_slot(0))) && s.complete_entry(), "qguard select+entry");

            auto mark = c.emitted.size();
            require(s.receive(request(seed, 31, 3, accept_3145)), "CMD 31 accept 3145");
            const auto a31_ok = find_last_plain(c, mark, 31);
            require(a31_ok && (*a31_ok)[0] == 1, "ACK 31 accepted 3145");
            auto qs = db.load_quests(q_acc, q_role);
            require(qs.size() == 1 && qs[0].quest_id == 3145 && qs[0].status == "active" && qs[0].progress == 1,
                    "3145 stored active progress=1");

            mark = c.emitted.size();
            require(s.receive(request(seed, 31, 4, accept_3145)), "duplicate CMD 31 while active");
            const auto a31_dup = find_last_plain(c, mark, 31);
            require(a31_dup && (*a31_dup)[0] == 0 && (*a31_dup)[1] == 18 && (*a31_dup)[2] == 0,
                    "ACK 31 silent refusal 18 for already_active");
            qs = db.load_quests(q_acc, q_role);
            require(qs.size() == 1 && qs[0].quest_id == 3145 && qs[0].status == "active" && qs[0].progress == 1,
                    "3145 unchanged after duplicate accept");

            db.update_quest_progress(q_acc, q_role, 3145, 0);
            mark = c.emitted.size();
            require(s.receive(request(seed, 34, 5, submit_3145)), "CMD 34 submit 3145");
            const auto a34 = find_last_plain(c, mark, 34);
            require(a34 && (*a34)[0] == 1, "ACK 34 completed 3145");
            qs = db.load_quests(q_acc, q_role);
            require(qs.size() == 1 && qs[0].quest_id == 3145 && qs[0].status == "completed",
                    "3145 stored completed");
        }
        {
            dfo::Store db(q_db);
            auto sc = scenario();
            sc.full_systems_enabled = true;
            sc.quest_catalog = qcat;
            Captured c;
            ns::NativeSession s(db, seed, sink(c), log(c), sc);
            authenticate(s, seed, "qguard", "local-Test-password9");
            require(s.receive(request(seed, 4, 2, select_slot(0))), "qguard cold select");
            const auto entry_mark = c.emitted.size();
            require(s.complete_entry(), "qguard cold entry");

            const auto n342 = find_last_plain(c, entry_mark, 342);
            require(n342 && n342->size() >= 8, "NOTI 342 sent on cold entry");
            const auto done_cnt = gr::detail::u32le(std::span<const byte>(*n342).subspan(0, 4));
            bool found_3145_done = false;
            for (std::uint32_t i = 0; i < done_cnt && 4 + (i + 1) * 4 <= n342->size(); ++i) {
                if (gr::detail::u32le(std::span<const byte>(*n342).subspan(4 + i * 4, 4)) == 3145u) found_3145_done = true;
            }
            require(found_3145_done, "NOTI 342 contains completed 3145");

            const auto n291 = find_last_plain(c, entry_mark, 291);
            require(n291 && n291->size() >= 2, "NOTI 291 sent on cold entry");
            const auto act_cnt = gr::detail::u16le(std::span<const byte>(*n291).subspan(0, 2));
            for (std::uint16_t i = 0; i < act_cnt && 2 + (i + 1) * 6 <= n291->size(); ++i) {
                require(gr::detail::u16le(std::span<const byte>(*n291).subspan(2 + i * 6, 2)) != 3145u,
                        "NOTI 291 must not contain completed 3145");
            }

            const auto mark = c.emitted.size();
            require(s.receive(request(seed, 31, 3, accept_3145)), "relog auto-accept CMD 31 for completed 3145");
            const auto a31_ref = find_last_plain(c, mark, 31);
            require(a31_ref && (*a31_ref)[0] == 0 && (*a31_ref)[1] == 18 && (*a31_ref)[2] == 0,
                    "ACK 31 silent refusal 18 for already_completed");
            const auto qs = db.load_quests(q_acc, q_role);
            require(qs.size() == 1 && qs[0].quest_id == 3145 && qs[0].status == "completed",
                    "3145 remained completed after relog CMD 31");
        }
        std::filesystem::remove(q_db);
        std::filesystem::remove(q_tsv);
    }
    { // Cross-channel move flow ("移动到合适频道"): ch1 -> CMD 3/ACK 3 -> ch10 -> direct CMD 4.
        const auto m_db = path.parent_path() / (path.stem().wstring() + L"-movech.sqlite");
        std::filesystem::remove(m_db);
        {
            dfo::Store db(m_db);
            db.enable_native_state();
            const auto m_acc = db.register_account("movech", "local-Test-password9");
            const auto m_role = db.create_role(m_acc, "MoveChSlayer");
            (void)m_role;

            auto find_last_plain = [&](const Captured& c, std::size_t from, std::uint16_t id) -> std::optional<Bytes> {
                for (std::size_t i = c.emitted.size(); i-- > from;) {
                    if (packet_id(c.emitted[i]) == id) return server_plain(seed, c.emitted[i]);
                }
                return std::nullopt;
            };
            auto has_packet = [&](const Captured& c, std::size_t from, std::uint16_t id, byte kind) -> bool {
                for (std::size_t i = from; i < c.emitted.size(); ++i) {
                    if (c.emitted[i].size() >= 16 && c.emitted[i][0] == kind && packet_id(c.emitted[i]) == id)
                        return true;
                }
                return false;
            };
            auto has_journal = [&](const Captured& c, std::string_view needle) -> bool {
                for (const auto& entry : c.journal) {
                    if (entry.find(needle) != std::string::npos) return true;
                }
                return false;
            };

            // Session 1: channel 1 (艾尔文防线 1) -> normal entry -> CMD 3 -> ACK 3 -> close.
            {
                auto sc1 = scenario();
                sc1.full_systems_enabled = true;
                sc1.channel_id = 1;
                sc1.channel_name = "艾尔文防线 1";
                Captured c1;
                ns::NativeSession s1(db, seed, sink(c1), log(c1), sc1);
                s1.start();
                require(s1.receive(request(seed, 1554, 0, precheck("movech"))), "move ch1 precheck");
                require(s1.receive(request(seed, 1, 1, login("movech", "local-Test-password9"))), "move ch1 login");
                require(s1.receive(request(seed, 8, 2, Bytes{255, 255, 2, 0, 0, 0, 0, 0})), "move ch1 roster");
                require(s1.receive(request(seed, 4, 3, select_slot(0))), "move ch1 select");
                require(s1.complete_entry(), "move ch1 complete_entry");

                const auto mark = c1.emitted.size();
                require(s1.receive(request(seed, 3, 4, Bytes{1})), "move ch1 CMD 3");
                const auto ack3 = find_last_plain(c1, mark, 3);
                require(ack3 && ack3->size() >= 5 &&
                        (*ack3)[0] == 1 && (*ack3)[1] == 0 && (*ack3)[2] == 0 && (*ack3)[3] == 0 && (*ack3)[4] == 0,
                        "move ch1 ACK 3 must be {1,0,0,0,0}");
                require(has_journal(c1, "menu_channel_select_acked"), "move ch1 journal menu_channel_select_acked");
                s1.close();
            }

            // Session 2: channel 10 (格兰之森 1) -> CMD 1554 -> CMD 1 -> direct CMD 4 (no CMD 8).
            {
                auto sc2 = scenario();
                sc2.full_systems_enabled = true;
                sc2.channel_id = 10;
                sc2.channel_name = "格兰之森 1";
                Captured c2;
                ns::NativeSession s2(db, seed, sink(c2), log(c2), sc2);
                s2.start();
                require(!c2.emitted.empty() && packet_id(c2.emitted[0]) == 1 && c2.emitted[0][0] == 0,
                        "move ch10 banner NOTI 1 sent");
                require(has_journal(c2, "\"channel_id\":10") && has_journal(c2, "格兰之森 1"),
                        "move ch10 banner journal carries channel metadata");

                require(s2.receive(request(seed, 1554, 0, precheck("movech"))), "move ch10 precheck");
                require(s2.receive(request(seed, 1, 1, login("movech", "local-Test-password9"))), "move ch10 login");

                const auto mark = c2.emitted.size();
                require(s2.receive(request(seed, 4, 2, select_slot(0))), "move ch10 direct CMD 4");
                require(s2.complete_entry(), "move ch10 complete_entry");
                require(has_packet(c2, mark, 4, 1), "move ch10 ACK 4 received");
                require(has_packet(c2, mark, 2, 0), "move ch10 NOTI 2 actor_basic received");
                require(has_packet(c2, mark, 24, 0), "move ch10 NOTI 24 town_entry received");
                require(has_packet(c2, mark, 124, 0), "move ch10 NOTI 124 received");
                require(!s2.closed() && !has_journal(c2, "session_fault"), "move ch10 session remains open without fault");
                s2.close();
            }
        }
        std::filesystem::remove(m_db);
    }
    { // Live GM sync: external Store writes pushed in-world via apply_live_gm_sync without relog.
        const auto gm_db = path.parent_path() / (path.stem().wstring() + L"-livegm.sqlite");
        std::filesystem::remove(gm_db);
        {
            dfo::Store db(gm_db);
            db.enable_native_state();
            const auto gm_acc = db.register_account("livegm", "local-Test-password9");
            const auto gm_role = db.create_role(gm_acc, "LiveGmSlayer");
            auto sc = scenario();
            sc.full_systems_enabled = true;
            Captured c;
            ns::NativeSession s(db, seed, sink(c), log(c), sc);
            authenticate(s, seed, "livegm", "local-Test-password9");
            require(s.receive(request(seed, 4, 2, select_slot(0))) && s.complete_entry(), "livegm select+entry");

            auto find_last_plain = [&](std::size_t from, std::uint16_t want_id) -> std::optional<Bytes> {
                for (std::size_t i = c.emitted.size(); i > from; --i) {
                    if (packet_id(c.emitted[i - 1]) == want_id) return server_plain(seed, c.emitted[i - 1]);
                }
                return std::nullopt;
            };
            auto has_noti = [&](std::size_t from, std::uint16_t want_id) -> bool {
                for (std::size_t i = from; i < c.emitted.size(); ++i) {
                    if (packet_id(c.emitted[i]) == want_id && c.emitted[i][0] == 0) return true;
                }
                return false;
            };

            // Initial entry emits NOTI 14 gold update
            require(has_noti(0, 14), "entry systems sync emits NOTI 14 gold");

            // External Store edits while session is active in town
            {
                dfo::Store ext(gm_db);
                ext.enable_native_state();
                auto prof = ext.load_character_profile(gm_acc, gm_role);
                prof.level = 50;
                prof.exp = 1234567;
                prof.gold = 9999999;
                prof.cera = 100000;
                prof.fame = 42000;
                prof.fatigue_used = 5;
                prof.fatigue_max = 156;
                ext.save_character_profile(gm_acc, gm_role, prof);
                ext.put_native_inventory(gm_acc, gm_role, 65, 1000, 99, 0);
                dfo::Store::CharacterStats cs{};
                cs.enabled = true;
                cs.hp_max = 99999;
                cs.mp_max = 88888;
                cs.str = 5000;
                ext.save_character_stats(gm_acc, gm_role, cs);
                ext.complete_quest(gm_acc, gm_role, 3145);
                ext.save_native_position(gm_acc, gm_role, 38, 0, 800, 220);
            }

            // 1. profile sync
            auto mark = c.emitted.size();
            auto r_prof = s.apply_live_gm_sync("profile");
            require(r_prof.ok && r_prof.role_id == gm_role, "livegm profile ok");
            const auto n37 = find_last_plain(mark, 37);
            require(n37 && (*n37)[0] == 50, "livegm NOTI 37 level=50");
            const auto n14 = find_last_plain(mark, 14);
            require(n14 && n14->size() >= 13 && gr::detail::u32le(std::span(*n14).subspan(9, 4)) == 9999999u,
                    "livegm NOTI 14 gold=9999999");
            require(has_noti(mark, 36) && has_noti(mark, 2) && has_noti(mark, 19) &&
                    has_noti(mark, 2257) && has_noti(mark, 342) && has_noti(mark, 21),
                    "livegm profile emits 36/2/19/2257/342/21");

            // 2. items sync
            mark = c.emitted.size();
            auto r_items = s.apply_live_gm_sync("items");
            require(r_items.ok && has_noti(mark, 13) && has_noti(mark, 14), "livegm items emits 13+14");
            const auto n13 = find_last_plain(mark, 13);
            require(n13 && n13->size() >= 5 + 181 &&
                    gr::detail::u16le(std::span(*n13).subspan(3, 2)) >= 1 &&
                    gr::detail::u16le(std::span(*n13).subspan(5, 2)) == 65 &&
                    gr::detail::u32le(std::span(*n13).subspan(7, 4)) == 1000u &&
                    gr::detail::u32le(std::span(*n13).subspan(11, 4)) == 99u,
                    "livegm NOTI 13 contains slot 65 strawberry x99");

            // 3. stats sync
            mark = c.emitted.size();
            auto r_stats = s.apply_live_gm_sync("stats");
            require(r_stats.ok && has_noti(mark, 2) && has_noti(mark, 2257), "livegm stats emits 2+2257");
            const auto n2 = find_last_plain(mark, 2);
            require(n2 && n2->size() >= 273 && gr::detail::u32le(std::span(*n2).subspan(269, 4)) == 99999u,
                    "livegm NOTI 2 mode1 carries custom hp_max=99999");

            // 4. quests sync
            mark = c.emitted.size();
            auto r_q = s.apply_live_gm_sync("quests");
            require(r_q.ok && has_noti(mark, 342) && has_noti(mark, 21) && has_noti(mark, 291),
                    "livegm quests emits 342+21+291");

            // 5. position sync
            mark = c.emitted.size();
            auto r_pos = s.apply_live_gm_sync("position");
            require(r_pos.ok && has_noti(mark, 23) && has_noti(mark, 24) &&
                    s.position() && s.position()->x == 800 && s.position()->y == 220,
                    "livegm position emits 23+24 and updates position");

            // 6. Fame regression: GM fame=42000 survives CMD 19 equip/unequip,
            //    max_fame stays monotonic, CMD 260/507 trigger updates, and
            //    unchanged 3->3 swap does NOT emit redundant NOTI 2257.
            {
                std::uint16_t seq = 3;
                {
                    dfo::Store ext(gm_db);
                    ext.enable_native_state();
                    ext.put_native_inventory(gm_acc, gm_role, 9, 10400u, 0u, 60u);
                    ext.put_native_inventory(gm_acc, gm_role, 66, 1000u, 2u, 0u);
                }
                auto make_cmd19 = [](byte ss, std::uint16_t sl, std::uint32_t stpl, std::uint32_t cnt,
                                     byte ds, std::uint16_t dl, std::uint32_t dtpl) {
                    ns::Bytes b;
                    b.push_back(ss);
                    b.push_back(static_cast<byte>(sl)); b.push_back(static_cast<byte>(sl >> 8));
                    for (unsigned i = 0; i < 4; ++i) b.push_back(static_cast<byte>(stpl >> (8 * i)));
                    for (unsigned i = 0; i < 4; ++i) b.push_back(static_cast<byte>(cnt >> (8 * i)));
                    b.push_back(ds);
                    b.push_back(static_cast<byte>(dl)); b.push_back(static_cast<byte>(dl >> 8));
                    for (unsigned i = 0; i < 4; ++i) b.push_back(static_cast<byte>(dtpl >> (8 * i)));
                    b.insert(b.end(), 4, 0);
                    b.insert(b.end(), 4, 0xff);
                    b.insert(b.end(), 3, 0);
                    return b;
                };

                // Equip coat 10400 (0:9 -> 3:14) -> fame rises to 42180, max_fame=42180
                mark = c.emitted.size();
                require(s.receive(request(seed, 19, seq++, make_cmd19(0, 9, 10400u, 1u, 3, 14, 0u))), "fame cmd19 equip");
                const auto eq_n2257 = find_last_plain(mark, 2257);
                require(eq_n2257 && eq_n2257->size() >= 10, "fame noti2257 on equip");
                const auto eq_cur = gr::detail::u32le(std::span(*eq_n2257).subspan(2, 4));
                const auto eq_max = gr::detail::u32le(std::span(*eq_n2257).subspan(6, 4));
                require(eq_cur == 42180u && eq_max == 42180u, "GM fame 42000 preserved + 180 coat");

                // Unequip coat 10400 (3:14 -> 0:9) -> cur drops to 42000, max stays 42180
                mark = c.emitted.size();
                require(s.receive(request(seed, 19, seq++, make_cmd19(3, 14, 10400u, 1u, 0, 9, 0u))), "fame cmd19 unequip");
                const auto un_n2257 = find_last_plain(mark, 2257);
                require(un_n2257 && un_n2257->size() >= 10, "fame noti2257 on unequip");
                const auto un_cur = gr::detail::u32le(std::span(*un_n2257).subspan(2, 4));
                const auto un_max = gr::detail::u32le(std::span(*un_n2257).subspan(6, 4));
                require(un_cur == 42000u && un_max == 42180u, "GM fame stays 42000 and max_fame stays 42180");

                // Unchanged 3->3 swap must NOT emit redundant NOTI 2257
                mark = c.emitted.size();
                require(s.receive(request(seed, 19, seq++, make_cmd19(3, 14, 0u, 1u, 3, 15, 0u))), "fame cmd19 noop swap");
                require(!has_noti(mark, 2257), "no redundant NOTI 2257 on unchanged 3->3 swap");

                // CMD 507 buff consumable adds buff (+50 fame) -> emits NOTI 2257
                mark = c.emitted.size();
                ns::Bytes b507(12, 0);
                b507[0] = 66; b507[1] = 0; // slot 66
                b507[2] = 0;               // list = 0
                b507[3] = 1;               // action_type = 1
                require(s.receive(request(seed, 507, seq++, b507)), "fame cmd507 buff item");
                const auto bf_n2257 = find_last_plain(mark, 2257);
                require(bf_n2257 && bf_n2257->size() >= 10 &&
                        gr::detail::u32le(std::span(*bf_n2257).subspan(2, 4)) == 42050u,
                        "CMD 507 triggers NOTI 2257 +50 buff fame");

                // CMD 260 skill tree switch runs cleanly (0 -> 1)
                mark = c.emitted.size();
                ns::Bytes sw{1};
                require(s.receive(request(seed, 260, seq++, sw)), "fame cmd260 switch tree");
                require(has_noti(mark, 19), "CMD 260 sends NOTI 19");
            }

            // Never resend NOTI 2 mode 0 during live sync
            for (std::size_t i = 0; i < c.emitted.size(); ++i) {
                if (packet_id(c.emitted[i]) == 2 && i > 10) {
                    const auto body = server_plain(seed, c.emitted[i]);
                    require(!body.empty() && body[0] == 1, "livegm must never resend NOTI 2 mode 0");
                }
            }
            s.close();
        }
        std::filesystem::remove(gm_db);
    }
    for(const auto& event:all_journals){require(event.find("local-Test-password9")==std::string::npos&&event.find("plain_hex")==std::string::npos,"journal credential exclusion");}
    std::cout<<"{\"self_test\":true,\"map_hp_checkpoint\":true,\"paired_result_vitals\":true,\"town_reentry\":true,\"final_clock\":true,\"overlap_clock\":true,\"poll_budget\":true,\"fresh_vs_door\":true,\"real_sqlite_auth\":true,\"roster_ownership\":true,\"create_role\":true,\"select_existing_role\":true,\"persistent_coordinate_restore\":true,\"movement_map_bounds\":true,\"tutorial_committed_before_ack\":true,\"motion623_decode_only\":true,\"explicit124_only\":true,\"wrong_password_rejected\":true,\"sequence_replay_rejected\":true,\"checksum_failure_poisoned\":true,\"metadata_forgery_rejected\":true,\"emit_failure_poisoned\":true,\"network_operations\":false,\"target_execution\":false,\"native_client_acceptance\":false}\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

