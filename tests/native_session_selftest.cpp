#include "../src/native_session.hpp"
#include <iostream>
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
            if(pass==0){again.close();require(!again.pending_replay_room(),"closed connection loses pending scope");continue;}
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
        for(byte uid:{byte{2},byte{0},byte{1}}){
            report[0]=uid;room.receive(request(seed,39,seq++,report));
            const auto& ack=fight.emitted.at(count);const auto& notice=fight.emitted.at(count+1);
            require(ack[0]==1&&packet_id(ack)==39&&server_plain(seed,ack)==Bytes({1,0,0,0,0,0,0,0}),"ACK39");
            require(notice[0]==0&&packet_id(notice)==38&&server_plain(seed,notice)==Bytes({uid,0,0,0,0,0,255,0}),"NOTI38 uid; no items");
            room.receive(request(seed,39,seq++,report));count+=3;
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
        count+=2;
        require(fight.emitted.size()==count&&packet_id(fight.emitted.back())==38&&db.native_birth(account,role)==active,"second room combat does not clear dungeon");
        const auto finish_one=[&](byte id){
            report[0]=id;room.receive(request(seed,39,seq++,report));count+=2;
            require(fight.emitted.size()==count&&packet_id(fight.emitted.back())==38&&
                server_plain(seed,fight.emitted.back()).at(0)==id,"death matches active UID");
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
        require(fight.emitted.size()==count&&room.replay_phase()=="noti31_sent","no early town or short result");
        room.receive(request(seed,46,seq++,Bytes(128)));
        room.receive(request(seed,46,seq++,Bytes(128)));
        room.receive(request(seed,42,seq++,Bytes{1}));
        require(fight.emitted.size()==count&&room.replay_phase()=="cmd46_received","no result ack or long return");
        room.receive(request(seed,42,seq++,Bytes{}));++count;
        room.receive(request(seed,42,seq++,Bytes{}));
        require(fight.emitted.size()==count&&packet_id(fight.emitted.back())==42&&
                fight.emitted.back()[0]==1&&server_plain(seed,fight.emitted.back())[0]==1,"single ACK42");
        destination[4]=1;room.receive(request(seed,36,seq++,destination));destination[4]=0;
        destination[0]=39;room.receive(request(seed,36,seq++,destination));destination[0]=38;
        destination.push_back(1);room.receive(request(seed,36,seq++,destination));destination.pop_back();
        require(fight.emitted.size()==count,"wrong return location or trailing data");
        room.receive(request(seed,36,seq++,destination));count+=2;
        room.receive(request(seed,36,seq++,destination));
        require(fight.emitted.size()==count&&room.replay_phase()=="noti24_sent"&&
                packet_id(fight.emitted[count-2])==36&&fight.emitted[count-2][0]==1&&
                server_plain(seed,fight.emitted[count-2])[0]==1&&
                packet_id(fight.emitted.back())==24&&fight.emitted.back()[0]==0,"single ACK36 and NOTI24");
        const auto town=server_plain(seed,fight.emitted.back());
        require(town.size()==20&&town[0]==38&&town[4]==0&&
                gr::detail::u16le(std::span(town).subspan(10,2))==role&&
                gr::detail::u16le(std::span(town).subspan(12,2))==1677&&
                gr::detail::u16le(std::span(town).subspan(14,2))==222,"server-owned destination");
        require(fight.emitted.size()==count&&db.native_birth(account,role)==active&&
                db.native_position(account,role)->x==1096&&db.native_position(account,role)->y==207&&
                db.native_inventory(account,role).empty(),"no fifth room, rewards, checkpoint mutation or fake completion");
        db.begin_native_birth(account,role,"test-newer-attempt",active->revision);
        room.receive(request(seed,39,seq++,report));
        require(fight.emitted.size()==count,"stale room denied");
        auto invalid=request(seed,39,seq,report);invalid.raw[7]^=1;
        rejects([&]{room.receive(invalid);});
        require(room.closed()&&fight.emitted.size()==count,"bad CMD39 checksum closes without reply");
    }
    for(const auto& event:all_journals){require(event.find("local-Test-password9")==std::string::npos&&event.find("plain_hex")==std::string::npos,"journal credential exclusion");}
    std::cout<<"{\"self_test\":true,\"real_sqlite_auth\":true,\"roster_ownership\":true,\"create_role\":true,\"select_existing_role\":true,\"persistent_coordinate_restore\":true,\"movement_map_bounds\":true,\"tutorial_committed_before_ack\":true,\"motion623_decode_only\":true,\"explicit124_only\":true,\"wrong_password_rejected\":true,\"sequence_replay_rejected\":true,\"checksum_failure_poisoned\":true,\"metadata_forgery_rejected\":true,\"emit_failure_poisoned\":true,\"network_operations\":false,\"target_execution\":false,\"native_client_acceptance\":false}\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

