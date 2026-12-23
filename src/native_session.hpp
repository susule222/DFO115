#pragma once
// Reusable isolated native session, extracted from firstflight's candidate flow.
// No sockets, process control, file paths, screenshots, fixture account creation,
// or automatic NOTI124. Caller owns a dedicated115 Store, native-state migration,
// per-connection fresh seed, externally serialized calls and callback lifetimes.
#include "native_auth.hpp"
#include "native_roster.hpp"
#include "native_character_layout.hpp"
#include "native_entry_layout.hpp"
#include "native_town_layout.hpp"
#include "native_options_layout.hpp"
#include "native_options_save.hpp"
#include "native_baseline.hpp"
#include "native_inventory_layout.hpp"
#include "native_inventory_move_layout.hpp"
#include "native_equipment_layout.hpp"
#include "native_inventory_use_layout.hpp"
#include "native_prologue_layout.hpp"
#include "native_prologue_bootstrap.hpp"
#include "native_replay_monsters.hpp"
#include "native_item_effects.hpp"
#include "store.hpp"
#include <chrono>
#include <functional>
#include <utility>

namespace dfo115::native_session {
using byte=native_login::byte;
using Bytes=native_login::Bytes;
struct Rectangle {int x,y,width,height;};
struct Scenario {
    std::uint32_t town{},area{};
    std::uint16_t spawn_x{},spawn_y{};
    std::vector<Rectangle> movable;
    // Explicit fixture-only switch, never inferred from a client flag.
    bool observe_slayer_prologue=false;
    bool replay_saved_slayer=false; // explicitly cloned save, not the ordinary service
    std::uint32_t channel_id=1;
    std::string channel_name="Local115 Lab";
    // Geometry must be supplied from the caller's independently checked PVF.
    // Only rectangle bounds, NOT pathing/speed/collision authority, are enforced.
    bool contains(int x,int y) const {
        if(x<0||x>4096||y<0||y>4096)return false;
        return std::any_of(movable.begin(),movable.end(),[&](const auto& r){
            return x>=r.x&&y>=r.y&&x<=r.x+r.width&&y<=r.y+r.height;
        });
    }
    void validate() const {
        if(replay_saved_slayer&&!observe_slayer_prologue)throw std::runtime_error("replay requires isolated prologue path");
        if(!town||town>65535||area>65535||movable.empty()||movable.size()>256)
            throw std::runtime_error("native scenario map or rectangle count invalid");
        for(const auto& r:movable)
            if(r.x<0||r.y<0||r.x>4096||r.y>4096||r.width<0||r.height<0||r.width>4096-r.x||r.height>4096-r.y)
                throw std::runtime_error("native scenario rectangle bounds invalid");
        if(!contains(spawn_x,spawn_y))throw std::runtime_error("native scenario spawn outside movable rectangles");
    }
};

class NativeSession final {
public:
    // Emit is synchronous: consume/copy the entire frame before returning;
    // throw on an incomplete write. Journal gets a complete JSON object and
    // never credentials or decrypted bodies. No callback may re-enter session.
    using Emit=std::function<void(std::span<const byte>)>;
    using Journal=std::function<void(std::string_view)>;
private:
    dfo::Store& store_;
    game_preface::Seed seed_{};
    Emit emit_;
    Journal journal_;
    Scenario scenario_;
    native_login::Authentication authentication_;
    std::optional<std::int64_t> selected_;
    std::optional<dfo::NativePosition> position_;
    std::uint32_t expected_sequence_{};
    std::optional<dfo::NativeBirth> bootstrap_;
    enum class RoomPhase { Idle, AwaitingBinding, AwaitingLoad, FinishSent, ClearEnabled,
                           ResultReceived, ReturnRequested, TownSent };
    RoomPhase room_phase_=RoomPhase::Idle;
    byte room_x_=0;
    struct Spawn {std::uint16_t uid;bool reported;};
    std::vector<Spawn> spawned_;
    bool room_reports_complete() const {
        return !spawned_.empty()&&std::all_of(spawned_.begin(),spawned_.end(),
            [](const Spawn& v){return v.reported;});
    }
    void publish_replay_map(byte x,std::int64_t revision){
        const auto count=native_prologue::bootstrap::rosters.at(x).size();
        if(count==3)publish_solo<3>(x,revision);
        else if(count==5)publish_solo<5>(x,revision);
        else throw std::runtime_error("unsupported solo profile");
    }
    template<std::size_t N>void publish_solo(byte x,std::int64_t revision){
        native_prologue::bootstrap::FreshRoomFields<N> f{};
        f.room_mode=1;f.seed=static_cast<std::uint32_t>(revision)+x;
        f.at9=0xffffffffu;std::fill(f.entry_parameters.begin()+4,f.entry_parameters.begin()+12,byte{0xff});
        const auto first=native_prologue::bootstrap::first_uid(x);
        std::vector<Spawn> next;
        next.reserve(N);
        for(std::size_t i=0;i<f.monsters.size();++i){
            // Non-overlapping runtime IDs keep a delayed death out of the next room.
            f.monsters[i].runtime_id=static_cast<std::uint16_t>(first+i);
            f.monsters[i].at17=100;
            next.push_back({f.monsters[i].runtime_id,false});
        }
        const auto frame=native_login::response(seed_,29,native_prologue::bootstrap::solo_map_fields(f,x),0);
        if(x!=0){
            const std::array<byte,1> ok{1};
            emit_(native_login::response(seed_,45,ok));
        }
        emit_(frame);
        room_x_=x;room_phase_=RoomPhase::AwaitingLoad;
        spawned_.swap(next);
    }
    bool started_{},closed_{},login_ack_sent_{},entry_sent_{},entry_complete_sent_{},staging_prologue_{},prologue_gate_matched_{};

    static std::string quoted(std::string_view value){
        std::string out="\"";
        for(const unsigned char c:value){
            if(c=='"'||c=='\\'){out+='\\';out+=static_cast<char>(c);}
            else if(c<0x20){constexpr char hex[]="0123456789abcdef";out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}
            else out+=static_cast<char>(c);
        }
        out+='"';return out;
    }
    void record(std::string_view event,std::string_view fields={}){
        std::string value="{\"event\":"+quoted(event);
        if(!fields.empty()){value+=',';value+=fields;}value+='}';journal_(value);
    }
    void record_town_stat_projection(std::int64_t role,bool wearing){
        if(scenario_.town!=38||scenario_.area!=0)return;
        const auto p=native_item_effects::male_slayer_lv1_town_fixture(wearing);
        record("town_stat_projection", "\"character_id\":"+std::to_string(role)+
            ",\"wearing_coat10400\":"+(wearing?"true":"false")+",\"vit\":"+std::to_string(p.vitality)+
            ",\"spi\":"+std::to_string(p.spirit)+",\"hp_max\":"+std::to_string(p.maxima.hp)+
            ",\"mp_max\":"+std::to_string(p.maxima.mp)+",\"physical_defense\":"+std::to_string(p.physical_defense)+
            ",\"magical_defense\":"+std::to_string(p.magical_defense)+R"(,"fixture_only":true,"current_vitals_written":false,"wire_stats_modified":false)");
    }
    void fault() noexcept {
        closed_=true;
        try{record("session_fault",R"("connection_should_close":true)");}catch(...){}
    }
    void ensure_open() const {
        if(closed_)throw std::runtime_error("native session is closed");
    }
    void send(std::uint16_t id,std::span<const byte> payload,byte kind=1){
        const auto frame=native_login::response(seed_,id,payload,kind);emit_(frame);
    }
    std::int64_t verified_account() const {
        ensure_open();return authentication_.verified_account();
    }
    std::int64_t owned_selected() {
        const auto account=verified_account();
        if(!selected_||!store_.role(account,*selected_))throw std::runtime_error("native selected role ownership missing");
        return *selected_;
    }
    std::vector<native_character::Row> rows(const std::vector<dfo::LocalRole>& roles) const {
        if(roles.size()>native_character::capacity)throw std::runtime_error("native roster capacity exceeded");
        std::vector<native_character::Row> out;
        for(const auto& role:roles){
            if(role.level!=1)throw std::runtime_error("native roster only supports level1");
            out.push_back({static_cast<std::uint16_t>(out.size()),role.name});
        }
        return out;
    }
    void send_roster(std::int64_t account){
        const auto role_rows=rows(store_.roles(account));
        send(2,native_character::roster(role_rows),0);
        record("roster_sent","\"account_id\":"+std::to_string(account)+",\"role_count\":"+std::to_string(role_rows.size()));
    }
    void select(std::span<const byte> payload,std::int64_t account){
        if(payload.size()!=16||!std::all_of(payload.begin()+4,payload.end(),[](byte b){return b==0;}))
            throw std::runtime_error("unverified select character schema");
        const auto slot=game_request::detail::u32le(payload);
        const auto roles=store_.roles(account);
        if(slot>=roles.size()||!store_.role(account,roles[slot].id))throw std::runtime_error("native character slot or ownership invalid");
        const auto& role=roles[slot];
        if(role.id<=0||role.id>=65535||role.level!=1)throw std::runtime_error("native actor or level outside candidate bounds");
        auto saved=store_.native_position(account,role.id);
        const auto born=scenario_.observe_slayer_prologue?store_.native_birth(account,role.id):std::nullopt;
        const bool staging=born&&born->stage!=dfo::NativeBirth::Stage::Completed;
        if(scenario_.replay_saved_slayer && (role.name!="LabSlayer9"||roles.size()!=1||!staging||!saved))
            throw std::runtime_error("replay save identity or state mismatch");
        if(staging&&(born->route!=native_prologue::slayer_route||(saved&&!scenario_.replay_saved_slayer)))
            throw std::runtime_error("prologue staging must use its source route without a town checkpoint");
        const auto x=saved?saved->x:static_cast<int>(scenario_.spawn_x);
        const auto y=saved?saved->y:static_cast<int>(scenario_.spawn_y);
        if(saved&&(saved->town!=static_cast<int>(scenario_.town)||saved->area!=static_cast<int>(scenario_.area)))
            throw std::runtime_error("saved map outside isolated scenario");
        if(!scenario_.contains(x,y))throw std::runtime_error("saved position outside movable rectangles");
        const native_entry::State state{role.name,static_cast<std::uint16_t>(role.id),0,scenario_.town,scenario_.area,static_cast<std::uint16_t>(x),static_cast<std::uint16_t>(y),static_cast<byte>(scenario_.channel_id)};
        // Fully encode before mutation/success output. Fresh position is committed
        // before SELECT success; any emit failure poisons the session for close.
        const auto option198=store_.native_account_option198(account);
        const auto options=store_.native_account_u16_options(account);
        std::vector<std::pair<unsigned,unsigned>> values;
        for(const auto& option:options)values.emplace_back(option.index,static_cast<std::uint16_t>(option.value));
        const auto option_blob=native_options::account_options(values);
        const auto owned_inventory=store_.native_inventory(account,role.id);
        std::vector<native_inventory::OrdinaryItem> inventory_rows;
        for(const auto& item:owned_inventory)inventory_rows.push_back({static_cast<std::uint16_t>(item.slot),item.template_id,item.data,item.durability});
        const auto worn=store_.equipment(account,role.id);
        std::vector<Bytes> worn_frames;
        for(const auto& item:worn){
            if(item.slot!=14||item.template_id!=10400||item.data!=0||item.durability<1||item.durability>60)
                throw std::runtime_error("unverified equipped record");
            const auto row=native_inventory::ordinary_record({14,10400,item.data,item.durability});
            worn_frames.push_back(native_login::response(seed_,14,native_inventory_use::worn_coat10400_update(row),0));
        }
        const native_stats::Entry addition{static_cast<std::uint16_t>(role.id),{1,1},0,native_baseline::slayer_level1_stats()};
        const std::array<Bytes,7> batch{
            native_login::response(seed_,4,native_entry::select_success(state)),
            native_login::response(seed_,2826,option_blob,0),
            native_login::response(seed_,2,native_entry::actor_basic(state),0),
            native_login::response(seed_,2,native_stats::actor_addition(addition),0),
            native_login::response(seed_,13,native_inventory::normal_bag(inventory_rows),0),
            native_login::response(seed_,19,native_baseline::slayer_skill_info(),0),
            native_login::response(seed_,24,native_entry::town_entry(state),0)};
        if(!saved&&!staging)saved=store_.save_native_position(account,role.id,static_cast<int>(scenario_.town),static_cast<int>(scenario_.area),x,y);
        else if(saved)record("persisted_position_loaded","\"character_id\":"+std::to_string(role.id)+",\"revision\":"+std::to_string(saved->revision));
        entry_sent_=false;entry_complete_sent_=false;
        for(const auto& frame:batch)emit_(frame);
        for(const auto& frame:worn_frames)emit_(frame);
        record("equipment_restore_sent","\"count\":"+std::to_string(worn.size())+R"(,"native_stats_recalculation":true,"server_formula_verified":false)");
        if(worn.empty()||(worn.size()==1&&worn.front().durability==60))
            record_town_stat_projection(role.id,!worn.empty());
        selected_=role.id;position_=staging?std::nullopt:saved;entry_sent_=true;staging_prologue_=staging;prologue_gate_matched_=false;
        bootstrap_.reset();room_phase_=RoomPhase::Idle;
        if(scenario_.replay_saved_slayer)record("replay_role_selected","\"name\":"+quoted(role.name)+",\"role\":"+std::to_string(role.id));
        if(staging)record("prologue_actor_staged",R"("route":7115,"town_checkpoint_written":false,"dungeon_admitted":false)");
        record("basic_character_initialization_sent",std::string(R"("source_job":"swordman","level":1,"hp_wire":5200,"mp_wire":4800,"inventory_rows":)")+std::to_string(inventory_rows.size())+R"(,"skills_per_bank":8,"combat_verified":false)");
        record("account_option198_loaded", "\"present\":"+std::string(option198?"true":"false")+",\"value\":"+(option198?std::to_string(option198->value):"null"));
        record("entry_candidate_sent","\"actor\":"+std::to_string(state.actor)+",\"town\":"+std::to_string(state.town)+",\"area\":"+std::to_string(state.area)+",\"x\":"+std::to_string(state.x)+",\"y\":"+std::to_string(state.y)+R"(,"packet_ids":[4,2826,2,2,13,19,24],"visual_acceptance":false)");
    }
    void create(std::span<const byte> payload,std::int64_t account){
        if(scenario_.replay_saved_slayer)throw std::runtime_error("replay roster is fixed");
        const auto request=native_character::create_request(payload);
        if(!native_character::observed_basic_options(request))throw std::runtime_error("nonbaseline character options unsupported");
        auto roles=store_.roles(account);
        auto existing=std::find_if(roles.begin(),roles.end(),[&](const auto& role){return role.name==request.name;});
        if(existing==roles.end()){
            if(roles.size()>=native_character::capacity||store_.role_name_exists(request.name))
                throw std::runtime_error("native character capacity or name conflict");
            // Validate both serializers before committing the new name.
            const auto slot=static_cast<std::uint16_t>(roles.size());
            (void)native_character::create_success(slot,request.name);
            auto preview=rows(roles);preview.push_back({slot,request.name});(void)native_character::roster(preview);
            const auto id=scenario_.observe_slayer_prologue ? store_.create_native_prologue_role(account,request.name,native_prologue::slayer_route) : store_.create_role(account,request.name);
            record("character_committed","\"account_id\":"+std::to_string(account)+",\"character_id\":"+std::to_string(id)+",\"name\":"+quoted(request.name)+R"(,"profession":0,"level":1)");
            roles=store_.roles(account);
            existing=std::find_if(roles.begin(),roles.end(),[&](const auto& role){return role.name==request.name;});
        }
        if(existing==roles.end())throw std::runtime_error("created character missing from owned roster");
        const auto slot=static_cast<std::uint16_t>(std::distance(roles.begin(),existing));
        const auto role_rows=rows(roles);
        const auto ack=native_login::response(seed_,5,native_character::create_success(slot,request.name));
        const auto roster=native_login::response(seed_,2,native_character::roster(role_rows),0);
        emit_(ack);emit_(roster);record("create_ack_and_roster_sent","\"slot\":"+std::to_string(slot));
    }
    bool receive_checked(const game_request::Frame& supplied){
        ensure_open();if(!started_)throw std::runtime_error("native session not started");
        if(supplied.raw.size()>65536)throw std::runtime_error("native session frame exceeds limit");
        // Public Frame has mutable metadata; validate against raw before trusting it.
        const auto frame=game_request::parse_frame(supplied.raw);
        if(frame.kind!=supplied.kind||frame.id!=supplied.id||frame.sequence!=supplied.sequence||frame.kind!=1)
            throw std::runtime_error("native frame metadata mismatch or noncommand");
        if(expected_sequence_>65535||frame.sequence!=expected_sequence_)
            throw std::runtime_error("native sequence replay, gap or exhausted");
        ++expected_sequence_;
        record("client_frame","\"id\":"+std::to_string(frame.id)+",\"sequence\":"+std::to_string(frame.sequence)+",\"bytes\":"+std::to_string(frame.raw.size()));
        const auto stage=authentication_.stage();
        if(stage==native_login::Authentication::Stage::precheck||stage==native_login::Authentication::Stage::login){
            if((stage==native_login::Authentication::Stage::precheck&&frame.id!=1554)||(stage==native_login::Authentication::Stage::login&&frame.id!=1))
                throw std::runtime_error("unexpected login stage command");
            auto plain=native_login::request(seed_,frame);const native_login::WipePlain wipe{plain};
            record("verified_decode","\"id\":"+std::to_string(frame.id)+R"(,"checksum_matches":true)");
            if(stage==native_login::Authentication::Stage::precheck){
                authentication_.precheck(frame,plain);const std::array<byte,4> pass{1,0,0,0};send(1554,pass);
                record("precheck_ack_sent",R"("business_pass":true,"account_authenticated":false)");return true;
            }
            if(!authentication_.login(frame,plain,[&](auto name,auto password){return store_.authenticate(name,password);} )){
                closed_=true;record("local_auth_rejected",R"("account_authenticated":false,"login_ack_sent":false,"connection_should_close":true)");return false;
            }
            const auto now=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            send(1,native_login::login_success(static_cast<std::uint32_t>(now)));login_ack_sent_=true;
            record("local_auth_accepted","\"account_id\":"+std::to_string(authentication_.verified_account())+R"(,"account_authenticated":true,"login_ack_sent":true)");return true;
        }
        const auto account=verified_account();
        const bool replay_command=scenario_.replay_saved_slayer&&
            (frame.id==37||frame.id==39||frame.id==45||frame.id==475||
             frame.id==46||frame.id==42||frame.id==36);
        if(frame.id!=2&&frame.id!=3&&frame.id!=7&&frame.id!=8&&frame.id!=848&&frame.id!=684&&frame.id!=5&&frame.id!=4&&frame.id!=143&&frame.id!=35&&frame.id!=623&&frame.id!=2377&&frame.id!=19&&frame.id!=44&&frame.id!=15&&!(scenario_.observe_slayer_prologue&&frame.id==16)&&!replay_command){
            record("post_login_unhandled","\"id\":"+std::to_string(frame.id)+R"(,"checksum_verified":false,"business_response_sent":false)");return true;
        }
        auto payload=native_login::request(seed_,frame);const native_login::WipePlain wipe{payload};
        record("post_login_verified","\"id\":"+std::to_string(frame.id)+",\"plain_bytes\":"+std::to_string(payload.size())+R"(,"checksum_matches":true)");
        switch(frame.id){
        case 3:
        case 7:{
            // 2.38.8.22 ACK3 (0x145344480: return to channel select) and
            // ACK7 (0x145348c70: return to character select) read u8(1) + u32(0).
            const std::array<byte,5> ok{1,0,0,0,0};
            send(frame.id,ok);
            selected_.reset();position_.reset();
            entry_sent_=false;entry_complete_sent_=false;
            staging_prologue_=false;prologue_gate_matched_=false;
            bootstrap_.reset();room_phase_=RoomPhase::Idle;
            record(frame.id==3?"menu_channel_select_acked":"menu_character_select_acked",
                   "\"ack\":"+std::to_string(frame.id));
            break;
        }
        case 8:
            if(native_login::requests_roster(payload))send_roster(account);
            else record("roster_request_shape_unhandled",R"("business_response_sent":false)");
            break;
        case 848:{Bytes ack(24,0);ack[0]=1;send(848,ack);break;}
        case 684:{
            const auto name=native_character::name_request(payload);
            if(store_.role_name_exists(name))throw std::runtime_error("character name occupied; refusal schema unverified");
            const std::array<byte,1> ack{1};send(684,ack);record("character_name_available","\"name\":"+quoted(name));break;
        }
        case 5:create(payload,account);break;
        case 4:
            if(scenario_.replay_saved_slayer && selected_){
                // A replay connection owns one attempt. A duplicate select must
                // not reset the pending binding or reissue inventory packets.
                record("replay_duplicate_select_ignored",R"("reset":false)");break;
            }
            select(payload,account);break;
        case 15:{
            // The original client's tutorial caller sends a nonzero source
            // dungeon ID. Merely seeing that command must never grant admission
            // or mark clear. First close the scene/bootstrap/room chain.
            const auto id=native_prologue::decode_gate(payload);
            const bool matched=staging_prologue_&&entry_complete_sent_&&selected_&&id==native_prologue::slayer_route;
            if(matched)(void)owned_selected();
            prologue_gate_matched_=matched;
            record("dungeon_gate_observed","\"dungeon_id\":"+std::to_string(id)+
                ",\"selected_role\":"+(selected_?std::to_string(*selected_):"null")+
                ",\"swordman_prologue\":"+(id==native_prologue::slayer_route?"true":"false")+
                ",\"pending_prologue_match\":"+(matched?"true":"false")+
                R"(,"admitted":false,"ack_sent":false)");
            if(scenario_.replay_saved_slayer && matched && !bootstrap_){
                const std::array<byte,1> ok{1};send(15,ok);
                record("replay_gate_ack_sent",R"("route":7115)");
            }
            break;
        }
        case 16:{
            if(!staging_prologue_||!prologue_gate_matched_){
                record("prologue_select_unmatched",R"("admitted":false,"ack_sent":false)");break;
            }
            (void)owned_selected();
            const auto request=native_prologue::decode_select(payload);
            constexpr char hex[]="0123456789abcdef";
            std::string tail;tail.reserve(request.native_tail.size()*2);
            for(const auto b:request.native_tail){tail+=hex[b>>4];tail+=hex[b&15];}
            record("prologue_select_observed","\"dungeon_id\":"+std::to_string(request.route)+
                ",\"difficulty\":"+std::to_string(request.difficulty)+",\"entry_option\":"+std::to_string(request.entry_option)+
                ",\"entry_mode\":"+std::to_string(request.entry_mode)+",\"scenario_tail\":"+quoted(tail)+
                ",\"source_route_match\":"+(request.route==native_prologue::slayer_route?"true":"false")+
                R"(,"admitted":false,"ack_sent":false)");
            if(scenario_.replay_saved_slayer && !bootstrap_ && request.route==native_prologue::slayer_route &&
               request.entry_option==0 && request.difficulty==0 && request.entry_mode==0){
                const auto role=owned_selected();
                const auto current=store_.native_birth(account,role);
                if(!current||current->route!=7115||current->stage==dfo::NativeBirth::Stage::Completed)
                    throw std::runtime_error("no pending local replay");
                namespace b=native_prologue::bootstrap;
                // Experimental solo ordinary profile. Leave optional lists off,
                // normal level1, no special initialization. No room admission until read-back.
                const auto selection=b::select_fields({0,0,0,1,1,0,false,0,1});
                b::DungeonFields fields{}; fields.difficulty=request.difficulty;
                fields.at30=0xff; // do not apply optional <5 global override
                const auto dungeon=b::dungeon_fields(fields);
                const std::array<byte,1> ok{1};
                const std::array<Bytes,3> frames{native_login::response(seed_,27,selection,0),
                    native_login::response(seed_,16,ok),native_login::response(seed_,28,dungeon,0)};
                const auto tag="r25-"+std::to_string(role)+"-"+std::to_string(current->revision);
                bootstrap_=store_.begin_native_birth(account,role,tag,current->revision);
                for(const auto& f:frames)emit_(f);
                room_phase_=RoomPhase::AwaitingBinding;
                record("replay_dungeon_binding_sent","\"route\":7115,\"role\":"+std::to_string(role)+",\"revision\":"+std::to_string(bootstrap_->revision)+R"(,"room_released":false)");
            }
            break;
        }
        case 37:{
            if(room_phase_!=RoomPhase::AwaitingLoad||!bootstrap_||payload.size()!=16||
               std::any_of(payload.begin(),payload.end(),[](byte v){return v!=0;})||
               store_.native_birth(account,owned_selected())!=bootstrap_){
                record("replay_load_out_of_stage",R"("acked":false)");break;
            }
            const std::array<byte,1> ok{1};
            const auto ack=native_login::response(seed_,37,ok);
            const auto done=native_login::response(seed_,30,native_prologue::solo_loading_finished,0);
            const auto info="\"route\":7115,\"map\":"+std::to_string(native_prologue::rooms[room_x_].map);
            emit_(ack);record(room_x_?"replay_next_room_load_acked":"replay_first_room_load_acked",info+R"(,"clear":false)");
            emit_(done);
            if(room_x_==0){
                const auto actor=owned_selected();
                send(3,native_prologue::bootstrap::solo_dungeon_state(actor),0);
                record("replay_actor_state_sent","\"actor\":"+std::to_string(actor)+R"(,"state":4,"notification":3)");
            }
            room_phase_=RoomPhase::FinishSent;
            record("replay_loading_finish_sent",info+R"(,"notification":30,"plain_bytes":5,"input_or_intro_verified":false)");
            break;
        }
        case 45:{
            const auto x=payload.empty()?-1:static_cast<int>(payload[0]);
            const auto y=payload.size()<2?-1:static_cast<int>(payload[1]);
            record("replay_map_request","\"bytes\":"+std::to_string(payload.size())+
                   ",\"x\":"+std::to_string(x)+",\"y\":"+std::to_string(y)+
                   ",\"special\":"+(payload.size()>10?std::to_string(payload[10]):"null")+
                   ",\"padding_zero\":"+(!payload.empty()&&payload.back()==0?"true":"false"));
            if(room_phase_!=RoomPhase::FinishSent||!bootstrap_||!room_reports_complete()||
               !native_prologue::bootstrap::next_right_step(room_x_,payload)||
               store_.native_birth(account,owned_selected())!=bootstrap_){
                record("replay_map_request_rejected",R"("map_sent":false)");break;
            }
            publish_replay_map(static_cast<byte>(room_x_+1),bootstrap_->revision);
            record("replay_map_transition_sent","\"ack\":45,\"notification\":29,\"map\":"+std::to_string(native_prologue::rooms[room_x_].map)+
                   ",\"entities\":"+std::to_string(spawned_.size())+",\"clear\":false");
            break;
        }
        case 46:case 42:case 36:{
            // The tutorial emits these in sequence after NOTI31. The opaque
            // 128-byte report is not an XP amount or proof of earned loot.
            const auto required=frame.id==46?RoomPhase::ClearEnabled:
                                frame.id==42?RoomPhase::ResultReceived:RoomPhase::ReturnRequested;
            const auto length=frame.id==46?128u:frame.id==42?0u:24u;
            if(room_phase_!=required||!bootstrap_||payload.size()!=length||
               store_.native_birth(account,owned_selected())!=bootstrap_){
                record("replay_exit_rejected","\"id\":"+std::to_string(frame.id)+R"(,"reason":"phase_size_or_revision")");break;
            }
            if(frame.id==46){
                room_phase_=RoomPhase::ResultReceived;
                record("replay_result_received",R"("bytes":128,"rewards":false,"persisted":false)");
                break;
            }
            const std::array<byte,1> ok{1};
            if(frame.id==42){
                send(42,ok);room_phase_=RoomPhase::ReturnRequested;
                record("replay_return_requested",R"("ack":42,"persisted":false)");break;
            }
            // CNTownModule::moveTownArea: two u32, two u16, one u8,
            // u32, u16 and two u8. Never echo submitted coordinates.
            const auto fields=std::span<const byte>(payload);
            const auto town=game_request::detail::u32le(fields.first(4));
            const auto area=game_request::detail::u32le(fields.subspan(4,4));
            record("replay_return_area","\"town\":"+std::to_string(town)+",\"area\":"+std::to_string(area)+
                   ",\"x\":"+std::to_string(game_request::detail::u16le(fields.subspan(8,2)))+
                   ",\"y\":"+std::to_string(game_request::detail::u16le(fields.subspan(10,2))));
            const auto x=native_prologue::return_x,y=native_prologue::return_y;
            if(town!=native_prologue::return_town||area!=native_prologue::return_area||
               town!=scenario_.town||area!=scenario_.area||!scenario_.contains(x,y)||
               payload[21]||payload[22]||payload[23]){
                record("replay_exit_rejected",R"("id":36,"reason":"destination_or_padding")");break;
            }
            const auto role=store_.role(account,owned_selected());
            if(!role||role->id<=0||role->id>=65535)throw std::runtime_error("invalid replay exit actor");
            const native_entry::State state{role->name,static_cast<std::uint16_t>(role->id),0,town,area,x,y};
            const auto area_users=native_login::response(seed_,24,native_entry::town_entry(state),0);
            send(36,ok);emit_(area_users);
            room_phase_=RoomPhase::TownSent;
            record("replay_town_sent",R"("ack":36,"notification":24,"town":38,"area":0,"x":1677,"y":222,"persisted":false)");
            break;
        }
        case 475:{
            // R30: the tutorial sends an empty command immediately after the
            // last death. NOTI31 permits the next client step, not a DB clear.
            if(room_phase_!=RoomPhase::FinishSent||!bootstrap_||!payload.empty()||
               !native_prologue::rooms.at(room_x_).boss||!room_reports_complete()||
               store_.native_birth(account,owned_selected())!=bootstrap_){
                record("replay_clear_request_rejected",R"("notification_sent":false)");break;
            }
            // ENABLE_CLEAR_DUNGEON reads a u32; zero avoids its optional update.
            const std::array<byte,4> no_update{};
            send(31,no_update,0);
            room_phase_=RoomPhase::ClearEnabled;
            record("replay_clear_enabled",R"("route":7115,"map":53130,"request":475,"notification":31,"plain_bytes":4,"rewards":false,"persisted":false)");
            break;
        }
        case 39:{
            // Visual reconciliation only. A client report is not trusted
            // damage, proof of a kill, a loot entitlement or a dungeon clear.
            if(room_phase_!=RoomPhase::FinishSent||!bootstrap_||
               store_.native_birth(account,owned_selected())!=bootstrap_){
                record("replay_report_rejected",R"("reason":"inactive_room")");break;
            }
            const auto report=native_prologue::solo_report(payload);
            if(!report){
                record("replay_report_rejected","\"reason\":\"length\",\"bytes\":"+std::to_string(payload.size()));break;
            }
            const auto uid=report->uid();
            if(!uid){
                record("replay_report_rejected","\"reason\":\"shape\",\"object\":"+std::to_string(report->object)+
                    ",\"rows\":"+std::to_string(report->rows)+",\"trailing_mask\":"+std::to_string(report->trailing_mask));break;
            }
            const auto it=std::find_if(spawned_.begin(),spawned_.end(),[&](const Spawn& v){return v.uid==*uid;});
            if(it==spawned_.end()){
                record("replay_report_rejected","\"reason\":\"not_spawned\",\"uid\":"+std::to_string(*uid));break;
            }
            const std::array<byte,1> ok{1};
            const auto ack=native_login::response(seed_,39,ok);
            if(it->reported){
                emit_(ack);
                record("replay_report_duplicate","\"uid\":"+std::to_string(*uid)+R"(,"notified":false)");break;
            }
            const auto notice=native_login::response(seed_,38,native_prologue::no_drop_death(*uid),0);
            emit_(ack);emit_(notice);it->reported=true;
            record("replay_death_notice_sent","\"uid\":"+std::to_string(*uid)+",\"unique_reports\":"+
                   std::to_string(std::count_if(spawned_.begin(),spawned_.end(),[](const Spawn& v){return v.reported;}))+
                   ",\"map\":"+std::to_string(native_prologue::rooms[room_x_].map)+R"(,"ack":39,"notification":38,"drops":0,"clear":false)");
            break;
        }
        case 143:{
            const auto role=owned_selected();const auto guide=native_town::decode_tutorial_change(payload);
            store_.save_tutorial(account,role,guide.index,guide.completed);send(143,native_town::tutorial_saved_ack());
            record("tutorial_committed_and_acked","\"index\":"+std::to_string(guide.index)+",\"completed\":"+(guide.completed?"true":"false"));break;
        }
        case 35:{
            const auto role=owned_selected();
            const auto move=native_town::decode_move(payload);
            if(staging_prologue_){record("prologue_staging_movement_ignored",R"("persisted":false)");break;}
            if(!position_)throw std::runtime_error("native selected position missing");
            if(position_->town!=static_cast<int>(scenario_.town)||position_->area!=static_cast<int>(scenario_.area)||!scenario_.contains(move.x,move.y)){
                record("movement_rejected_map_bounds",R"("persisted":false,"ack_sent":false)");break;
            }
            position_=store_.save_native_position(account,role,position_->town,position_->area,move.x,move.y);
            record("movement_committed","\"character_id\":"+std::to_string(role)+",\"x\":"+std::to_string(move.x)+",\"y\":"+std::to_string(move.y)+",\"revision\":"+std::to_string(position_->revision)+R"(,"ack_sent":false)");break;
        }
        case 19:{
            const auto role=owned_selected();
            if(!entry_sent_||!entry_complete_sent_)throw std::runtime_error("inventory move before completed entry");
            const auto request=native_inventory_move::decode_request(payload);
            record("inventory_move_verified_request","\"source_space\":"+std::to_string(request.source_space)+",\"source_slot\":"+std::to_string(request.source_slot)+",\"source_template\":"+std::to_string(request.source_template)+",\"count\":"+std::to_string(request.count)+",\"destination_space\":"+std::to_string(request.destination_space)+",\"destination_slot\":"+std::to_string(request.destination_slot)+",\"destination_template\":"+std::to_string(request.destination_template)+",\"extra\":"+std::to_string(request.extra)+",\"selection\":"+std::to_string(request.selection)+",\"flags\":["+std::to_string(request.flags[0])+","+std::to_string(request.flags[1])+","+std::to_string(request.flags[2])+"]");
            if(request.source_space==3||request.destination_space==3){
                const auto exchange=native_equipment::validate_coat10400_exchange(request);
                const auto ack=native_equipment::success_ack(request);
                const bool wearing=exchange.direction==native_equipment::Direction::wear;
                const auto item=wearing?store_.equip_native_coat(account,role,exchange.bag_slot)
                                       :store_.unequip_native_coat(account,role,exchange.bag_slot);
                record("equipment_exchange_committed","\"character_id\":"+std::to_string(role)+",\"wearing\":"+(wearing?"true":"false")+",\"bag_slot\":"+std::to_string(exchange.bag_slot)+",\"equipment_slot\":14,\"template_id\":"+std::to_string(item.template_id)+",\"durability\":"+std::to_string(item.durability)+",\"revision\":"+std::to_string(item.revision));
                send(19,ack);
                record("equipment_exchange_ack_sent",R"("native_stats_recalculation":true,"server_formula_verified":false,"retry":false)");
                if(!wearing||item.durability==60)record_town_stat_projection(role,wearing);
                break;
            }
            try {native_inventory_move::validate_empty_bag_move(request);}
            catch(const std::runtime_error&){
                record("inventory_move_rejected_shape",R"("persisted":false,"ack_sent":false,"close_for_authoritative_reload":true)");throw;
            }
            const auto slots=native_inventory_move::owned_move(request);
            const auto ack=native_inventory_move::success_ack(request); // encode before commit
            dfo::NativeInventoryItem moved{};
            try {moved=store_.move_native_inventory(account,role,slots.occupied,slots.empty);}
            catch(const dfo::NativeInventoryMoveRejected&){
                record("inventory_move_rejected_store",R"("persisted":false,"ack_sent":false,"close_for_authoritative_reload":true)");throw;
            }
            record("inventory_move_committed","\"character_id\":"+std::to_string(role)+",\"source_slot\":"+std::to_string(slots.occupied)+",\"destination_slot\":"+std::to_string(moved.slot)+",\"template_id\":"+std::to_string(moved.template_id)+",\"quantity\":"+std::to_string(moved.data)+",\"revision\":"+std::to_string(moved.revision));
            // This native ACK swaps slots. Emit ONCE; after failure disconnect,
            // never retry it. A new login reloads committed authoritative rows.
            send(19,ack);
            record("inventory_move_ack_sent",R"("native_slot_swap":true,"retry":false)");break;
        }
        case 44:{
            // Verification only: no write, HP update or ACK until the original
            // client's use/cooldown and current-vitals restore are verified.
            if(!entry_sent_||!entry_complete_sent_){
                record("inventory_use_observation_skipped",R"("reason":"entry_incomplete","persisted":false,"ack_sent":false)");break;
            }
            const auto role=owned_selected();
            native_inventory_use::UseRequest use{};
            try {
                use=native_inventory_use::decode_zero_padded(payload);
                native_inventory_use::validate_ordinary_shape(use);
            } catch(const std::runtime_error&) {
                record("inventory_use_observation_skipped",R"("reason":"unsupported_shape","persisted":false,"ack_sent":false)");break;
            }
            if(use.template_id!=1000||use.slot<65||use.slot>104){
                record("inventory_use_observation_skipped",R"("reason":"outside_strawberry_profile","persisted":false,"ack_sent":false)");break;
            }
            const auto bag=store_.native_inventory(account,role);
            const auto owned=std::find_if(bag.begin(),bag.end(),[&](const auto& item){
                return item.slot==use.slot&&item.template_id==use.template_id&&item.data>=1&&item.data<=1000&&item.durability==0;
            });
            record("inventory_use_observed", "\"slot\":"+std::to_string(use.slot)+
                ",\"template_id\":1000,\"owned_match\":"+(owned!=bag.end()?"true":"false")+
                R"(,"persisted":false,"ack_sent":false)");
            break;
        }
        case 2377:{
            // Scope is authenticated account, never a client-supplied account ID.
            // Unsupported shapes/options are observed but never given fake success.
            std::optional<native_options_save::Request> request;
            try {request=native_options_save::decode_request(payload);}
            catch(const std::runtime_error&) {
                record("option2377_shape_unhandled", "\"plain_bytes\":"+std::to_string(payload.size())+",\"scope\":"+(payload.size()>13?std::to_string(payload[13]):"null")+",\"group\":"+(payload.size()>14?std::to_string(payload[14]):"null")+R"(,"saved":false,"ack_sent":false)");break;
            }
            std::string fields="\"items\":[";
            for(const auto& e:request->entries){if(fields.back()!='[')fields+=',';fields+="{\"index\":"+std::to_string(e.index)+",\"value\":"+std::to_string(e.value)+"}";}
            fields+=']';record("option2377_verified_request",fields);
            try {native_options_save::validate_supported(*request);}
            catch(const std::runtime_error&) {record("option2377_semantics_unhandled",R"("saved":false,"ack_sent":false)");break;}
            const auto ack=native_options_save::success_ack(*request); // validate before mutation
            std::vector<std::pair<unsigned,int>> values;
            for(const auto& e:request->entries)values.emplace_back(e.index,e.value);
            const auto saved=store_.save_native_account_u16_options(account,values);
            record("account_u16_options_committed","\"account_id\":"+std::to_string(account)+",\"request_count\":"+std::to_string(values.size())+",\"stored_count\":"+std::to_string(saved.size()));
            send(2377,ack);
            record("account_u16_options_ack_sent", "\"item_count\":"+std::to_string(values.size()));break;
        }
        case 623:record("motion623_decode_only",R"("business_response_sent":false,"persisted":false)");break;
        default:record("post_login_decode_only","\"id\":"+std::to_string(frame.id)+R"(,"business_response_sent":false)");break;
        }
        return true;
    }
public:
    NativeSession(dfo::Store& store,std::span<const byte> seed,Emit emit,Journal journal,Scenario scenario)
        :store_(store),emit_(std::move(emit)),journal_(std::move(journal)),scenario_(std::move(scenario)){
        game_preface::validate_seed(seed);scenario_.validate();
        if(!emit_||!journal_)throw std::runtime_error("native session callbacks required");
        std::copy(seed.begin(),seed.end(),seed_.begin());
    }
    ~NativeSession(){SecureZeroMemory(seed_.data(),seed_.size());}
    NativeSession(const NativeSession&)=delete;NativeSession& operator=(const NativeSession&)=delete;
    void start(){
        try{ensure_open();if(started_)throw std::runtime_error("native banner already sent");
            const auto banner=game_preface::build_banner(seed_,scenario_.channel_name,1,scenario_.channel_id);emit_(banner);started_=true;
            record("banner_sent","\"account_authenticated\":false,\"channel_id\":"+std::to_string(scenario_.channel_id)+",\"channel_name\":"+quoted(scenario_.channel_name));
        }catch(...){fault();throw;}
    }
    bool receive(const game_request::Frame& frame){
        if(closed_)return false;
        try{return receive_checked(frame);}catch(...){fault();throw;}
    }
    // Explicit A/B control only. Never sent by receive/select automatically.
    // Idempotent false on already sent; failures poison the session.
    bool complete_entry(){
        try{ensure_open();(void)owned_selected();if(!entry_sent_)throw std::runtime_error("entry candidate not sent");
            if(entry_complete_sent_)return false;
            const std::array<byte,4> zero{};send(124,zero,0);entry_complete_sent_=true;
            record("entry_complete124_candidate_sent",R"("explicit_control":true,"visual_acceptance":false)");return true;
        }catch(...){fault();throw;}
    }
    void close() noexcept {closed_=true;}
    struct PendingRoom { std::int64_t role,revision; };
    std::optional<PendingRoom> pending_replay_room() const noexcept {
        if(closed_||!scenario_.replay_saved_slayer||!selected_||!bootstrap_||
           room_phase_!=RoomPhase::AwaitingBinding)return std::nullopt;
        return PendingRoom{*selected_,bootstrap_->revision};
    }
    std::string_view replay_phase() const noexcept {
        switch(room_phase_){
        case RoomPhase::AwaitingBinding:return "awaiting_binding";
        case RoomPhase::AwaitingLoad:return "awaiting_cmd37";
        case RoomPhase::FinishSent:return "noti30_sent";
        case RoomPhase::ClearEnabled:return "noti31_sent";
        case RoomPhase::ResultReceived:return "cmd46_received";
        case RoomPhase::ReturnRequested:return "ack42_sent";
        case RoomPhase::TownSent:return "noti24_sent";
        default:return "before_binding";
        }
    }
    bool release_checked_replay_room(std::int64_t role,std::int64_t revision){
        try {
            ensure_open();
            const auto pending=pending_replay_room();
            if(!pending||pending->role!=role||pending->revision!=revision||
               store_.native_birth(verified_account(),role)!=bootstrap_)return false;
            publish_replay_map(0,revision);
            record("replay_first_room_sent",R"("route":7115,"map":53127,"entities":3,"load_verified":false)");
            return true;
        }catch(...){fault();throw;}
    }
    bool closed() const noexcept{return closed_;}
    bool authenticated() const noexcept{return !closed_&&authentication_.stage()==native_login::Authentication::Stage::authenticated;}
    std::optional<std::int64_t> account() const {return authenticated()?authentication_.account():std::nullopt;}
    std::optional<std::int64_t> selected_role() const {return authenticated()?selected_:std::nullopt;}
    std::optional<dfo::NativePosition> position() const {return authenticated()?position_:std::nullopt;}
    bool login_ack_sent() const noexcept{return login_ack_sent_;}
    bool entry_sent() const noexcept{return entry_sent_;}
    bool entry_complete_sent() const noexcept{return entry_complete_sent_;}
    std::uint32_t expected_sequence() const noexcept{return expected_sequence_;}
};
}
