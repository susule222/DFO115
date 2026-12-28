#pragma once
// Reusable isolated native session, extracted from firstflight's candidate flow.
// No sockets, process control, file paths, screenshots, fixture account creation,
// or automatic NOTI124. Caller owns a dedicated115 Store, native-state migration,
// per-connection fresh seed, externally serialized calls and callback lifetimes.
#include "native_auth.hpp"
#include "battle_observation.hpp"
#include "room_events.hpp"
#include "native_roster.hpp"
#include "native_character_layout.hpp"
#include "native_entry_layout.hpp"
#include "native_town_layout.hpp"
#include "native_options_layout.hpp"
#include "native_options_save.hpp"
#include "native_baseline.hpp"
#include "native_skills_mutation.hpp"
#include "native_inventory_layout.hpp"
#include "native_inventory_move_layout.hpp"
#include "native_equipment_layout.hpp"
#include "native_inventory_use_layout.hpp"
#include "native_prologue_layout.hpp"
#include "native_prologue_bootstrap.hpp"
#include "native_replay_monsters.hpp"
#include "native_item_effects.hpp"
#include "native_item_catalog.hpp"
#include "native_world.hpp"
#include "native_quest.hpp"
#include "native_fame.hpp"
#include "native_buff.hpp"
#include "native_profession.hpp"
#include "native_creature.hpp"
#include "native_disjoint.hpp"
#include "native_guild.hpp"
#include "native_events.hpp"
#include "native_misc_systems.hpp"
#include "native_dungeon.hpp"
#include "native_shop.hpp"
#include "native_adventure.hpp"
#include "store.hpp"
#include <bitset>
#include <chrono>
#include <ctime>
#include <functional>
#include <memory>
#include <unordered_set>
#include <utility>

namespace dfo115::native_session {
using byte=native_login::byte;
using Bytes=native_login::Bytes;
// Bind only skills the profile already knows. Never derive slots from
// the initial skill triples, change ranks, or generate new skills here.
inline Bytes replay_skill_info(const dfo::Store::ReplaySlots& slots,byte level){
    const auto rows=native_baseline::slayer_level1_skills();
    std::array<native_skills::Tree,2> banks{};
    for(std::size_t b=0;b<banks.size();++b){
        if(!slots[b].valid())throw std::runtime_error("invalid replay bar");
        banks[b].skills=rows;
        unsigned bound=0;
        for(auto& row:banks[b].skills){
            if(row.slot!=65535)throw std::runtime_error("unexpected baseline shortcut");
            if(row.id!=46&&row.id!=5)continue;
            if(row.rank!=1)throw std::runtime_error("unexpected initial active rank");
            row.slot=row.id==46?slots[b].upper:slots[b].hard;
            ++bound;
        }
        if(bound!=2)throw std::runtime_error("missing initial active skill");
    }
    return native_skills::skill_info(level,banks);
}
inline Bytes encode_skill_trees(unsigned level,const dfo::Store::SkillTreePair& pair){
    std::array<native_skills::Tree,2> banks{};
    for(std::size_t b=0;b<2;++b){
        banks[b].sp=pair[b].sp;
        banks[b].tp=pair[b].tp;
        banks[b].flag=0;
        banks[b].skills.reserve(pair[b].skills.size());
        for(const auto& row:pair[b].skills){
            banks[b].skills.push_back({row.id,row.rank,row.slot,row.commands});
        }
        banks[b].vp_point=pair[b].vp_point;
        banks[b].vp_intensions.reserve(pair[b].vp_intensions.size());
        for(const auto& vi:pair[b].vp_intensions){
            banks[b].vp_intensions.push_back({vi.slot,vi.id,vi.option});
        }
        banks[b].vp_variations.reserve(pair[b].vp_variations.size());
        for(const auto& vv:pair[b].vp_variations){
            banks[b].vp_variations.push_back({vv.id,vv.option,vv.flag});
        }
    }
    return native_skills::skill_info(level,banks);
}
struct Rectangle {int x,y,width,height;};
struct Scenario {
    std::uint32_t town{},area{};
    std::uint16_t spawn_x{},spawn_y{};
    std::vector<Rectangle> movable;
    // Explicit fixture-only switch, never inferred from a client flag.
    bool observe_slayer_prologue=false;
    bool replay_saved_slayer=false; // explicitly cloned save, not the ordinary service
    bool skill_tree_enabled=false; // R57: all-classes 115US PVF skill tree (SP, CMD29/28/331/483)
    bool full_systems_enabled=false; // Full town/Seria/quest/fame/buff/profession/guild/event systems
    bool emit_events_on_entry=false; // Opt-in NOTI108 on login (off until live-verified)
    std::uint64_t dungeon_return_debounce_ms=800; // Suppress spurious CMD 15 bounces right after CMD 132/42/17 return
    std::shared_ptr<const native_dungeon::Catalog> dungeon_catalog{};
    std::shared_ptr<const native_quest::Catalog> quest_catalog{};
    std::shared_ptr<const native_item::Catalog> item_catalog{};
    std::shared_ptr<const native_shop::Catalog> shop_catalog{};
    std::shared_ptr<const native_adventure::Catalog> adventure_catalog{};
    std::uint32_t channel_id=1;
    std::string channel_name="Local115 Lab";
    // Opt-in only for the isolated Lv2 two-berry desktop fixture.
    std::function<std::int64_t()> r41_clock{};
    bool observe_desktop_vitals=false;
    // Configured by the simulation only. Never use the QA reader as input.
    std::optional<dfo::ReplayRates> replay_rates{};
    bool sync_replay=false; // only an isolated, opted-in R45b lobby
    bool fresh_actors=false; // local prologue actor initialization; off by default
    bool map_health=false; // R46 isolated solo replay only
    bool field_control=false; // R45 isolated QA, no authority
    bool battle_control=false; // R44: server-only comparison in the first room
    bool battle_tick_log=false; // opt-in data already owned by this service
    // Geometry must be supplied from the caller's independently checked PVF.
    // Only rectangle bounds, NOT pathing/speed/collision authority, are enforced.
    bool contains(int x,int y) const {
        if(x<0||x>4096||y<0||y>4096)return false;
        return std::any_of(movable.begin(),movable.end(),[&](const auto& r){
            return x>=r.x&&y>=r.y&&x<=r.x+r.width&&y<=r.y+r.height;
        });
    }
    void validate() const {
        if(fresh_actors&&!map_health)throw std::invalid_argument("actor start requires isolated room health");
        if(map_health&&(!sync_replay||!replay_saved_slayer||!observe_slayer_prologue||
                       !replay_rates||replay_rates->hp_per_min))
            throw std::runtime_error("Map HP requires the isolated combat profile");
        if(sync_replay&&(!battle_tick_log||battle_control||field_control||!replay_rates||observe_desktop_vitals))
            throw std::runtime_error("cannot mix authoritative sync and diagnostic modes");
        if(field_control&&!battle_control)throw std::runtime_error("field control requires isolation");
        if(battle_control&&(!battle_tick_log||!replay_rates||*replay_rates!=dfo::ReplayRates{}))
            throw std::runtime_error("battle comparison requires logged zero-rate controls");
        if(battle_tick_log&&!replay_rates)throw std::runtime_error("missing battle clock");
        if(replay_rates&&(!r41_clock||observe_desktop_vitals))
            throw std::runtime_error("battle requires isolated server clock without observer");
        if(observe_desktop_vitals&&!r41_clock)throw std::runtime_error("R42 clock missing");
        if(r41_clock&&!replay_saved_slayer)throw std::runtime_error("R41 requires isolated prologue");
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
    std::optional<dfo::ReplayActorStart> actor_start_;
    dfo::Store::ReplaySlots bars_{};
    enum class RoomPhase { Idle, AwaitingBinding, AwaitingLoad, FinishSent, ClearEnabled,
                           ResultReceived, ReturnRequested, AbandonRequested, TownSent };
    RoomPhase room_phase_=RoomPhase::Idle;
    // Only validated post-bind progress on this connection counts.
    enum class Intro { Start, Seen30, SeenBoth };
    Intro intro_=Intro::Start;
    byte room_x_=0;
    struct Spawn {std::uint16_t uid;bool reported;std::int64_t attack_ordinal=0;};
    std::vector<Spawn> spawned_;
    // This run must finish every spawned object, even those credited on a
    // previous connection. Lifetime XP cannot prove this attempt completed.
    std::bitset<native_prologue::bootstrap::spawn_count> run_reports_{};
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
    std::optional<dfo::NativeBirth> town_selection_;
    std::optional<native_dungeon::ActiveRun> dungeon_run_;
    std::uint32_t dungeon_seed_counter_{1};
    std::uint64_t last_dungeon_return_ms_{0};
    std::vector<native_shop::BuybackEntry> npc_buyback_list_;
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
    void record_town_stat_projection(std::int64_t role,bool wearing,byte level){
        if(scenario_.town!=38||scenario_.area!=0)return;
        const auto p=native_item_effects::slayer_town_fixture(level,wearing);
        record("town_stat_projection", "\"character_id\":"+std::to_string(role)+
            ",\"level\":"+std::to_string(level)+",\"wearing_coat10400\":"+(wearing?"true":"false")+",\"vit\":"+std::to_string(p.vitality)+
            ",\"spi\":"+std::to_string(p.spirit)+",\"hp_max\":"+std::to_string(p.maxima.hp)+
            ",\"mp_max\":"+std::to_string(p.maxima.mp)+",\"physical_defense\":"+std::to_string(p.physical_defense)+
            ",\"magical_defense\":"+std::to_string(p.magical_defense)+R"(,"fixture_only":true,"current_vitals_written":false,"wire_stats_modified":false)");
    }
    // Explicit manual measurement is a local QA input, not an inferred
    // monster hit. The ordinary client protocol has no setter for this field.
    struct PendingStats {std::int64_t hp{},mp{},timestamp{};};
    PendingStats candidate_{};
    bool aligned_=false;
    std::int64_t snapshot_hp_=0,snapshot_mp_=0;
    std::int64_t last_sample_time_=0;
    std::optional<dfo::Store::EarlyHP> early_hp_;
    bool r41_active_=false;
    std::int64_t recovery_end_=0;
    std::int64_t combat_seq_=0;
    std::int64_t battle_due_=0;
    std::optional<dfo::ReplayClockClose> clear_clock_;
    bool tracks_final_clock() const{
        return scenario_.map_health&&r41_active_&&room_x_==3&&
               scenario_.replay_rates==dfo::ReplayRates{0,room_events::coated_lv2_mp_per_min,0};
    }
    dfo::BattleResult battle_step(dfo::ReplayBattle op,std::int64_t now){
        if(!scenario_.replay_rates||!r41_active_||!bootstrap_||closed_||!entry_complete_sent_||
           room_phase_!=RoomPhase::FinishSent||selected_role()!=1)
            throw dfo::BattleRejected("battle unavailable");
        const auto result=store_.step_battle(verified_account(),owned_selected(),*bootstrap_,
            room_x_,*scenario_.replay_rates,op,now,
            actor_start_&&op.kind==dfo::ReplayBattle::Kind::Enter&&room_x_==0?&*actor_start_:nullptr);
        if(op.kind==dfo::ReplayBattle::Kind::Enter)actor_start_.reset();
        combat_seq_=result.sequence;
        const auto delay=result.recheck_ms;
        battle_due_=(now<INT64_MAX-delay)?now+delay:INT64_MAX;
        return result;
    }
    static constexpr const char* profile_="r41-lv2-coat-7115";
    void log_vitals(std::string_view what,const dfo::NativeVitals& v){
        record(what,"\"hp\":"+std::to_string(v.hp)+",\"max\":"+std::to_string(v.hp_max)+
            ",\"mp\":"+std::to_string(v.mp)+",\"mp_max\":"+std::to_string(v.mp_max)+
            ",\"revision\":"+std::to_string(v.revision)+",\"attempt\":"+
            std::to_string(bootstrap_?bootstrap_->revision:0)+",\"room\":"+std::to_string(room_x_));
    }
    void open_health(std::int64_t account,std::int64_t role){
        clear_clock_.reset();
        early_hp_.reset();r41_active_=false;aligned_=false;candidate_={};last_sample_time_=0;
        if(!scenario_.r41_clock||!bootstrap_)return;
        const auto gear=store_.equipment(account,role);
        const auto level=role==1?native_prologue::bootstrap::replay_level(store_.replay_experience(account,role)):0;
        if(level==1&&scenario_.fresh_actors&&scenario_.map_health&&role==1&&gear.size()==1&&
           gear.front().slot==14&&gear.front().template_id==10400&&
           gear.front().data==0&&gear.front().durability==60){
            try{
                early_hp_=store_.early_hp(account,role,*bootstrap_,room_x_);
                const auto& x=*early_hp_;
                if(x.last_exit>=0&&x.last_exit+1==x.room)
                    record("r54_l1_carry_hp","\"room\":"+std::to_string(x.room)+
                        ",\"last_hp\":"+std::to_string(x.ceiling)+",\"cap\":"+std::to_string(x.cap));
                else record("r54_l1_wait_hp",R"("has_new_sample":false)");
            }catch(const dfo::BattleRejected&){
                record("r54_l1_skipped",R"("reason":"no_clean_early_profile")");
            }
            return;
        }
        if(role!=1||level!=2||
           gear.size()!=1||gear.front().slot!=14||gear.front().template_id!=10400||
           gear.front().data!=0||gear.front().durability!=60){
            record("r41_inactive",R"("reason":"unsupported_role_or_gear")");return;
        }
        const auto maximum=native_item_effects::slayer_town_fixture(2,true).maxima;
        const dfo::TrustedBaselineVitals base{maximum.hp,maximum.hp,maximum.mp,maximum.mp,profile_};
        store_.initialize_native_vitals_if_missing(account,role,base);
        const auto now=scenario_.r41_clock();
        r41_active_=true;
        const auto v=scenario_.replay_rates?
            battle_step({dfo::ReplayBattle::Kind::Enter,0,0},now).vitals:
            store_.refresh_native_recovery(account,role,now);
        log_vitals("r41_room_health",v);
        // A short window also finishes a pending recovery on fast reconnect.
        if(now<=INT64_MAX-1000)recovery_end_=now+1000;
    }
    void try_berry(const native_inventory_use::UseRequest& use,std::int64_t account,std::int64_t role){
        using P=native_item_effects::StrawberryProfile;
        if(!r41_active_||!bootstrap_||room_phase_!=RoomPhase::FinishSent||!scenario_.r41_clock){
            record("r41_use_rejected",R"("reason":"outside_loaded_room","ack":false)");return;
        }
        const auto now=scenario_.r41_clock();
        if(scenario_.replay_rates)battle_step({dfo::ReplayBattle::Kind::Tick,0,0},now);
        const dfo::TrustedStrawberryProfile profile{true,P::hp_amount,P::recovery_duration_ms,
            P::pvf_cooldown_ms,profile_,false};
        const auto op="r41:"+std::to_string(bootstrap_->revision);
        dfo::NativeConsumeResult result;
        try{
            result=store_.consume_native_strawberry(account,role,op,use.token,use.slot,profile,now,&*bootstrap_);
        }catch(const dfo::NativeConsumableRejected&){
            record("r41_use_rejected",R"("reason":"stale_or_invalid","ack":false)");return;
        }
        using State=dfo::NativeConsumeResult::State;
        if(result.state!=State::Applied){
            const auto reason=result.state==State::Replayed?std::string("duplicate"):result.reason;
            record("r41_use_rejected","\"reason\":"+quoted(reason)+R"(,"ack":false)");return;
        }
        recovery_end_=now+P::recovery_duration_ms;
        if(scenario_.replay_rates){
            // 60 HP in 1000 ms: the first whole point is due at 17 ms.
            constexpr auto first=(P::recovery_duration_ms+P::hp_amount-1)/P::hp_amount;
            battle_due_=std::min<std::int64_t>(battle_due_,now+first);
        }
        aligned_=false;candidate_={};
        record("r41_berry_committed","\"slot\":"+std::to_string(use.slot)+
            ",\"remaining\":"+std::to_string(result.remaining?result.remaining->data:0)+
            ",\"hp_before\":"+std::to_string(result.vitals.hp)+
            ",\"duration_ms\":"+std::to_string(P::recovery_duration_ms)+
            ",\"cooldown_ms\":"+std::to_string(result.cooldown_ready_utc_ms-now));
        // ACK drives the client's ordinary stack decrement. Do not send a second removal.
        send(44,native_inventory_use::success_ack(use));
        record("r41_berry_ack",R"("id":44,"ack":true)");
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
    void send_replay_xp(int total){
        send(37,native_prologue::bootstrap::solo_experience(total),0);
        record("replay_xp_sent","\"notification\":37,\"level\":"+
               std::to_string(native_prologue::bootstrap::replay_level(total))+",\"total\":"+std::to_string(total));
    }
    std::int64_t verified_account() const {
        ensure_open();return authentication_.verified_account();
    }
    std::int64_t owned_selected() {
        const auto account=verified_account();
        if(!selected_||!store_.role(account,*selected_))throw std::runtime_error("native selected role ownership missing");
        return *selected_;
    }
    std::uint16_t account_char_slot_limit(std::int64_t account) const {
        if (!scenario_.full_systems_enabled) return native_character::capacity;
        return store_.load_account_char_slot_limit(account, native_character::base_capacity_115);
    }
    std::vector<native_character::Row> rows(const std::vector<dfo::LocalRole>& roles) const {
        const auto slot_cap = account_char_slot_limit(verified_account());
        if(roles.size()>slot_cap)throw std::runtime_error("native roster capacity exceeded");
        std::vector<native_character::Row> out;
        for(const auto& role:roles){
            if(!scenario_.full_systems_enabled&&role.level!=1)throw std::runtime_error("native roster only supports level1");
            if(scenario_.full_systems_enabled){
                const auto prof=store_.load_character_profile(verified_account(),role.id);
                out.push_back({static_cast<std::uint16_t>(out.size()),role.name,prof.level,prof.job,prof.grow_type,prof.fame});
            }else{
                const int balance=scenario_.replay_saved_slayer?store_.replay_experience(verified_account(),role.id):0;
                out.push_back({static_cast<std::uint16_t>(out.size()),role.name,native_prologue::bootstrap::replay_level(balance)});
            }
        }
        return out;
    }
    void send_roster(std::int64_t account){
        const auto slot_cap = account_char_slot_limit(account);
        const auto role_rows=rows(store_.roles(account));
        send(2,native_character::roster(role_rows, slot_cap),0);
        if(scenario_.full_systems_enabled){
            const auto adv=store_.load_adventure_profile(account);
            send(1363,native_adventure::encode_noti1363_club_name(adv.club_name),0);
        }
        record("roster_sent","\"account_id\":"+std::to_string(account)+",\"role_count\":"+std::to_string(role_rows.size())+",\"slot_limit\":"+std::to_string(slot_cap));
    }
    static Bytes full_actor_addition(std::int64_t role,std::uint64_t xp,const native_stats::Stats& base,std::uint32_t fame=0){
        if(role<=0||role>=65535)
            throw std::runtime_error("outside full addition actor range");
        return native_stats::actor_addition({static_cast<std::uint16_t>(role),{1,1},xp,base,fame});
    }
    native_stats::Stats build_character_base_stats(std::int64_t account,std::int64_t role_id,unsigned level) const {
        auto base=native_baseline::slayer_unadvanced_stats(level);
        if(scenario_.full_systems_enabled){
            const auto prof=store_.load_character_profile(account,role_id);
            base=native_baseline::character_stats_for_job(prof.job,prof.grow_type,level);
            const auto cs=store_.load_character_stats(account,role_id);
            if(cs.enabled){
                base.hp=cs.hp_max;
                base.mp=cs.mp_max;
                base.core={cs.str,cs.intl,cs.vit,cs.spr};
                base.element={cs.elem_fire,cs.elem_water,cs.elem_light,cs.elem_dark};
                base.movement=cs.move_speed;
                base.attack_casting={cs.attack_speed,cs.cast_speed};
                base.recovery_jump={cs.hit_recovery,cs.jump_power};
                base.inventory=cs.inventory_limit;
            }
            const auto adv_prof=store_.load_adventure_profile(account);
            const auto adv_bonus=effective_adventure_catalog().stat_bonus_for_level(std::max<std::uint32_t>(1u,adv_prof.club_level));
            if(adv_bonus>0u){
                const auto add_u16=[adv_bonus](std::uint16_t v)->std::uint16_t{
                    const std::uint32_t sum=static_cast<std::uint32_t>(v)+adv_bonus;
                    return sum>0xffffu?0xffffu:static_cast<std::uint16_t>(sum);
                };
                base.core={add_u16(base.core[0]),add_u16(base.core[1]),add_u16(base.core[2]),add_u16(base.core[3])};
            }
        }
        return base;
    }
    static Bytes slayer_addition(std::int64_t role,int xp,const native_stats::Stats& base,std::uint32_t fame=0){
        if(role<=0||role>=65535||xp<0||xp>=native_progression::thresholds.back())
            throw std::runtime_error("outside replay addition profile");
        return native_stats::actor_addition({static_cast<std::uint16_t>(role),{1,1},
            static_cast<std::uint64_t>(xp),base,fame});
    }
    // The login and level-change paths must encode the same persisted slots.
    // This is a client view refresh only: never issue a grant or write equipment.
    std::vector<Bytes> worn_updates(const std::vector<dfo::NativeInventoryItem>& worn) const {
        if(worn.size()>1)throw std::runtime_error("unexpected worn slots for this profile");
        std::vector<Bytes> worn_frames;
        for(const auto& item:worn){
            if(item.slot!=14||item.template_id!=10400||item.data!=0||item.durability<1||item.durability>60)
                throw std::runtime_error("unverified equipped record");
            const auto row=native_inventory::ordinary_record({14,10400,item.data,item.durability});
            worn_frames.push_back(native_login::response(seed_,14,native_inventory_use::worn_coat10400_update(row),0));
        }
        return worn_frames;
    }
    std::vector<Bytes> build_full_worn_frames(std::int64_t account,std::int64_t role_id,std::size_t* out_count=nullptr) const {
        const auto worn_eq=store_.load_equipment_any(account,role_id);
        const auto worn_av=store_.load_worn_avatars(account,role_id);
        const auto worn_cr=store_.load_worn_creatures(account,role_id);
        std::vector<native_equipment::WornRecordItem> av_items;
        av_items.reserve(worn_av.size());
        for(const auto& a:worn_av){
            if(a.slot<=49&&a.template_id!=0) av_items.push_back({a.slot,a.template_id,1u,0u,true,a.option_val,a.expire_unix});
        }
        std::vector<native_equipment::WornRecordItem> all_noti14;
        all_noti14.reserve(worn_eq.size()+av_items.size()+worn_cr.size());
        for(const auto& e:worn_eq){
            if(e.slot>=1&&e.slot<=49&&e.template_id!=0){
                all_noti14.push_back({static_cast<std::uint16_t>(e.slot),e.template_id,e.data,e.durability,false,0u,0});
            }
        }
        for(const auto& a:av_items) all_noti14.push_back(a);
        for(const auto& c:worn_cr){
            if(c.slot<=49&&c.template_id!=0){
                all_noti14.push_back({c.slot,c.template_id,c.hunger,0u,false,0u,0});
            }
        }
        if(out_count)*out_count=all_noti14.size();
        std::vector<Bytes> frames;
        if(!av_items.empty()&&role_id>0&&role_id<65535){
            frames.push_back(native_login::response(
                seed_,328,native_equipment::encode_noti328_worn_appearance(static_cast<std::uint16_t>(role_id),av_items),0));
        }
        if(!all_noti14.empty()){
            frames.push_back(native_login::response(
                seed_,14,native_equipment::encode_noti14_worn_items(all_noti14),0));
        }
        return frames;
    }
    void emit_appearance_update(std::int64_t account,std::int64_t role_id) {
        if(!scenario_.full_systems_enabled||role_id<=0||role_id>=65535) return;
        const auto worn_av=store_.load_worn_avatars(account,role_id);
        std::vector<native_equipment::WornRecordItem> items;
        items.reserve(worn_av.size());
        for(const auto& a:worn_av){
            if(a.slot<=47&&a.template_id!=0) items.push_back({a.slot,a.template_id,1u,0u,true,a.option_val,a.expire_unix});
        }
        send(328,native_equipment::encode_noti328_worn_appearance(static_cast<std::uint16_t>(role_id),items),0);
    }
    void select(std::span<const byte> payload,std::int64_t account){
        if(payload.size()!=16||!std::all_of(payload.begin()+4,payload.end(),[](byte b){return b==0;}))
            throw std::runtime_error("unverified select character schema");
        const auto slot=game_request::detail::u32le(payload);
        const auto roles=store_.roles(account);
        if(slot>=roles.size()||!store_.role(account,roles[slot].id))throw std::runtime_error("native character slot or ownership invalid");
        const auto& role=roles[slot];
        if(role.id<=0||role.id>=65535||(!scenario_.full_systems_enabled&&role.level!=1))throw std::runtime_error("native actor or level outside candidate bounds");
        auto saved=store_.native_position(account,role.id);
        const auto born=scenario_.observe_slayer_prologue?store_.native_birth(account,role.id):std::nullopt;
        const bool staging=born&&born->stage!=dfo::NativeBirth::Stage::Completed;
        if(scenario_.replay_saved_slayer && (role.name!="LabSlayer9"||roles.size()!=1||!born||born->route!=native_prologue::slayer_route||!saved))
            throw std::runtime_error("replay save identity or state mismatch");
        if(staging&&(born->route!=native_prologue::slayer_route||(saved&&!scenario_.replay_saved_slayer)))
            throw std::runtime_error("prologue staging must use its source route without a town checkpoint");
        auto eff_town=scenario_.town;
        auto eff_area=scenario_.area;
        int x=saved?saved->x:static_cast<int>(scenario_.spawn_x);
        int y=saved?saved->y:static_cast<int>(scenario_.spawn_y);
        if(saved&&scenario_.full_systems_enabled){
            eff_town=static_cast<std::uint32_t>(saved->town);
            eff_area=static_cast<std::uint32_t>(saved->area);
            const auto clamped=native_world::clamp_to_area(eff_town,eff_area,static_cast<std::uint16_t>(x),static_cast<std::uint16_t>(y));
            x=clamped.x;y=clamped.y;
        }else{
            if(saved&&(saved->town!=static_cast<int>(scenario_.town)||saved->area!=static_cast<int>(scenario_.area)))
                throw std::runtime_error("saved map outside isolated scenario");
            if(!scenario_.contains(x,y))throw std::runtime_error("saved position outside movable rectangles");
        }
        const int xp=scenario_.replay_saved_slayer?store_.replay_experience(account,role.id):0;
        const auto full_prof=scenario_.full_systems_enabled?store_.load_character_profile(account,role.id):dfo::Store::CharacterProfile{};
        const auto level=scenario_.full_systems_enabled?full_prof.level:native_prologue::bootstrap::replay_level(xp);
        const auto base=build_character_base_stats(account,role.id,level);
        native_entry::State state{role.name,static_cast<std::uint16_t>(role.id),0,eff_town,eff_area,static_cast<std::uint16_t>(x),static_cast<std::uint16_t>(y),level,static_cast<byte>(scenario_.channel_id)};
        std::uint32_t digest_level=0;
        std::optional<dfo::Store::SkillTreePair> skill_trees;
        if(scenario_.full_systems_enabled||scenario_.skill_tree_enabled){
            skill_trees=store_.load_skill_trees(account,role.id,level);
        }
        if(scenario_.full_systems_enabled){
            state.job=full_prof.job;
            state.grow_type=full_prof.grow_type;
            state.gold=full_prof.gold;
            state.cash=full_prof.cera;
            state.fatigue_used=full_prof.fatigue_used;
            state.fatigue_max=full_prof.fatigue_max;
            {
                const auto now_unix=std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                for(const auto& c:store_.load_active_contracts(account,now_unix)){
                    if(c.expire_unix>now_unix){
                        state.active_contracts.emplace_back(
                            c.contract_type,
                            static_cast<std::uint64_t>(c.expire_unix-now_unix));
                        if(c.contract_type==0x75u&&state.fatigue_max<234u)state.fatigue_max=234u;
                        else if(c.contract_type==0x76u&&state.fatigue_max<273u)state.fatigue_max=273u;
                    }
                }
            }
            state.completed_tutorials=store_.completed_tutorials(account,role.id);
            digest_level=store_.load_story_digest_level(account,role.id);
            if(digest_level==0&&std::any_of(state.completed_tutorials.begin(),state.completed_tutorials.end(),[](unsigned idx){return idx>=31;})){
                digest_level=level;
                store_.save_story_digest_level(account,role.id,digest_level);
            }
            std::unordered_set<std::uint16_t> active_set;
            for(const auto& q:store_.load_quests(account,role.id)){
                if(q.status=="active"){
                    state.active_quests.emplace_back(q.quest_id,q.progress);
                    active_set.insert(q.quest_id);
                }
            }
            {
                const auto saved_alarms=store_.load_quest_alarms(account,role.id);
                std::size_t n_alarm=0;
                if(saved_alarms){
                    for(const auto qid:*saved_alarms){
                        if(n_alarm>=4)break;
                        if(qid>0&&qid<65535u&&active_set.contains(static_cast<std::uint16_t>(qid))){
                            state.alarm_quests[n_alarm++]=qid;
                        }
                    }
                }else{
                    const auto& qcat=effective_quest_catalog();
                    for(const auto& [qid,_]:state.active_quests){
                        if(n_alarm>=4)break;
                        const auto* def=qcat.find(qid);
                        if(def&&def->grade=="[epic]")continue;
                        state.alarm_quests[n_alarm++]=qid;
                    }
                }
            }
            const auto famed_prof=recalculate_and_apply_fame(account,role.id,false);
            state.fame=famed_prof.fame;
        }
        // Fully encode before mutation/success output. Fresh position is committed
        // before SELECT success; any emit failure poisons the session for close.
        const auto option198=store_.native_account_option198(account);
        const auto options=store_.native_account_u16_options(account);
        std::vector<std::pair<unsigned,unsigned>> values;
        for(const auto& option:options)values.emplace_back(option.index,static_cast<std::uint16_t>(option.value));
        const auto option_blob=native_options::account_options(values);
        std::optional<Bytes> char_options_2827;
        if(scenario_.full_systems_enabled){
            const auto char_opts=store_.native_character_u16_options(account,role.id);
            std::vector<native_options::CharacterU16Value> char_values;
            char_values.reserve(char_opts.size());
            for(const auto& opt:char_opts){
                char_values.push_back({static_cast<std::uint8_t>(opt.group),
                                       static_cast<std::uint16_t>(opt.index),
                                       static_cast<std::uint16_t>(opt.value)});
            }
            const auto char_option_blob=native_options::character_options(char_values,/*default_buff_icons_visible=*/true);
            char_options_2827=native_login::response(seed_,native_options::character_notification,char_option_blob,0);
        }
        if(scenario_.full_systems_enabled&&scenario_.item_catalog){
            const auto repaired=store_.repair_inventory_classification(account,role.id,
                [&](std::uint32_t tpl){return make_item_grant_policy(tpl,0);});
            if(repaired>0){
                record("inventory_classification_repaired","\"character_id\":"+std::to_string(role.id)+
                    ",\"count\":"+std::to_string(repaired));
            }
        }
        const auto owned_inventory=store_.native_inventory(account,role.id);
        std::vector<native_inventory::OrdinaryItem> inventory_rows;
        for(const auto& item:owned_inventory)inventory_rows.push_back({static_cast<std::uint16_t>(item.slot),item.template_id,item.data,item.durability});
        const auto worn=scenario_.full_systems_enabled?std::vector<dfo::NativeInventoryItem>{}:store_.equipment(account,role.id);
        std::size_t restored_worn_count=worn.size();
        const auto worn_frames=scenario_.full_systems_enabled
            ? build_full_worn_frames(account,role.id,&restored_worn_count)
            : worn_updates(worn);
        const auto slots=scenario_.replay_saved_slayer?store_.replay_slots(account,role.id):dfo::Store::ReplaySlots{};

        const auto skill_payload=scenario_.skill_tree_enabled
            ? encode_skill_trees(level,*skill_trees)
            : (scenario_.replay_saved_slayer?replay_skill_info(slots,level):native_baseline::slayer_skill_info());
        std::vector<native_inventory::OrdinaryItem> safe_rows, vault_rows;
        if(scenario_.full_systems_enabled){
            for(const auto& it:store_.load_cargo_items(account,role.id,2u)){
                if(it.slot>0&&it.slot<=0x7fff&&it.template_id>0)
                    safe_rows.push_back({static_cast<std::uint16_t>(it.slot),it.template_id,it.data,it.durability});
            }
            for(const auto& it:store_.load_cargo_items(account,role.id,0x2du)){
                if(it.slot>0&&it.slot<=0x7fff&&it.template_id>0)
                    vault_rows.push_back({static_cast<std::uint16_t>(it.slot),it.template_id,it.data,it.durability});
            }
        }
        const auto cargo_safe=native_login::response(seed_,13,native_inventory::cargo_space(2,24,safe_rows),0);
        const auto cargo_vault=native_login::response(seed_,13,native_inventory::cargo_space(0x2d,8,vault_rows),0);
        const auto seen_cinematics=native_login::response(seed_,1352,native_misc::encode_seen_cinematics_all(),0);
        const auto story_digest=native_login::response(seed_,1370,native_misc::encode_story_digest_level(digest_level),0);
        const std::array<Bytes,7> batch{
            native_login::response(seed_,4,native_entry::select_success(state)),
            native_login::response(seed_,2826,option_blob,0),
            native_login::response(seed_,2,native_entry::actor_basic(state),0),
            native_login::response(seed_,2,scenario_.full_systems_enabled?full_actor_addition(role.id,full_prof.exp,base,state.fame):slayer_addition(role.id,xp,base,state.fame),0),
            native_login::response(seed_,13,native_inventory::normal_bag(inventory_rows),0),
            native_login::response(seed_,19,skill_payload,0),
            native_login::response(seed_,24,native_entry::town_entry(state),0)};
        if(!saved&&!staging)saved=store_.save_native_position(account,role.id,static_cast<int>(scenario_.town),static_cast<int>(scenario_.area),x,y);
        else if(saved)record("persisted_position_loaded","\"character_id\":"+std::to_string(role.id)+",\"revision\":"+std::to_string(saved->revision));
        entry_sent_=false;entry_complete_sent_=false;
        for(std::size_t i=0;i<6;++i)emit_(batch[i]);
        // Send Personal Safe (space=2), Account Vault (space=0x2d), Seen Cinematics (1352),
        // and Story Digest level (1370) BEFORE NOTI 24 (town_entry) so DFO.exe initializes
        // g_CargoLevel0/1 and cinematic/story-digest skip state prior to first render.
        if(scenario_.full_systems_enabled){emit_(*char_options_2827);emit_(cargo_safe);emit_(cargo_vault);emit_(seen_cinematics);emit_(story_digest);}
        emit_(batch[6]);
        if(scenario_.replay_saved_slayer){
            bars_=slots;
            record("replay_skill_sent",R"("notification":19,"skill":46,"rank":1,"slots":[)"+
                   std::to_string(slots[0].upper)+","+std::to_string(slots[1].upper)+
                   R"(],"skill5_slots":[)"+std::to_string(slots[0].hard)+","+std::to_string(slots[1].hard)+
                   R"(],"visual_verified":false)");
        }
        for(const auto& frame:worn_frames)emit_(frame);
        record("equipment_restore_sent","\"count\":"+std::to_string(restored_worn_count)+R"(,"native_stats_recalculation":true,"server_formula_verified":false)");
        if(!scenario_.full_systems_enabled&&(worn.empty()||(worn.size()==1&&worn.front().durability==60)))
            record_town_stat_projection(role.id,!worn.empty(),level);
        selected_=role.id;position_=staging?std::nullopt:saved;entry_sent_=true;staging_prologue_=staging;prologue_gate_matched_=false;
        bootstrap_.reset();room_phase_=RoomPhase::Idle;
        dungeon_run_.reset();
        actor_start_.reset();
        if(scenario_.fresh_actors&&staging&&level==2&&born&&born->stage==dfo::NativeBirth::Stage::Begun){
            // Capture the actual profile sent in the select batch. Selection alone
            // never heals; only a successful first load of the next attempt can.
            if(const auto saved_vitals=store_.native_vitals(account,role.id))
                actor_start_=dfo::ReplayActorStart{*born,*saved_vitals,base.base_percent};
        }
        if(scenario_.replay_saved_slayer)record("replay_role_selected","\"name\":"+quoted(role.name)+",\"role\":"+std::to_string(role.id));
        if(scenario_.replay_saved_slayer)record("replay_xp_restored","\"total\":"+std::to_string(xp)+",\"level\":"+std::to_string(level));
        town_selection_.reset();
        if(scenario_.replay_saved_slayer&&!staging){
            if(scenario_.map_health)town_selection_=born;
            room_phase_=RoomPhase::TownSent;
            record("replay_completed_town_restored","\"revision\":"+std::to_string(born->revision)+
                   ",\"x\":"+std::to_string(state.x)+",\"y\":"+std::to_string(state.y));
        }
        if(staging)record("prologue_actor_staged",R"("route":7115,"town_checkpoint_written":false,"dungeon_admitted":false)");
        record("basic_character_initialization_sent",std::string(R"("source_job":"swordman","level":)")+
            std::to_string(level)+",\"stats_basis\":"+std::to_string(level)+
            ",\"hp_wire\":"+std::to_string(base.hp)+",\"mp_wire\":"+std::to_string(base.mp)+
            ",\"inventory_rows\":"+std::to_string(inventory_rows.size())+
            ",\"skills_per_bank\":"+std::to_string(skill_trees?(*skill_trees)[0].skills.size():std::size_t{8})+R"(,"combat_verified":false)");
        record("account_option198_loaded", "\"present\":"+std::string(option198?"true":"false")+",\"value\":"+(option198?std::to_string(option198->value):"null"));
        record("entry_candidate_sent","\"actor\":"+std::to_string(state.actor)+",\"town\":"+std::to_string(state.town)+",\"area\":"+std::to_string(state.area)+",\"x\":"+std::to_string(state.x)+",\"y\":"+std::to_string(state.y)+R"(,"packet_ids":[4,2826,2,2,13,19,24],"visual_acceptance":false)");
    }
    void create(std::span<const byte> payload,std::int64_t account){
        if(scenario_.replay_saved_slayer)throw std::runtime_error("replay roster is fixed");
        const auto request=native_character::create_request(payload);
        if(!native_character::observed_basic_options(request))throw std::runtime_error("nonbaseline character options unsupported");
        auto roles=store_.roles(account);
        auto existing=std::find_if(roles.begin(),roles.end(),[&](const auto& role){return role.name==request.name;});
        const auto slot_cap = account_char_slot_limit(account);
        if(existing==roles.end()){
            if(roles.size()>=slot_cap||store_.role_name_exists(request.name))
                throw std::runtime_error("native character capacity or name conflict");
            // Validate both serializers before committing the new name.
            const auto slot=static_cast<std::uint16_t>(roles.size());
            (void)native_character::create_success(slot,request.name,slot_cap);
            auto preview=rows(roles);preview.push_back({slot,request.name});(void)native_character::roster(preview,slot_cap);
            const auto id=scenario_.observe_slayer_prologue ? store_.create_native_prologue_role(account,request.name,native_prologue::slayer_route) : store_.create_role(account,request.name);
            record("character_committed","\"account_id\":"+std::to_string(account)+",\"character_id\":"+std::to_string(id)+",\"name\":"+quoted(request.name)+R"(,"profession":0,"level":1)");
            roles=store_.roles(account);
            existing=std::find_if(roles.begin(),roles.end(),[&](const auto& role){return role.name==request.name;});
        }
        if(existing==roles.end())throw std::runtime_error("created character missing from owned roster");
        const auto slot=static_cast<std::uint16_t>(std::distance(roles.begin(),existing));
        const auto role_rows=rows(roles);
        const auto ack=native_login::response(seed_,5,native_character::create_success(slot,request.name,slot_cap));
        const auto roster=native_login::response(seed_,2,native_character::roster(role_rows,slot_cap),0);
        emit_(ack);emit_(roster);record("create_ack_and_roster_sent","\"slot\":"+std::to_string(slot));
        sync_account_achievements(account, 0, false);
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
        if(scenario_.sync_replay && frame.id==38 && r41_active_ && bootstrap_ && !closed_ &&
           entry_complete_sent_ && room_phase_==RoomPhase::FinishSent && selected_role()==1){
            if(!battle_observation::shape(38,frame.raw.size())){
                record("r45b_ignored",R"("reason":"cast_size")");return true;
            }
            auto body=native_login::request(seed_,frame);
            const native_login::WipePlain clear_observation{body};
            const auto cast=room_events::cast(frame.id,frame.raw.size(),body);
            if(!cast)throw std::runtime_error("unexpected checked cast length");
            const auto kind=room_events::classify(*cast);
            const auto actor=owned_selected();
            if(kind==room_events::Action::Ignore||store_.replay_slots(account,actor)!=bars_||
               !bars_[0].valid()||!bars_[1].valid()||
               store_.native_birth(account,actor)!=bootstrap_){
                record("r45b_ignored",R"("reason":"cast_profile")");return true;
            }
            const auto now=scenario_.r41_clock();
            const bool free=kind==room_events::Action::FreeUpper;
            if(!free&&combat_seq_==INT64_MAX)throw dfo::BattleRejected("exhausted battle sequence");
            const auto op=free?dfo::ReplayBattle{dfo::ReplayBattle::Kind::Upper,0,0}:
                dfo::ReplayBattle{dfo::ReplayBattle::Kind::Ghost,combat_seq_+1,room_events::ghost_cost};
            const auto result=battle_step(op,now);
            const bool applied=result.state==dfo::BattleResult::State::Applied && result.vitals.hp>0;
            const bool cooling=result.state==dfo::BattleResult::State::Cooldown;
            record("r45b_skill","\"skill\":"+std::to_string(cast->skill)+
                ",\"cooldown\":"+(cooling?"true":"false")+
                ",\"sequence\":"+std::to_string(frame.sequence)+",\"debited\":"+
                std::to_string(applied&&!free?room_events::ghost_cost:0)+
                ",\"applied\":"+(applied?"true":"false")+",\"mp\":"+std::to_string(result.vitals.mp)+
                ",\"hp\":"+std::to_string(result.vitals.hp)+",\"attempt\":"+std::to_string(bootstrap_->revision)+
                ",\"room\":"+std::to_string(room_x_)+",\"revision\":"+std::to_string(result.vitals.revision));
            return true;
        }
        if(scenario_.sync_replay && frame.id==48 && r41_active_ && bootstrap_ &&
           !closed_ && entry_complete_sent_ && room_phase_==RoomPhase::FinishSent){
            // The only observed writers serialize one category byte. One
            // writer is gated probabilistically; neither transmits damage.
            record("r48_category_only",R"("id":48,"verified":false,"attributed":false,"debit":0)");
            return true;
        }
        if(scenario_.battle_control && (frame.id==38 || frame.id==48) && !closed_ &&
           entry_complete_sent_ && r41_active_ && bootstrap_ && room_x_==0 &&
           room_phase_==RoomPhase::FinishSent && selected_role()==1){
            const auto scope="\"id\":"+std::to_string(frame.id)+",\"room\":0,\"attempt\":"+
                std::to_string(bootstrap_->revision)+",\"bytes\":"+std::to_string(frame.raw.size());
            if(!battle_observation::shape(frame.id,frame.raw.size())){
                // In particular, there is no approved reader for command 48.
                record("r44_metadata",scope+R"(,"checksum_verified":false,"write":false,"ack":false)");
                return true;
            }
            // Use only the existing request verifier. An integrity failure
            // follows the normal session failure path, never a fallback parser.
            auto body=native_login::request(seed_,frame);
            const native_login::WipePlain clear_observation{body};
            if(scenario_.field_control){
                const auto f=room_events::cast(frame.id,frame.raw.size(),body);
                if(!f)throw std::runtime_error("unexpected checked cast length");
                record("r45_skill_fields",scope+","+room_events::describe(*f)+
                       R"(,"checksum_verified":true,"write":false,"ack":false)");
                return true;
            }
            const auto values=battle_observation::numeric_candidates(body);
            record("r44_checked",scope+R"(,"checksum_verified":true,"write":false,"ack":false,"candidates":)"+values);
            return true;
        }
        const bool replay_command=scenario_.replay_saved_slayer&&
            (frame.id==28||frame.id==37||frame.id==39||frame.id==45||frame.id==475||
             frame.id==46||frame.id==42||frame.id==36);
        const bool skill_command=scenario_.skill_tree_enabled&&
            (frame.id==28||frame.id==29||frame.id==331||frame.id==483||frame.id==2179);
        const bool full_command=scenario_.full_systems_enabled&&(
            frame.id==15||frame.id==16||frame.id==17||frame.id==18||frame.id==20||
            frame.id==21||frame.id==22||frame.id==26||
            frame.id==31||frame.id==32||frame.id==33||frame.id==34||frame.id==36||frame.id==37||frame.id==39||
            frame.id==42||frame.id==43||frame.id==45||frame.id==46||frame.id==475||
            frame.id==62||frame.id==63||frame.id==64||frame.id==67||frame.id==68||frame.id==69||frame.id==70||frame.id==71||frame.id==72||frame.id==73||frame.id==74||frame.id==75||
            frame.id==78||frame.id==79||frame.id==81||frame.id==95||frame.id==96||frame.id==117||frame.id==118||frame.id==132||frame.id==134||frame.id==135||frame.id==139||frame.id==140||frame.id==141||
            frame.id==153||frame.id==154||frame.id==156||frame.id==158||frame.id==160||frame.id==179||
            frame.id==182||frame.id==183||frame.id==184||frame.id==185||frame.id==186||frame.id==187||frame.id==188||frame.id==189||frame.id==195||frame.id==200||
            frame.id==224||frame.id==235||frame.id==236||frame.id==238||frame.id==239||frame.id==240||
            frame.id==247||frame.id==248||frame.id==249||frame.id==252||frame.id==260||frame.id==261||
            frame.id==265||frame.id==272||frame.id==290||frame.id==303||frame.id==309||frame.id==310||frame.id==334||frame.id==339||frame.id==340||frame.id==341||
            frame.id==342||frame.id==343||frame.id==346||frame.id==347||frame.id==348||
            frame.id==355||frame.id==365||frame.id==375||frame.id==404||frame.id==405||frame.id==408||frame.id==409||frame.id==462||frame.id==469||
            frame.id==507||frame.id==510||frame.id==560||frame.id==585||frame.id==603||frame.id==637||frame.id==643||
            frame.id==680||frame.id==681||frame.id==707||frame.id==731||frame.id==736||
            frame.id==737||frame.id==738||frame.id==740||frame.id==741||frame.id==753||
            frame.id==754||frame.id==782||frame.id==783||frame.id==874||
            frame.id==1301||frame.id==1395||frame.id==1406||frame.id==1417||frame.id==1418||
            frame.id==1430||frame.id==1431||frame.id==1436||frame.id==1438||frame.id==1445||frame.id==1446||
            frame.id==1468||frame.id==1469||frame.id==1470||frame.id==1491||
            frame.id==1498||frame.id==1499||frame.id==1500||frame.id==1565||
            frame.id==1719||frame.id==1721||frame.id==1726||frame.id==1811||
            frame.id==1837||frame.id==1838||frame.id==1839||frame.id==1840||frame.id==1841||frame.id==1842||frame.id==1843||
            frame.id==1875||frame.id==1876||
            frame.id==1929||frame.id==1960||frame.id==1983||frame.id==1984||frame.id==2036||frame.id==2122||frame.id==2139||frame.id==2178||
            frame.id==2256||frame.id==2285||
            frame.id==120||frame.id==171||frame.id==217||frame.id==407||frame.id==433||frame.id==468||
            frame.id==495||frame.id==498||frame.id==744||frame.id==1302||frame.id==1419||frame.id==1563||
            frame.id==1593||frame.id==2423);
        if(scenario_.full_systems_enabled&&(frame.id==2127||frame.id==682||frame.id==283||frame.id==38)){
            // High-frequency telemetry/heartbeat (2127), one-way client notify (682),
            // per-kill counter report (283), and in-dungeon skill cast report (38); silently absorb.
            return true;
        }
        if(frame.id!=2&&frame.id!=3&&frame.id!=7&&frame.id!=8&&frame.id!=848&&frame.id!=684&&frame.id!=5&&frame.id!=4&&frame.id!=143&&frame.id!=35&&frame.id!=623&&frame.id!=2377&&frame.id!=19&&frame.id!=44&&frame.id!=15&&frame.id!=2285&&!(scenario_.observe_slayer_prologue&&frame.id==16)&&!replay_command&&!skill_command&&!full_command){
            record("post_login_unhandled","\"id\":"+std::to_string(frame.id)+R"(,"checksum_verified":false,"business_response_sent":false)");return true;
        }
        auto payload=native_login::request(seed_,frame);const native_login::WipePlain wipe{payload};
        record("post_login_verified","\"id\":"+std::to_string(frame.id)+",\"plain_bytes\":"+std::to_string(payload.size())+R"(,"checksum_matches":true)");
        auto current_skill_level=[&](std::int64_t role_id)->unsigned{
            if(scenario_.full_systems_enabled)
                return static_cast<unsigned>(store_.load_character_profile(account,role_id).level);
            if(scenario_.replay_saved_slayer)
                return static_cast<unsigned>(native_prologue::bootstrap::replay_level(store_.replay_experience(account,role_id)));
            const auto r=store_.role(account,role_id);
            if(!r)throw std::runtime_error("selected role missing");
            return static_cast<unsigned>(std::clamp(r->level,1,115));
        };
        if(scenario_.full_systems_enabled&&
           handle_adventure_club_name_command(account,frame.id,payload)){
            return true;
        }
        if(scenario_.full_systems_enabled&&entry_sent_&&selected_&&
           handle_full_system_command(account,frame.id,payload)){
            return true;
        }
        switch(frame.id){
        case 3:
        case 7:{
            const std::array<byte,5> ok{1,0,0,0,0};
            send(frame.id,ok);
            selected_.reset();position_.reset();
            entry_sent_=false;entry_complete_sent_=false;
            staging_prologue_=false;prologue_gate_matched_=false;
            bootstrap_.reset();room_phase_=RoomPhase::Idle;
            dungeon_run_.reset();
            last_dungeon_return_ms_=0;
            record(frame.id==3?"menu_channel_select_acked":"menu_character_select_acked",
                   "\"ack\":"+std::to_string(frame.id));
            break;
        }
        case 2285:{
            send(2285,native_misc::encode_exit_dialog_ack(),1);
            record("menu_exit_dialog_acked",R"("stage":"pre_entry","bytes":129)");
            break;
        }
        case 29:{
            if(!scenario_.skill_tree_enabled||!entry_sent_){
                record("skill_tree_purchase_rejected",R"("reason":"disabled_or_not_entered")");break;
            }
            const auto role=owned_selected();
            const auto req=native_skills_mutation::decode_buy_skill(payload);
            if(!req){
                send(29,native_skills_mutation::encode_buy_skill_refusal(1));
                record("skill_tree_purchase_rejected",R"("reason":"decode_failed")");break;
            }
            std::vector<std::tuple<std::uint16_t,std::uint8_t,std::uint8_t>> ops;
            ops.reserve(req->entries.size());
            for(const auto& e:req->entries)ops.emplace_back(e.id,e.refund,e.delta);
            dfo::Store::SkillVpMutation vp_mut{};
            if(req->has_vp_intension){
                vp_mut.update_intensions=true;
                for(std::size_t i=0;i<req->vp_intensions.size();++i){
                    const auto& vi=req->vp_intensions[i];
                    if(vi.id!=0&&(vi.option==1||vi.option==2))
                        vp_mut.intensions.push_back({static_cast<std::uint8_t>(i),vi.id,vi.option});
                }
            }
            if(req->has_vp_variation){
                vp_mut.update_variations=true;
                for(const auto& vv:req->vp_variations){
                    if(vv.id!=0&&(vv.option==1||vv.option==2))
                        vp_mut.variations.push_back({vv.id,vv.option,vv.active});
                }
            }
            const bool has_vp=req->has_vp_intension||req->has_vp_variation;
            const unsigned lv=current_skill_level(role);
            try {
                const auto res=store_.apply_skill_purchase(account,role,lv,req->tree,ops,has_vp?&vp_mut:nullptr);
                std::vector<native_skills::Skill> ack_rows;
                ack_rows.reserve(res.changed.size());
                for(const auto& row:res.changed)ack_rows.push_back({row.id,row.rank,row.slot,{}});
                std::array<native_skills_mutation::VpIntensionEntry,3> ack_vi{};
                for(auto& e:ack_vi)e={0,3,2};
                for(const auto& vi:res.trees[req->tree].vp_intensions){
                    if(vi.slot<3)ack_vi[vi.slot]={vi.id,vi.option,0};
                }
                std::array<native_skills_mutation::VpVariationEntry,5> ack_vv{};
                for(auto& e:ack_vv)e={0,3,0,1};
                for(std::size_t i=0;i<res.trees[req->tree].vp_variations.size()&&i<5;++i){
                    const auto& vv=res.trees[req->tree].vp_variations[i];
                    ack_vv[i]={vv.id,vv.option,1,0};
                }
                const auto ack29=native_login::response(seed_,29,
                    native_skills_mutation::encode_buy_skill_ack(
                        req->tree,res.trees[req->tree].sp,res.trees[req->tree].tp,ack_rows,
                        req->has_vp_intension,ack_vi,
                        req->has_vp_variation,res.trees[req->tree].vp_point,ack_vv,0),1);
                const auto noti19=native_login::response(seed_,19,encode_skill_trees(lv,res.trees),0);
                emit_(ack29);emit_(noti19);
                if(scenario_.full_systems_enabled)refresh_fame(account,role);
                record("skill_tree_purchase_committed","\"tree\":"+std::to_string(req->tree)+
                       ",\"count\":"+std::to_string(res.changed.size())+
                       ",\"sp\":"+std::to_string(res.trees[req->tree].sp)+
                       ",\"vp_point\":"+std::to_string(res.trees[req->tree].vp_point)+
                       ",\"level\":"+std::to_string(lv));
            } catch(const dfo::Store::SkillTreeError& ex) {
                send(29,native_skills_mutation::encode_buy_skill_refusal(1));
                record("skill_tree_purchase_rejected","\"reason\":"+quoted(ex.what()));
            }
            break;
        }
        case 483:{
            if(!scenario_.skill_tree_enabled||!entry_sent_){
                record("skill_tree_reset_rejected",R"("reason":"disabled_or_not_entered")");break;
            }
            const auto role=owned_selected();
            const auto req=native_skills_mutation::decode_skill_init(payload);
            if(!req){
                send(483,native_skills_mutation::encode_skill_init_refusal(1));
                record("skill_tree_reset_rejected",R"("reason":"decode_failed")");break;
            }
            const unsigned lv=current_skill_level(role);
            try {
                const auto trees=store_.reset_skill_tree(account,role,lv,req->tree);
                const auto ack483=native_login::response(seed_,483,native_skills_mutation::encode_skill_init_ack(req->tree,0),1);
                const auto noti19=native_login::response(seed_,19,encode_skill_trees(lv,trees),0);
                emit_(ack483);emit_(noti19);
                if(scenario_.full_systems_enabled)refresh_fame(account,role);
                record("skill_tree_reset_committed","\"tree\":"+std::to_string(req->tree)+
                       ",\"sp\":"+std::to_string(trees[req->tree].sp)+
                       ",\"level\":"+std::to_string(lv));
            } catch(const dfo::Store::SkillTreeError& ex) {
                send(483,native_skills_mutation::encode_skill_init_refusal(1));
                record("skill_tree_reset_rejected","\"reason\":"+quoted(ex.what()));
            }
            break;
        }
        case 331:{
            if(!scenario_.skill_tree_enabled||!entry_sent_){
                record("skill_tree_commands_rejected",R"("reason":"disabled_or_not_entered")");break;
            }
            const auto role=owned_selected();
            const auto req=native_skills_mutation::decode_skill_commands(payload);
            if(!req){
                send(331,native_skills_mutation::encode_skill_commands_refusal(1));
                record("skill_tree_commands_rejected",R"("reason":"decode_failed")");break;
            }
            const unsigned lv=current_skill_level(role);
            const std::uint8_t active_bank=scenario_.full_systems_enabled
                ? store_.load_character_profile(account,role).active_skill_tree
                : std::uint8_t{0};
            try {
                const auto trees=store_.save_skill_commands(account,role,lv,active_bank,*req);
                const auto ack331=native_login::response(seed_,331,native_skills_mutation::encode_skill_commands_ack(),1);
                const auto noti19=native_login::response(seed_,19,encode_skill_trees(lv,trees),0);
                emit_(ack331);emit_(noti19);
                record("skill_tree_commands_saved","\"tree\":"+std::to_string(active_bank)+
                       ",\"count\":"+std::to_string(req->size()));
            } catch(const dfo::Store::SkillTreeError& ex) {
                send(331,native_skills_mutation::encode_skill_commands_refusal(1));
                record("skill_tree_commands_rejected","\"reason\":"+quoted(ex.what()));
            }
            break;
        }
        case 2179:{
            if(!scenario_.skill_tree_enabled||!entry_sent_){
                record("skill_tree_batch_slot_rejected",R"("reason":"disabled_or_not_entered")");break;
            }
            const auto role=owned_selected();
            const auto req=native_skills_mutation::decode_skill_batch_move(payload);
            if(!req){
                send(2179,native_skills_mutation::encode_skill_batch_move_refusal(1));
                record("skill_tree_batch_slot_rejected",R"("reason":"decode_failed")");break;
            }
            const unsigned lv=current_skill_level(role);
            try {
                const auto trees=store_.move_skill_slots_batch(account,role,lv,req->tree,req->moves);
                const auto ack2179=native_login::response(seed_,2179,native_skills_mutation::encode_skill_batch_move_ack(*req),1);
                bool refresh_palette=false;
                for(const auto& [from,to]:req->moves){
                    if(to==255||((from<14)!=(to<14))){refresh_palette=true;break;}
                }
                emit_(ack2179);
                if(refresh_palette){
                    emit_(native_login::response(seed_,19,encode_skill_trees(lv,trees),0));
                }
                record("skill_tree_batch_slot_moved","\"tree\":"+std::to_string(req->tree)+
                       ",\"count\":"+std::to_string(req->moves.size())+
                       ",\"refresh_noti19\":"+(refresh_palette?"true":"false"));
            } catch(const dfo::Store::SkillTreeError& ex) {
                send(2179,native_skills_mutation::encode_skill_batch_move_refusal(1));
                record("skill_tree_batch_slot_rejected","\"reason\":"+quoted(ex.what()));
            }
            break;
        }
        case 28:{
            // kind 1 shortcut command, not the kind 0 dungeon notification.
            if(scenario_.skill_tree_enabled&&entry_sent_){
                const auto role=owned_selected();
                const auto req=native_skills_mutation::decode_skill_move(payload);
                if(!req){
                    send(28,native_skills_mutation::encode_skill_move_refusal(1));
                    record("skill_tree_slot_rejected",R"("reason":"decode_failed")");break;
                }
                const unsigned lv=current_skill_level(role);
                try {
                    const auto trees=store_.move_skill_slot(account,role,lv,req->tree,req->from,req->to);
                    const auto ack28=native_login::response(seed_,28,native_skills_mutation::encode_skill_move_ack(*req),1);
                    const bool refresh_palette=(req->to==255)||((req->from<14)!=(req->to<14));
                    emit_(ack28);
                    if(refresh_palette){
                        emit_(native_login::response(seed_,19,encode_skill_trees(lv,trees),0));
                    }
                    record("skill_tree_slot_moved","\"tree\":"+std::to_string(req->tree)+
                           ",\"from\":"+std::to_string(req->from)+",\"to\":"+std::to_string(req->to)+
                           ",\"refresh_noti19\":"+(refresh_palette?"true":"false"));
                } catch(const dfo::Store::SkillTreeError& ex) {
                    send(28,native_skills_mutation::encode_skill_move_refusal(1));
                    record("skill_tree_slot_rejected","\"reason\":"+quoted(ex.what()));
                }
                break;
            }
            if(!scenario_.replay_saved_slayer||room_phase_!=RoomPhase::FinishSent||!bootstrap_||payload.size()!=16){
                record("replay_slot_rejected",R"("reason":"phase_or_size")");break;
            }
            const auto bank=payload[0],from=payload[1],to=payload[2];
            const auto fields="\"bank\":"+std::to_string(bank)+",\"from\":"+std::to_string(from)+",\"to\":"+std::to_string(to);
            const bool marker=std::all_of(payload.begin()+3,payload.begin()+7,[](byte v){return v==255;});
            // The CMD28 sender writes 3 u8 and a 4-byte marker. On the
            // observed client the remaining envelope is not uniformly zero.
            // All 16 bytes were checksummed. Never use the unknown suffix as
            // a slot, rank or state override. Record occupancy, not its data.
            unsigned mask=0;
            for(std::size_t i=7;i<16;++i)if(payload[i])mask|=1u<<(i-7);
            record("replay_slot_shape",fields+",\"tail_mask\":"+std::to_string(mask));
            if(!marker||bank>=bars_.size()||from>=dfo::Store::ReplayBar::capacity||to>=dfo::Store::ReplayBar::capacity||from==to){
                record("replay_slot_rejected",fields+",\"marker\":"+std::to_string(marker));break;
            }
            const std::array<byte,4> ok{1,bank,from,to};
            const auto ack=native_login::response(seed_,28,ok,1);
            const auto before=bars_[bank];
            const auto next=store_.move_replay_skill(account,owned_selected(),*bootstrap_,bank,from,to,before);
            if(!next){
                record("replay_slot_rejected",fields+R"(,"reason":"empty_stale_or_inactive")");break;
            }
            bars_[bank]=*next;
            record("replay_slot_committed",fields+",\"moved\":"+std::to_string(before.skill(from))+
                   ",\"displaced\":"+std::to_string(before.skill(to))+
                   ",\"upper\":"+std::to_string(next->upper)+",\"hard\":"+std::to_string(next->hard));
            emit_(ack);
            record("replay_slot_acked",fields);break;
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
                run_reports_.reset();
                for(const auto& f:frames)emit_(f);
                intro_=Intro::Start;room_phase_=RoomPhase::AwaitingBinding;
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
                const auto xp=store_.replay_experience(account,actor);
                if(xp)send_replay_xp(xp);
            }
            room_phase_=RoomPhase::FinishSent;
            open_health(account,owned_selected());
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
            // Only after checked command parsing, issued monsters, door,
            // attempt and ownership checks. No HP change on CMD39/48/585.
            if(scenario_.map_health&&!r41_active_&&early_hp_&&early_hp_->room==room_x_){
                // A per-door absolute observation is not an attack. There is
                // no verified pre-level MP or amount field in this command.
                if(const auto hp=room_events::door_hp(payload)){
                    try{
                        const auto next=store_.record_early_hp(account,owned_selected(),*bootstrap_,
                                                                *early_hp_,*hp,scenario_.r41_clock());
                        record("r54_l1_door_hp","\"room\":"+std::to_string(room_x_)+
                            ",\"hp\":"+std::to_string(next.ceiling)+",\"cap\":"+std::to_string(next.cap)+
                            R"(,"hit":false,"mp_written":false)");
                    }catch(const dfo::BattleRejected&){
                        record("r54_l1_skipped",R"("reason":"stale_or_inconsistent")");
                    }
                }else record("r54_l1_skipped",R"("reason":"unsupported_early_checkpoint")");
                early_hp_.reset();
            }
            if(scenario_.map_health&&r41_active_){
                const auto now=scenario_.r41_clock();
                bool applied=false;
                if(auto hp=room_events::door_hp(payload)){
                    try{
                        const auto result=battle_step({dfo::ReplayBattle::Kind::MapHP,0,*hp},now);
                        applied=true;
                        log_vitals("r46_map_hp",result.vitals);
                    }catch(const dfo::BattleRejected&){
                        record("r46_hp_skipped",R"("reason":"stale_or_inconsistent","grant":false)");
                    }
                }else{
                    record("r46_hp_skipped",R"("reason":"invalid_checkpoint","grant":false)");
                }
                if(!applied){
                    // A rejected measurement cannot erase active time up to
                    // the door. Settle only the server clocks, without the HP claim.
                    const auto tick=battle_step({dfo::ReplayBattle::Kind::Tick,0,0},now);
                    log_vitals("r51_exit_clock_only",tick.vitals);
                }
            }
            publish_replay_map(static_cast<byte>(room_x_+1),bootstrap_->revision);
            record("replay_map_transition_sent","\"ack\":45,\"notification\":29,\"map\":"+std::to_string(native_prologue::rooms[room_x_].map)+
                   ",\"entities\":"+std::to_string(spawned_.size())+",\"clear\":false");
            break;
        }
        case 46:case 42:case 36:{
            // The tutorial emits these in sequence after NOTI31. The opaque
            // 128-byte report never proves XP, loot, a kill, or a hit.
            // Mid-tutorial "return to town" sends CMD42 + CMD36 during FinishSent
            // without completing the prologue (never allowed during ClearEnabled).
            const bool phase_ok=frame.id==46?room_phase_==RoomPhase::ClearEnabled:
                                frame.id==42?(room_phase_==RoomPhase::ResultReceived||room_phase_==RoomPhase::FinishSent):
                                             (room_phase_==RoomPhase::ReturnRequested||room_phase_==RoomPhase::AbandonRequested);
            const auto length=frame.id==46?128u:frame.id==42?0u:24u;
            if(!phase_ok||!bootstrap_||payload.size()!=length||
               store_.native_birth(account,owned_selected())!=bootstrap_){
                record("replay_exit_rejected","\"id\":"+std::to_string(frame.id)+R"(,"reason":"phase_size_or_revision")");break;
            }
            if(frame.id==46){
                // Arrival of a result packet alone is not a clear. Require the
                // per-connection room chain, final map, all 16 unique reports,
                // verified 475 and the matching active attempt before commit.
                if(bootstrap_->stage!=dfo::NativeBirth::Stage::Begun||
                   !run_reports_.all()||!room_reports_complete()||
                   !native_prologue::rooms.at(room_x_).boss||room_x_+1u!=native_prologue::rooms.size()){
                    record("replay_clear_not_proven",R"("persisted":false)");break;
                }
                const auto role=owned_selected();
                const auto tag="clear-7115-"+bootstrap_->attempt_id;
                const dfo::TrustedNativeBirthClear proof{7115,bootstrap_->attempt_id,tag,true};
                std::optional<dfo::ReplayFinal> end;
                const bool measure=tracks_final_clock();
                std::optional<dfo::ReplayClockClose> clock_only;
                if(measure){
                    if(!clear_clock_||clear_clock_->attempt_revision!=bootstrap_->revision)
                        throw dfo::BattleRejected("missing final room clock");
                    if(auto v=room_events::solo_result(payload))
                        end=dfo::ReplayFinal{v->hp,v->mp,clear_clock_->now,bootstrap_->revision};
                    else clock_only=clear_clock_;
                }
                const auto completed=store_.complete_native_birth(account,role,proof,end,clock_only);
                clear_clock_.reset();
                if(completed.stage!=dfo::NativeBirth::Stage::Completed||completed.clear_event_id!=tag)
                    throw std::runtime_error("replay completion not committed");
                if(measure){
                    const auto saved=store_.native_vitals(account,role);
                    if(!saved)throw std::runtime_error("missing saved result");
                    log_vitals(end?"r49_result_vitals":"r55_result_clock_only",*saved);
                }
                if(clock_only){
                    record("r49_result_skipped",R"("reason":"unsupported_solo_result","grant":false)");
                }
                bootstrap_=completed;
                record("replay_clear_committed","\"revision\":"+std::to_string(completed.revision)+
                       R"(,"verified_slots":16,"exit_saved":true,"loot":false)");
                room_phase_=RoomPhase::ResultReceived;
                record("replay_result_received",R"("bytes":128,"rewards":false,"persisted":true)");
                break;
            }
            const std::array<byte,1> ok{1};
            if(frame.id==42){
                const bool completed_exit=(room_phase_==RoomPhase::ResultReceived);
                if(completed_exit && bootstrap_->stage!=dfo::NativeBirth::Stage::Completed)
                    throw std::runtime_error("return before clear commit");
                if(!completed_exit && bootstrap_->stage!=dfo::NativeBirth::Stage::Begun)
                    throw std::runtime_error("abandon outside active prologue");
                const auto actor=owned_selected();
                const auto ack42=native_login::response(seed_,42,ok);
                // Reset CharacterInfo+0x2c from 4 (dungeon/ghost) back to 0 (town).
                // Leaving state=4 in town renders the blue silhouette and locks town input.
                const auto town_state=native_login::response(seed_,3,native_prologue::bootstrap::solo_town_state(actor),0);
                emit_(ack42);emit_(town_state);
                room_phase_=completed_exit?RoomPhase::ReturnRequested:RoomPhase::AbandonRequested;
                record(completed_exit?"replay_return_requested":"replay_abandon_requested",
                       "\"ack\":42,\"notification\":3,\"actor\":"+std::to_string(actor)+
                       ",\"state\":0,\"persisted\":"+(completed_exit?"true":"false"));break;
            }
            const bool completed_exit=(room_phase_==RoomPhase::ReturnRequested);
            if(completed_exit && bootstrap_->stage!=dfo::NativeBirth::Stage::Completed)
                throw std::runtime_error("return before clear commit");
            if(!completed_exit && bootstrap_->stage!=dfo::NativeBirth::Stage::Begun)
                throw std::runtime_error("abandon outside active prologue");
            // CNTownModule::moveTownArea: two u32, two u16, one u8,
            // u32, u16 and two u8. Never echo submitted coordinates.
            const auto fields=std::span<const byte>(payload);
            const auto town=game_request::detail::u32le(fields.first(4));
            const auto area=game_request::detail::u32le(fields.subspan(4,4));
            record("replay_return_area","\"town\":"+std::to_string(town)+",\"area\":"+std::to_string(area)+
                   ",\"x\":"+std::to_string(game_request::detail::u16le(fields.subspan(8,2)))+
                   ",\"y\":"+std::to_string(game_request::detail::u16le(fields.subspan(10,2))));
            if(town!=native_prologue::return_town||area!=native_prologue::return_area||
               town!=scenario_.town||area!=scenario_.area||
               payload[21]||payload[22]||payload[23]){
                record("replay_exit_rejected",R"("id":36,"reason":"destination_or_padding")");break;
            }
            const auto role=store_.role(account,owned_selected());
            if(!role||role->id<=0||role->id>=65535)throw std::runtime_error("invalid replay exit actor");
            const auto checkpoint=store_.native_position(account,role->id);
            if(!checkpoint||checkpoint->town!=static_cast<int>(town)||checkpoint->area!=static_cast<int>(area)||
               !scenario_.contains(checkpoint->x,checkpoint->y))throw std::runtime_error("replay exit position invalid");
            if(completed_exit&&(checkpoint->x!=native_prologue::return_x||checkpoint->y!=native_prologue::return_y))
                throw std::runtime_error("replay exit changed");
            const auto x=static_cast<std::uint16_t>(checkpoint->x);
            const auto y=static_cast<std::uint16_t>(checkpoint->y);
            const auto level=native_prologue::bootstrap::replay_level(store_.replay_experience(account,role->id));
            const native_entry::State state{role->name,static_cast<std::uint16_t>(role->id),0,town,area,x,y,level};
            const auto ack36=native_login::response(seed_,36,ok);
            const auto user_area_frame=native_login::response(seed_,23,native_entry::user_area(state),0);
            const auto area_users=native_login::response(seed_,24,native_entry::town_entry(state),0);
            emit_(ack36);emit_(user_area_frame);emit_(area_users);
            position_=checkpoint;staging_prologue_=false;prologue_gate_matched_=false;
            room_phase_=RoomPhase::TownSent;
            record("replay_town_sent","\"ack\":36,\"notifications\":[23,24],\"town\":"+std::to_string(town)+
                   ",\"area\":"+std::to_string(area)+",\"x\":"+std::to_string(x)+",\"y\":"+std::to_string(y)+
                   ",\"persisted\":true,\"abandoned\":"+(completed_exit?"false":"true"));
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
            // Capture the last active instant before the result wait. No
            // writes until the verified clear commits, even for clock-only.
            if(tracks_final_clock())
                clear_clock_=dfo::ReplayClockClose{scenario_.r41_clock(),bootstrap_->revision};
            // ENABLE_CLEAR_DUNGEON reads a u32; zero avoids its optional update.
            const std::array<byte,4> no_update{};
            send(31,no_update,0);
            room_phase_=RoomPhase::ClearEnabled;
            record("replay_clear_enabled",R"("route":7115,"map":53130,"request":475,"notification":31,"plain_bytes":4,"rewards":false,"persisted":false)");
            break;
        }
        case 39:{
            // Replay-only base XP is keyed by issued spawn. A client report
            // is not authoritative damage, a loot entitlement or a clear.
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
            const auto role=owned_selected();
            // Crossing into the supported profile can happen after room zero.
            // Do not wait for a door or run the full-health select path again.
            std::optional<std::int64_t> level_clock;
            if(scenario_.fresh_actors&&!r41_active_&&scenario_.replay_rates==
               dfo::ReplayRates{0,room_events::coated_lv2_mp_per_min,0})
                level_clock=scenario_.r41_clock();
            const auto award=store_.credit_replay_spawn(account,role,*bootstrap_,room_x_,it->uid,level_clock);
            if(award.level_entry){
                const auto& opened=*award.level_entry;
                early_hp_.reset();r41_active_=true;actor_start_.reset();
                combat_seq_=opened.sequence;
                battle_due_=*level_clock<INT64_MAX-opened.recheck_ms?*level_clock+opened.recheck_ms:INT64_MAX;
                recovery_end_=0;
                log_vitals("r53_growth_health",opened.vitals);
            }
            record("replay_xp_committed","\"uid\":"+std::to_string(it->uid)+
                   ",\"delta\":"+std::to_string(award.delta)+",\"total\":"+std::to_string(award.total));
            const auto old_level=native_prologue::bootstrap::replay_level(award.total-award.delta);
            const auto new_level=native_prologue::bootstrap::replay_level(award.total);
            if(new_level>old_level)
                record("replay_level_up","\"from\":"+std::to_string(old_level)+",\"to\":"+
                       std::to_string(new_level)+",\"total\":"+std::to_string(award.total));
            emit_(ack);emit_(notice);it->reported=true;run_reports_.set(it->uid);
            record("replay_death_notice_sent","\"uid\":"+std::to_string(*uid)+",\"unique_reports\":"+
                   std::to_string(std::count_if(spawned_.begin(),spawned_.end(),[](const Spawn& v){return v.reported;}))+
                   ",\"map\":"+std::to_string(native_prologue::rooms[room_x_].map)+R"(,"ack":39,"notification":38,"drops":0,"clear":false)");
            if(award.delta)send_replay_xp(award.total);
            if(new_level>old_level){
                // Only on a real crossing. Mode 1 carries an empty legacy
                // skill section, so follow it with both current skill banks.
                // Refresh the worn view after stats and skills, without
                // re-entering town or performing an inventory transaction.
                const auto base=native_baseline::slayer_unadvanced_stats(new_level);
                const auto current=store_.replay_slots(account,role);
                const auto stats=native_login::response(seed_,2,slayer_addition(role,award.total,base),0);
                const auto skill_body=scenario_.skill_tree_enabled
                    ? encode_skill_trees(new_level,store_.grant_skill_level_sp(account,role,old_level,new_level))
                    : replay_skill_info(current,new_level);
                const auto skills=native_login::response(seed_,19,skill_body,0);
                const auto gear=store_.equipment(account,role);
                const auto updates=worn_updates(gear);
                emit_(stats);emit_(skills);bars_=current;
                for(const auto& f:updates)emit_(f);
                record("replay_growth_sent","\"level\":"+std::to_string(new_level)+
                    ",\"hp_wire\":"+std::to_string(base.hp)+",\"mp_wire\":"+std::to_string(base.mp)+
                    ",\"upper\":"+std::to_string(current[0].upper)+",\"ghost\":"+std::to_string(current[0].hard)+
                    ",\"worn_count\":"+std::to_string(updates.size())+
                    ",\"notices\":"+(updates.empty()?"[2,19]":"[2,19,14]")+
                    R"(,"vitals_written":)"+(award.level_entry?"true":"false")+R"(,"inventory_written":false)");
                if(gear.empty()||gear.front().durability==60)
                    record_town_stat_projection(role,!gear.empty(),new_level);
            }
            break;
        }
        case 143:{
            const auto role=owned_selected();const auto guide=native_town::decode_tutorial_change(payload);
            store_.save_tutorial(account,role,guide.index,guide.completed);send(143,native_town::tutorial_saved_ack());
            if(scenario_.full_systems_enabled&&guide.completed&&guide.index>=31){
                store_.save_story_digest_level(account,role,store_.load_character_profile(account,role).level);
            }
            if(room_phase_==RoomPhase::AwaitingBinding && guide.completed){
                if(guide.index==30 && intro_==Intro::Start)intro_=Intro::Seen30;
                else if(guide.index==1 && intro_==Intro::Seen30)intro_=Intro::SeenBoth;
            }
            record("tutorial_committed_and_acked","\"index\":"+std::to_string(guide.index)+",\"completed\":"+(guide.completed?"true":"false"));break;
        }
        case 35:{
            if(scenario_.full_systems_enabled&&dungeon_run_&&dungeon_run_->phase!=native_dungeon::RunPhase::Selecting)break;
            const auto role=owned_selected();
            const auto move=native_town::decode_move(payload);
            if(staging_prologue_){record("prologue_staging_movement_ignored",R"("persisted":false)");break;}
            if(!position_)throw std::runtime_error("native selected position missing");
            const bool move_ok=scenario_.full_systems_enabled
                ? native_world::is_valid_move(static_cast<std::uint32_t>(position_->town),static_cast<std::uint32_t>(position_->area),move.x,move.y,true)
                : (position_->town==static_cast<int>(scenario_.town)&&position_->area==static_cast<int>(scenario_.area)&&scenario_.contains(move.x,move.y));
            if(!move_ok){
                record("movement_rejected_map_bounds",R"("persisted":false,"ack_sent":false)");break;
            }
            position_=store_.save_native_position(account,role,position_->town,position_->area,move.x,move.y);
            record("movement_committed","\"character_id\":"+std::to_string(role)+",\"town\":"+std::to_string(position_->town)+",\"area\":"+std::to_string(position_->area)+",\"x\":"+std::to_string(move.x)+",\"y\":"+std::to_string(move.y)+",\"revision\":"+std::to_string(position_->revision)+R"(,"ack_sent":false)");break;
        }
        case 19:{
            const auto role=owned_selected();
            if(!entry_sent_||!entry_complete_sent_)throw std::runtime_error("inventory move before completed entry");
            if(scenario_.full_systems_enabled){
                native_inventory_move::Request request{};
                try {
                    request=native_inventory_move::decode_request(payload);
                } catch(const std::runtime_error& e) {
                    record("inventory_move_decode_failed","\"reason\":"+quoted(e.what()));
                    send(19,native_equipment::encode_general_failure_ack(0,0,1));
                    break;
                }
                record("inventory_move_verified_request","\"source_space\":"+std::to_string(request.source_space)+",\"source_slot\":"+std::to_string(request.source_slot)+",\"source_template\":"+std::to_string(request.source_template)+",\"count\":"+std::to_string(request.count)+",\"destination_space\":"+std::to_string(request.destination_space)+",\"destination_slot\":"+std::to_string(request.destination_slot)+",\"destination_template\":"+std::to_string(request.destination_template)+",\"extra\":"+std::to_string(request.extra)+",\"selection\":"+std::to_string(request.selection)+",\"flags\":["+std::to_string(request.flags[0])+","+std::to_string(request.flags[1])+","+std::to_string(request.flags[2])+"]");
                auto action_name=[](dfo::Store::EquipmentExchangeResult::Action a)->const char*{
                    switch(a){
                    case dfo::Store::EquipmentExchangeResult::Action::Equipped:return "equipped";
                    case dfo::Store::EquipmentExchangeResult::Action::Unequipped:return "unequipped";
                    case dfo::Store::EquipmentExchangeResult::Action::Swapped:return "swapped";
                    }
                    return "unknown";
                };
                try {
                    const auto s_sp=request.source_space;
                    const auto d_sp=request.destination_space;
                    if((s_sp==0&&d_sp==3)||(s_sp==3&&d_sp==0)){
                        const auto bag_slot=(s_sp==0)?request.source_slot:request.destination_slot;
                        const auto equip_slot=(s_sp==0)?request.destination_slot:request.source_slot;
                        if(bag_slot<9u||bag_slot>64u){
                            throw dfo::NativeEquipmentRejected("equipment exchange requires equipment tab slot 9..64");
                        }
                        if(equip_slot<=11u){
                            throw dfo::NativeEquipmentRejected("equipment cannot be worn in avatar slot");
                        }
                        if(scenario_.item_catalog){
                            const auto inv=store_.native_inventory(account,role);
                            for(const auto& it:inv){
                                if(it.slot==static_cast<int>(bag_slot)){
                                    if(const auto* def=scenario_.item_catalog->find(it.template_id)){
                                        if(def->category!=native_item::Category::Equipment&&
                                           def->category!=native_item::Category::Unknown){
                                            throw dfo::NativeEquipmentRejected("non-equipment item cannot be equipped");
                                        }
                                    }
                                    break;
                                }
                            }
                        }
                        const auto res=store_.exchange_equipment_any(account,role,bag_slot,equip_slot);
                        send(19,native_equipment::encode_general_success_ack(request));
                        if(equip_slot==12u||equip_slot==13u) emit_appearance_update(account,role);
                        refresh_fame(account,role);
                        record("equipment_exchange_committed","\"character_id\":"+std::to_string(role)+
                               ",\"bag_slot\":"+std::to_string(bag_slot)+
                               ",\"equipment_slot\":"+std::to_string(equip_slot)+
                               ",\"action\":"+quoted(action_name(res.action))+
                               ",\"worn_template_after\":"+std::to_string(res.worn_template_after)+
                               ",\"bag_template_after\":"+std::to_string(res.bag_template_after));
                    } else if((s_sp==1&&d_sp==3)||(s_sp==3&&d_sp==1)){
                        const auto bag_slot=(s_sp==1)?request.source_slot:request.destination_slot;
                        const auto worn_slot=(s_sp==1)?request.destination_slot:request.source_slot;
                        const auto res=store_.exchange_worn_avatar(account,role,bag_slot,worn_slot);
                        send(19,native_equipment::encode_general_success_ack(request));
                        emit_appearance_update(account,role);
                        refresh_fame(account,role);
                        record("avatar_exchange_committed","\"character_id\":"+std::to_string(role)+
                               ",\"bag_slot\":"+std::to_string(bag_slot)+
                               ",\"worn_slot\":"+std::to_string(worn_slot)+
                               ",\"action\":"+quoted(action_name(res.action))+
                               ",\"worn_template_after\":"+std::to_string(res.worn_template_after)+
                               ",\"bag_template_after\":"+std::to_string(res.bag_template_after));
                    } else if((s_sp==7&&d_sp==3)||(s_sp==3&&d_sp==7)){
                        const auto bag_slot=(s_sp==7)?request.source_slot:request.destination_slot;
                        const auto worn_slot=(s_sp==7)?request.destination_slot:request.source_slot;
                        const auto res=store_.exchange_worn_creature(account,role,bag_slot,worn_slot);
                        send(19,native_equipment::encode_general_success_ack(request));
                        refresh_fame(account,role);
                        record("creature_exchange_committed","\"character_id\":"+std::to_string(role)+
                               ",\"bag_slot\":"+std::to_string(bag_slot)+
                               ",\"worn_slot\":"+std::to_string(worn_slot)+
                               ",\"action\":"+quoted(action_name(res.action))+
                               ",\"worn_template_after\":"+std::to_string(res.worn_template_after)+
                               ",\"bag_template_after\":"+std::to_string(res.bag_template_after));
                    } else if(s_sp==7&&d_sp==7){
                        store_.swap_creature_bag_slots(account,role,request.source_slot,request.destination_slot);
                        send(19,native_equipment::encode_general_success_ack(request));
                        record("creature_bag_move_committed","\"character_id\":"+std::to_string(role)+
                               ",\"source_slot\":"+std::to_string(request.source_slot)+
                               ",\"destination_slot\":"+std::to_string(request.destination_slot));
                    } else if(s_sp==0&&d_sp==0){
                        std::uint32_t stack_lim=1u;
                        if(request.source_slot>=65&&request.destination_slot>=65) stack_lim=1000u;
                        if(scenario_.item_catalog){
                            const auto tpl=request.source_template?request.source_template:request.destination_template;
                            if(const auto* def=scenario_.item_catalog->find(tpl)){
                                stack_lim=native_item::is_stackable_category(def->category)?std::max<std::uint32_t>(1u,def->stack_limit):1u;
                            }
                        }
                        const bool changed_stack=store_.move_or_merge_inventory_slots(
                            account,role,request.source_slot,request.destination_slot,request.count,stack_lim);
                        send(19,native_equipment::encode_general_success_ack(request));
                        if(changed_stack) emit_inventory_refresh(account,role);
                        record("inventory_move_committed","\"character_id\":"+std::to_string(role)+
                               ",\"source_slot\":"+std::to_string(request.source_slot)+
                               ",\"destination_slot\":"+std::to_string(request.destination_slot)+
                               ",\"stack_op\":"+(changed_stack?"true":"false"));
                    } else if((s_sp==0&&(d_sp==2||d_sp==0x2d))||((s_sp==2||s_sp==0x2d)&&d_sp==0)){
                        const bool bag_first=(s_sp==0);
                        const auto bag_slot=bag_first?request.source_slot:request.destination_slot;
                        const auto c_space=bag_first?d_sp:s_sp;
                        const auto c_slot=bag_first?request.destination_slot:request.source_slot;
                        store_.exchange_bag_and_cargo(account,role,bag_slot,c_space,c_slot,request.count);
                        send(19,native_equipment::encode_general_success_ack(request));
                        record("cargo_exchange_committed","\"character_id\":"+std::to_string(role)+
                               ",\"bag_slot\":"+std::to_string(bag_slot)+
                               ",\"cargo_space\":"+std::to_string(c_space)+
                               ",\"cargo_slot\":"+std::to_string(c_slot));
                    } else if((s_sp==2&&d_sp==2)||(s_sp==0x2d&&d_sp==0x2d)){
                        store_.swap_cargo_slots(account,role,s_sp,request.source_slot,request.destination_slot);
                        send(19,native_equipment::encode_general_success_ack(request));
                        record("cargo_swap_committed","\"character_id\":"+std::to_string(role)+
                               ",\"cargo_space\":"+std::to_string(s_sp)+
                               ",\"source_slot\":"+std::to_string(request.source_slot)+
                               ",\"destination_slot\":"+std::to_string(request.destination_slot));
                    } else if(s_sp==1&&d_sp==1){
                        store_.swap_avatar_bag_slots(account,role,request.source_slot,request.destination_slot);
                        send(19,native_equipment::encode_general_success_ack(request));
                        record("avatar_bag_move_committed","\"character_id\":"+std::to_string(role)+
                               ",\"source_slot\":"+std::to_string(request.source_slot)+
                               ",\"destination_slot\":"+std::to_string(request.destination_slot));
                    } else if(s_sp==3&&d_sp==3){
                        const auto worn_av=store_.load_worn_avatars(account,role);
                        const bool has_av=std::any_of(worn_av.begin(),worn_av.end(),[&](const auto& a){
                            return a.slot==request.source_slot||a.slot==request.destination_slot;
                        });
                        if(has_av){
                            store_.swap_worn_avatars(account,role,request.source_slot,request.destination_slot);
                        } else {
                            store_.swap_worn_equipment_any(account,role,request.source_slot,request.destination_slot);
                        }
                        send(19,native_equipment::encode_general_success_ack(request));
                        emit_appearance_update(account,role);
                        refresh_fame(account,role);
                        record("worn_swap_committed","\"character_id\":"+std::to_string(role)+
                               ",\"source_slot\":"+std::to_string(request.source_slot)+
                               ",\"destination_slot\":"+std::to_string(request.destination_slot));
                    } else {
                        record("inventory_move_refused","\"source_space\":"+std::to_string(s_sp)+
                               ",\"destination_space\":"+std::to_string(d_sp)+
                               R"(,"reason":"unsupported_space_pair")");
                        send(19,native_equipment::encode_general_failure_ack(s_sp,d_sp,1));
                    }
                } catch(const dfo::NativeEquipmentRejected& e) {
                    record("inventory_move_refused","\"source_space\":"+std::to_string(request.source_space)+
                           ",\"destination_space\":"+std::to_string(request.destination_space)+
                           ",\"reason\":"+quoted(e.what()));
                    send(19,native_equipment::encode_general_failure_ack(request.source_space,request.destination_space,1));
                } catch(const dfo::NativeInventoryMoveRejected& e) {
                    record("inventory_move_refused","\"source_space\":"+std::to_string(request.source_space)+
                           ",\"destination_space\":"+std::to_string(request.destination_space)+
                           ",\"reason\":"+quoted(e.what()));
                    send(19,native_equipment::encode_general_failure_ack(request.source_space,request.destination_space,1));
                }
                break;
            }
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
                if(!wearing||item.durability==60){
                    const int balance=scenario_.replay_saved_slayer?store_.replay_experience(account,role):0;
                    record_town_stat_projection(role,wearing,native_prologue::bootstrap::replay_level(balance));
                }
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
            // Default remains observation-only outside explicit R41 playback.
            if(!entry_sent_||!entry_complete_sent_){
                record("inventory_use_observation_skipped",R"("reason":"entry_incomplete","persisted":false,"ack_sent":false)");break;
            }
            const auto role=owned_selected();
            native_inventory_use::UseRequest use{};
            try {
                if(scenario_.r41_clock&&payload.size()==16){
                    // Only the first 15 bytes are the application fields.
                    // The transport suffix is covered by the existing frame check.
                    use=native_inventory_use::decode_exact(std::span<const byte>(payload).first(15));
                    record("r41_use_shape","\"slot\":"+std::to_string(use.slot)+
                        ",\"space\":"+std::to_string(use.space)+",\"template\":"+std::to_string(use.template_id)+
                        ",\"tail_zero\":"+(use.tail==0?"true":"false")+",\"padding_zero\":"+(payload[15]==0?"true":"false"));
                }else use=native_inventory_use::decode_zero_padded(payload);
                native_inventory_use::validate_ordinary_shape(use);
            } catch(const std::runtime_error&) {
                record("inventory_use_observation_skipped",R"("reason":"unsupported_shape","persisted":false,"ack_sent":false)");break;
            }
            if(use.template_id!=1000||use.slot<65||use.slot>104){
                if(scenario_.full_systems_enabled){
                    const auto bag=store_.native_inventory(account,role);
                    const auto owned=std::find_if(bag.begin(),bag.end(),[&](const auto& item){
                        return item.slot==use.slot&&item.template_id==use.template_id&&item.data>=1;
                    });
                    if(owned!=bag.end()){
                        if(use.template_id==native_creature::kCreatureFoodItemId){
                            bool fed=false;
                            const auto worn_cr=store_.load_worn_creatures(account,role);
                            if(!worn_cr.empty()){
                                fed=store_.feed_creature(account,role,3u,worn_cr.front().slot,20u).has_value();
                            } else {
                                const auto bag_cr=store_.load_creature_inventory(account,role);
                                if(!bag_cr.empty()){
                                    fed=store_.feed_creature(account,role,7u,bag_cr.front().slot,20u).has_value();
                                }
                            }
                            if(fed){
                                store_.consume_inventory_item(account,role,use.slot,1u);
                                send(44,native_inventory_use::success_ack(use));
                                emit_inventory_refresh(account,role);
                                emit_creature_bag(account,role);
                                record("creature_fed","\"source\":\"cmd44\",\"slot\":"+std::to_string(use.slot));
                                break;
                            }
                        }
                        if(const auto pet_id=native_creature::resolve_creature_egg_output(use.template_id)){
                            store_.consume_inventory_item(account,role,use.slot,1u);
                            const auto hatched=store_.add_creature_item(account,role,*pet_id);
                            send(44,native_inventory_use::success_ack(use));
                            emit_inventory_refresh(account,role);
                            emit_creature_bag(account,role);
                            record("creature_egg_hatched","\"egg\":"+std::to_string(use.template_id)+",\"creature\":"+std::to_string(hatched.template_id)+",\"slot\":"+std::to_string(hatched.slot));
                            break;
                        }
                    }
                    const auto prof=store_.load_character_profile(account,role);
                    const auto delta=try_exp_consumable_delta(use.template_id,prof);
                    if(delta&&owned!=bag.end()){
                        try {
                            store_.consume_inventory_item(account,role,use.slot,1u);
                            apply_xp_gold_and_levelup(account,role,*delta,0u,false,0u);
                            send(44,native_inventory_use::success_ack(use));
                            emit_inventory_refresh(account,role);
                            record("exp_consumable_used","\"source\":\"cmd44\",\"item_id\":"+std::to_string(use.template_id)+",\"xp\":"+std::to_string(*delta));
                            break;
                        } catch(...) {}
                    }
                }
                record("inventory_use_observation_skipped",R"("reason":"outside_strawberry_profile","persisted":false,"ack_sent":false)");break;
            }
            if(scenario_.r41_clock){try_berry(use,account,role);break;}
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
            // Scope is authenticated account (1) or selected character (0), never a client-supplied ID.
            // Unsupported shapes/options are observed but never given fake success.
            if(payload.size()>13 && payload[13]==0){
                std::optional<native_options_save::CharacterRequest> char_request;
                try {char_request=native_options_save::decode_character_request(payload);}
                catch(const std::runtime_error&) {
                    record("option2377_shape_unhandled", "\"plain_bytes\":"+std::to_string(payload.size())+",\"scope\":0,\"group\":"+(payload.size()>14?std::to_string(payload[14]):"null")+R"(,"saved":false,"ack_sent":false)");break;
                }
                std::string fields="\"scope\":0,\"group\":"+std::to_string(char_request->group)+",\"items\":[";
                for(const auto& e:char_request->entries){if(fields.back()!='[')fields+=',';fields+="{\"index\":"+std::to_string(e.index)+",\"value\":"+std::to_string(e.value)+"}";}
                fields+=']';record("option2377_verified_request",fields);
                if(!selected_){record("option2377_semantics_unhandled",R"("saved":false,"ack_sent":false)");break;}
                try {native_options_save::validate_character_supported(*char_request);}
                catch(const std::runtime_error&) {record("option2377_semantics_unhandled",R"("saved":false,"ack_sent":false)");break;}
                const auto ack=native_options_save::character_success_ack(*char_request);
                std::vector<std::pair<unsigned,int>> values;
                for(const auto& e:char_request->entries)values.emplace_back(e.index,e.value);
                const auto role_id=owned_selected();
                const auto saved=store_.save_native_character_u16_options(account,role_id,char_request->group,values);
                record("character_u16_options_committed","\"character_id\":"+std::to_string(role_id)+",\"group\":"+std::to_string(char_request->group)+",\"request_count\":"+std::to_string(values.size())+",\"stored_count\":"+std::to_string(saved.size()));
                send(2377,ack);
                record("character_u16_options_ack_sent","\"group\":"+std::to_string(char_request->group)+",\"item_count\":"+std::to_string(values.size()));break;
            }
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
    struct QAScope {
        std::int64_t attempt{};
        unsigned room{};
        bool operator==(const QAScope&) const = default;
    };
    std::optional<QAScope> qa_scope() const {
        if(!scenario_.observe_desktop_vitals||!r41_active_||!bootstrap_||closed_||!entry_complete_sent_||
           room_phase_!=RoomPhase::FinishSent||selected_role()!=1||recovery_end_!=0)return {};
        return QAScope{bootstrap_->revision,room_x_};
    }
    // Consume only two consecutive, distinct and stable samples after a room
    // finishes loading. This is telemetry, never proof of a cast or a hit.
    bool sample_qa(const QAScope scope,std::int64_t captured,std::int64_t hp,std::int64_t hp_max,
                   std::int64_t mp,std::int64_t mp_max){
        if(qa_scope()!=scope)return false;
        const auto now=scenario_.r41_clock();
        if(captured<=last_sample_time_||captured<=0||captured>now||now-captured>500)return false;
        last_sample_time_=captured;
        if(hp_max!=1532||mp_max!=1319||hp<=0||hp>hp_max||mp<0||mp>mp_max){
            candidate_={};return false;
        }
        const auto previous=candidate_;
        candidate_={hp,mp,captured};
        if(previous.hp!=hp||previous.mp!=mp||captured-previous.timestamp<35||
           captured-previous.timestamp>400)return false;
        if(aligned_&&snapshot_hp_==hp&&snapshot_mp_==mp)return false;
        const bool first=!aligned_;
        const auto dh=first?0:hp-snapshot_hp_;
        const auto dm=first?0:mp-snapshot_mp_;
        aligned_=true;snapshot_hp_=hp;snapshot_mp_=mp;
        // No store mutation, packet emission, or inferred combat attribution.
        record(first?"r42_vitals_baseline":"r42_vitals_changed",
            "\"sample_ms\":"+std::to_string(captured)+",\"first_ms\":"+std::to_string(previous.timestamp)+
            ",\"hp\":"+std::to_string(hp)+",\"hp_max\":"+std::to_string(hp_max)+
            ",\"mp\":"+std::to_string(mp)+",\"mp_max\":"+std::to_string(mp_max)+
            ",\"delta_hp\":"+std::to_string(dh)+",\"delta_mp\":"+std::to_string(dm)+
            R"(,"source":"local_qa","cause_verified":false)");
        return true;
    }
    // The damage producer must have simulated contact and defence, not
    // merely observed an attack, a player's lower HP, or a death notice.
    // Only callable on this session's event loop. Each new map issues fresh
    // spawn IDs; delayed and duplicated hits cannot damage a later attempt.
    struct ResolvedHit {
        std::int64_t attempt, target;
        unsigned room, source;
        std::int64_t ordinal, damage;
    };
    dfo::BattleResult resolve_monster_hit(const ResolvedHit& hit){
        if(!scenario_.sync_replay||!bootstrap_||!r41_active_||closed_||
           !entry_complete_sent_||room_phase_!=RoomPhase::FinishSent||
           hit.attempt!=bootstrap_->revision||hit.room!=room_x_||
           hit.target!=owned_selected()||hit.damage<=0||combat_seq_==INT64_MAX)
            throw dfo::BattleRejected("inactive hit context");
        auto it=std::find_if(spawned_.begin(),spawned_.end(),
            [&](const Spawn& m){return m.uid==hit.source;});
        if(it==spawned_.end()||it->reported||it->attack_ordinal==INT64_MAX||
           hit.ordinal!=it->attack_ordinal+1)
            throw dfo::BattleRejected("stale monster hit");
        const auto result=battle_step({dfo::ReplayBattle::Kind::Hit,combat_seq_+1,hit.damage,hit.source,hit.ordinal},
                                      scenario_.r41_clock());
        it->attack_ordinal=hit.ordinal;
        log_vitals(result.state==dfo::BattleResult::State::Applied?"r45b_resolved_hit":"r45b_denied_hit",
                   result.vitals);
        return result;
    }
    // Invoked by a trusted simulation, not by any network message dispatcher.
    dfo::BattleResult resolve_battle(std::int64_t attempt,unsigned room,dfo::ReplayBattle op){
        if(scenario_.sync_replay||!scenario_.replay_rates||!bootstrap_||attempt!=bootstrap_->revision||room!=room_x_||
           (op.kind!=dfo::ReplayBattle::Kind::Hit&&op.kind!=dfo::ReplayBattle::Kind::Cast))
            throw dfo::BattleRejected("invalid event scope");
        const auto result=battle_step(op,scenario_.r41_clock());
        log_vitals(result.state!=dfo::BattleResult::State::Applied?"r43_battle_denied":
            (op.kind==dfo::ReplayBattle::Kind::Cast?"r43_cast":"r43_hit"),result.vitals);
        return result;
    }
    // Local operator checkpoint for the currently loaded map; not a game request.
    bool observe_qa_hp(std::int64_t actor,std::int64_t attempt,unsigned room,std::int64_t rev,
                       std::int64_t seen,std::int64_t maximum){
        if(scenario_.replay_rates||scenario_.observe_desktop_vitals||!r41_active_||closed_||!bootstrap_||!scenario_.r41_clock||room_phase_!=RoomPhase::FinishSent||
           bootstrap_->revision!=attempt||room_x_!=room||selected_role()!=actor||room_reports_complete())return false;
        const auto owner=verified_account();
        const auto now=scenario_.r41_clock();
        if(now<recovery_end_)return false;
        const auto v=store_.native_vitals(owner,actor);
        if(!v||v->revision!=rev||v->ruleset!=profile_||maximum!=v->hp_max||seen<=0||seen>=v->hp)return false;
        try{
            const auto after=store_.damage_replay_actor(owner,actor,*bootstrap_,rev,v->hp-seen,now);
            log_vitals("r41_user_observed_hp",after);return true;
        }catch(const dfo::NativeConsumableRejected&){return false;}
    }
    // Do not sleep for the entire socket poll if HP/MP becomes due first.
    // Keep the normal idle cap and never spin on a deadline crossed mid-loop.
    int idle_budget_ms() const{
        constexpr int idle=50;
        if(!scenario_.replay_rates||!r41_active_||closed_||
           room_phase_!=RoomPhase::FinishSent||!scenario_.r41_clock)return idle;
        const auto now=scenario_.r41_clock();
        if(now<0)return idle;
        const auto due=recovery_end_>0?std::min(battle_due_,recovery_end_):battle_due_;
        if(due<=now)return 1;
        return static_cast<int>(std::min<std::int64_t>(idle,due-now));
    }
    void settle_due(){
        // While waiting for the clear, a generic item timer must not move
        // last_utc_ms beyond the still-uncommitted final combat timestamp.
        if(room_phase_==RoomPhase::ClearEnabled&&clear_clock_)return;
        if(scenario_.replay_rates&&r41_active_&&!closed_&&room_phase_==RoomPhase::FinishSent){
            const auto now=scenario_.r41_clock();
            const bool healed=recovery_end_&&now>=recovery_end_;
            if(now>=battle_due_||healed){
                const auto updated=battle_step({dfo::ReplayBattle::Kind::Tick,0,0},now);
                if(healed){recovery_end_=0;log_vitals("r43_recovery_settled",updated.vitals);}
                if(scenario_.battle_tick_log)log_vitals("r43b_db_tick",updated.vitals);
            }
            return;
        }
        if(!recovery_end_||closed_||!scenario_.r41_clock||!selected_role())return;
        const auto now=scenario_.r41_clock();
        if(now<recovery_end_)return;
        const auto v=store_.refresh_native_recovery(verified_account(),owned_selected(),now);
        log_vitals("r41_recovery_settled",v);
        recovery_end_=0;
    }
    const native_quest::Catalog& effective_quest_catalog() const {
        if (scenario_.quest_catalog) return *scenario_.quest_catalog;
        static const native_quest::Catalog empty;
        return empty;
    }
    void send_quest_triggers_291(std::int64_t account, std::int64_t role_id) {
        std::vector<std::pair<std::uint16_t, std::uint32_t>> active_pairs;
        for (const auto& q : store_.load_quests(account, role_id)) {
            if (q.status == "active") active_pairs.emplace_back(q.quest_id, q.progress);
        }
        send(291, native_quest::encode_quest_triggers_291(active_pairs), 0);
    }
    static std::pair<std::uint32_t, std::uint32_t> current_utc_day_and_ym() {
        const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        std::tm utc{};
        gmtime_s(&utc, &now);
        const std::uint32_t y = static_cast<std::uint32_t>(utc.tm_year + 1900);
        const std::uint32_t m = static_cast<std::uint32_t>(utc.tm_mon + 1);
        const std::uint32_t d = static_cast<std::uint32_t>(utc.tm_mday);
        return {y * 10000u + m * 100u + d, y * 100u + m};
    }
    void emit_entry_systems_sync(std::int64_t account, std::int64_t role_id) {
        if (!scenario_.full_systems_enabled) return;
        const auto sync_now_unix = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        send(1960, native_adventure::encode_ack1960_server_time(sync_now_unix), 1);
        {
            const auto [today_ymd, _ym] = current_utc_day_and_ym();
            (void)_ym;
            auto adv = store_.load_adventure_profile(account);
            if (adv.last_login_day != today_ymd) {
                if (adv.last_login_day == 0u) {
                    adv.consecutive_days = std::max<std::uint32_t>(1u, adv.consecutive_days);
                } else if (today_ymd == adv.last_login_day + 1u) {
                    adv.consecutive_days += 1u;
                } else {
                    adv.consecutive_days = 1u;
                }
                adv.last_login_day = today_ymd;
                store_.save_adventure_profile(account, adv);
            }
        }
        const auto prof = store_.load_character_profile(account, role_id);
        {
            const auto trees = store_.load_skill_trees(account, role_id, prof.level);
            send(37, native_dungeon::encode_experience_noti37(
                prof.level, prof.exp, trees[0].sp, trees[1].sp, trees[0].tp, trees[1].tp), 0);
        }
        const auto quests = store_.load_quests(account, role_id);
        std::unordered_set<std::uint16_t> active_q, done_q;
        std::vector<std::uint32_t> done_ids;
        std::vector<std::pair<std::uint16_t, std::uint32_t>> active_pairs;
        for (const auto& q : quests) {
            if (q.status == "active") {
                active_q.insert(q.quest_id);
                active_pairs.emplace_back(q.quest_id, q.progress);
            } else if (q.status == "completed") {
                done_q.insert(q.quest_id);
                done_ids.push_back(q.quest_id);
            }
        }
        const auto& qcat = effective_quest_catalog();
        send(342, native_quest::encode_completed_quests(done_ids), 0);
        send(21, native_quest::encode_available_quests(prof.level, qcat.acceptable_ids(prof.level, prof.job, active_q, done_q)), 0);
        send(291, native_quest::encode_quest_triggers_291(active_pairs), 0);
        const auto ej = store_.load_expert_job(account, role_id);
        send(205, native_profession::encode_expert_job_info(ej.giveup_count, ej.job, ej.recipes, ej.rarities, ej.shop_level, ej.shop_endurance), 0);
        if (const auto g = store_.load_character_guild(account, role_id)) {
            const auto contents = store_.load_guild_contents(g->id);
            const auto members = store_.load_guild_members(g->id);
            byte my_grade = 2;
            for (const auto& m : members) { if (m.character_id == role_id) { my_grade = m.grade; break; } }
            send(70, native_guild::encode_guild_info(*g, contents, my_grade, static_cast<std::uint16_t>(scenario_.channel_id)), 0);
            send(237, native_guild::encode_guild_cargo_noti(120, store_.load_guild_cargo(g->id)), 0);
        } else {
            send(308, native_guild::encode_join_guild_info_empty(), 0);
        }
        const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        const auto buffs = store_.load_buffs(account, role_id, now_unix);
        if (!buffs.empty()) {
            std::vector<native_buff::VariousBuffEntry> wire;
            wire.reserve(buffs.size());
            for (const auto& b : buffs) wire.push_back({b.buff_index, b.param0, b.param1, b.overlap});
            send(473, native_buff::encode_various_buff_add(wire), 0);
        }
        send(345, native_misc::encode_titlebook_quests(store_.load_titlebook(account, role_id)), 0);
        if (role_id > 0 && role_id < 65535 && (prof.fame > 0 || prof.max_fame > 0)) {
            const auto mf = std::max(prof.fame, prof.max_fame);
            send(2257, native_fame::encode_fame_update(static_cast<std::uint16_t>(role_id), prof.fame, mf), 0);
        }
        if (scenario_.emit_events_on_entry) {
            send(108, native_events::encode_active_events(native_events::default_active_events()), 0);
        }
        send(36, native_dungeon::encode_fatigue_noti36(prof.fatigue_used, prof.fatigue_max, prof.fatigue_used), 0);
        send(14, native_dungeon::encode_gold_inventory_update(prof.gold), 0);
        emit_avatar_bag(account, role_id);
        emit_creature_bag(account, role_id);
        emit_shop_balances_and_limits(account, role_id, true);
        send(183, native_misc::encode_auction_hall_state_noti183(2), 0);
        send(99, native_misc::encode_new_mail_noti99(0), 0);
        send(66, native_shop::encode_noti66_char_slot_limit(static_cast<std::uint8_t>(account_char_slot_limit(account))), 0);
        sync_account_achievements(account, role_id, false);
        emit_adventure_sync(account, role_id);
        send_dungeon_permissions();
        record("full_systems_entry_sync_sent", "\"character_id\":" + std::to_string(role_id) +
               ",\"completed_quests\":" + std::to_string(done_ids.size()) +
               ",\"expert_job\":" + std::to_string(ej.job) +
               ",\"buffs\":" + std::to_string(buffs.size()));
    }
    void send_quest_lists(std::int64_t account, std::int64_t role_id) {
        const auto prof = store_.load_character_profile(account, role_id);
        std::unordered_set<std::uint16_t> active_q, done_q;
        std::vector<std::uint32_t> done_ids;
        for (const auto& q : store_.load_quests(account, role_id)) {
            if (q.status == "active") active_q.insert(q.quest_id);
            else if (q.status == "completed") { done_q.insert(q.quest_id); done_ids.push_back(q.quest_id); }
        }
        const auto& qcat = effective_quest_catalog();
        send(342, native_quest::encode_completed_quests(done_ids), 0);
        send(21, native_quest::encode_available_quests(prof.level, qcat.acceptable_ids(prof.level, prof.job, active_q, done_q)), 0);
    }
    bool update_active_quests_for_kill(std::int64_t account, std::int64_t role_id,
                                       std::uint32_t dungeon_id, std::uint32_t monster_tpl) {
        const auto& qcat = effective_quest_catalog();
        bool changed = false;
        for (const auto& q : store_.load_quests(account, role_id)) {
            if (q.status != "active" || q.progress == 0) continue;
            const auto* def = qcat.find(q.quest_id);
            if (!def) continue;
            const auto next = native_quest::apply_monster_kill(*def, q.progress, dungeon_id, monster_tpl);
            if (next != q.progress) {
                store_.update_quest_progress(account, role_id, q.quest_id, next);
                changed = true;
            }
        }
        if (changed) send_quest_triggers_291(account, role_id);
        return changed;
    }
    bool update_active_quests_for_clear(std::int64_t account, std::int64_t role_id,
                                        std::uint32_t dungeon_id,
                                        const std::unordered_set<std::uint32_t>& cleared_maps,
                                        bool dungeon_cleared) {
        const auto& qcat = effective_quest_catalog();
        bool changed = false;
        for (const auto& q : store_.load_quests(account, role_id)) {
            if (q.status != "active" || q.progress == 0) continue;
            const auto* def = qcat.find(q.quest_id);
            if (!def) continue;
            const auto next = native_quest::apply_room_or_dungeon_clear(*def, q.progress, dungeon_id, cleared_maps, dungeon_cleared);
            if (next != q.progress) {
                store_.update_quest_progress(account, role_id, q.quest_id, next);
                changed = true;
            }
        }
        if (changed) send_quest_triggers_291(account, role_id);
        return changed;
    }
    bool update_active_quests_for_children(std::int64_t account, std::int64_t role_id) {
        const auto& qcat = effective_quest_catalog();
        const auto quests = store_.load_quests(account, role_id);
        std::unordered_set<std::uint16_t> completed;
        for (const auto& q : quests) {
            if (q.status == "completed") completed.insert(q.quest_id);
        }
        bool changed = false;
        for (const auto& q : quests) {
            if (q.status != "active" || q.progress == 0) continue;
            const auto* def = qcat.find(q.quest_id);
            if (!def) continue;
            const auto next = native_quest::apply_child_quests_completed(*def, q.progress, completed);
            if (next != q.progress) {
                store_.update_quest_progress(account, role_id, q.quest_id, next);
                changed = true;
            }
        }
        if (changed) send_quest_triggers_291(account, role_id);
        return changed;
    }
    void return_to_town_from_dungeon(std::int64_t account, std::int64_t role_id, bool from_select, bool send_ack42) {
        const auto role = store_.role(account, role_id);
        if (!role || role->id <= 0 || role->id >= 65535) return;
        std::uint32_t town = scenario_.town;
        std::uint32_t area = scenario_.area;
        std::uint16_t x = scenario_.spawn_x;
        std::uint16_t y = scenario_.spawn_y;
        if (position_) {
            town = static_cast<std::uint32_t>(position_->town);
            area = static_cast<std::uint32_t>(position_->area);
            x = static_cast<std::uint16_t>(position_->x);
            y = static_cast<std::uint16_t>(position_->y);
        } else if (const auto saved = store_.native_position(account, role_id)) {
            town = static_cast<std::uint32_t>(saved->town);
            area = static_cast<std::uint32_t>(saved->area);
            x = static_cast<std::uint16_t>(saved->x);
            y = static_cast<std::uint16_t>(saved->y);
            position_ = saved;
        }
        // Nudge away from left dungeon-gate trigger zones so returning to town
        // doesn't immediately re-enter the gate on residual movement.
        bool nudged = false;
        if (town == 38u && area == 2u && x < 280u) { x = 280u; nudged = true; }
        else if (town == 38u && area == 6u && x < 220u) { x = 220u; nudged = true; }
        if (nudged) {
            position_ = store_.save_native_position(account, role_id, static_cast<int>(town), static_cast<int>(area), x, y);
        }
        const auto prof = store_.load_character_profile(account, role_id);
        native_entry::State state{role->name, static_cast<std::uint16_t>(role->id), 0, town, area, x, y, prof.level, static_cast<byte>(scenario_.channel_id)};
        state.job = prof.job;
        state.grow_type = prof.grow_type;
        dungeon_run_.reset();
        last_dungeon_return_ms_ = steady_now_ms();
        if (from_select) {
            send(132, native_dungeon::encode_exit_select_return(), 0);
        } else if (send_ack42) {
            const std::array<byte, 1> ok{1};
            send(42, ok, 1);
        }
        send(3, native_prologue::bootstrap::solo_town_state(role_id), 0);
        send(23, native_entry::user_area(state), 0);
        send(24, native_entry::town_entry(state), 0);
        record("dungeon_return_to_town", std::string("\"from_select\":") + (from_select ? "true" : "false") +
               ",\"town\":" + std::to_string(town) + ",\"area\":" + std::to_string(area) +
               ",\"x\":" + std::to_string(x) + ",\"y\":" + std::to_string(y));
    }
    dfo::Store::CharacterProfile recalculate_and_apply_fame(
        std::int64_t account, std::int64_t role_id, bool emit_updates,
        bool force_noti2257 = false, bool* out_changed = nullptr) {
        const auto prof = store_.load_character_profile(account, role_id);
        const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const auto buffs = store_.load_buffs(account, role_id, now_unix);
        const auto guild = store_.load_character_guild(account, role_id);
        const auto gcontents = guild ? store_.load_guild_contents(guild->id) : std::vector<dfo::Store::GuildContentRecord>{};
        const auto trees = store_.load_skill_trees(account, role_id, prof.level);
        const auto worn_avatars = scenario_.full_systems_enabled
            ? store_.load_worn_avatars(account, role_id)
            : std::vector<dfo::Store::AvatarItemRecord>{};
        const auto worn_creatures = scenario_.full_systems_enabled
            ? store_.load_worn_creatures(account, role_id)
            : std::vector<dfo::Store::CreatureItemRecord>{};
        const auto* icat = scenario_.item_catalog.get();
        const auto fb = scenario_.full_systems_enabled
            ? native_fame::calculate(prof.level, {}, store_.load_equipment_any(account, role_id),
                                     trees[prof.active_skill_tree].skills.size(), buffs.size(),
                                     guild.has_value(), gcontents.size(), worn_avatars, icat, worn_creatures)
            : native_fame::calculate(prof.level, store_.equipment(account, role_id), {},
                                     trees[prof.active_skill_tree].skills.size(), buffs.size(),
                                     guild.has_value(), gcontents.size(), worn_avatars, icat, worn_creatures);
        const auto rec = native_fame::reconcile(prof, fb.total());
        const auto old_fame = prof.fame;
        const auto old_max_fame = std::max(prof.fame, prof.max_fame);
        auto upd = prof;
        upd.fame = rec.cur_fame;
        upd.max_fame = rec.max_fame;
        upd.fame_bonus = rec.fame_bonus;
        upd.fame_base_calc = rec.fame_base_calc;
        const bool state_changed = (upd.fame != old_fame) || (upd.max_fame != prof.max_fame) ||
                                   (upd.fame_bonus != prof.fame_bonus) || (upd.fame_base_calc != prof.fame_base_calc);
        const bool wire_changed = (upd.fame != old_fame) || (upd.max_fame != old_max_fame);
        if (out_changed) *out_changed = wire_changed;
        if (state_changed) {
            store_.save_character_profile(account, role_id, upd);
        }
        record(emit_updates ? "fame_updated" : "fame_computed",
               "\"character_id\":" + std::to_string(role_id) +
               ",\"total\":" + std::to_string(fb.total()) +
               ",\"fame\":" + std::to_string(upd.fame) +
               ",\"max_fame\":" + std::to_string(upd.max_fame) +
               ",\"fame_bonus\":" + std::to_string(upd.fame_bonus) +
               ",\"level_fame\":" + std::to_string(fb.base_level) +
               ",\"equip_fame\":" + std::to_string(fb.equipment) +
               ",\"avatar_fame\":" + std::to_string(fb.avatars) +
               ",\"creature_fame\":" + std::to_string(fb.creatures) +
               ",\"skill_fame\":" + std::to_string(fb.skills) +
               ",\"buff_fame\":" + std::to_string(fb.buffs) +
               ",\"guild_fame\":" + std::to_string(fb.guild));
        if (emit_updates && (force_noti2257 || wire_changed) && role_id > 0 && role_id < 65535) {
            const auto actor = static_cast<std::uint16_t>(role_id);
            send(2257, native_fame::encode_fame_update(actor, upd.fame, upd.max_fame), 0);
        }
        if (emit_updates && wire_changed) {
            sync_account_achievements(account, role_id, true);
            if (scenario_.full_systems_enabled && role_id > 0 && role_id < 65535) {
                const auto ov = build_adventure_overview(account, role_id, static_cast<std::uint16_t>(role_id));
                send(1331, native_adventure::encode_noti1331_overview(ov, 2u), 0);
            }
        }
        return upd;
    }
    void refresh_fame(std::int64_t account, std::int64_t role_id) {
        (void)recalculate_and_apply_fame(account, role_id, true, false);
    }
    std::optional<dfo::Store::InventoryGrantPolicy> make_item_grant_policy(
        std::uint32_t template_id, std::uint16_t fallback_durability = 0) const {
        if (!scenario_.item_catalog) return std::nullopt;
        const auto* def = scenario_.item_catalog->find(template_id);
        if (!def || !native_item::is_space0_category(def->category)) return std::nullopt;
        const auto range = native_item::slot_range_for(def->category, 0);
        if (range.min_slot == 0) return std::nullopt;
        dfo::Store::InventoryGrantPolicy policy{};
        policy.slot_min = range.min_slot;
        policy.slot_max = range.unlocked_max;
        policy.stack_slot_max = range.hard_max;
        policy.stackable = native_item::is_stackable_category(def->category);
        if (policy.stackable) {
            policy.stack_limit = def->stack_limit > 0 ? def->stack_limit : 1000u;
            policy.durability = 0u;
            policy.allow_quickslots = (def->category == native_item::Category::Consumable);
        } else {
            policy.stack_limit = 1u;
            policy.durability = fallback_durability > 0u ? fallback_durability : def->durability;
            policy.allow_quickslots = false;
        }
        return policy;
    }
    bool grant_catalog_item(std::int64_t account, std::int64_t role_id,
                            std::uint32_t template_id, std::uint32_t amount,
                            std::uint16_t fallback_durability = 0) {
        if (template_id == 0 || amount == 0) return false;
        if (scenario_.item_catalog) {
            const auto* def = scenario_.item_catalog->find(template_id);
            if (def && def->category == native_item::Category::Avatar) {
                const auto qty = std::max<std::uint32_t>(1u, std::min<std::uint32_t>(amount, 20u));
                for (std::uint32_t i = 0; i < qty; ++i) (void)store_.add_avatar_item(account, role_id, template_id);
                record("item_granted", "\"template_id\":" + std::to_string(template_id) + ",\"amount\":" + std::to_string(qty) + ",\"category\":\"avatar\"");
                return true;
            }
            if (def && def->category == native_item::Category::Creature) {
                const auto qty = std::max<std::uint32_t>(1u, std::min<std::uint32_t>(amount, 20u));
                for (std::uint32_t i = 0; i < qty; ++i) (void)store_.add_creature_item(account, role_id, template_id);
                record("item_granted", "\"template_id\":" + std::to_string(template_id) + ",\"amount\":" + std::to_string(qty) + ",\"category\":\"creature\"");
                return true;
            }
            if (def && def->category == native_item::Category::NonSpace0) {
                record("item_grant_non_space0_skipped",
                       "\"template_id\":" + std::to_string(template_id) +
                       ",\"amount\":" + std::to_string(amount));
                return false;
            }
            if (const auto policy = make_item_grant_policy(template_id, fallback_durability)) {
                const auto added = store_.grant_inventory_item(account, role_id, template_id, amount, *policy);
                record("item_granted",
                       "\"template_id\":" + std::to_string(template_id) +
                       ",\"amount\":" + std::to_string(amount) +
                       ",\"category\":" + quoted(native_item::category_name(def->category)) +
                       ",\"first_slot\":" + std::to_string(added.empty() ? 0 : added.front().slot) +
                       ",\"rows\":" + std::to_string(added.size()));
                return !added.empty();
            }
        }
        store_.add_inventory_item(account, role_id, template_id, amount, fallback_durability);
        return true;
    }
    void emit_inventory_refresh(std::int64_t account, std::int64_t role_id) {
        const auto inv = store_.native_inventory(account, role_id);
        std::vector<native_inventory::OrdinaryItem> rows;
        rows.reserve(inv.size());
        for (const auto& it : inv) rows.push_back({static_cast<std::uint16_t>(it.slot), it.template_id, it.data, it.durability});
        send(13, native_inventory::normal_bag(rows), 0);
    }
    const native_shop::Catalog& effective_shop_catalog() const {
        if (scenario_.shop_catalog) return *scenario_.shop_catalog;
        static const native_shop::Catalog empty;
        return empty;
    }
    std::pair<std::uint8_t, std::uint64_t> activate_contract_item(
        std::int64_t account, std::int64_t role_id, std::uint32_t item_id,
        std::uint64_t qty, const native_shop::ContractDef& cdef, const char* source,
        bool* fatigue_updated = nullptr) {
        const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const std::uint64_t mult = std::max<std::uint64_t>(1ull, qty);
        constexpr std::uint64_t kMaxAdd = 36500ull * 86400ull; // cap single extension at 100 years
        const std::uint64_t add_u64 = (cdef.duration_seconds > kMaxAdd / mult)
            ? kMaxAdd : (cdef.duration_seconds * mult);
        const std::int64_t expire_unix = store_.extend_account_contract(
            account, cdef.contract_type, static_cast<std::int64_t>(add_u64), now_unix);
        const std::uint64_t rem_sec = (expire_unix > now_unix)
            ? static_cast<std::uint64_t>(expire_unix - now_unix) : add_u64;
        if (cdef.contract_type == 0x75u || cdef.contract_type == 0x76u) {
            const std::uint16_t target_fp = (cdef.contract_type == 0x76u) ? 273u : 234u;
            auto fp_prof = store_.load_character_profile(account, role_id);
            if (fp_prof.fatigue_max < target_fp) {
                fp_prof.fatigue_max = target_fp;
                store_.save_character_profile(account, role_id, fp_prof);
                if (fatigue_updated) *fatigue_updated = true;
            }
        }
        record("contract_activated",
               std::string("\"source\":\"") + source +
               "\",\"item_id\":" + std::to_string(item_id) +
               ",\"contract_type\":" + std::to_string(cdef.contract_type) +
               ",\"added_sec\":" + std::to_string(add_u64) +
               ",\"remaining_sec\":" + std::to_string(rem_sec));
        return {cdef.contract_type, rem_sec};
    }
    void emit_avatar_bag(std::int64_t account, std::int64_t role_id) {
        const auto avs = store_.load_avatar_inventory(account, role_id);
        std::vector<native_inventory::OrdinaryItem> rows;
        std::vector<std::uint32_t> opts;
        std::vector<std::int64_t> exps;
        rows.reserve(avs.size());
        opts.reserve(avs.size());
        exps.reserve(avs.size());
        for (const auto& a : avs) {
            rows.push_back({a.slot, a.template_id, 1u, 0u});
            opts.push_back(a.option_val);
            exps.push_back(a.expire_unix);
        }
        send(13, native_shop::encode_noti13_avatar_bag(rows, 0, opts, exps), 0);
    }
    void emit_creature_bag(std::int64_t account, std::int64_t role_id) {
        const auto crs = store_.load_creature_inventory(account, role_id);
        std::vector<native_inventory::OrdinaryItem> rows;
        rows.reserve(crs.size());
        for (const auto& c : crs) rows.push_back({c.slot, c.template_id, c.hunger, 0u});
        send(13, native_creature::encode_noti13_creature_bag(rows), 0);
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> collect_shop_limits(std::int64_t account, std::int64_t role_id) {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;
        for (const auto& l : store_.load_shop_limits(account, role_id, 0u)) pairs.emplace_back(l.goods_no, l.bought_count);
        for (const auto& l : store_.load_shop_limits(account, role_id, 1u)) pairs.emplace_back(l.goods_no, l.bought_count);
        return pairs;
    }
    void emit_shop_balances_and_limits(std::int64_t account, std::int64_t role_id, bool silent = true) {
        const auto prof = store_.load_character_profile(account, role_id);
        send(53, native_shop::encode_noti53_cera_balance(prof.cera, silent, 1u), 0);
        send(413, native_shop::encode_noti413_mileage_balance(prof.mileage, 0u), 0);
        send(693, native_shop::encode_noti693_buy_limits(0u, collect_shop_limits(account, role_id)), 0);
    }
    bool is_avatar_template(std::uint32_t template_id, bool catalog_flag = false) const {
        if (catalog_flag) return true;
        if (scenario_.item_catalog) {
            if (const auto* def = scenario_.item_catalog->find(template_id)) {
                return def->category == native_item::Category::Avatar;
            }
        }
        return false;
    }
    bool is_creature_template(std::uint32_t template_id) const {
        if (scenario_.item_catalog) {
            if (const auto* def = scenario_.item_catalog->find(template_id)) {
                return def->category == native_item::Category::Creature;
            }
        }
        return false;
    }
    std::vector<native_inventory::OrdinaryItem> grant_shop_item(
        std::int64_t account, std::int64_t role_id, std::uint32_t template_id,
        std::uint32_t amount, bool avatar_flag, bool& out_is_avatar) {
        out_is_avatar = is_avatar_template(template_id, avatar_flag);
        std::vector<native_inventory::OrdinaryItem> out;
        if (out_is_avatar) {
            const auto qty = std::max<std::uint32_t>(1u, std::min<std::uint32_t>(amount, 20u));
            for (std::uint32_t i = 0; i < qty; ++i) {
                const auto av = store_.add_avatar_item(account, role_id, template_id);
                out.push_back({av.slot, av.template_id, 1u, 0u});
            }
            return out;
        }
        if (is_creature_template(template_id)) {
            const auto qty = std::max<std::uint32_t>(1u, std::min<std::uint32_t>(amount, 20u));
            for (std::uint32_t i = 0; i < qty; ++i) {
                const auto cr = store_.add_creature_item(account, role_id, template_id);
                out.push_back({cr.slot, cr.template_id, cr.hunger, 0u});
            }
            emit_creature_bag(account, role_id);
            return out;
        }
        if (const auto policy = make_item_grant_policy(template_id, 0u)) {
            const auto added = store_.grant_inventory_item(account, role_id, template_id, amount, *policy);
            for (const auto& it : added) out.push_back({static_cast<std::uint16_t>(it.slot), it.template_id, it.data, it.durability});
            return out;
        }
        const auto it = store_.add_inventory_item(account, role_id, template_id, amount, 0u);
        out.push_back({static_cast<std::uint16_t>(it.slot), it.template_id, it.data, it.durability});
        return out;
    }
    bool perform_town_transition(std::int64_t account, std::int64_t role_id,
                                 std::uint32_t dest_town, std::uint32_t dest_area,
                                 std::uint16_t req_x, std::uint16_t req_y,
                                 bool save_return, bool restore_return,
                                 std::uint16_t ack_id) {
        const auto role = store_.role(account, role_id);
        if (!role || role->id <= 0 || role->id >= 65535) return false;
        auto anchor = store_.load_world_anchor(account, role_id);
        if (save_return && position_ && !native_world::is_seria_room(static_cast<std::uint32_t>(position_->town), static_cast<std::uint32_t>(position_->area))) {
            anchor.has_return = true;
            anchor.return_town = position_->town;
            anchor.return_area = position_->area;
            anchor.return_x = position_->x;
            anchor.return_y = position_->y;
        }
        std::uint16_t x = req_x, y = req_y;
        if (restore_return && anchor.has_return && static_cast<int>(dest_town) == anchor.return_town && static_cast<int>(dest_area) == anchor.return_area) {
            x = static_cast<std::uint16_t>(anchor.return_x);
            y = static_cast<std::uint16_t>(anchor.return_y);
            anchor.has_return = false;
        }
        const auto pt = native_world::clamp_to_area(dest_town, dest_area, x, y);
        if (native_world::is_seria_room(dest_town, dest_area)) {
            anchor.last_seria_town = static_cast<int>(dest_town);
            anchor.last_seria_area = static_cast<int>(dest_area);
        }
        store_.save_world_anchor(account, role_id, anchor);
        position_ = store_.save_native_position(account, role_id, static_cast<int>(dest_town), static_cast<int>(dest_area), pt.x, pt.y);
        const auto prof = store_.load_character_profile(account, role_id);
        native_entry::State state{role->name, static_cast<std::uint16_t>(role->id), 0, dest_town, dest_area, pt.x, pt.y, prof.level, static_cast<byte>(scenario_.channel_id)};
        state.job = prof.job; state.grow_type = prof.grow_type;
        send(ack_id, ack_id == 462 ? native_world::encode_aura_teleport_success() : native_world::encode_area_change_success(), 1);
        send(23, native_entry::user_area(state), 0);
        send(24, native_entry::town_entry(state), 0);
        record("town_area_changed", "\"ack\":" + std::to_string(ack_id) +
               ",\"notifications\":[23,24],\"town\":" + std::to_string(dest_town) +
               ",\"area\":" + std::to_string(dest_area) +
               ",\"x\":" + std::to_string(pt.x) + ",\"y\":" + std::to_string(pt.y));
        return true;
    }
    const native_dungeon::Catalog& effective_dungeon_catalog() const {
        if (scenario_.dungeon_catalog) return *scenario_.dungeon_catalog;
        static const native_dungeon::Catalog fallback = [] {
            native_dungeon::Catalog c;
            c.add_builtin_7115_fallback();
            return c;
        }();
        return fallback;
    }
    void send_dungeon_permissions() {
        const auto& cat = effective_dungeon_catalog();
        const auto& ids = cat.all_dungeon_ids();
        constexpr std::size_t kChunk = 500;
        for (std::size_t off = 0; off < ids.size(); off += kChunk) {
            const auto count = std::min(kChunk, ids.size() - off);
            send(5, native_dungeon::encode_dungeon_permissions(std::span<const std::uint32_t>(ids).subspan(off, count), 4), 0);
        }
        record("dungeon_permissions_sent", "\"count\":" + std::to_string(ids.size()));
    }
    std::vector<native_dungeon::SpawnedMonster> build_room_spawns(const native_dungeon::Catalog& cat,
                                                                   std::uint32_t map_id, byte basis_level,
                                                                   std::uint16_t& next_entity_id) const {
        std::vector<native_dungeon::SpawnedMonster> out;
        const auto defs = cat.monsters_for_map(map_id);
        out.reserve(std::min<std::size_t>(defs.size(), 255u));
        for (const auto& m : defs) {
            if (out.size() >= 255u || next_entity_id >= 65534u) break;
            native_dungeon::SpawnedMonster sp{};
            sp.runtime_id = next_entity_id++;
            sp.source_index = m.source_index;
            sp.template_id = m.template_id;
            sp.level = basis_level > 0 ? basis_level : byte{1};
            sp.rank = m.rank;
            sp.team = m.team;
            sp.can_pass = m.can_pass;
            sp.spo_flag = m.spo_flag;
            sp.spo_index = m.spo_index;
            sp.dead = false;
            out.push_back(sp);
        }
        return out;
    }
    static std::uint64_t steady_now_ms() noexcept {
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    void grant_free_card_if_needed(std::int64_t account, std::int64_t role_id, int index) {
        if (!dungeon_run_ || dungeon_run_->card_picked) return;
        dungeon_run_->card_picked = true;
        dungeon_run_->card_free_index = std::clamp(index, 0, 3);
        auto prof = store_.load_character_profile(account, role_id);
        const std::uint64_t next_gold = static_cast<std::uint64_t>(prof.gold) + dungeon_run_->card_gold_reward;
        prof.gold = next_gold > 0xffffffffull ? 0xffffffffu : static_cast<std::uint32_t>(next_gold);
        store_.save_character_profile(account, role_id, prof);
        send(14, native_dungeon::encode_gold_inventory_update(prof.gold), 0);
        record("dungeon_card_reward_granted", "\"index\":" + std::to_string(dungeon_run_->card_free_index) +
               ",\"gold_delta\":" + std::to_string(dungeon_run_->card_gold_reward) +
               ",\"gold_total\":" + std::to_string(prof.gold));
    }
    bool start_retry_run(bool send_ack43) {
        if (!dungeon_run_) return false;
        const auto account = verified_account();
        const auto role_id = owned_selected();
        if (!native_dungeon::dungeon_is_no_fatigue(dungeon_run_->dungeon_id)) {
            const auto prof = store_.load_character_profile(account, role_id);
            if (prof.fatigue_used >= prof.fatigue_max) {
                send(16, native_dungeon::encode_dungeon_select_refusal(22), 1);
                record("dungeon_retry_rejected", "\"dungeon_id\":" + std::to_string(dungeon_run_->dungeon_id) + R"(,"reason":"fatigue_exhausted")");
                return false;
            }
        }
        const auto& cat = effective_dungeon_catalog();
        const auto* def = cat.find_dungeon(dungeon_run_->dungeon_id);
        const auto* maze = def ? def->find_maze(dungeon_run_->maze_index) : nullptr;
        const auto* start_room = maze ? maze->find_room(maze->start_x, maze->start_y) : nullptr;
        if (!maze || !start_room) return false;
        dungeon_run_->cur_x = start_room->x;
        dungeon_run_->cur_y = start_room->y;
        dungeon_run_->seed = dungeon_seed_counter_++;
        dungeon_run_->next_entity_id = 4096;
        dungeon_run_->boss_runtime_id = 0;
        dungeon_run_->monster_exp_total = 0;
        dungeon_run_->started_ms = steady_now_ms();
        dungeon_run_->clear_enabled = false;
        dungeon_run_->cleared = false;
        dungeon_run_->result_sent = false;
        dungeon_run_->card_scrolled = false;
        dungeon_run_->card_layout_sent = false;
        dungeon_run_->card_picked = false;
        dungeon_run_->card_free_index = -1;
        dungeon_run_->card_gold_reward = 0;
        dungeon_run_->phase = native_dungeon::RunPhase::AwaitingLoad;
        dungeon_run_->visited_rooms.clear();
        dungeon_run_->fp_charged_rooms.clear();
        dungeon_run_->cleared_maps.clear();
        dungeon_run_->dynamic_dead.clear();
        dungeon_run_->visited_rooms.insert(native_dungeon::ActiveRun::room_key(start_room->x, start_room->y));
        dungeon_run_->room_spawns = build_room_spawns(cat, start_room->map_id, dungeon_run_->basis_level, dungeon_run_->next_entity_id);
        if (send_ack43) {
            const std::array<byte, 1> ok{1};
            send(43, ok, 1);
        }
        send(28, native_dungeon::encode_dungeon_info(dungeon_run_->dungeon_id, dungeon_run_->difficulty, dungeon_run_->maze_index, maze->boss_x, maze->boss_y), 0);
        send(29, native_dungeon::encode_start_map_fresh(start_room->x, start_room->y, dungeon_run_->seed, start_room->map_id, dungeon_run_->room_spawns), 0);
        return true;
    }
    const native_adventure::Catalog& effective_adventure_catalog() const {
        if (scenario_.adventure_catalog) return *scenario_.adventure_catalog;
        static const native_adventure::Catalog defaults;
        return defaults;
    }
    std::vector<native_adventure::CollectionEntry> build_adventure_collection_entries(std::int64_t account) {
        const auto chars = store_.load_account_char_summaries(account);
        const auto saved_slots = store_.load_adventure_collection(account);
        std::unordered_map<std::uint32_t, const dfo::Store::AdventureCharSummary*> by_id;
        for (const auto& c : chars) by_id.emplace(static_cast<std::uint32_t>(c.id), &c);
        std::vector<native_adventure::CollectionEntry> entries;
        std::unordered_set<std::uint32_t> placed;
        for (const auto& s : saved_slots) {
            if (s.slot_idx >= native_adventure::kCollectionMaxSlots) continue;
            const auto it = by_id.find(s.char_id);
            if (it == by_id.end() || placed.contains(s.char_id)) continue;
            if (entries.size() >= native_adventure::kCollectionMaxSlots) break;
            const auto& c = *it->second;
            entries.push_back({c.job, c.grow_type, static_cast<std::uint32_t>(c.id), 0u, c.name, c.level, 1u, c.fame});
            placed.insert(static_cast<std::uint32_t>(c.id));
        }
        for (const auto& c : chars) {
            if (placed.contains(static_cast<std::uint32_t>(c.id))) continue;
            if (entries.size() >= native_adventure::kCollectionMaxSlots) break;
            entries.push_back({c.job, c.grow_type, static_cast<std::uint32_t>(c.id), 0u, c.name, c.level, 1u, c.fame});
        }
        return entries;
    }
    native_adventure::OverviewState build_adventure_overview(std::int64_t account, std::int64_t role_id, std::uint16_t actor_id) {
        const auto& acat = effective_adventure_catalog();
        auto rec = store_.load_adventure_profile(account);
        const auto calc_lv = acat.level_for_exp(rec.club_exp);
        if (calc_lv > rec.club_level) rec.club_level = calc_lv;
        native_adventure::OverviewState ov{};
        ov.server_id = 1;
        ov.account_id = static_cast<std::uint32_t>(account);
        ov.actor_id = actor_id != 0 ? actor_id : static_cast<std::uint16_t>(role_id);
        ov.created_date = rec.created_date > 0 ? rec.created_date : 20260101u;
        ov.club_level = std::max<std::uint32_t>(1u, rec.club_level);
        ov.club_exp = rec.club_exp;
        ov.optimal_clears = rec.optimal_clears;
        ov.consecutive_days = std::max<std::uint32_t>(1u, rec.consecutive_days);
        ov.growth_capsule_exp = rec.growth_capsule_exp;
        ov.growth_capsule_claimed = rec.growth_capsule_claimed;
        ov.club_name = rec.club_name;
        for (std::size_t i = 0; i < native_adventure::kShopSlotCount; ++i) {
            ov.shops[i] = {rec.shop_points[i], rec.shop_exps[i]};
        }
        const auto [_today_ymd, cur_ym] = current_utc_day_and_ym();
        (void)_today_ymd;
        for (const auto& b : store_.load_adventure_shop_buys(account, cur_ym)) {
            ov.shop_buys.push_back({b.item_id, b.bought_count});
        }
        ov.collection = build_adventure_collection_entries(account);
        ov.honor_rank_id = rec.honor_rank_id;
        ov.emblem_frame = rec.emblem_frame;
        ov.emblem_type = rec.emblem_type;
        ov.achievements.main_challenge_id = rec.main_challenge_id;
        ov.achievements.main_challenge_extra = rec.main_challenge_extra;
        const auto stored_ach = store_.load_adventure_achievements(account);
        if (!acat.achievements().empty()) {
            std::unordered_map<std::uint32_t, std::uint32_t> cat_pts;
            ov.achievements.categories = compute_achievement_category_rows(acat, stored_ach, cat_pts);
            for (const auto& a : stored_ach) {
                if (a.kind == 0) continue;
                ov.achievements.objectives.push_back({a.id, std::max<std::uint32_t>(1u, a.tier), a.value, a.f2, a.f3});
            }
            const auto total_pts = cat_pts[1u];
            if (total_pts > 0) {
                const auto metrics = store_.load_account_achievement_metrics(account);
                ov.achievements.progress_pct = native_adventure::compute_achievement_rank_pct(
                    total_pts, metrics.higher_ranked_accounts, metrics.ranked_accounts);
            }
        } else {
            for (const auto& a : stored_ach) {
                if (a.kind == 0) {
                    ov.achievements.categories.push_back({a.id, a.tier, a.value});
                } else {
                    ov.achievements.objectives.push_back({a.id, std::max<std::uint32_t>(1u, a.tier), a.value, a.f2, a.f3});
                }
            }
        }
        return ov;
    }
    static std::vector<native_adventure::AchievementCatRow> compute_achievement_category_rows(
        const native_adventure::Catalog& acat,
        const std::vector<dfo::Store::AdventureAchievementRecord>& stored,
        std::unordered_map<std::uint32_t, std::uint32_t>& out_cat_pts) {
        static constexpr std::array<std::uint32_t, 6> kCatIds{1u, 100u, 200u, 300u, 400u, 500u};
        out_cat_pts.clear();
        for (auto cid : kCatIds) out_cat_pts[cid] = 0u;
        for (const auto& a : stored) {
            if (a.kind == 0 || a.tier < 2u) continue;
            const auto* def = acat.find_achievement(a.id);
            if (!def) continue;
            out_cat_pts[1u] += def->reward_points;
            if (out_cat_pts.contains(def->category_id)) {
                out_cat_pts[def->category_id] += def->reward_points;
            }
        }
        std::vector<native_adventure::AchievementCatRow> rows;
        rows.reserve(kCatIds.size());
        for (auto cid : kCatIds) {
            rows.push_back({cid, 1u, out_cat_pts[cid]});
        }
        return rows;
    }
    void sync_account_achievements(std::int64_t account, std::int64_t role_id, bool emit_noti) {
        if (!scenario_.full_systems_enabled) return;
        const auto& acat = effective_adventure_catalog();
        if (acat.achievements().empty()) return;
        const auto rec = store_.load_adventure_profile(account);
        const auto metrics = store_.load_account_achievement_metrics(account);
        auto stored = store_.load_adventure_achievements(account);
        std::unordered_map<std::uint32_t, dfo::Store::AdventureAchievementRecord> obj_map;
        std::unordered_map<std::uint32_t, dfo::Store::AdventureAchievementRecord> cat_map;
        for (const auto& a : stored) {
            if (a.kind == 0) cat_map[a.id] = a;
            else obj_map[a.id] = a;
        }
        std::vector<dfo::Store::AdventureAchievementRecord> dirty;
        for (const auto& def : acat.achievements()) {
            if (def.cond_type.empty()) continue;
            std::uint32_t val = 0;
            bool handled = true;
            if (def.cond_type == "level_up") {
                for (const auto& c : metrics.chars) {
                    if (def.cond_param0 < 0 || static_cast<std::int32_t>(c.job) == def.cond_param0) {
                        val = std::max<std::uint32_t>(val, c.level);
                    }
                }
            } else if (def.cond_type == "achieve_honor") {
                for (const auto& c : metrics.chars) {
                    if (def.cond_param0 < 0 || static_cast<std::int32_t>(c.job) == def.cond_param0) {
                        val = std::max<std::uint32_t>(val, std::max(c.fame, c.max_fame));
                    }
                }
            } else if (def.cond_type == "create_character") {
                val = static_cast<std::uint32_t>(metrics.chars.size());
            } else if (def.cond_type == "job_master") {
                std::unordered_set<std::uint8_t> distinct_grows;
                for (const auto& c : metrics.chars) {
                    if (c.grow_type == 0) continue;
                    if (def.cond_param0 >= 0 && static_cast<std::int32_t>(c.job) != def.cond_param0) continue;
                    if (def.matches_target(c.grow_type)) distinct_grows.insert(c.grow_type);
                }
                val = static_cast<std::uint32_t>(distinct_grows.size());
            } else if (def.cond_type == "adventure_level") {
                val = std::max<std::uint32_t>(1u, rec.club_level);
            } else if (def.cond_type == "expert_job_master") {
                val = metrics.expert_job_master_count;
            } else if (def.cond_type == "level_up_expert_job") {
                for (const auto& [ej, lv] : metrics.max_expert_job_level) {
                    if (def.matches_target(ej)) val = std::max<std::uint32_t>(val, lv);
                }
            } else if (def.cond_type == "profer_dungeon_clear") {
                val = rec.optimal_clears;
            } else if (def.cond_type == "quest_clear") {
                if (def.cond_targets.empty()) {
                    val = metrics.total_completed_quests;
                } else {
                    for (auto qid : metrics.completed_quest_ids) {
                        if (def.matches_target(qid)) ++val;
                    }
                }
            } else if (def.cond_type == "get_title") {
                for (auto tid : metrics.owned_title_ids) {
                    if (def.matches_target(tid)) ++val;
                }
            } else if (def.cond_type == "complete_other_achievements") {
                for (auto aid : def.cond_targets) {
                    const auto it = obj_map.find(aid);
                    if (it != obj_map.end() && it->second.tier >= 2u) ++val;
                }
            } else {
                handled = false;
            }
            if (!handled || val == 0) continue;
            const auto it = obj_map.find(def.id);
            if (it == obj_map.end()) {
                dfo::Store::AdventureAchievementRecord nr{1u, def.id, 1u, val, 0u, 0u, 0u};
                obj_map[def.id] = nr;
                dirty.push_back(nr);
            } else if (it->second.tier < 2u && val > it->second.value) {
                it->second.tier = std::max<std::uint32_t>(1u, it->second.tier);
                it->second.value = val;
                dirty.push_back(it->second);
            }
        }
        // Recompute persisted kind=0 category point rows so ranking SQL stays accurate.
        std::vector<dfo::Store::AdventureAchievementRecord> all_obj;
        all_obj.reserve(obj_map.size());
        for (const auto& [k, v] : obj_map) { (void)k; all_obj.push_back(v); }
        std::unordered_map<std::uint32_t, std::uint32_t> cat_pts;
        const auto cat_rows = compute_achievement_category_rows(acat, all_obj, cat_pts);
        for (const auto& cr : cat_rows) {
            const auto it = cat_map.find(cr.id);
            if (it == cat_map.end() || it->second.tier != cr.tier || it->second.value != cr.value) {
                dfo::Store::AdventureAchievementRecord nr{0u, cr.id, cr.tier, cr.value, 0u, 0u, 0u};
                dirty.push_back(nr);
            }
        }
        if (!dirty.empty()) {
            store_.upsert_adventure_achievements(account, dirty);
            if (emit_noti && entry_sent_) {
                const auto actor = (role_id > 0 && role_id < 65535) ? static_cast<std::uint16_t>(role_id) : std::uint16_t{1};
                const auto ov = build_adventure_overview(account, role_id, actor);
                send(2168, native_adventure::encode_achievements_trailer(ov.achievements), 0);
            }
        }
    }
    void record_achievement_event(std::int64_t account, std::int64_t role_id,
                                  std::string_view cond_type, std::uint32_t target_id = 0u,
                                  std::uint32_t delta = 1u, bool emit_noti = true) {
        if (!scenario_.full_systems_enabled || delta == 0u) return;
        const auto& acat = effective_adventure_catalog();
        if (acat.achievements().empty()) return;
        auto stored = store_.load_adventure_achievements(account);
        std::unordered_map<std::uint32_t, dfo::Store::AdventureAchievementRecord> obj_map;
        for (const auto& a : stored) {
            if (a.kind != 0) obj_map[a.id] = a;
        }
        std::vector<dfo::Store::AdventureAchievementRecord> dirty;
        for (const auto& def : acat.achievements()) {
            if (def.cond_type != cond_type) continue;
            if (!def.cond_targets.empty() && (target_id == 0u || !def.matches_target(target_id))) continue;
            const auto it = obj_map.find(def.id);
            if (it == obj_map.end()) {
                const auto next_val = std::min<std::uint64_t>(0xffffffffull, delta);
                dfo::Store::AdventureAchievementRecord nr{1u, def.id, 1u, static_cast<std::uint32_t>(next_val), 0u, 0u, 0u};
                obj_map[def.id] = nr;
                dirty.push_back(nr);
            } else if (it->second.tier < 2u) {
                const auto cap = std::max<std::uint32_t>(def.target_value, it->second.value);
                const auto next_val = static_cast<std::uint32_t>(
                    std::min<std::uint64_t>(cap, static_cast<std::uint64_t>(it->second.value) + delta));
                if (next_val > it->second.value) {
                    it->second.tier = std::max<std::uint32_t>(1u, it->second.tier);
                    it->second.value = next_val;
                    dirty.push_back(it->second);
                }
            }
        }
        if (!dirty.empty()) {
            store_.upsert_adventure_achievements(account, dirty);
            if (emit_noti && entry_sent_) {
                const auto actor = (role_id > 0 && role_id < 65535) ? static_cast<std::uint16_t>(role_id) : std::uint16_t{1};
                const auto ov = build_adventure_overview(account, role_id, actor);
                send(2168, native_adventure::encode_achievements_trailer(ov.achievements), 0);
            }
        }
    }
    bool handle_adventure_club_name_command(std::int64_t account, std::uint16_t cmd_id, std::span<const byte> payload) {
        switch (cmd_id) {
        case 1436: {
            const auto nm = native_adventure::decode_str_u32(payload);
            if (!nm || nm->empty()) {
                send(1436, native_adventure::encode_refusal_u16(0x14u), 1);
                record("adventure_club_name_validate_rejected", R"("reason":"invalid")");
                return true;
            }
            if (store_.adventure_club_name_exists(*nm, account)) {
                send(1436, native_adventure::encode_refusal_u16(3u), 1);
                record("adventure_club_name_validate_rejected", R"("reason":"duplicate")");
                return true;
            }
            send(1436, native_adventure::encode_ack1436_club_name_validate(*nm), 1);
            record("adventure_club_name_validated", "\"name\":" + quoted(*nm) + ",\"in_world\":" + (entry_sent_ ? "true" : "false"));
            return true;
        }
        case 1430: {
            const auto nm = native_adventure::decode_str_u32(payload);
            if (!nm || nm->empty()) {
                send(1430, native_adventure::encode_refusal_u16(0x14u), 1);
                record("adventure_club_name_set_rejected", R"("reason":"invalid")");
                return true;
            }
            if (store_.adventure_club_name_exists(*nm, account)) {
                send(1430, native_adventure::encode_refusal_u16(3u), 1);
                record("adventure_club_name_set_rejected", R"("reason":"duplicate")");
                return true;
            }
            auto rec = store_.load_adventure_profile(account);
            rec.club_name = *nm;
            store_.save_adventure_profile(account, rec);
            send(1430, native_adventure::encode_ack1430_club_name(rec.club_name), 1);
            send(1363, native_adventure::encode_noti1363_club_name(rec.club_name), 0);
            if (entry_sent_ && selected_) {
                const auto role_id = owned_selected();
                const auto ov = build_adventure_overview(account, role_id, static_cast<std::uint16_t>(role_id));
                send(1331, native_adventure::encode_noti1331_overview(ov, 0u), 0);
            }
            record("adventure_club_name_saved", "\"name\":" + quoted(rec.club_name) + ",\"in_world\":" + (entry_sent_ ? "true" : "false"));
            return true;
        }
        case 1431: {
            const auto nm = native_adventure::decode_str_u32(payload);
            if (!nm || nm->empty()) {
                send(1431, native_adventure::encode_refusal_u16(0x14u), 1);
                return true;
            }
            if (store_.adventure_club_name_exists(*nm, account)) {
                send(1431, native_adventure::encode_refusal_u16(3u), 1);
                return true;
            }
            auto rec = store_.load_adventure_profile(account);
            send(1431, native_adventure::encode_ack1431_club_name_check(*nm), 1);
            if (!rec.club_name.empty()) {
                send(1363, native_adventure::encode_noti1363_club_name(rec.club_name), 0);
            }
            record("adventure_club_name_checked", "\"name\":" + quoted(*nm) + ",\"in_world\":" + (entry_sent_ ? "true" : "false"));
            return true;
        }
        default:
            return false;
        }
    }
    void emit_adventure_sync(std::int64_t account, std::int64_t role_id) {
        const auto actor = (role_id > 0 && role_id < 65535) ? static_cast<std::uint16_t>(role_id) : std::uint16_t{1};
        const auto ov = build_adventure_overview(account, role_id, actor);
        const auto& acat = effective_adventure_catalog();
        send(1363, native_adventure::encode_noti1363_club_name(ov.club_name), 0);
        send(1331, native_adventure::encode_noti1331_overview(ov, 0u), 0);
        send(1337, native_adventure::encode_noti1337_level_exp(
            actor, ov.club_level, ov.club_exp, acat.next_level_exp(ov.club_level)), 0);
        send(2168, native_adventure::encode_achievements_trailer(ov.achievements), 0);
    }
    void award_adventure_progress(std::int64_t account, std::int64_t role_id,
                                  std::uint64_t exp_gain, std::uint32_t honor_crystal_gain,
                                  bool count_dungeon_clear) {
        if (!scenario_.full_systems_enabled) return;
        if (exp_gain == 0 && honor_crystal_gain == 0 && !count_dungeon_clear) return;
        auto rec = store_.load_adventure_profile(account);
        const auto& acat = effective_adventure_catalog();
        const std::uint32_t old_hc = rec.shop_points[0];
        const std::uint32_t old_club_lv = rec.club_level;
        if (exp_gain > 0) {
            rec.club_exp += exp_gain;
            rec.growth_capsule_exp += exp_gain / 2ull;
            const auto calc_lv = acat.level_for_exp(rec.club_exp);
            if (calc_lv > rec.club_level) rec.club_level = calc_lv;
        }
        if (honor_crystal_gain > 0) {
            const std::uint64_t next_hc = static_cast<std::uint64_t>(rec.shop_points[0]) + honor_crystal_gain;
            rec.shop_points[0] = next_hc > 0xffffffffull ? 0xffffffffu : static_cast<std::uint32_t>(next_hc);
        }
        if (count_dungeon_clear) {
            rec.optimal_clears += 1u;
            const std::uint64_t next_coin = static_cast<std::uint64_t>(rec.shop_points[3]) + 10u;
            rec.shop_points[3] = next_coin > 0xffffffffull ? 0xffffffffu : static_cast<std::uint32_t>(next_coin);
        }
        store_.save_adventure_profile(account, rec);
        const auto actor = (role_id > 0 && role_id < 65535) ? static_cast<std::uint16_t>(role_id) : std::uint16_t{1};
        const auto ov = build_adventure_overview(account, role_id, actor);
        send(1337, native_adventure::encode_noti1337_level_exp(
            actor, ov.club_level, ov.club_exp, acat.next_level_exp(ov.club_level)), 0);
        if (honor_crystal_gain > 0 && rec.shop_points[0] != old_hc) {
            send(1343, native_adventure::encode_noti1343_shop_toast(old_hc, rec.shop_points[0], 0u), 0);
        }
        send(1331, native_adventure::encode_noti1331_overview(ov, 0u), 0);
        if (rec.club_level > old_club_lv) {
            const auto prof = store_.load_character_profile(account, role_id);
            const auto base = build_character_base_stats(account, role_id, prof.level);
            send(2, full_actor_addition(role_id, prof.exp, base, prof.fame), 0);
            sync_account_achievements(account, role_id, true);
        }
    }
    native_progression::ContractExpResult apply_active_contract_exp(std::int64_t account, std::uint64_t base_exp) {
        if (!scenario_.full_systems_enabled || base_exp == 0ULL) return {base_exp, 0ULL};
        const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        bool has_growth = false, has_neo_basic = false, has_neo_plus = false;
        for (const auto& c : store_.load_active_contracts(account, now_unix)) {
            if (c.expire_unix <= now_unix) continue;
            if (c.contract_type == 79u) has_growth = true;
            else if (c.contract_type == 0x75u) has_neo_basic = true;
            else if (c.contract_type == 0x76u) has_neo_plus = true;
        }
        return native_progression::apply_contract_exp_bonus(base_exp, has_growth, has_neo_basic, has_neo_plus);
    }
    static std::optional<std::uint64_t> try_exp_consumable_delta(
        std::uint32_t item_id, const dfo::Store::CharacterProfile& prof) {
        if (prof.level >= native_progression::max_level_115) return std::nullopt;
        if (item_id == 10332975u) {
            return native_adventure::kGrowthCapsuleUnitExp;
        }
        struct TicketRange { std::uint32_t item_id; std::uint8_t min_lv, max_lv; };
        static constexpr std::array<TicketRange, 10> kTickets{{
            {10327304u,   1,  29},
            {10327296u,  30,  39},
            {10327297u,  40,  49},
            {10327298u,  50,  59},
            {10327299u,  60,  69},
            {10327300u,  70,  79},
            {590007116u, 80,  89},
            {10327301u,  90,  94},
            {10327302u,  95,  99},
            {10327303u, 100, 109},
        }};
        for (const auto& t : kTickets) {
            if (t.item_id == item_id) {
                if (prof.level < t.min_lv || prof.level > t.max_lv) return std::nullopt;
                const auto cur_exp = std::max(prof.exp, native_progression::min_exp_for_level_115(prof.level));
                const auto target = native_progression::full_thresholds_115[static_cast<std::size_t>(prof.level) - 1u];
                return target > cur_exp ? (target - cur_exp) : 1ULL;
            }
        }
        return std::nullopt;
    }
    void apply_xp_gold_and_levelup(std::int64_t account, std::int64_t role_id,
                                   std::uint64_t xp_delta, std::uint32_t gold_delta,
                                   bool feed_adventure = true, std::uint32_t bonus_exp_display = 0u) {
        auto prof = store_.load_character_profile(account, role_id);
        const auto old_lv = prof.level;
        prof.exp = std::max(prof.exp, native_progression::min_exp_for_level_115(prof.level));
        std::uint64_t effective_xp_gain = 0ULL;
        if (prof.level >= native_progression::max_level_115) {
            prof.exp = native_progression::max_exp_115;
        } else {
            const std::uint64_t next_exp = (prof.exp > native_progression::max_exp_115 - xp_delta)
                ? native_progression::max_exp_115
                : (prof.exp + xp_delta);
            effective_xp_gain = next_exp - prof.exp;
            prof.exp = next_exp;
            const auto calc_lv = native_progression::level_for_exp_115(prof.exp);
            if (calc_lv > prof.level) prof.level = calc_lv;
        }
        const std::uint64_t next_gold = static_cast<std::uint64_t>(prof.gold) + gold_delta;
        prof.gold = next_gold > 0xffffffffull ? 0xffffffffu : static_cast<std::uint32_t>(next_gold);
        // Store::save_character_profile grants SP ONCE per level gained and syncs guild member level.
        prof = store_.save_character_profile(account, role_id, prof);
        const auto trees = store_.load_skill_trees(account, role_id, prof.level);
        const auto eff_bonus = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(bonus_exp_display, effective_xp_gain));
        send(37, native_dungeon::encode_experience_noti37(
            prof.level, prof.exp, trees[0].sp, trees[1].sp, trees[0].tp, trees[1].tp, 0u, eff_bonus), 0);
        if (feed_adventure && xp_delta > 0ULL) {
            award_adventure_progress(account, role_id, xp_delta, 0u, false);
        }
        if (prof.level > old_lv) {
            bool fame_changed = false;
            const auto famed_prof = recalculate_and_apply_fame(account, role_id, false, false, &fame_changed);
            const auto base = build_character_base_stats(account, role_id, prof.level);
            send(2, full_actor_addition(role_id, famed_prof.exp, base, famed_prof.fame), 0);
            send(19, encode_skill_trees(prof.level, trees), 0);
            if (scenario_.full_systems_enabled) {
                for (const auto& wf : build_full_worn_frames(account, role_id)) emit_(wf);
            }
            if (fame_changed && role_id > 0 && role_id < 65535) {
                const auto actor = static_cast<std::uint16_t>(role_id);
                send(2257, native_fame::encode_fame_update(actor, famed_prof.fame, famed_prof.max_fame), 0);
            }
            if (scenario_.full_systems_enabled && role_id > 0 && role_id < 65535) {
                const auto actor = static_cast<std::uint16_t>(role_id);
                send(1331, native_adventure::encode_noti1331_overview(build_adventure_overview(account, role_id, actor), 2u), 0);
            }
            send_quest_lists(account, role_id);
            send_dungeon_permissions();
            sync_account_achievements(account, role_id, true);
            record("character_leveled_up", "\"from\":" + std::to_string(old_lv) +
                   ",\"to\":" + std::to_string(prof.level) +
                   ",\"sp0\":" + std::to_string(trees[0].sp) +
                   ",\"sp1\":" + std::to_string(trees[1].sp) +
                   ",\"exp\":" + std::to_string(prof.exp));
        }
    }
    void award_dungeon_xp_gold(std::int64_t account, std::int64_t role_id, std::uint64_t xp_delta,
                               std::uint32_t gold_delta, std::uint32_t bonus_exp_display = 0u) {
        apply_xp_gold_and_levelup(account, role_id, xp_delta, gold_delta, true, bonus_exp_display);
    }
    std::vector<native_disjoint::DisjointRewardEntry> grant_disjoint_reward_deltas(
        std::int64_t account, std::int64_t role_id,
        const std::vector<native_disjoint::DisjointYield>& yields) {
        std::unordered_map<std::uint16_t, std::uint32_t> before_counts;
        for (const auto& it : store_.native_inventory(account, role_id)) {
            if (it.slot > 0 && it.slot <= 0xffff) {
                before_counts[static_cast<std::uint16_t>(it.slot)] = it.data;
            }
        }
        std::vector<native_disjoint::DisjointRewardEntry> rewards;
        rewards.reserve(yields.size());
        for (const auto& y : yields) {
            if (y.template_id == 0u || y.amount == 0u) continue;
            dfo::Store::InventoryGrantPolicy policy = native_disjoint::fallback_grant_policy(y.template_id);
            if (const auto cat_policy = make_item_grant_policy(y.template_id, 0u)) {
                policy = *cat_policy;
            }
            const auto touched = store_.grant_inventory_item(account, role_id, y.template_id, y.amount, policy);
            for (const auto& row : touched) {
                if (row.slot <= 0 || row.slot > 0xffff) continue;
                const auto slot = static_cast<std::uint16_t>(row.slot);
                const auto it_prev = before_counts.find(slot);
                const std::uint32_t prev = (it_prev == before_counts.end()) ? 0u : it_prev->second;
                const std::uint32_t delta = (row.data > prev) ? (row.data - prev) : row.data;
                before_counts[slot] = row.data;
                if (delta > 0u && rewards.size() < 255u) {
                    rewards.push_back({slot, row.template_id, delta});
                }
            }
        }
        return rewards;
    }
    bool execute_disjoint_batch(
        std::int64_t account, std::int64_t role_id, std::uint8_t space,
        const std::vector<native_disjoint::DisjointSlotEntry>& items,
        std::uint32_t disassembler_level,
        std::vector<std::uint16_t>& out_removed_slots,
        std::vector<native_disjoint::DisjointRewardEntry>& out_rewards) {
        out_removed_slots.clear();
        out_rewards.clear();
        if (items.empty() || space > 1u) return false;

        std::unordered_set<std::uint16_t> seen_slots;
        std::vector<native_disjoint::DisjointYield> yields;

        if (space == 0u) {
            std::unordered_map<std::uint16_t, dfo::NativeInventoryItem> inv_by_slot;
            for (const auto& it : store_.native_inventory(account, role_id)) {
                if (it.slot > 0 && it.slot <= 0xffff) {
                    inv_by_slot.emplace(static_cast<std::uint16_t>(it.slot), it);
                }
            }
            const auto eq_range = native_item::slot_range_for(native_item::Category::Equipment);
            for (const auto& req_item : items) {
                if (!seen_slots.insert(req_item.slot).second) continue;
                if (req_item.slot < eq_range.min_slot || req_item.slot > eq_range.hard_max) continue;
                const auto it = inv_by_slot.find(req_item.slot);
                if (it == inv_by_slot.end()) continue;
                std::uint32_t fame = 0u;
                if (scenario_.item_catalog) {
                    if (const auto* def = scenario_.item_catalog->find(it->second.template_id)) {
                        if (def->category != native_item::Category::Equipment) continue;
                        fame = def->fame;
                    }
                }
                store_.delete_inventory_slot(account, role_id, req_item.slot);
                out_removed_slots.push_back(req_item.slot);
                auto part = native_disjoint::compute_disjoint_yields(
                    0u, it->second.template_id, fame, it->second.durability, disassembler_level);
                yields.insert(yields.end(), part.begin(), part.end());
            }
        } else {
            std::unordered_map<std::uint16_t, dfo::Store::AvatarItemRecord> av_by_slot;
            for (const auto& av : store_.load_avatar_inventory(account, role_id)) {
                av_by_slot.emplace(av.slot, av);
            }
            for (const auto& req_item : items) {
                if (!seen_slots.insert(req_item.slot).second) continue;
                const auto it = av_by_slot.find(req_item.slot);
                if (it == av_by_slot.end()) continue;
                if (!store_.delete_avatar_item(account, role_id, req_item.slot)) continue;
                out_removed_slots.push_back(req_item.slot);
                auto part = native_disjoint::compute_disjoint_yields(
                    1u, it->second.template_id, 0u, 0u, disassembler_level);
                yields.insert(yields.end(), part.begin(), part.end());
            }
        }

        if (out_removed_slots.empty()) return false;
        native_disjoint::merge_yields(yields);
        out_rewards = grant_disjoint_reward_deltas(account, role_id, yields);
        return true;
    }
    bool handle_full_system_command(std::int64_t account, std::uint16_t id, std::span<const byte> payload) {
        const auto role_id = owned_selected();
        switch (id) {
        case 15: {
            if (scenario_.replay_saved_slayer && staging_prologue_) return false;
            if (scenario_.dungeon_return_debounce_ms > 0 && last_dungeon_return_ms_ > 0) {
                const auto now_ms = steady_now_ms();
                if (now_ms >= last_dungeon_return_ms_ &&
                    (now_ms - last_dungeon_return_ms_) < scenario_.dungeon_return_debounce_ms) {
                    const std::array<byte, 1> ok{1};
                    send(15, ok, 1);
                    record("dungeon_select_debounced", "\"elapsed_ms\":" + std::to_string(now_ms - last_dungeon_return_ms_));
                    return true;
                }
            }
            send_dungeon_permissions();
            const std::array<byte, 1> ok{1};
            send(15, ok, 1);
            send(27, native_dungeon::encode_enter_select_dungeon(), 0);
            native_dungeon::ActiveRun run{};
            run.phase = native_dungeon::RunPhase::Selecting;
            dungeon_run_ = std::move(run);
            record("dungeon_select_opened", R"("ack":15,"notifications":[5,27])");
            return true;
        }
        case 17: {
            const std::array<byte, 1> ok{1};
            send(17, ok, 1);
            return_to_town_from_dungeon(account, role_id, true, false);
            return true;
        }
        case 132: {
            return_to_town_from_dungeon(account, role_id, true, false);
            return true;
        }
        case 16: {
            if (scenario_.replay_saved_slayer && staging_prologue_) return false;
            const auto req = native_dungeon::decode_select_dungeon(payload);
            if (!req) {
                send(16, native_dungeon::encode_dungeon_select_refusal(19), 1);
                record("dungeon_select_rejected", R"("reason":"decode_failed")");
                return true;
            }
            const auto& cat = effective_dungeon_catalog();
            const auto* def = cat.find_dungeon(req->dungeon_id);
            if (!def) {
                send(16, native_dungeon::encode_dungeon_select_refusal(19), 1);
                record("dungeon_select_rejected", "\"dungeon_id\":" + std::to_string(req->dungeon_id) + R"(,"reason":"missing_in_catalog")");
                return true;
            }
            const auto prof = store_.load_character_profile(account, role_id);
            if (prof.level < def->min_level) {
                send(16, native_dungeon::encode_dungeon_select_refusal(14), 1);
                record("dungeon_select_rejected", "\"dungeon_id\":" + std::to_string(req->dungeon_id) + R"(,"reason":"level_too_low")");
                return true;
            }
            if (!native_dungeon::dungeon_is_no_fatigue(def->id) && prof.fatigue_used >= prof.fatigue_max) {
                send(16, native_dungeon::encode_dungeon_select_refusal(22), 1);
                record("dungeon_select_rejected", "\"dungeon_id\":" + std::to_string(req->dungeon_id) + R"(,"reason":"fatigue_exhausted")");
                return true;
            }
            std::unordered_set<std::uint16_t> active_q;
            for (const auto& q : store_.load_quests(account, role_id)) {
                if (q.status == "active") active_q.insert(q.quest_id);
            }
            const auto* maze = cat.select_maze(*def, active_q);
            const auto* start_room = maze ? maze->find_room(maze->start_x, maze->start_y) : nullptr;
            if (!maze || !start_room) {
                send(16, native_dungeon::encode_dungeon_select_refusal(19), 1);
                record("dungeon_select_rejected", "\"dungeon_id\":" + std::to_string(req->dungeon_id) + R"(,"reason":"missing_start_room")");
                return true;
            }
            native_dungeon::ActiveRun run{};
            run.dungeon_id = def->id;
            run.difficulty = req->difficulty;
            run.maze_index = maze->index;
            run.basis_level = def->basis_level;
            run.cur_x = start_room->x;
            run.cur_y = start_room->y;
            run.seed = dungeon_seed_counter_++;
            run.next_entity_id = 4096;
            run.started_ms = steady_now_ms();
            run.phase = native_dungeon::RunPhase::AwaitingLoad;
            run.room_spawns = build_room_spawns(cat, start_room->map_id, run.basis_level, run.next_entity_id);
            run.visited_rooms.insert(native_dungeon::ActiveRun::room_key(run.cur_x, run.cur_y));
            const auto info28 = native_dungeon::encode_dungeon_info(run.dungeon_id, run.difficulty, run.maze_index, maze->boss_x, maze->boss_y);
            const std::array<byte, 1> ok{1};
            const auto map29 = native_dungeon::encode_start_map_fresh(run.cur_x, run.cur_y, run.seed, start_room->map_id, run.room_spawns);
            send(16, ok, 1);
            send(28, info28, 0);
            send(29, map29, 0);
            const auto mon_cnt = run.room_spawns.size();
            dungeon_run_ = std::move(run);
            record("dungeon_entered", "\"dungeon_id\":" + std::to_string(def->id) +
                   ",\"difficulty\":" + std::to_string(req->difficulty) +
                   ",\"maze\":" + std::to_string(maze->index) +
                   ",\"map\":" + std::to_string(start_room->map_id) +
                   ",\"monsters\":" + std::to_string(mon_cnt));
            return true;
        }
        case 37: {
            if (scenario_.replay_saved_slayer && bootstrap_) return false;
            if (!dungeon_run_) return true;
            const std::array<byte, 1> ok{1};
            send(37, ok, 1);
            send(30, native_prologue::solo_loading_finished, 0);
            if (!dungeon_run_->entered_state_sent) {
                send(3, native_prologue::bootstrap::solo_dungeon_state(role_id), 0);
                dungeon_run_->entered_state_sent = true;
            }
            if (!native_dungeon::dungeon_is_no_fatigue(dungeon_run_->dungeon_id)) {
                const auto rkey = native_dungeon::ActiveRun::room_key(dungeon_run_->cur_x, dungeon_run_->cur_y);
                if (dungeon_run_->fp_charged_rooms.insert(rkey).second) {
                    auto prof = store_.load_character_profile(account, role_id);
                    if (prof.fatigue_used < prof.fatigue_max) {
                        ++prof.fatigue_used;
                        store_.save_character_profile(account, role_id, prof);
                    }
                    send(36, native_dungeon::encode_fatigue_noti36(prof.fatigue_used, prof.fatigue_max, prof.fatigue_used), 0);
                    record("dungeon_fatigue_charged", "\"used\":" + std::to_string(prof.fatigue_used) +
                           ",\"max\":" + std::to_string(prof.fatigue_max) +
                           ",\"room_x\":" + std::to_string(dungeon_run_->cur_x) +
                           ",\"room_y\":" + std::to_string(dungeon_run_->cur_y));
                }
            }
            dungeon_run_->phase = native_dungeon::RunPhase::InRoom;
            record("dungeon_room_loaded", "\"dungeon_id\":" + std::to_string(dungeon_run_->dungeon_id) +
                   ",\"x\":" + std::to_string(dungeon_run_->cur_x) +
                   ",\"y\":" + std::to_string(dungeon_run_->cur_y));
            return true;
        }
        case 39: {
            if (scenario_.replay_saved_slayer && bootstrap_) return false;
            if (!dungeon_run_) return true;
            const auto uid = native_dungeon::decode_monster_death(payload);
            if (!uid) {
                record("dungeon_kill_rejected", "\"bytes\":" + std::to_string(payload.size()));
                return true;
            }
            const std::array<byte, 1> ok{1};
            send(39, ok, 1);
            auto& spawns = dungeon_run_->room_spawns;
            const auto it = std::find_if(spawns.begin(), spawns.end(), [&](const native_dungeon::SpawnedMonster& s) {
                return s.runtime_id == *uid;
            });
            if (it != spawns.end() && !it->dead) {
                it->dead = true;
                if (it->rank == 3 || it->rank == 8) dungeon_run_->boss_runtime_id = it->runtime_id;
                send(38, native_prologue::no_drop_death(*uid), 0);
                const auto base_xp = native_progression::monster_kill_exp_115(
                    dungeon_run_->basis_level, it->rank, dungeon_run_->difficulty, false);
                const auto ce = apply_active_contract_exp(account, base_xp);
                dungeon_run_->monster_exp_total += ce.total_exp;
                award_dungeon_xp_gold(account, role_id, ce.total_exp, 0u,
                    static_cast<std::uint32_t>(std::min<std::uint64_t>(ce.bonus_exp, 0xffffffffULL)));
                const auto xp = ce.total_exp;
                update_active_quests_for_kill(account, role_id, dungeon_run_->dungeon_id, it->template_id);
                record_achievement_event(account, role_id, "kill_mob", it->template_id, 1u, true);
                const bool room_cleared = std::all_of(spawns.begin(), spawns.end(), [](const native_dungeon::SpawnedMonster& s) {
                    return s.dead || s.team == 0 || s.can_pass != 0 || s.spo_flag != 0;
                });
                if (room_cleared) {
                    const auto& cat = effective_dungeon_catalog();
                    const auto* def = cat.find_dungeon(dungeon_run_->dungeon_id);
                    const auto* maze = def ? def->find_maze(dungeon_run_->maze_index) : nullptr;
                    const auto* room = maze ? maze->find_room(dungeon_run_->cur_x, dungeon_run_->cur_y) : nullptr;
                    if (room) {
                        dungeon_run_->cleared_maps.insert(room->map_id);
                        update_active_quests_for_clear(account, role_id, dungeon_run_->dungeon_id, dungeon_run_->cleared_maps, false);
                    }
                }
                record("dungeon_monster_killed", "\"uid\":" + std::to_string(*uid) +
                       ",\"template\":" + std::to_string(it->template_id) +
                       ",\"rank\":" + std::to_string(it->rank) +
                       ",\"xp\":" + std::to_string(xp));
            } else if (it == spawns.end() && dungeon_run_->dynamic_dead.insert(*uid).second) {
                send(38, native_prologue::no_drop_death(*uid), 0);
                const auto base_xp = native_progression::monster_kill_exp_115(
                    dungeon_run_->basis_level, 0u, dungeon_run_->difficulty, true);
                const auto ce = apply_active_contract_exp(account, base_xp);
                dungeon_run_->monster_exp_total += ce.total_exp;
                award_dungeon_xp_gold(account, role_id, ce.total_exp, 0u,
                    static_cast<std::uint32_t>(std::min<std::uint64_t>(ce.bonus_exp, 0xffffffffULL)));
                record("dungeon_dynamic_monster_killed", "\"uid\":" + std::to_string(*uid) +
                       ",\"xp\":" + std::to_string(ce.total_exp));
            }
            return true;
        }
        case 45: {
            if (scenario_.replay_saved_slayer && bootstrap_) return false;
            if (!dungeon_run_) return true;
            const auto target = native_dungeon::decode_move_map(payload);
            if (!target) return true;
            const auto& cat = effective_dungeon_catalog();
            const auto* def = cat.find_dungeon(dungeon_run_->dungeon_id);
            const auto* maze = def ? def->find_maze(dungeon_run_->maze_index) : nullptr;
            const auto* room = maze ? maze->find_room(target->first, target->second) : nullptr;
            if (!room) {
                record("dungeon_move_rejected", "\"x\":" + std::to_string(target->first) +
                       ",\"y\":" + std::to_string(target->second));
                return true;
            }
            const auto key = native_dungeon::ActiveRun::room_key(room->x, room->y);
            const bool revisit = (dungeon_run_->visited_rooms.find(key) != dungeon_run_->visited_rooms.end());
            dungeon_run_->cur_x = room->x;
            dungeon_run_->cur_y = room->y;
            dungeon_run_->phase = native_dungeon::RunPhase::AwaitingLoad;
            dungeon_run_->dynamic_dead.clear();
            const std::array<byte, 1> ok{1};
            send(45, ok, 1);
            if (revisit) {
                dungeon_run_->room_spawns.clear();
                send(29, native_dungeon::encode_start_map_revisit(room->x, room->y, dungeon_run_->seed), 0);
                record("dungeon_room_revisited", "\"map\":" + std::to_string(room->map_id) +
                       ",\"x\":" + std::to_string(room->x) + ",\"y\":" + std::to_string(room->y));
            } else {
                dungeon_run_->visited_rooms.insert(key);
                dungeon_run_->room_spawns = build_room_spawns(cat, room->map_id, dungeon_run_->basis_level, dungeon_run_->next_entity_id);
                send(29, native_dungeon::encode_start_map_fresh(room->x, room->y, dungeon_run_->seed, room->map_id, dungeon_run_->room_spawns), 0);
                record("dungeon_room_entered", "\"map\":" + std::to_string(room->map_id) +
                       ",\"x\":" + std::to_string(room->x) + ",\"y\":" + std::to_string(room->y) +
                       ",\"monsters\":" + std::to_string(dungeon_run_->room_spawns.size()));
            }
            return true;
        }
        case 117: {
            if (scenario_.replay_saved_slayer && bootstrap_) return false;
            if (!dungeon_run_) return true;
            const auto req = native_dungeon::decode_boss_check(payload);
            if (!req) {
                record("dungeon_boss_check_rejected", "\"bytes\":" + std::to_string(payload.size()));
                return true;
            }
            if (!dungeon_run_->clear_enabled) {
                const auto& cat = effective_dungeon_catalog();
                const auto* def = cat.find_dungeon(dungeon_run_->dungeon_id);
                const auto* maze = def ? def->find_maze(dungeon_run_->maze_index) : nullptr;
                const auto* room = maze ? maze->find_room(dungeon_run_->cur_x, dungeon_run_->cur_y) : nullptr;
                if (room) {
                    dungeon_run_->cleared_maps.insert(room->map_id);
                }
                dungeon_run_->boss_runtime_id = req->target;
                dungeon_run_->clear_enabled = true;
                dungeon_run_->phase = native_dungeon::RunPhase::ClearEnabled;
                update_active_quests_for_clear(account, role_id, dungeon_run_->dungeon_id, dungeon_run_->cleared_maps, true);
                send(115, native_dungeon::encode_boss_check_confirmed(req->target), 0);
                const std::array<byte, 4> no_update{};
                send(31, no_update, 0);
                record("dungeon_boss_check_confirmed", "\"dungeon_id\":" + std::to_string(dungeon_run_->dungeon_id) +
                       ",\"target\":" + std::to_string(req->target));
            }
            return true;
        }
        case 475: {
            if (scenario_.replay_saved_slayer && bootstrap_) return false;
            if (!dungeon_run_) return true;
            const auto& cat = effective_dungeon_catalog();
            const auto* def = cat.find_dungeon(dungeon_run_->dungeon_id);
            const auto* maze = def ? def->find_maze(dungeon_run_->maze_index) : nullptr;
            const auto* room = maze ? maze->find_room(dungeon_run_->cur_x, dungeon_run_->cur_y) : nullptr;
            if (room) dungeon_run_->cleared_maps.insert(room->map_id);
            update_active_quests_for_clear(account, role_id, dungeon_run_->dungeon_id, dungeon_run_->cleared_maps, true);
            const std::array<byte, 4> no_update{};
            send(31, no_update, 0);
            dungeon_run_->clear_enabled = true;
            dungeon_run_->phase = native_dungeon::RunPhase::ClearEnabled;
            record("dungeon_clear_enabled", "\"dungeon_id\":" + std::to_string(dungeon_run_->dungeon_id));
            return true;
        }
        case 46: {
            if (scenario_.replay_saved_slayer && bootstrap_) return false;
            if (!dungeon_run_) return true;
            if (!dungeon_run_->result_sent) {
                const auto req = native_dungeon::decode_play_result(payload);
                const std::uint16_t actor = (req && req->parsed_solo) ? req->actor : static_cast<std::uint16_t>(role_id);
                const byte rank_point = req ? req->rank_point : byte{0};
                const std::uint32_t combat_score = (req && req->parsed_solo) ? req->combat_score : 0u;
                const byte grade = native_dungeon::rank_grade_from_percent(rank_point);
                const auto now_ms = steady_now_ms();
                const std::uint32_t elapsed_ms = (dungeon_run_->started_ms > 0 && now_ms > dungeon_run_->started_ms)
                    ? static_cast<std::uint32_t>(std::max<std::uint64_t>(1000u, now_ms - dungeon_run_->started_ms))
                    : 1000u;
                const auto utc_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                const std::uint32_t blv = dungeon_run_->basis_level > 0 ? dungeon_run_->basis_level : 1u;
                const auto clr = native_progression::dungeon_clear_exp_115(
                    static_cast<byte>(blv), dungeon_run_->difficulty, rank_point);
                const auto ce = apply_active_contract_exp(account, clr.base_exp + clr.score_exp);
                const std::uint32_t card_gold = 500u + blv * 100u;
                dungeon_run_->cleared = true;
                dungeon_run_->result_sent = true;
                dungeon_run_->card_gold_reward = card_gold;
                dungeon_run_->phase = native_dungeon::RunPhase::Cleared;
                const auto& cat = effective_dungeon_catalog();
                const auto* def = cat.find_dungeon(dungeon_run_->dungeon_id);
                const auto* maze = def ? def->find_maze(dungeon_run_->maze_index) : nullptr;
                const auto* room = maze ? maze->find_room(dungeon_run_->cur_x, dungeon_run_->cur_y) : nullptr;
                if (room) dungeon_run_->cleared_maps.insert(room->map_id);
                update_active_quests_for_clear(account, role_id, dungeon_run_->dungeon_id, dungeon_run_->cleared_maps, true);
                std::uint64_t quest_base_exp_acc = 0;
                std::uint64_t quest_bonus_exp_acc = 0;
                {
                    const auto& qcat = effective_quest_catalog();
                    for (const auto& q : store_.load_quests(account, role_id)) {
                        if (q.status != "active" || q.progress != 0u) continue;
                        const auto* qdef = qcat.find(q.quest_id);
                        if (!qdef) continue;
                        if (native_quest::apply_room_or_dungeon_clear(*qdef, 1u, dungeon_run_->dungeon_id, dungeon_run_->cleared_maps, true) == 0u) {
                            const std::uint64_t q_base = qdef->exp_reward > 0u
                                ? qdef->exp_reward
                                : native_progression::quest_fallback_exp_115(qdef->min_level, qdef->grade, qdef->repeatable);
                            const auto q_ce = apply_active_contract_exp(account, q_base);
                            quest_base_exp_acc += q_base;
                            quest_bonus_exp_acc += q_ce.bonus_exp;
                        }
                    }
                }
                const auto rec = store_.record_dungeon_clear(
                    account, role_id, dungeon_run_->dungeon_id, dungeon_run_->difficulty,
                    elapsed_ms, grade, rank_point, combat_score, utc_ms);
                send(34, native_dungeon::encode_play_result_notice(
                    actor, grade, rank_point, elapsed_ms, rec.best_ms, true, rec.improved, rec.prev_best_ms, 0u), 0);
                award_dungeon_xp_gold(account, role_id, ce.total_exp, 0u,
                    static_cast<std::uint32_t>(std::min<std::uint64_t>(ce.bonus_exp, 0xffffffffULL)));
                award_adventure_progress(account, role_id, 0u, 20u, true);
                record_achievement_event(account, role_id, "play_dungeon", dungeon_run_->dungeon_id, 1u, false);
                record_achievement_event(account, role_id, "specific_dungeon_clear", dungeon_run_->dungeon_id, 1u, false);
                record_achievement_event(account, role_id, "play_higher_dungeon", dungeon_run_->dungeon_id, 1u, false);
                record_achievement_event(account, role_id, "play_legion_dungeon", dungeon_run_->dungeon_id, 1u, false);
                sync_account_achievements(account, role_id, true);
                {
                    auto mprof = store_.load_character_profile(account, role_id);
                    const std::uint32_t old_m = mprof.mileage;
                    const std::uint64_t next_m = static_cast<std::uint64_t>(old_m) + 5u;
                    mprof.mileage = next_m > 0xffffffffull ? 0xffffffffu : static_cast<std::uint32_t>(next_m);
                    store_.save_character_profile(account, role_id, mprof);
                    send(413, native_shop::encode_noti413_mileage_balance(mprof.mileage, 0u), 0);
                    send(524, native_shop::encode_noti524_mileage_gain(old_m, mprof.mileage, 0u), 0);
                }
                native_dungeon::ClearRewardState cr{};
                cr.base_exp = static_cast<std::uint32_t>(std::min<std::uint64_t>(clr.base_exp, 0xffffffffULL));
                cr.score_exp = static_cast<std::uint32_t>(std::min<std::uint64_t>(clr.score_exp, 0xffffffffULL));
                cr.monster_exp = static_cast<std::uint32_t>(std::min<std::uint64_t>(dungeon_run_->monster_exp_total, 0xffffffffULL));
                cr.contract_bonus_exp = static_cast<std::uint32_t>(std::min<std::uint64_t>(ce.bonus_exp, 0xffffffffULL));
                cr.quest_base_exp = static_cast<std::uint32_t>(std::min<std::uint64_t>(quest_base_exp_acc, 0xffffffffULL));
                cr.quest_bonus_exp = static_cast<std::uint32_t>(std::min<std::uint64_t>(quest_bonus_exp_acc, 0xffffffffULL));
                cr.cards[0].push_back({0u, card_gold, {}});
                send(35, native_dungeon::encode_clear_reward(cr), 0);
                const std::array<std::uint32_t, 1> one_id{dungeon_run_->dungeon_id};
                send(5, native_dungeon::encode_dungeon_permissions(one_id, 4), 0);
                send_quest_lists(account, role_id);
                record("dungeon_cleared", "\"dungeon_id\":" + std::to_string(dungeon_run_->dungeon_id) +
                       ",\"grade\":" + std::to_string(grade) +
                       ",\"rank_pct\":" + std::to_string(rank_point) +
                       ",\"combat_score\":" + std::to_string(combat_score) +
                       ",\"best_ms\":" + std::to_string(rec.best_ms) +
                       ",\"improved\":" + (rec.improved ? "true" : "false") +
                       ",\"base_xp\":" + std::to_string(clr.base_exp) +
                       ",\"score_xp\":" + std::to_string(clr.score_exp) +
                       ",\"bonus_xp\":" + std::to_string(ce.bonus_exp) +
                       ",\"quest_base_xp\":" + std::to_string(cr.quest_base_exp) +
                       ",\"quest_bonus_xp\":" + std::to_string(cr.quest_bonus_exp) +
                       ",\"card_gold\":" + std::to_string(card_gold) +
                       ",\"elapsed_ms\":" + std::to_string(elapsed_ms));
            }
            return true;
        }
        case 69: {
            const std::array<byte, 1> ok{1};
            send(69, ok, 1);
            if (dungeon_run_) dungeon_run_->card_scrolled = true;
            record("dungeon_card_scrolled", R"("ack":69)");
            return true;
        }
        case 70: {
            send(70, native_dungeon::encode_card_layout_ack(), 1);
            if (dungeon_run_) dungeon_run_->card_layout_sent = true;
            record("dungeon_card_layout_sent", R"("ack":70)");
            return true;
        }
        case 71: {
            const auto req = native_dungeon::decode_card_selection(payload);
            if (req && req->side == 0) {
                grant_free_card_if_needed(account, role_id, req->index);
            }
            const int free_idx = (dungeon_run_ && dungeon_run_->card_free_index >= 0) ? dungeon_run_->card_free_index : (req ? req->index : 0);
            send(71, native_dungeon::encode_card_selected(free_idx, -1), 1);
            record("dungeon_card_selected", "\"index\":" + std::to_string(free_idx));
            return true;
        }
        case 72: {
            const auto req = native_dungeon::decode_settlement_exit(payload);
            if (!req) {
                send(72, native_dungeon::encode_settlement_exit_refusal(4, 0), 1);
                return true;
            }
            if (req->state == 2) {
                send(72, native_dungeon::encode_settlement_exit_ack(req->state, req->option), 1);
                return true;
            }
            if (dungeon_run_ && dungeon_run_->result_sent && !dungeon_run_->card_picked) {
                grant_free_card_if_needed(account, role_id, 0);
                send(71, native_dungeon::encode_card_selected(0, -1), 1);
            }
            send(72, native_dungeon::encode_settlement_exit_ack(req->state, req->option), 1);
            if (req->option == 0 && dungeon_run_) {
                if (start_retry_run(false)) {
                    record("dungeon_settlement_retry", "\"dungeon_id\":" + std::to_string(dungeon_run_->dungeon_id));
                }
            } else if (req->option == 1) {
                send_dungeon_permissions();
                send(27, native_dungeon::encode_enter_select_dungeon(), 0);
                native_dungeon::ActiveRun sel{};
                sel.phase = native_dungeon::RunPhase::Selecting;
                dungeon_run_ = std::move(sel);
                record("dungeon_settlement_select", R"("notifications":[5,27])");
            } else {
                return_to_town_from_dungeon(account, role_id, false, false);
            }
            return true;
        }
        case 42: {
            if (scenario_.replay_saved_slayer && bootstrap_) return false;
            return_to_town_from_dungeon(account, role_id, false, true);
            return true;
        }
        case 43: {
            if (!dungeon_run_) return true;
            const auto did = dungeon_run_->dungeon_id;
            if (start_retry_run(true)) {
                record("dungeon_retried", "\"dungeon_id\":" + std::to_string(did));
            }
            return true;
        }
        case 36: {
            if (scenario_.replay_saved_slayer && (room_phase_ == RoomPhase::ReturnRequested || room_phase_ == RoomPhase::AbandonRequested))
                return false;
            const auto req = native_world::decode_area_change(payload);
            if (!req) {
                send(36, native_world::encode_area_change_failure(1, 38, 0), 1);
                record("town_area_rejected", R"("reason":"decode_failed")");
                return true;
            }
            const bool entering_seria = native_world::is_seria_room(req->town, req->area);
            const bool leaving_seria = position_ && native_world::is_seria_room(static_cast<std::uint32_t>(position_->town), static_cast<std::uint32_t>(position_->area)) && !native_world::is_seria_warp_tail(req->tail_flags[0]);
            perform_town_transition(account, role_id, req->town, req->area, req->x, req->y, entering_seria, leaving_seria, 36);
            return true;
        }
        case 1418: {
            const auto anchor = store_.load_world_anchor(account, role_id);
            std::uint32_t ret_town = anchor.has_return ? static_cast<std::uint32_t>(anchor.return_town) : 38u;
            if (ret_town != 38u && !native_world::seria_warp_target(ret_town)) ret_town = 38u;
            send(1418, native_world::encode_seria_return_town_ack(ret_town), 1);
            record("seria_return_town_acked", "\"return_town\":" + std::to_string(ret_town));
            return true;
        }
        case 462: {
            const auto req = native_world::decode_aura_teleport(payload);
            if (!req) { send(462, native_world::Bytes{0, 1, 0}, 1); return true; }
            perform_town_transition(account, role_id, req->town, req->area, req->x, req->y, native_world::is_seria_room(req->town, req->area), false, 462);
            return true;
        }
        case 31: {
            const auto qid = native_quest::decode_quest_request(31, payload);
            if (!qid) { send(31, native_quest::encode_quest_refusal(), 1); return true; }
            const auto& qcat = effective_quest_catalog();
            const auto* def = qcat.find(*qid);
            if (!def) {
                send(31, native_quest::encode_quest_refusal(19), 1);
                record("quest_accept_rejected", "\"quest_id\":" + std::to_string(*qid) + R"(,"reason":"missing_in_catalog")");
                return true;
            }
            const auto quests = store_.load_quests(account, role_id);
            std::unordered_set<std::uint16_t> active, completed;
            for (const auto& q : quests) {
                if (q.status == "active") active.insert(q.quest_id);
                else if (q.status == "completed") completed.insert(q.quest_id);
            }
            if (active.contains(*qid)) {
                send(31, native_quest::encode_quest_refusal(18), 1);
                record("quest_accept_rejected", "\"quest_id\":" + std::to_string(*qid) + R"(,"reason":"already_active")");
                return true;
            }
            if (completed.contains(*qid) && def->repeatable != 1) {
                send(31, native_quest::encode_quest_refusal(18), 1);
                record("quest_accept_rejected", "\"quest_id\":" + std::to_string(*qid) + R"(,"reason":"already_completed")");
                return true;
            }
            std::uint32_t init_rem = native_quest::initial_remaining(*def);
            if (init_rem > 0) {
                init_rem = native_quest::apply_child_quests_completed(*def, init_rem, completed);
            }
            store_.accept_quest(account, role_id, *qid, init_rem);
            if (def->grade != "[epic]") {
                auto alarms = store_.load_quest_alarms(account, role_id).value_or(std::vector<std::uint32_t>{});
                if (alarms.size() < 4 && std::find(alarms.begin(), alarms.end(), static_cast<std::uint32_t>(*qid)) == alarms.end()) {
                    alarms.push_back(*qid);
                    store_.save_quest_alarms(account, role_id, alarms);
                }
            }
            send(31, native_quest::encode_quest_accepted(*qid, init_rem), 1);
            send_quest_triggers_291(account, role_id);
            send_quest_lists(account, role_id);
            record("quest_accepted", "\"quest_id\":" + std::to_string(*qid) + ",\"remaining\":" + std::to_string(init_rem) +
                   ",\"type\":" + quoted(def->type));
            return true;
        }
        case 32: {
            const auto qid = native_quest::decode_quest_request(32, payload);
            if (!qid) { send(32, native_quest::encode_quest_refusal(), 1); return true; }
            store_.abandon_quest(account, role_id, *qid);
            if (auto alarms = store_.load_quest_alarms(account, role_id)) {
                const auto it = std::find(alarms->begin(), alarms->end(), static_cast<std::uint32_t>(*qid));
                if (it != alarms->end()) {
                    alarms->erase(it);
                    store_.save_quest_alarms(account, role_id, *alarms);
                }
            }
            send(32, native_quest::encode_quest_abandoned(*qid), 1);
            send_quest_triggers_291(account, role_id);
            send_quest_lists(account, role_id);
            record("quest_abandoned", "\"quest_id\":" + std::to_string(*qid));
            return true;
        }
        case 33: {
            const auto qid = native_quest::decode_quest_check(payload);
            if (!qid) return true;
            const auto& qcat = effective_quest_catalog();
            const auto* def = qcat.find(*qid);
            if (!def) return true;
            const auto quests = store_.load_quests(account, role_id);
            const auto it = std::find_if(quests.begin(), quests.end(), [&](const auto& q) {
                return q.quest_id == *qid && q.status == "active";
            });
            if (it == quests.end()) return true;
            if (it->progress > 0 && native_quest::is_check_settleable(*def)) {
                store_.update_quest_progress(account, role_id, *qid, 0);
                send_quest_triggers_291(account, role_id);
                record("quest_check_settled", "\"quest_id\":" + std::to_string(*qid) + ",\"type\":" + quoted(def->type));
            } else if (it->progress == 0) {
                send_quest_triggers_291(account, role_id);
            }
            return true;
        }
        case 34: {
            const auto req = native_quest::decode_quest_submit(payload);
            if (!req) { send(34, native_quest::encode_quest_refusal(), 1); return true; }
            const auto& qcat = effective_quest_catalog();
            const auto* def = qcat.find(req->id);
            const auto quests = store_.load_quests(account, role_id);
            std::unordered_set<std::uint16_t> completed;
            const dfo::Store::QuestRecord* active_rec = nullptr;
            for (const auto& q : quests) {
                if (q.status == "completed") completed.insert(q.quest_id);
                if (q.quest_id == req->id && q.status == "active") active_rec = &q;
            }
            if (!active_rec || !def) {
                send(34, native_quest::encode_quest_refusal(19), 1);
                record("quest_submit_rejected", "\"quest_id\":" + std::to_string(req->id) + R"(,"reason":"not_active")");
                return true;
            }
            std::uint32_t rem = native_quest::apply_child_quests_completed(*def, active_rec->progress, completed);
            if (rem != active_rec->progress) {
                store_.update_quest_progress(account, role_id, req->id, rem);
            }
            if (rem > 0) {
                send(34, native_quest::encode_quest_refusal(19), 1);
                record("quest_submit_rejected", "\"quest_id\":" + std::to_string(req->id) +
                       ",\"remaining\":" + std::to_string(rem) + R"(,"reason":"incomplete")");
                return true;
            }
            store_.complete_quest(account, role_id, req->id);
            if (auto alarms = store_.load_quest_alarms(account, role_id)) {
                const auto it = std::find(alarms->begin(), alarms->end(), static_cast<std::uint32_t>(req->id));
                if (it != alarms->end()) {
                    alarms->erase(it);
                    store_.save_quest_alarms(account, role_id, *alarms);
                }
            }
            const auto ce = apply_active_contract_exp(account, def->exp_reward);
            const auto exp_gain = ce.total_exp;
            bool items_changed = false;
            for (const auto& ri : def->items) {
                try {
                    if (grant_catalog_item(account, role_id, ri.template_id, ri.count, ri.durability))
                        items_changed = true;
                } catch (...) {}
            }
            apply_xp_gold_and_levelup(account, role_id, exp_gain, def->gold_reward, true,
                static_cast<std::uint32_t>(std::min<std::uint64_t>(ce.bonus_exp, 0xffffffffULL)));
            send(34, native_quest::encode_quest_finished(req->id, exp_gain), 1);
            if (items_changed || def->gold_reward > 0) emit_inventory_refresh(account, role_id);
            update_active_quests_for_children(account, role_id);
            send_quest_triggers_291(account, role_id);
            send_quest_lists(account, role_id);
            sync_account_achievements(account, role_id, true);
            record("quest_completed", "\"quest_id\":" + std::to_string(req->id) + ",\"exp_gain\":" + std::to_string(exp_gain));
            return true;
        }
        case 260: {
            const auto tree = native_buff::decode_skill_tree_switch(payload);
            if (!tree) { send(260, native_buff::Bytes{0, 1, 0}, 1); return true; }
            auto prof = store_.load_character_profile(account, role_id);
            prof.active_skill_tree = *tree;
            store_.save_character_profile(account, role_id, prof);
            send(260, native_buff::encode_skill_tree_switch_ack(*tree), 1);
            send(19, encode_skill_trees(prof.level, store_.load_skill_trees(account, role_id, prof.level)), 0);
            refresh_fame(account, role_id);
            record("skill_tree_switched", "\"tree\":" + std::to_string(*tree));
            return true;
        }
        case 236: {
            auto ej = store_.load_expert_job(account, role_id);
            auto prof = store_.load_character_profile(account, role_id);
            ej.shop_endurance = 100;
            store_.save_expert_job(account, role_id, ej);
            send(236, native_profession::encode_repair_success(prof.gold, ej.shop_endurance), 1);
            record("expert_job_repaired", "\"endurance\":" + std::to_string(ej.shop_endurance));
            return true;
        }
        case 238: {
            const auto req = native_profession::decode_craft(payload);
            if (!req) { send(238, native_profession::encode_refusal(1), 1); return true; }
            auto ej = store_.load_expert_job(account, role_id);
            auto prof = store_.load_character_profile(account, role_id);
            const auto* rec = native_profession::find_recipe(req->recipe_id);
            if (!rec) { send(238, native_profession::encode_refusal(1), 1); return true; }
            const std::uint32_t total_cost = rec->gold_cost * req->count;
            if (prof.gold < total_cost) { send(238, native_profession::encode_refusal(2), 1); return true; }
            prof.gold -= total_cost;
            store_.save_character_profile(account, role_id, prof);
            try {
                grant_catalog_item(account, role_id, rec->output_template, rec->output_amount * req->count, 0);
            } catch (...) {
                send(238, native_profession::encode_refusal(3), 1);
                return true;
            }
            ej.exp += rec->exp_gain * req->count;
            if (ej.exp >= 100u * ej.level && ej.level < 11) { ej.exp -= 100u * ej.level; ++ej.level; }
            store_.save_expert_job(account, role_id, ej);
            const std::array<native_profession::CraftOutput, 1> outs{{{rec->output_template, rec->output_amount}}};
            send(238, native_profession::encode_craft_success(outs, req->count), 1);
            emit_inventory_refresh(account, role_id);
            send(205, native_profession::encode_expert_job_info(ej.giveup_count, ej.job, ej.recipes, ej.rarities, ej.shop_level, ej.shop_endurance), 0);
            record_achievement_event(account, role_id, "compound_item", rec->output_template, req->count, false);
            sync_account_achievements(account, role_id, true);
            record("expert_job_crafted", "\"recipe\":" + std::to_string(req->recipe_id) + ",\"count\":" + std::to_string(req->count));
            return true;
        }
        case 239: {
            auto ej = store_.load_expert_job(account, role_id);
            auto prof = store_.load_character_profile(account, role_id);
            ej.job = 0;
            ej.recipes.clear();
            ej.rarities.clear();
            if (ej.giveup_count < 255) ++ej.giveup_count;
            store_.save_expert_job(account, role_id, ej);
            send(239, native_profession::encode_give_up_success(prof.gold, ej.giveup_count), 1);
            send(205, native_profession::encode_expert_job_info(ej.giveup_count, ej.job, ej.recipes, ej.rarities, ej.shop_level, ej.shop_endurance), 0);
            record("expert_job_given_up", "\"giveup_count\":" + std::to_string(ej.giveup_count));
            return true;
        }
        case 240: {
            auto ej = store_.load_expert_job(account, role_id);
            auto prof = store_.load_character_profile(account, role_id);
            if (ej.shop_level < 11) ++ej.shop_level;
            ej.shop_endurance = 100;
            store_.save_expert_job(account, role_id, ej);
            send(240, native_profession::encode_upgrade_success(prof.gold, ej.shop_level, ej.shop_endurance), 1);
            send(205, native_profession::encode_expert_job_info(ej.giveup_count, ej.job, ej.recipes, ej.rarities, ej.shop_level, ej.shop_endurance), 0);
            sync_account_achievements(account, role_id, true);
            record("expert_job_upgraded", "\"shop_level\":" + std::to_string(ej.shop_level));
            return true;
        }
        case 26: {
            const auto req = native_disjoint::decode_cmd26_npc_disjoint(payload);
            if (!req) {
                send(26, native_disjoint::encode_refusal(1u), 1);
                record("equipment_disassemble_rejected", R"("reason":"bad_cmd26_payload")");
                return true;
            }
            std::vector<std::uint16_t> removed_slots;
            std::vector<native_disjoint::DisjointRewardEntry> rewards;
            if (!execute_disjoint_batch(account, role_id, req->space, req->items, 1u, removed_slots, rewards)) {
                send(26, native_disjoint::encode_refusal(1u), 1);
                record("equipment_disassemble_rejected",
                       "\"reason\":\"no_valid_items\",\"space\":" + std::to_string(req->space));
                return true;
            }
            send(26, native_disjoint::encode_ack26_disjoint_ok(removed_slots, req->space, req->target_id, rewards), 1);
            emit_inventory_refresh(account, role_id);
            if (req->space == 1u) emit_avatar_bag(account, role_id);
            record_achievement_event(account, role_id, "disjoint_item", 0u,
                                     static_cast<std::uint32_t>(removed_slots.size()), true);
            record("equipment_disassembled",
                   "\"mode\":\"npc\",\"space\":" + std::to_string(req->space) +
                   ",\"removed\":" + std::to_string(removed_slots.size()) +
                   ",\"rewards\":" + std::to_string(rewards.size()));
            return true;
        }
        case 235: {
            const auto req = native_disjoint::decode_cmd235_player_disjoint(payload);
            if (!req) {
                send(235, native_disjoint::encode_refusal(1u), 1);
                record("player_disassemble_rejected", R"("reason":"bad_cmd235_payload")");
                return true;
            }
            auto ej = store_.load_expert_job(account, role_id);
            const auto prof = store_.load_character_profile(account, role_id);
            const std::uint32_t dis_lv = (ej.job == 3u && ej.shop_level > 0u) ? ej.shop_level : 1u;
            std::vector<std::uint16_t> removed_slots;
            std::vector<native_disjoint::DisjointRewardEntry> rewards;
            if (!execute_disjoint_batch(account, role_id, req->space, req->items, dis_lv, removed_slots, rewards)) {
                send(235, native_disjoint::encode_refusal(1u), 1);
                record("player_disassemble_rejected",
                       "\"reason\":\"no_valid_items\",\"space\":" + std::to_string(req->space));
                return true;
            }
            if (ej.job == 3u) {
                const std::uint32_t spend = std::min<std::uint32_t>(
                    ej.shop_endurance, static_cast<std::uint32_t>(removed_slots.size()));
                ej.shop_endurance -= spend;
                ej.exp += static_cast<std::uint32_t>(removed_slots.size()) * 10u;
                store_.save_expert_job(account, role_id, ej);
            }
            send(235, native_disjoint::encode_ack235_disjoint_ok(
                removed_slots, req->space, req->target_actor, rewards, prof.gold, ej.shop_endurance), 1);
            emit_inventory_refresh(account, role_id);
            if (req->space == 1u) emit_avatar_bag(account, role_id);
            if (ej.job == 3u) {
                send(205, native_profession::encode_expert_job_info(
                    ej.giveup_count, ej.job, ej.recipes, ej.rarities, ej.shop_level, ej.shop_endurance), 0);
            }
            record_achievement_event(account, role_id, "disjoint_item", 0u,
                                     static_cast<std::uint32_t>(removed_slots.size()), true);
            record("player_disassembled",
                   "\"space\":" + std::to_string(req->space) +
                   ",\"removed\":" + std::to_string(removed_slots.size()) +
                   ",\"rewards\":" + std::to_string(rewards.size()) +
                   ",\"endurance\":" + std::to_string(ej.shop_endurance));
            return true;
        }
        case 408: {
            send(408, native_disjoint::encode_refusal(1u), 1);
            record("expert_extraction_refused", R"("ok":false,"reason":"unsupported_cmd408_layout")");
            return true;
        }
        case 603: {
            send(603, native_profession::encode_repair_self_success(), 1);
            record("expert_repair_self_acked", R"("ok":true)");
            return true;
        }
        case 1929: {
            const auto req = native_profession::decode_enchant_craft(payload);
            if (!req) { send(1929, native_profession::encode_refusal(1), 1); return true; }
            const std::array<native_profession::CraftOutput, 1> outs{{{2000u, req->count}}};
            send(1929, native_profession::encode_enchant_craft_success(outs), 1);
            return true;
        }
        case 67: case 79: case 139: case 140: case 141: {
            const auto g = store_.load_character_guild(account, role_id);
            if (!g) {
                send(id, native_guild::ack_err(1), 1);
            } else {
                const bool include_header = (id == 67 || id == 140);
                const bool include_tail = (id == 140 || id == 141);
                send(id, native_guild::encode_guild_member_list_ack(g->id, g->name, include_header, include_tail), 1);
            }
            return true;
        }
        case 74: case 339: {
            if (const auto g = store_.load_character_guild(account, role_id)) {
                send(70, native_guild::encode_guild_info(*g, store_.load_guild_contents(g->id), 0, static_cast<std::uint16_t>(scenario_.channel_id)), 0);
            }
            if (id != 74 && id != 339) send(id, native_guild::ack_ok(), 1);
            return true;
        }
        case 156: {
            auto sp = payload;
            const auto name = native_guild::detail::read_str(sp, 49);
            send(156, (!name || store_.guild_name_exists(*name)) ? native_guild::ack_err(1) : native_guild::ack_ok(), 1);
            return true;
        }
        case 68: {
            auto sp = payload;
            const auto name = native_guild::detail::read_str(sp, 49);
            if (!name || name->empty() || store_.guild_name_exists(*name)) {
                send(68, native_guild::ack_err(1), 1);
                return true;
            }
            const auto g = store_.create_guild(account, role_id, *name, "Welcome!");
            send(68, native_guild::ack_ok(), 1);
            send(70, native_guild::encode_guild_info(g, {}, 0, static_cast<std::uint16_t>(scenario_.channel_id)), 0);
            refresh_fame(account, role_id);
            record("guild_created", "\"guild_id\":" + std::to_string(g.id));
            return true;
        }
        case 75: {
            if (payload.size() >= 4) {
                const auto gid = native_world::detail::u32(payload, 0);
                if (const auto g = store_.load_guild_by_id(gid)) {
                    store_.join_guild(account, role_id, gid);
                    send(75, native_guild::ack_ok(), 1);
                    send(70, native_guild::encode_guild_info(*g, store_.load_guild_contents(gid), 2, static_cast<std::uint16_t>(scenario_.channel_id)), 0);
                    refresh_fame(account, role_id);
                    return true;
                }
            }
            send(75, native_guild::ack_err(1), 1);
            return true;
        }
        case 78: case 153: {
            if (const auto g = store_.load_character_guild(account, role_id)) {
                store_.leave_guild(account, role_id);
                const auto r = store_.role(account, role_id);
                send(59, native_guild::encode_guild_secede_noti(g->id, static_cast<std::uint32_t>(role_id), 0, g->name, r ? r->name : ""), 0);
                refresh_fame(account, role_id);
            }
            send(id, native_guild::ack_ok(), 1);
            return true;
        }
        case 154: {
            auto sp = payload;
            const auto notice = native_guild::detail::read_str(sp, 255);
            if (const auto g = store_.load_character_guild(account, role_id); g && notice) {
                store_.update_guild_notice(g->id, *notice);
                send(141, native_guild::encode_guild_notice_noti(*notice), 0);
            }
            send(154, native_guild::ack_ok(), 1);
            return true;
        }
        case 179: {
            auto sp = payload;
            const auto name = native_guild::detail::read_str(sp, 49);
            if (const auto g = store_.load_character_guild(account, role_id); g && name && !name->empty()) {
                store_.update_guild_name(g->id, *name);
                send(218, native_guild::encode_guild_rename_noti(*name), 0);
            }
            send(179, native_guild::ack_ok(), 1);
            return true;
        }
        case 224: {
            auto sp = payload;
            const auto memo = native_guild::detail::read_str(sp, 64);
            if (const auto g = store_.load_character_guild(account, role_id); g && memo) {
                store_.update_guild_member_memo(g->id, role_id, *memo);
                const auto r = store_.role(account, role_id);
                send(197, native_guild::encode_guild_member_memo_noti(r ? r->name : "", *memo), 0);
            }
            send(224, native_guild::ack_ok(), 1);
            return true;
        }
        case 261: {
            if (const auto g = store_.load_character_guild(account, role_id)) {
                send(237, native_guild::encode_guild_cargo_noti(120, store_.load_guild_cargo(g->id)), 0);
            }
            send(261, native_guild::ack_ok(), 1);
            return true;
        }
        case 303: {
            if (const auto g = store_.load_character_guild(account, role_id)) {
                try { store_.disband_guild(account, role_id, g->id); refresh_fame(account, role_id); } catch (...) {}
            }
            send(303, native_guild::ack_ok(), 1);
            return true;
        }
        case 346: {
            if (const auto g = store_.load_character_guild(account, role_id); g && payload.size() >= 4) {
                const auto amount = native_world::detail::u32(payload, 0);
                auto prof = store_.load_character_profile(account, role_id);
                if (amount > 0 && prof.gold >= amount) {
                    prof.gold -= amount;
                    store_.save_character_profile(account, role_id, prof);
                    store_.donate_guild_fund(g->id, amount);
                }
            }
            send(346, native_guild::ack_ok(), 1);
            return true;
        }
        case 355: case 738: {
            std::uint32_t coins = 0;
            if (const auto g = store_.load_character_guild(account, role_id)) {
                const auto day_key = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count() / 86400;
                coins = store_.mark_guild_attendance(account, role_id, g->id, day_key);
                record("guild_attendance_marked", "\"coins\":" + std::to_string(coins));
            }
            send(id, native_guild::ack_ok(), 1);
            return true;
        }
        case 753: {
            if (const auto g = store_.load_character_guild(account, role_id); g && payload.size() >= 5) {
                const byte ctype = payload[0];
                const auto cid = native_world::detail::u32(payload, 1);
                const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                store_.upsert_guild_content({g->id, ctype, cid, 1, now_unix + 86400});
                store_.upsert_buff(account, role_id, {9000u + cid, ctype, 1, 1, now_unix + 86400, "guild"});
                const auto contents = store_.load_guild_contents(g->id);
                send(70, native_guild::encode_guild_info(*g, contents, 0, static_cast<std::uint16_t>(scenario_.channel_id)), 0);
                const std::array<native_buff::VariousBuffEntry, 1> add{{{9000u + cid, ctype, 1, 1}}};
                send(473, native_buff::encode_various_buff_add(add), 0);
                refresh_fame(account, role_id);
                record("guild_content_activated", "\"type\":" + std::to_string(ctype) + ",\"id\":" + std::to_string(cid));
            }
            send(753, native_guild::ack_ok(), 1);
            return true;
        }
        case 736: case 737: case 754: case 1445: case 1446: {
            send(id, native_guild::encode_guild_search_ack(store_.search_guilds("")), 1);
            return true;
        }
        case 1498: {
            send(1498, native_misc::encode_ranking_1498_empty_ack(), 1);
            return true;
        }
        case 1499: {
            send(1499, native_misc::encode_ranking_1499_empty_ack(), 1);
            return true;
        }
        case 1500: {
            send(1500, native_misc::encode_ranking_1500_empty_ack(), 1);
            return true;
        }
        case 680: {
            const auto cmd = native_events::decode_event_command(payload);
            if (!cmd) { send(680, native_events::encode_event_refusal(1), 1); return true; }
            store_.save_event_state(account, role_id, static_cast<std::uint16_t>(cmd->event_id), "{}");
            send(680, native_events::encode_event_action_success(cmd->event_id), 1);
            record("event_action_handled", "\"event_id\":" + std::to_string(cmd->event_id));
            return true;
        }
        case 681: {
            const auto cmd = native_events::decode_event_command(payload);
            if (!cmd) { send(681, native_events::encode_event_refusal(1), 1); return true; }
            send(681, native_events::encode_event_action_success(cmd->event_id), 1);
            return true;
        }
        case 643: {
            if (payload.size() >= 4) {
                const auto eid = static_cast<std::uint16_t>(native_world::detail::u32(payload, 0));
                if (!store_.has_event_claim(account, role_id, eid, 0)) {
                    store_.record_event_claim(account, role_id, eid, 0);
                    try { grant_catalog_item(account, role_id, 1000, 5, 0); } catch (...) {}
                    emit_inventory_refresh(account, role_id);
                }
            }
            send(643, native_guild::ack_ok(), 1);
            return true;
        }
        case 507: {
            const auto req = native_events::decode_use_stackable_action(payload);
            if (!req) { send(507, native_events::encode_event_refusal(1), 1); return true; }
            try {
                const auto inv = store_.native_inventory(account, role_id);
                const auto it = std::find_if(inv.begin(), inv.end(), [&](const auto& row) { return row.slot == static_cast<int>(req->slot); });
                if (it != inv.end() && native_shop::is_usable_char_slot_ticket(it->template_id)) {
                    const auto new_limit = store_.expand_account_char_slot_limit(
                        account, 1u, native_character::base_capacity_115, native_character::max_capacity_115);
                    if (!new_limit) {
                        send(507, native_events::encode_event_refusal(1), 1);
                        return true;
                    }
                    store_.consume_inventory_item(account, role_id, req->slot, 1u);
                    send(507, native_events::encode_use_stackable_action_success(*req), 1);
                    emit_inventory_refresh(account, role_id);
                    send(66, native_shop::encode_noti66_char_slot_limit(static_cast<std::uint8_t>(*new_limit)), 0);
                    record("character_slot_expanded", "\"source\":\"cmd507\",\"item_id\":" + std::to_string(it->template_id) + ",\"new_limit\":" + std::to_string(*new_limit));
                    return true;
                }
                if (it != inv.end()) {
                    if (const auto* cdef = effective_shop_catalog().find_contract(it->template_id)) {
                        store_.consume_inventory_item(account, role_id, req->slot, 1u);
                        bool fp_up = false;
                        const auto [ct, rem] = activate_contract_item(account, role_id, it->template_id, 1u, *cdef, "cmd507", &fp_up);
                        send(507, native_events::encode_use_stackable_action_success(*req), 1);
                        emit_inventory_refresh(account, role_id);
                        send(66, native_shop::encode_noti66_contract(ct, rem), 0);
                        if (fp_up) {
                            const auto fp_prof = store_.load_character_profile(account, role_id);
                            send(36, native_dungeon::encode_fatigue_noti36(fp_prof.fatigue_used, fp_prof.fatigue_max, fp_prof.fatigue_used), 0);
                        }
                        return true;
                    }
                }
                store_.consume_inventory_item(account, role_id, req->slot, 1);
                const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                store_.upsert_buff(account, role_id, {8000u + (req->action_type & 0xffu), req->action_type, 1, 1, now_unix + 1800, "item"});
                const std::array<native_buff::VariousBuffEntry, 1> add{{{8000u + (req->action_type & 0xffu), req->action_type, 1, 1}}};
                send(473, native_buff::encode_various_buff_add(add), 0);
                send(507, native_events::encode_use_stackable_action_success(*req), 1);
                emit_inventory_refresh(account, role_id);
                refresh_fame(account, role_id);
                return true;
            } catch (...) {
                send(507, native_events::encode_event_refusal(1), 1);
                return true;
            }
        }
        case 20: {
            const auto space = native_misc::decode_sort_items_space(payload);
            if (!space) return true;
            send(20, native_misc::encode_sort_items_ack(*space, 0), 1);
            emit_inventory_refresh(account, role_id);
            return true;
        }
        case 18: {
            const auto req = native_misc::decode_delete_items(payload);
            if (!req) return true;
            std::vector<native_misc::DeleteItemEntry> deleted;
            for (const auto& it : req->items) {
                try {
                    store_.consume_inventory_item(account, role_id, it.slot, it.count);
                    deleted.push_back(it);
                } catch (...) {}
            }
            send(18, native_misc::encode_delete_items_ack(req->space, deleted), 1);
            if (!deleted.empty()) emit_inventory_refresh(account, role_id);
            return true;
        }
        case 707: {
            send(707, native_shop::encode_ack707_npc_limits(), 1);
            return true;
        }
        case 63: {
            emit_shop_balances_and_limits(account, role_id, true);
            record("cashshop_balance_queried", R"("ack":53,"mileage":413,"limits":693)");
            return true;
        }
        case 2036: {
            std::uint32_t mode = 0;
            if (payload.size() >= 17) {
                mode = static_cast<std::uint32_t>(payload[13]) |
                       (static_cast<std::uint32_t>(payload[14]) << 8) |
                       (static_cast<std::uint32_t>(payload[15]) << 16) |
                       (static_cast<std::uint32_t>(payload[16]) << 24);
            }
            if (mode != 0) {
                emit_shop_balances_and_limits(account, role_id, true);
                send(68, native_shop::encode_noti68_soldout_list(true, {}), 0);
            }
            record("cashshop_state_changed", "\"mode\":" + std::to_string(mode));
            return true;
        }
        case 200: {
            send(200, native_shop::encode_ack200_cera_point(0u, 0u), 1);
            return true;
        }
        case 252: {
            send(252, native_shop::encode_ack252_prebuy_ok(0u, 0u, 0u), 1);
            return true;
        }
        case 2122: {
            send(2122, native_shop::encode_ack2122_shop_url(""), 1);
            return true;
        }
        case 64: {
            const auto req = native_shop::decode_cera_buy_request(payload);
            if (!req || req->items.empty()) {
                send(64, native_shop::encode_cera_buy_refused(1u), 1);
                record("cashshop_buy_rejected", R"("reason":"bad_request")");
                return true;
            }
            const auto& scat = effective_shop_catalog();
            struct PlannedBuy {
                const native_shop::CashProduct* prod{};
                std::uint32_t qty{1};
                std::uint64_t cera_cost{};
                std::uint64_t gold_cost{};
                std::uint64_t mileage_cost{};
                std::uint32_t unit_price{};
                std::uint32_t bonus_mileage{};
                bool use_mileage{};
            };
            std::vector<PlannedBuy> planned;
            planned.reserve(req->items.size());
            std::uint64_t total_cera = 0, total_gold = 0, total_mileage = 0;
            std::uint32_t total_bonus_mileage = 0;
            std::unordered_map<std::uint32_t, std::uint32_t> batch_limit_used;
            std::size_t need_avatar_slots = 0, need_bag_slots = 0;
            std::uint32_t planned_char_slot_expansions = 0;
            for (const auto& it : req->items) {
                const std::uint8_t shop_kind = req->is_mileage ? 1u : 0u;
                const auto* prod = scat.find_cash_product(shop_kind, it.goods_no);
                if (!prod) {
                    send(64, native_shop::encode_cera_buy_refused(2u), 1);
                    record("cashshop_buy_rejected", "\"reason\":\"unknown_goods\",\"goods_no\":" + std::to_string(it.goods_no));
                    return true;
                }
                const std::uint32_t q = std::max<std::uint32_t>(1u, it.quantity);
                if (prod->limit_count > 0) {
                    const std::uint32_t scope = prod->kind;
                    const std::uint32_t already = store_.get_shop_limit(account, role_id, scope, prod->goods_no);
                    const std::uint32_t in_batch = batch_limit_used[prod->goods_no];
                    if (already + in_batch + q > prod->limit_count) {
                        send(64, native_shop::encode_cera_buy_refused(14u), 1);
                        record("cashshop_buy_rejected", "\"reason\":\"limit_reached\",\"goods_no\":" + std::to_string(prod->goods_no));
                        return true;
                    }
                    batch_limit_used[prod->goods_no] = in_batch + q;
                }
                PlannedBuy pb;
                pb.prod = prod;
                pb.qty = q;
                if (prod->kind == 1 || (req->is_mileage && prod->mileage_price > 0)) {
                    pb.use_mileage = true;
                    pb.unit_price = prod->mileage_price;
                    pb.mileage_cost = static_cast<std::uint64_t>(prod->mileage_price) * q;
                    total_mileage += pb.mileage_cost;
                } else if (prod->cera_price > 0) {
                    pb.unit_price = prod->cera_price;
                    pb.cera_cost = static_cast<std::uint64_t>(prod->cera_price) * q;
                    total_cera += pb.cera_cost;
                    if (prod->bonus_mileage > 0) {
                        pb.bonus_mileage = prod->bonus_mileage * q;
                    } else {
                        pb.bonus_mileage = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>((pb.cera_cost * 3ull) / 100ull));
                    }
                    total_bonus_mileage += pb.bonus_mileage;
                } else if (prod->gold_price > 0) {
                    pb.unit_price = prod->gold_price;
                    pb.gold_cost = static_cast<std::uint64_t>(prod->gold_price) * q;
                    total_gold += pb.gold_cost;
                }
                if (native_shop::is_direct_char_slot_kit(prod->item_id)) {
                    const auto add_slots = static_cast<std::uint64_t>(std::max<std::uint32_t>(1u, prod->count)) * q;
                    planned_char_slot_expansions += static_cast<std::uint32_t>(std::min<std::uint64_t>(100ull, add_slots));
                } else if (scat.find_contract(prod->item_id) != nullptr) {
                    // Contracts activate directly and never enter inventory.
                } else if (is_avatar_template(prod->item_id, prod->is_avatar)) {
                    need_avatar_slots += q;
                } else {
                    need_bag_slots += 1;
                }
                planned.push_back(pb);
            }
            if (planned_char_slot_expansions > 0) {
                const auto cur_slots = account_char_slot_limit(account);
                if (static_cast<std::uint32_t>(cur_slots) + planned_char_slot_expansions > native_character::max_capacity_115) {
                    send(64, native_shop::encode_cera_buy_refused(14u), 1);
                    record("cashshop_buy_rejected", "\"reason\":\"char_slot_limit_reached\",\"current\":" + std::to_string(cur_slots) + ",\"add\":" + std::to_string(planned_char_slot_expansions));
                    return true;
                }
            }
            auto prof = store_.load_character_profile(account, role_id);
            if (prof.cera < total_cera) {
                send(64, native_shop::encode_cera_buy_refused(4u), 1);
                record("cashshop_buy_rejected", "\"reason\":\"insufficient_cera\",\"need\":" + std::to_string(total_cera) + ",\"have\":" + std::to_string(prof.cera));
                return true;
            }
            if (prof.gold < total_gold) {
                send(64, native_shop::encode_cera_buy_refused(4u), 1);
                record("cashshop_buy_rejected", "\"reason\":\"insufficient_gold\",\"need\":" + std::to_string(total_gold) + ",\"have\":" + std::to_string(prof.gold));
                return true;
            }
            if (prof.mileage < total_mileage) {
                send(64, native_shop::encode_cera_buy_refused(4u), 1);
                record("cashshop_buy_rejected", "\"reason\":\"insufficient_mileage\",\"need\":" + std::to_string(total_mileage) + ",\"have\":" + std::to_string(prof.mileage));
                return true;
            }
            const auto existing_avs = store_.load_avatar_inventory(account, role_id);
            if (need_avatar_slots > 0 && existing_avs.size() + need_avatar_slots > 255) {
                send(64, native_shop::encode_cera_buy_refused(10u), 1);
                return true;
            }
            const auto existing_inv = store_.native_inventory(account, role_id);
            if (need_bag_slots > 0 && existing_inv.size() >= 240) {
                send(64, native_shop::encode_cera_buy_refused(10u), 1);
                return true;
            }
            // Commit currency + bonus mileage + item delivery + limits
            const std::uint32_t old_mileage = prof.mileage;
            prof.cera = static_cast<std::uint32_t>(prof.cera - total_cera);
            prof.gold = static_cast<std::uint32_t>(prof.gold - total_gold);
            const std::uint64_t next_mileage = static_cast<std::uint64_t>(prof.mileage) - total_mileage + total_bonus_mileage;
            prof.mileage = next_mileage > 0xffffffffull ? 0xffffffffu : static_cast<std::uint32_t>(next_mileage);
            store_.save_character_profile(account, role_id, prof);

            std::vector<native_inventory::OrdinaryItem> updated_normal;
            std::vector<native_inventory::OrdinaryItem> updated_avatars;
            std::vector<std::pair<std::uint8_t, std::uint64_t>> activated_contracts;
            bool contract_fatigue_updated = false;
            std::uint16_t expanded_char_slots_to = 0;
            bool touched_limits = false;
            const std::uint32_t batch_total = static_cast<std::uint32_t>(planned.size());
            for (std::uint32_t i = 0; i < batch_total; ++i) {
                const auto& pb = planned[i];
                const std::uint64_t grant_qty = static_cast<std::uint64_t>(pb.prod->count) * pb.qty;
                const std::uint32_t safe_qty = grant_qty > 999999ull ? 999999u : static_cast<std::uint32_t>(grant_qty);
                if (native_shop::is_direct_char_slot_kit(pb.prod->item_id)) {
                    const auto delta = static_cast<std::uint16_t>(std::min<std::uint64_t>(100ull, std::max<std::uint64_t>(1ull, grant_qty)));
                    const auto new_limit = store_.expand_account_char_slot_limit(
                        account, delta, native_character::base_capacity_115, native_character::max_capacity_115);
                    if (!new_limit) {
                        prof.cera = static_cast<std::uint32_t>(prof.cera + total_cera);
                        prof.gold = static_cast<std::uint32_t>(prof.gold + total_gold);
                        prof.mileage = old_mileage;
                        store_.save_character_profile(account, role_id, prof);
                        send(64, native_shop::encode_cera_buy_refused(14u), 1);
                        return true;
                    }
                    expanded_char_slots_to = *new_limit;
                } else if (const auto* cdef = scat.find_contract(pb.prod->item_id)) {
                    bool fp_up = false;
                    activated_contracts.push_back(
                        activate_contract_item(account, role_id, pb.prod->item_id, grant_qty, *cdef, "cmd64", &fp_up));
                    if (fp_up) contract_fatigue_updated = true;
                } else {
                    bool got_avatar = false;
                    try {
                        const auto rows = grant_shop_item(account, role_id, pb.prod->item_id, safe_qty, pb.prod->is_avatar, got_avatar);
                        if (got_avatar) updated_avatars.insert(updated_avatars.end(), rows.begin(), rows.end());
                        else updated_normal.insert(updated_normal.end(), rows.begin(), rows.end());
                    } catch (...) {
                        // Refund already deducted currencies on unexpected storage fault
                        prof.cera = static_cast<std::uint32_t>(prof.cera + total_cera);
                        prof.gold = static_cast<std::uint32_t>(prof.gold + total_gold);
                        prof.mileage = old_mileage;
                        store_.save_character_profile(account, role_id, prof);
                        send(64, native_shop::encode_cera_buy_refused(10u), 1);
                        return true;
                    }
                }
                if (pb.prod->limit_count > 0) {
                    store_.increment_shop_limit(account, role_id, pb.prod->kind, pb.prod->goods_no, pb.qty);
                    touched_limits = true;
                }
                send(64, native_shop::encode_cera_buy_ack(
                    pb.use_mileage ? 1u : 0u, pb.prod->goods_no, i + 1u, batch_total,
                    pb.unit_price, pb.qty, pb.use_mileage ? 5u : (pb.gold_cost > 0 ? 0u : 4u)), 1);
            }
            if (expanded_char_slots_to > 0) {
                send(66, native_shop::encode_noti66_char_slot_limit(static_cast<std::uint8_t>(expanded_char_slots_to)), 0);
                record("character_slot_expanded", "\"source\":\"cmd64\",\"new_limit\":" + std::to_string(expanded_char_slots_to));
            }
            for (const auto& [ct, rem_sec] : activated_contracts) {
                send(66, native_shop::encode_noti66_contract(ct, rem_sec), 0);
            }
            if (contract_fatigue_updated) {
                const auto fp_prof = store_.load_character_profile(account, role_id);
                send(36, native_dungeon::encode_fatigue_noti36(fp_prof.fatigue_used, fp_prof.fatigue_max, fp_prof.fatigue_used), 0);
            }
            if (!updated_normal.empty()) send(14, native_shop::encode_noti14_items(0u, updated_normal), 0);
            if (!updated_avatars.empty()) emit_avatar_bag(account, role_id);
            if (total_gold > 0) send(14, native_dungeon::encode_gold_inventory_update(prof.gold), 0);
            send(53, native_shop::encode_noti53_cera_balance(prof.cera, true, 1u), 0);
            send(413, native_shop::encode_noti413_mileage_balance(prof.mileage, 0u), 0);
            if (total_bonus_mileage > 0) send(524, native_shop::encode_noti524_mileage_gain(old_mileage, prof.mileage, 0u), 0);
            if (touched_limits) send(693, native_shop::encode_noti693_buy_limits(0u, collect_shop_limits(account, role_id)), 0);
            record("cashshop_buy_completed",
                   "\"items\":" + std::to_string(batch_total) +
                   ",\"cera_spent\":" + std::to_string(total_cera) +
                   ",\"gold_spent\":" + std::to_string(total_gold) +
                   ",\"mileage_spent\":" + std::to_string(total_mileage) +
                   ",\"mileage_earned\":" + std::to_string(total_bonus_mileage) +
                   ",\"cera_after\":" + std::to_string(prof.cera) +
                   ",\"mileage_after\":" + std::to_string(prof.mileage));
            return true;
        }
        case 21: {
            const auto req = native_shop::decode_npc_buy_request(payload);
            if (!req) {
                send(21, native_shop::encode_npc_buy_refused(1u), 1);
                return true;
            }
            const auto& scat = effective_shop_catalog();
            const auto np = scat.find_npc_price(req->item_template);
            const std::uint32_t unit_price = np ? np->buy_price : 0u;
            const std::uint64_t cost = static_cast<std::uint64_t>(unit_price) * req->quantity;
            auto prof = store_.load_character_profile(account, role_id);
            if (prof.gold < cost) {
                send(21, native_shop::encode_npc_buy_refused(4u), 1);
                record("npc_buy_rejected", "\"reason\":\"insufficient_gold\",\"need\":" + std::to_string(cost));
                return true;
            }
            bool got_avatar = false;
            std::vector<native_inventory::OrdinaryItem> added;
            try {
                added = grant_shop_item(account, role_id, req->item_template, req->quantity, false, got_avatar);
            } catch (...) {
                send(21, native_shop::encode_npc_buy_refused(10u), 1);
                return true;
            }
            if (added.empty()) {
                send(21, native_shop::encode_npc_buy_refused(10u), 1);
                return true;
            }
            prof.gold = static_cast<std::uint32_t>(prof.gold - cost);
            store_.save_character_profile(account, role_id, prof);
            send(21, native_shop::encode_npc_buy_ack(prof.gold, added.front()), 1);
            if (got_avatar) emit_avatar_bag(account, role_id);
            else send(14, native_shop::encode_noti14_items(0u, added), 0);
            send(14, native_dungeon::encode_gold_inventory_update(prof.gold), 0);
            record_achievement_event(account, role_id, "purchase_npc_shop", req->item_template, req->quantity, false);
            record_achievement_event(account, role_id, "acquire_item", req->item_template, req->quantity, true);
            record("npc_buy_completed",
                   "\"item_id\":" + std::to_string(req->item_template) +
                   ",\"qty\":" + std::to_string(req->quantity) +
                   ",\"cost\":" + std::to_string(cost));
            return true;
        }
        case 22: {
            const auto req = native_shop::decode_npc_sell_request(payload);
            if (!req) {
                send(22, native_shop::encode_npc_sell_refused(4u), 1);
                return true;
            }
            const auto& scat = effective_shop_catalog();
            auto prof = store_.load_character_profile(account, role_id);
            const auto inv = store_.native_inventory(account, role_id);
            std::vector<native_shop::NpcSoldItem> sold;
            std::uint64_t gained = 0;
            for (const auto& s : req->items) {
                if (s.space != 0) continue;
                auto it = std::find_if(inv.begin(), inv.end(), [&](const auto& row) { return row.slot == static_cast<int>(s.slot); });
                if (it == inv.end()) continue;
                const std::uint32_t max_amt = it->data > 0 ? it->data : 1u;
                const std::uint32_t take = std::min<std::uint32_t>(s.amount, max_amt);
                const auto np = scat.find_npc_price(it->template_id);
                const std::uint32_t unit_sell = np ? np->sell_price : 1u;
                const std::uint64_t line_gain = static_cast<std::uint64_t>(unit_sell) * take;
                try {
                    store_.consume_inventory_item(account, role_id, s.slot, take);
                } catch (...) {
                    continue;
                }
                gained += line_gain;
                sold.push_back({s.space, s.slot, take});
                native_shop::BuybackEntry bb;
                bb.price = line_gain > 0xffffffffull ? 0xffffffffu : static_cast<std::uint32_t>(std::max<std::uint64_t>(1u, line_gain));
                bb.item = {s.slot, it->template_id, take, it->durability};
                npc_buyback_list_.insert(npc_buyback_list_.begin(), bb);
                if (npc_buyback_list_.size() > 12) npc_buyback_list_.resize(12);
            }
            if (sold.empty()) {
                send(22, native_shop::encode_npc_sell_refused(0xebu), 1);
                return true;
            }
            const std::uint64_t next_gold = static_cast<std::uint64_t>(prof.gold) + gained;
            prof.gold = next_gold > 0xffffffffull ? 0xffffffffu : static_cast<std::uint32_t>(next_gold);
            store_.save_character_profile(account, role_id, prof);
            send(22, native_shop::encode_npc_sell_ack(prof.gold, sold), 1);
            send(292, native_shop::encode_noti292_buyback_list(npc_buyback_list_), 0);
            send(14, native_dungeon::encode_gold_inventory_update(prof.gold), 0);
            record("npc_sell_completed", "\"count\":" + std::to_string(sold.size()) + ",\"gold_gained\":" + std::to_string(gained));
            return true;
        }
        case 309: {
            send(292, native_shop::encode_noti292_buyback_list(npc_buyback_list_), 0);
            return true;
        }
        case 310: {
            const auto req = native_shop::decode_npc_buyback_request(payload);
            if (!req || req->index >= npc_buyback_list_.size()) {
                send(310, native_shop::encode_npc_buyback_refused(4u), 1);
                return true;
            }
            const auto bb = npc_buyback_list_[req->index];
            auto prof = store_.load_character_profile(account, role_id);
            if (prof.gold < bb.price) {
                send(310, native_shop::encode_npc_buyback_refused(4u), 1);
                return true;
            }
            bool got_avatar = false;
            std::vector<native_inventory::OrdinaryItem> added;
            try {
                added = grant_shop_item(account, role_id, bb.item.template_id, std::max<std::uint32_t>(1u, bb.item.data), false, got_avatar);
            } catch (...) {
                send(310, native_shop::encode_npc_buyback_refused(10u), 1);
                return true;
            }
            if (added.empty()) {
                send(310, native_shop::encode_npc_buyback_refused(10u), 1);
                return true;
            }
            prof.gold -= bb.price;
            store_.save_character_profile(account, role_id, prof);
            npc_buyback_list_.erase(npc_buyback_list_.begin() + static_cast<std::ptrdiff_t>(req->index));
            send(310, native_shop::encode_npc_buyback_ack(added.front()), 1);
            send(292, native_shop::encode_noti292_buyback_list(npc_buyback_list_), 0);
            send(14, native_dungeon::encode_gold_inventory_update(prof.gold), 0);
            record("npc_buyback_completed", "\"item_id\":" + std::to_string(bb.item.template_id) + ",\"price\":" + std::to_string(bb.price));
            return true;
        }
        case 160: {
            const auto req = native_shop::decode_booster_open_160(payload);
            if (!req) {
                send(160, native_shop::encode_booster_open_160_refused(1u), 1);
                return true;
            }
            const auto inv = store_.native_inventory(account, role_id);
            auto it = std::find_if(inv.begin(), inv.end(), [&](const auto& row) { return row.slot == static_cast<int>(req->slot); });
            if (it == inv.end() || it->template_id != req->item_id) {
                send(160, native_shop::encode_booster_open_160_refused(1u), 1);
                return true;
            }
            if (native_shop::is_usable_char_slot_ticket(req->item_id)) {
                const auto new_limit = store_.expand_account_char_slot_limit(
                    account, 1u, native_character::base_capacity_115, native_character::max_capacity_115);
                if (!new_limit) {
                    send(160, native_shop::encode_booster_open_160_refused(2u), 1);
                    return true;
                }
                try {
                    store_.consume_inventory_item(account, role_id, req->slot, 1u);
                } catch (...) {
                    send(160, native_shop::encode_booster_open_160_refused(1u), 1);
                    return true;
                }
                send(160, native_shop::encode_booster_open_160_ack(req->slot, req->item_id, 1u, {}), 1);
                emit_inventory_refresh(account, role_id);
                send(66, native_shop::encode_noti66_char_slot_limit(static_cast<std::uint8_t>(*new_limit)), 0);
                record("character_slot_expanded", "\"source\":\"cmd160\",\"item_id\":" + std::to_string(req->item_id) + ",\"new_limit\":" + std::to_string(*new_limit));
                return true;
            }
            if (const auto* cdef = effective_shop_catalog().find_contract(req->item_id)) {
                try {
                    store_.consume_inventory_item(account, role_id, req->slot, 1u);
                } catch (...) {
                    send(160, native_shop::encode_booster_open_160_refused(1u), 1);
                    return true;
                }
                bool fp_up = false;
                const auto [ct, rem] = activate_contract_item(account, role_id, req->item_id, 1u, *cdef, "cmd160", &fp_up);
                send(160, native_shop::encode_booster_open_160_ack(req->slot, req->item_id, 1u, {}), 1);
                emit_inventory_refresh(account, role_id);
                send(66, native_shop::encode_noti66_contract(ct, rem), 0);
                if (fp_up) {
                    const auto fp_prof = store_.load_character_profile(account, role_id);
                    send(36, native_dungeon::encode_fatigue_noti36(fp_prof.fatigue_used, fp_prof.fatigue_max, fp_prof.fatigue_used), 0);
                }
                return true;
            }
            {
                const auto cur_prof = store_.load_character_profile(account, role_id);
                if (const auto xp_delta = try_exp_consumable_delta(req->item_id, cur_prof)) {
                    try {
                        store_.consume_inventory_item(account, role_id, req->slot, 1u);
                    } catch (...) {
                        send(160, native_shop::encode_booster_open_160_refused(1u), 1);
                        return true;
                    }
                    apply_xp_gold_and_levelup(account, role_id, *xp_delta, 0u, false, 0u);
                    send(160, native_shop::encode_booster_open_160_ack(req->slot, req->item_id, 1u, {}), 1);
                    emit_inventory_refresh(account, role_id);
                    record("exp_consumable_used", "\"source\":\"cmd160\",\"item_id\":" + std::to_string(req->item_id) + ",\"xp\":" + std::to_string(*xp_delta));
                    return true;
                }
            }
            const auto* bdef = effective_shop_catalog().find_booster(req->item_id);
            if (!bdef || bdef->rewards.empty()) {
                send(160, native_shop::encode_booster_open_160_refused(2u), 1);
                return true;
            }
            const std::uint32_t open_n = std::min<std::uint32_t>(req->count, std::max<std::uint32_t>(1u, it->data));
            std::vector<native_shop::BoosterReward> granted;
            if (bdef->mode == "sel" && !req->chosen_ids.empty()) {
                for (const auto cid : req->chosen_ids) {
                    auto r = std::find_if(bdef->rewards.begin(), bdef->rewards.end(), [&](const auto& x) { return x.item_id == cid; });
                    if (r != bdef->rewards.end()) granted.push_back({r->item_id, r->count * open_n});
                }
            } else if (bdef->mode == "rnd") {
                const auto idx = static_cast<std::size_t>(std::chrono::steady_clock::now().time_since_epoch().count()) % bdef->rewards.size();
                granted.push_back({bdef->rewards[idx].item_id, bdef->rewards[idx].count * open_n});
            } else {
                for (const auto& r : bdef->rewards) granted.push_back({r.item_id, r.count * open_n});
            }
            if (granted.empty()) {
                send(160, native_shop::encode_booster_open_160_refused(2u), 1);
                return true;
            }
            try {
                store_.consume_inventory_item(account, role_id, req->slot, open_n);
            } catch (...) {
                send(160, native_shop::encode_booster_open_160_refused(1u), 1);
                return true;
            }
            bool any_avatar = false;
            bool fp_up_box = false;
            std::vector<std::pair<std::uint8_t, std::uint64_t>> box_contracts;
            for (const auto& g : granted) {
                if (const auto* cdef = effective_shop_catalog().find_contract(g.item_id)) {
                    bool fp_up = false;
                    box_contracts.push_back(activate_contract_item(account, role_id, g.item_id, g.count, *cdef, "cmd160_box", &fp_up));
                    if (fp_up) fp_up_box = true;
                } else {
                    bool got_av = false;
                    grant_shop_item(account, role_id, g.item_id, g.count, false, got_av);
                    if (got_av) any_avatar = true;
                }
            }
            send(160, native_shop::encode_booster_open_160_ack(req->slot, req->item_id, static_cast<std::uint16_t>(open_n), granted), 1);
            emit_inventory_refresh(account, role_id);
            if (any_avatar) emit_avatar_bag(account, role_id);
            for (const auto& [ct, rem] : box_contracts) send(66, native_shop::encode_noti66_contract(ct, rem), 0);
            if (fp_up_box) {
                const auto fp_prof = store_.load_character_profile(account, role_id);
                send(36, native_dungeon::encode_fatigue_noti36(fp_prof.fatigue_used, fp_prof.fatigue_max, fp_prof.fatigue_used), 0);
            }
            record("booster_opened", "\"box_id\":" + std::to_string(req->item_id) + ",\"rewards\":" + std::to_string(granted.size()));
            return true;
        }
        case 510: {
            const auto req = native_shop::decode_package_open_510(payload);
            if (!req) return true;
            const auto inv = store_.native_inventory(account, role_id);
            auto it = std::find_if(inv.begin(), inv.end(), [&](const auto& row) { return row.slot == static_cast<int>(req->slot); });
            if (it == inv.end()) return true;
            if (native_shop::is_usable_char_slot_ticket(it->template_id)) {
                const auto new_limit = store_.expand_account_char_slot_limit(
                    account, 1u, native_character::base_capacity_115, native_character::max_capacity_115);
                if (!new_limit) return true;
                try {
                    store_.consume_inventory_item(account, role_id, req->slot, 1u);
                } catch (...) {
                    return true;
                }
                emit_inventory_refresh(account, role_id);
                send(66, native_shop::encode_noti66_char_slot_limit(static_cast<std::uint8_t>(*new_limit)), 0);
                record("character_slot_expanded", "\"source\":\"cmd510\",\"item_id\":" + std::to_string(it->template_id) + ",\"new_limit\":" + std::to_string(*new_limit));
                return true;
            }
            if (const auto* cdef = effective_shop_catalog().find_contract(it->template_id)) {
                try {
                    store_.consume_inventory_item(account, role_id, req->slot, 1u);
                } catch (...) {
                    return true;
                }
                bool fp_up = false;
                const auto [ct, rem] = activate_contract_item(account, role_id, it->template_id, 1u, *cdef, "cmd510", &fp_up);
                emit_inventory_refresh(account, role_id);
                send(66, native_shop::encode_noti66_contract(ct, rem), 0);
                if (fp_up) {
                    const auto fp_prof = store_.load_character_profile(account, role_id);
                    send(36, native_dungeon::encode_fatigue_noti36(fp_prof.fatigue_used, fp_prof.fatigue_max, fp_prof.fatigue_used), 0);
                }
                return true;
            }
            {
                const auto cur_prof = store_.load_character_profile(account, role_id);
                if (const auto xp_delta = try_exp_consumable_delta(it->template_id, cur_prof)) {
                    try {
                        store_.consume_inventory_item(account, role_id, req->slot, 1u);
                    } catch (...) {
                        return true;
                    }
                    apply_xp_gold_and_levelup(account, role_id, *xp_delta, 0u, false, 0u);
                    emit_inventory_refresh(account, role_id);
                    record("exp_consumable_used", "\"source\":\"cmd510\",\"item_id\":" + std::to_string(it->template_id) + ",\"xp\":" + std::to_string(*xp_delta));
                    return true;
                }
            }
            const auto* bdef = effective_shop_catalog().find_booster(it->template_id);
            if (!bdef || bdef->rewards.empty()) return true;
            try {
                store_.consume_inventory_item(account, role_id, req->slot, 1u);
            } catch (...) {
                return true;
            }
            bool any_avatar = false;
            bool fp_up_box = false;
            std::vector<std::pair<std::uint8_t, std::uint64_t>> box_contracts;
            for (const auto& g : bdef->rewards) {
                if (const auto* cdef = effective_shop_catalog().find_contract(g.item_id)) {
                    bool fp_up = false;
                    box_contracts.push_back(activate_contract_item(account, role_id, g.item_id, g.count, *cdef, "cmd510_box", &fp_up));
                    if (fp_up) fp_up_box = true;
                } else {
                    bool got_av = false;
                    grant_shop_item(account, role_id, g.item_id, g.count, false, got_av);
                    if (got_av) any_avatar = true;
                }
            }
            emit_inventory_refresh(account, role_id);
            if (any_avatar) emit_avatar_bag(account, role_id);
            for (const auto& [ct, rem] : box_contracts) send(66, native_shop::encode_noti66_contract(ct, rem), 0);
            if (fp_up_box) {
                const auto fp_prof = store_.load_character_profile(account, role_id);
                send(36, native_dungeon::encode_fatigue_noti36(fp_prof.fatigue_used, fp_prof.fatigue_max, fp_prof.fatigue_used), 0);
            }
            record("package_opened_510", "\"box_id\":" + std::to_string(it->template_id) + ",\"rewards\":" + std::to_string(bdef->rewards.size()));
            return true;
        }
        case 2285: {
            send(2285, native_misc::encode_exit_dialog_ack(), 1);
            record("menu_exit_dialog_acked", R"("stage":"in_world","bytes":129)");
            return true;
        }
        case 1301: {
            const std::uint32_t town = (position_ && position_->town != 0) ? position_->town : 1u;
            const std::uint32_t area = (position_ && position_->town != 0) ? position_->area : 0u;
            send(1301, native_misc::encode_village_return_ack(town, area), 1);
            record("menu_village_return_acked", "\"town\":" + std::to_string(town) + ",\"area\":" + std::to_string(area));
            return true;
        }
        case 1395: {
            const auto req = native_misc::decode_adventure_overview_req(payload);
            const auto actor = (req && req->actor_id != 0) ? req->actor_id : static_cast<std::uint16_t>(role_id);
            const auto mode = req ? req->mode : 0u;
            sync_account_achievements(account, role_id, false);
            const auto ov = build_adventure_overview(account, role_id, actor);
            send(1395, native_adventure::encode_ack1395_overview(ov, mode), 1);
            return true;
        }
        case 1565: {
            send(1565, native_misc::encode_cmd1565_ack(payload), 1);
            return true;
        }
        case 1406: {
            const auto req = native_adventure::decode_cmd1406_shop_buy(payload);
            if (!req || req->shop_idx >= native_adventure::kShopSlotCount || req->item_id == 0 || req->count == 0) {
                send(1406, native_adventure::encode_refusal_u16(1u), 1);
                return true;
            }
            const auto& acat = effective_adventure_catalog();
            const auto* item = acat.find_shop_item(req->shop_idx, req->item_id);
            if (!item) {
                send(1406, native_adventure::encode_refusal_u16(2u), 1);
                record("adventure_shop_buy_rejected", "\"reason\":\"unknown_item\",\"shop\":" + std::to_string(req->shop_idx) + ",\"item\":" + std::to_string(req->item_id));
                return true;
            }
            auto rec = store_.load_adventure_profile(account);
            if (rec.club_level < item->min_club_level) {
                send(1406, native_adventure::encode_refusal_u16(4u), 1);
                return true;
            }
            const auto [_today_ymd, cur_ym] = current_utc_day_and_ym();
            (void)_today_ymd;
            std::uint32_t already = 0;
            for (const auto& b : store_.load_adventure_shop_buys(account, cur_ym)) {
                if (b.item_id == item->item_id) { already = b.bought_count; break; }
            }
            if (item->buy_limit > 0 && static_cast<std::uint64_t>(already) + req->count > item->buy_limit) {
                send(1406, native_adventure::encode_refusal_u16(5u), 1);
                record("adventure_shop_buy_rejected", "\"reason\":\"limit_reached\",\"item\":" + std::to_string(item->item_id));
                return true;
            }
            const std::uint64_t total_cost = static_cast<std::uint64_t>(item->cost) * req->count;
            if (rec.shop_points[req->shop_idx] < total_cost) {
                send(1406, native_adventure::encode_refusal_u16(3u), 1);
                record("adventure_shop_buy_rejected", "\"reason\":\"insufficient_points\",\"need\":" + std::to_string(total_cost) + ",\"have\":" + std::to_string(rec.shop_points[req->shop_idx]));
                return true;
            }
            const std::uint64_t grant_qty = static_cast<std::uint64_t>(item->item_count) * req->count;
            const std::uint32_t safe_qty = grant_qty > 999999ull ? 999999u : static_cast<std::uint32_t>(grant_qty);
            bool got_avatar = false;
            try {
                (void)grant_shop_item(account, role_id, item->item_id, safe_qty, false, got_avatar);
            } catch (...) {
                send(1406, native_adventure::encode_refusal_u16(6u), 1);
                return true;
            }
            const std::uint32_t old_pts = rec.shop_points[req->shop_idx];
            rec.shop_points[req->shop_idx] = static_cast<std::uint32_t>(old_pts - total_cost);
            store_.save_adventure_profile(account, rec);
            store_.increment_adventure_shop_buy(account, item->item_id, req->count, cur_ym);
            if (got_avatar) emit_avatar_bag(account, role_id);
            emit_inventory_refresh(account, role_id);
            send(1406, native_guild::ack_ok(), 1);
            send(1343, native_adventure::encode_noti1343_shop_toast(old_pts, rec.shop_points[req->shop_idx], req->shop_idx), 0);
            const auto ov = build_adventure_overview(account, role_id, static_cast<std::uint16_t>(role_id));
            send(1331, native_adventure::encode_noti1331_overview(ov, 0u), 0);
            record_achievement_event(account, role_id, "acquire_item", item->item_id, safe_qty, true);
            record("adventure_shop_buy_ok", "\"shop\":" + std::to_string(req->shop_idx) + ",\"item\":" + std::to_string(item->item_id) + ",\"count\":" + std::to_string(req->count) + ",\"cost\":" + std::to_string(total_cost));
            return true;
        }
        case 1468: {
            const auto req = native_adventure::decode_cmd1468_collection_query(payload);
            const auto all = build_adventure_collection_entries(account);
            std::map<byte, std::vector<native_adventure::CollectionEntry>> grouped;
            for (const auto& e : all) {
                if (e.char_id == 0) continue;
                if (req && req->group_id != 0 && req->group_id != 0xff && e.job != req->group_id) continue;
                grouped[e.job].push_back(e);
            }
            std::vector<std::pair<byte, std::vector<native_adventure::CollectionEntry>>> out;
            for (auto& kv : grouped) out.emplace_back(kv.first, std::move(kv.second));
            send(1468, native_adventure::encode_ack1468_collection_query(out), 1);
            return true;
        }
        case 1469: {
            const auto req = native_adventure::decode_cmd1469_collection_update(payload);
            if (!req || req->slot_idx >= native_adventure::kCollectionMaxSlots) {
                send(1469, native_adventure::encode_refusal_u16(1u), 1);
                return true;
            }
            const auto chars = store_.load_account_char_summaries(account);
            const dfo::Store::AdventureCharSummary* found = nullptr;
            for (const auto& c : chars) {
                if (static_cast<std::uint32_t>(c.id) == req->char_id) { found = &c; break; }
            }
            if (!found) {
                send(1469, native_adventure::encode_refusal_u16(2u), 1);
                return true;
            }
            store_.upsert_adventure_collection_slot(account, req->group_id, req->slot_idx, req->char_id);
            const native_adventure::CollectionEntry entry{
                found->job, found->grow_type, static_cast<std::uint32_t>(found->id), 0u,
                found->name, found->level, 1u, found->fame
            };
            send(1469, native_adventure::encode_ack1469_collection_update(entry), 1);
            const auto ov = build_adventure_overview(account, role_id, static_cast<std::uint16_t>(role_id));
            send(1331, native_adventure::encode_noti1331_overview(ov, 2u), 0);
            return true;
        }
        case 1470: {
            const auto req = native_adventure::decode_cmd1470_collection_clear(payload);
            if (!req || req->slot_idx >= native_adventure::kCollectionMaxSlots) {
                send(1470, native_adventure::encode_refusal_u16(1u), 1);
                return true;
            }
            store_.clear_adventure_collection_slot(account, req->slot_idx, req->sub_flag == 0 ? std::nullopt : std::optional<std::uint8_t>(req->sub_flag));
            send(1470, native_guild::ack_ok(), 1);
            const auto ov = build_adventure_overview(account, role_id, static_cast<std::uint16_t>(role_id));
            send(1331, native_adventure::encode_noti1331_overview(ov, 2u), 0);
            return true;
        }
        case 1491: {
            const auto req_cnt = native_adventure::decode_cmd1491_capsule_claim(payload);
            const std::uint32_t want = std::max<std::uint32_t>(1u, req_cnt ? *req_cnt : 1u);
            const auto cur_prof = store_.load_character_profile(account, role_id);
            if (cur_prof.level >= native_progression::max_level_115) {
                send(1491, native_adventure::encode_refusal_u16(4u), 1);
                return true;
            }
            auto rec = store_.load_adventure_profile(account);
            const std::uint64_t avail = rec.growth_capsule_exp / native_adventure::kGrowthCapsuleUnitExp;
            if (avail == 0) {
                send(1491, native_adventure::encode_refusal_u16(3u), 1);
                return true;
            }
            const std::uint64_t actual = std::min<std::uint64_t>(want, avail);
            const std::uint64_t exp_grant = actual * native_adventure::kGrowthCapsuleUnitExp;
            rec.growth_capsule_exp -= exp_grant;
            rec.growth_capsule_claimed += static_cast<std::uint32_t>(actual);
            store_.save_adventure_profile(account, rec);
            // Grant EXP to current character without feeding it back into the capsule.
            apply_xp_gold_and_levelup(account, role_id, exp_grant, 0u, false, 0u);
            const auto actor = static_cast<std::uint16_t>(role_id);
            const auto ov = build_adventure_overview(account, role_id, actor);
            const auto& acat = effective_adventure_catalog();
            send(1491, native_guild::ack_ok(), 1);
            send(1331, native_adventure::encode_noti1331_overview(ov, 0u), 0);
            send(1337, native_adventure::encode_noti1337_level_exp(actor, ov.club_level, ov.club_exp, acat.next_level_exp(ov.club_level)), 0);
            record("adventure_capsule_claimed", "\"count\":" + std::to_string(actual) + ",\"exp\":" + std::to_string(exp_grant));
            return true;
        }
        case 1960: {
            const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            send(1960, native_adventure::encode_ack1960_server_time(now_unix), 1);
            return true;
        }
        case 1983: {
            const auto req = native_adventure::decode_cmd1983_achievement_claim(payload);
            if (!req || req->target_id == 0 || (req->mode != 1u && req->mode != 2u)) {
                send(1983, native_adventure::encode_refusal_u16(1u), 1);
                return true;
            }
            const auto& acat = effective_adventure_catalog();
            if (acat.achievements().empty()) {
                send(1983, native_adventure::encode_refusal_u16(1u), 1);
                return true;
            }
            sync_account_achievements(account, role_id, false);
            auto stored = store_.load_adventure_achievements(account);
            std::unordered_map<std::uint32_t, dfo::Store::AdventureAchievementRecord> obj_map;
            for (const auto& a : stored) {
                if (a.kind != 0) obj_map[a.id] = a;
            }
            const std::uint32_t now_ts = static_cast<std::uint32_t>(std::clamp<std::int64_t>(
                std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count(),
                1ll, 0x7fff0000ll));
            std::vector<const native_adventure::AchievementDef*> to_claim;
            if (req->mode == 2u) {
                const auto* def = acat.find_achievement(req->target_id);
                const auto it = obj_map.find(req->target_id);
                if (def && it != obj_map.end() && it->second.tier < 2u && it->second.value >= def->target_value) {
                    to_claim.push_back(def);
                }
            } else {
                const bool all_cats = (req->target_id == 1u);
                const bool valid_cat = all_cats || req->target_id == 100u || req->target_id == 200u ||
                                       req->target_id == 300u || req->target_id == 400u || req->target_id == 500u;
                if (valid_cat) {
                    for (const auto& def : acat.achievements()) {
                        if (!all_cats && def.category_id != req->target_id) continue;
                        const auto it = obj_map.find(def.id);
                        if (it != obj_map.end() && it->second.tier < 2u && it->second.value >= def.target_value) {
                            to_claim.push_back(&def);
                        }
                    }
                }
            }
            if (to_claim.empty()) {
                send(1983, native_adventure::encode_refusal_u16(1u), 1);
                record("adventure_achievement_claim_rejected",
                       "\"mode\":" + std::to_string(req->mode) +
                       ",\"target_id\":" + std::to_string(req->target_id));
                return true;
            }
            std::vector<dfo::Store::AdventureAchievementRecord> dirty;
            std::vector<native_adventure::AchievementObjRow> claimed_rows;
            bool items_changed = false;
            std::uint32_t pts_gained = 0;
            for (const auto* def : to_claim) {
                auto& cur = obj_map[def->id];
                cur.kind = 1u;
                cur.id = def->id;
                cur.tier = 2u;
                cur.value = std::max<std::uint32_t>(cur.value, def->target_value);
                cur.f2 = 0u;
                cur.f3 = now_ts;
                cur.f4 = 0u;
                dirty.push_back(cur);
                claimed_rows.push_back({cur.id, cur.tier, cur.value, cur.f2, cur.f3});
                pts_gained += def->reward_points;
                for (const auto& [ri_id, ri_cnt] : def->reward_items) {
                    try {
                        if (grant_catalog_item(account, role_id, ri_id, ri_cnt, 0)) {
                            items_changed = true;
                        }
                    } catch (...) {}
                }
            }
            // Persist claimed rows + updated category rows atomically before meta-achievement sync.
            std::vector<dfo::Store::AdventureAchievementRecord> all_obj;
            all_obj.reserve(obj_map.size());
            for (const auto& [k, v] : obj_map) { (void)k; all_obj.push_back(v); }
            std::unordered_map<std::uint32_t, std::uint32_t> cat_pts;
            const auto cat_rows = compute_achievement_category_rows(acat, all_obj, cat_pts);
            for (const auto& cr : cat_rows) {
                dirty.push_back({0u, cr.id, cr.tier, cr.value, 0u, 0u, 0u});
            }
            store_.upsert_adventure_achievements(account, dirty);
            // Re-evaluate meta-achievements (e.g. complete_other_achievements).
            sync_account_achievements(account, role_id, false);
            const auto actor = static_cast<std::uint16_t>(role_id);
            const auto ov = build_adventure_overview(account, role_id, actor);
            native_adventure::AchievementSnapshot ack_snap{};
            ack_snap.categories = ov.achievements.categories;
            ack_snap.objectives = std::move(claimed_rows);
            send(1983, native_adventure::encode_ack1983_achievement_claim(ack_snap), 1);
            if (items_changed) emit_inventory_refresh(account, role_id);
            send(2168, native_adventure::encode_achievements_trailer(ov.achievements), 0);
            send(2170, native_adventure::encode_noti2170_achievement_stage(1u, actor), 0);
            record("adventure_achievement_claimed",
                   "\"mode\":" + std::to_string(req->mode) +
                   ",\"target_id\":" + std::to_string(req->target_id) +
                   ",\"count\":" + std::to_string(to_claim.size()) +
                   ",\"points_gained\":" + std::to_string(pts_gained) +
                   ",\"total_points\":" + std::to_string(cat_pts[1u]) +
                   ",\"items_changed\":" + (items_changed ? "true" : "false"));
            return true;
        }
        case 1984: {
            const auto rep_id = native_adventure::decode_cmd1984_main_challenge(payload);
            if (!rep_id) {
                send(1984, native_adventure::encode_refusal_u16(1u), 1);
                return true;
            }
            const std::uint32_t val = *rep_id;
            const auto& acat = effective_adventure_catalog();
            if (val != 0u && acat.reputation_count() > 0) {
                const auto stored = store_.load_adventure_achievements(account);
                std::unordered_map<std::uint32_t, std::uint32_t> cat_pts;
                (void)compute_achievement_category_rows(acat, stored, cat_pts);
                std::unordered_map<std::uint32_t, std::uint32_t> obj_tiers;
                for (const auto& a : stored) {
                    if (a.kind != 0) obj_tiers[a.id] = a.tier;
                }
                if (!acat.is_reputation_unlocked(val, cat_pts, obj_tiers)) {
                    send(1984, native_adventure::encode_refusal_u16(1u), 1);
                    record("adventure_reputation_rejected", "\"rep_id\":" + std::to_string(val));
                    return true;
                }
            }
            auto rec = store_.load_adventure_profile(account);
            rec.main_challenge_extra = static_cast<std::int16_t>(std::min<std::uint32_t>(val, 32767u));
            rec.honor_rank_id = val;
            store_.save_adventure_profile(account, rec);
            send(1984, native_adventure::encode_ack1984_main_challenge(val), 1);
            const auto actor = static_cast<std::uint16_t>(role_id);
            const auto ov = build_adventure_overview(account, role_id, actor);
            send(2168, native_adventure::encode_achievements_trailer(ov.achievements), 0);
            record("adventure_reputation_updated", "\"rep_id\":" + std::to_string(val));
            return true;
        }
        case 1719: {
            if (payload.size() > native_adventure::kSquadSaveBlobSize) {
                send(1719, native_adventure::encode_refusal_u16(1u), 1);
                return true;
            }
            auto rec = store_.load_adventure_profile(account);
            rec.squad_blob_hex = native_adventure::detail::hex_encode(payload);
            store_.save_adventure_profile(account, rec);
            send(1719, native_guild::ack_ok(), 1);
            send(1880, {}, 0);
            send(1881, {}, 0);
            return true;
        }
        case 1811: {
            const auto rec = store_.load_adventure_profile(account);
            send(1811, native_guild::ack_ok(), 1);
            send(1880, {}, 0);
            send(1881, {}, 0);
            record("adventure_squad_queried", "\"saved_hex_len\":" + std::to_string(rec.squad_blob_hex.size()));
            return true;
        }
        case 782: {
            send(782, native_guild::ack_ok(), 1);
            return true;
        }
        case 783: {
            if (payload.size() >= 11 && payload[0] == 0) {
                auto rec = store_.load_adventure_profile(account);
                rec.weekly_config_hex = native_adventure::detail::hex_encode(payload.subspan(1, 10));
                store_.save_adventure_profile(account, rec);
            }
            send(783, native_guild::ack_ok(), 1);
            return true;
        }
        case 2139: {
            send(2139, native_adventure::encode_ack2139_ok(), 1);
            return true;
        }
        case 1721: case 1876: {
            send(id, native_guild::ack_ok(), 1);
            return true;
        }
        case 1726: {
            send(1726, native_adventure::encode_ack1726(1u, 0u), 1);
            return true;
        }
        case 1875: {
            send(1875, native_adventure::encode_ack1875(), 1);
            return true;
        }
        case 375: {
            const auto actor = payload.size() >= 2
                ? static_cast<std::uint16_t>(static_cast<unsigned>(payload[0]) | (static_cast<unsigned>(payload[1]) << 8))
                : static_cast<std::uint16_t>(role_id);
            const auto adv = store_.load_adventure_profile(account);
            send(375, native_misc::encode_explorer_club_info_ack(actor, static_cast<byte>(std::min<std::uint32_t>(255u, adv.club_level))), 1);
            return true;
        }
        case 96: {
            const byte tab = payload.empty() ? byte{0} : payload[0];
            send(96, native_misc::encode_mailbox_open_ack(tab), 1);
            send(97, native_misc::encode_mailbox_list_empty_noti97(), 0);
            return true;
        }
        case 95: {
            const byte tab = payload.empty() ? byte{0} : payload[0];
            send(95, native_misc::encode_mailbox_receive_empty_ack(tab), 1);
            return true;
        }
        case 134: {
            send(134, native_misc::encode_mailbox_attachments_empty_ack(), 1);
            return true;
        }
        case 135: {
            send(135, native_misc::encode_refusal_u16(1u), 1);
            return true;
        }
        case 182: {
            const auto item_id = payload.size() >= 4 ? native_world::detail::u32(payload, 0) : 0u;
            send(182, native_misc::encode_auction_price_info_ack(item_id), 1);
            return true;
        }
        case 186: case 187: {
            send(186, native_misc::encode_auction_search_empty_ack(), 1);
            return true;
        }
        case 188: {
            send(188, native_misc::encode_auction_seller_empty_ack(), 1);
            return true;
        }
        case 189: {
            send(189, native_misc::encode_auction_bid_empty_ack(), 1);
            return true;
        }
        case 1839: {
            send(1839, native_misc::encode_auction_history_empty_ack(), 1);
            return true;
        }
        case 183: case 184: case 185: case 334:
        case 1837: case 1838: case 1840: case 1841: case 1842: case 1843: {
            send(id, native_misc::encode_refusal_u16(0x8cu), 1);
            return true;
        }
        case 409: {
            const auto qid = payload.size() >= 4 ? native_world::detail::u32(payload, 0) : 0u;
            send(409, native_misc::encode_titlebook_progress_ack(qid), 1);
            send(345, native_misc::encode_titlebook_quests(store_.load_titlebook(account, role_id)), 0);
            return true;
        }
        case 404: case 405: {
            const auto inv_space = payload.size() >= 4 ? native_world::detail::u32(payload, 0) : 0u;
            const auto tab_idx = payload.size() >= 16 ? native_world::detail::u32(payload, 12) : 0u;
            send(id, native_misc::encode_titlebook_move_refusal(1u, inv_space, tab_idx), 1);
            return true;
        }
        case 560: {
            const auto tid = payload.size() >= 4 ? native_world::detail::u32(payload, 0) : 0u;
            send(560, native_misc::encode_titlebook_skin_ack(tid), 1);
            return true;
        }
        case 195: {
            send(195, native_misc::encode_pvp_channel_info_empty_ack(), 1);
            return true;
        }
        case 62: {
            const byte op = payload.empty() ? byte{0} : payload[0];
            send(62, native_misc::encode_social_op_ack(op), 1);
            return true;
        }
        case 290: {
            send(290, native_guild::ack_ok(), 1);
            return true;
        }
        case 118: {
            send(118, native_misc::encode_refusal_u16(1u), 1);
            return true;
        }
        case 217: {
            constexpr char hex[] = "0123456789abcdef";
            std::string plain_hex;
            plain_hex.reserve(payload.size() * 2);
            for (const auto b : payload) { plain_hex += hex[b >> 4]; plain_hex += hex[b & 15]; }
            record("client_overflow_info", "\"id\":217,\"plain_bytes\":" + std::to_string(payload.size()) +
                   ",\"plain_hex\":" + quoted(plain_hex));
            return true;
        }
        case 1417: {
            if (const auto cid = native_misc::decode_record_seen_cinematic(payload)) {
                store_.record_seen_cinematic(account, *cid);
                record("cinematic_seen_recorded", "\"cinematic_id\":" + std::to_string(*cid));
            }
            return true;
        }
        case 1438: {
            const auto prof = store_.load_character_profile(account, role_id);
            store_.save_story_digest_level(account, role_id, prof.level);
            send(1438, native_misc::encode_story_digest_ack(), 1);
            record("story_digest_updated", "\"level\":" + std::to_string(prof.level));
            return true;
        }
        case 2178: case 2256: case 585: case 637: case 120:
        case 469:
        case 498: {
            const auto req_alarms = native_quest::decode_quest_alarms_498(payload);
            if (!req_alarms) return true;
            std::unordered_set<std::uint32_t> active_ids;
            for (const auto& q : store_.load_quests(account, role_id)) {
                if (q.status == "active") active_ids.insert(q.quest_id);
            }
            std::vector<std::uint32_t> clean;
            clean.reserve(4);
            for (const auto qid : *req_alarms) {
                if (active_ids.contains(qid) && clean.size() < 4) clean.push_back(qid);
            }
            store_.save_quest_alarms(account, role_id, clean);
            record("quest_alarms_saved", "\"count\":" + std::to_string(clean.size()));
            return true;
        }
        case 272: {
            const auto req = native_creature::decode_cmd272_creature_interact(payload);
            if (!req) {
                send(272, native_creature::encode_refusal(1u), 1);
                return true;
            }
            bool fed = false;
            const auto bag = store_.native_inventory(account, role_id);
            const auto food_it = std::find_if(bag.begin(), bag.end(), [&](const auto& it) {
                return it.slot == static_cast<int>(req->item_slot) &&
                       it.template_id == native_creature::kCreatureFoodItemId && it.data >= 1u;
            });
            if (food_it != bag.end()) {
                if (store_.feed_creature(account, role_id, req->target_space, req->target_slot, 20u)) {
                    store_.consume_inventory_item(account, role_id, req->item_slot, 1u);
                    fed = true;
                }
            }
            if (!fed) {
                // Allow pure inspection/interaction if creature exists in target space/slot.
                const bool exists = (req->target_space == 3u)
                    ? [&]() {
                          const auto ws = store_.load_worn_creatures(account, role_id);
                          return std::any_of(ws.begin(), ws.end(), [&](const auto& c) { return c.slot == req->target_slot; });
                      }()
                    : [&]() {
                          const auto bs = store_.load_creature_inventory(account, role_id);
                          return std::any_of(bs.begin(), bs.end(), [&](const auto& c) { return c.slot == req->target_slot; });
                      }();
                if (!exists) {
                    send(272, native_creature::encode_refusal(1u), 1);
                    return true;
                }
            }
            send(272, native_creature::encode_ack272_ok(req->target_space, req->target_slot), 1);
            if (fed) emit_inventory_refresh(account, role_id);
            emit_creature_bag(account, role_id);
            record("creature_interacted", "\"space\":" + std::to_string(req->target_space) +
                   ",\"slot\":" + std::to_string(req->target_slot) + ",\"fed\":" + (fed ? "true" : "false"));
            return true;
        }
        case 247: {
            const auto req = native_creature::decode_cmd247_cargo_or_creature_in(payload);
            if (!req) {
                send(247, native_creature::encode_refusal(1u), 1);
                return true;
            }
            send(247, native_creature::encode_ack247_ok(req->src_space, req->src_slot, req->count, req->dst_slot), 1);
            record("creature_cmd247_acked", "\"src_space\":" + std::to_string(req->src_space) + ",\"src_slot\":" + std::to_string(req->src_slot));
            return true;
        }
        case 248: {
            const auto req = native_creature::decode_cmd248_cargo_or_creature_out(payload);
            if (!req) {
                send(248, native_creature::encode_refusal(1u), 1);
                return true;
            }
            send(248, native_creature::encode_ack248_ok(req->src_slot, req->dst_space, 0u, req->count), 1);
            record("creature_cmd248_acked", "\"dst_space\":" + std::to_string(req->dst_space) + ",\"src_slot\":" + std::to_string(req->src_slot));
            return true;
        }
        case 81: case 874: {
            send(id, native_creature::encode_refusal(1u), 1);
            record("creature_cmd_refused", "\"id\":" + std::to_string(id));
            return true;
        }
        case 171: case 407: case 433: case 468: case 495: case 744:
        case 1302: case 1419: case 1563: case 1593: case 2423:
        case 73: case 158: case 249: case 265:
        case 340: case 341: case 342: case 343: case 347: case 348:
        case 365: case 731: case 740: case 741: {
            record("system_query_observed", "\"id\":" + std::to_string(id) + R"(,"ack":false)");
            return true;
        }
        default:
            return false;
        }
    }
    // Explicit A/B control only. Never sent by receive/select automatically.
    // Idempotent false on already sent; failures poison the session.
    bool complete_entry(){
        try{ensure_open();(void)owned_selected();if(!entry_sent_)throw std::runtime_error("entry candidate not sent");
            if(entry_complete_sent_)return false;
            const std::array<byte,4> zero{};send(124,zero,0);entry_complete_sent_=true;
            // The isolated completed-town branch only. A return on the same
            // connection still owns a bootstrap and never enters this path.
            if(scenario_.map_health&&room_phase_==RoomPhase::TownSent&&!bootstrap_&&town_selection_){
                const auto v=store_.enter_replay_town(verified_account(),owned_selected(),*town_selection_);
                if(v)log_vitals("r50_town_actor_initialized",*v);
                else record("r50_town_unchanged",R"("vitals_written":false)");
            }
            if(scenario_.full_systems_enabled){
                emit_entry_systems_sync(verified_account(),owned_selected());
            }
            record("entry_complete124_candidate_sent",R"("explicit_control":true,"visual_acceptance":false)");return true;
        }catch(...){fault();throw;}
    }
    struct LiveGmSyncResult {
        bool ok{};
        std::int64_t role_id{};
        std::vector<std::string> pushed;
        std::string note;
    };
    LiveGmSyncResult apply_live_gm_sync(std::string_view scope) {
        try {
            LiveGmSyncResult res{};
            if (closed_ || !scenario_.full_systems_enabled || !authenticated() ||
                !entry_sent_ || !entry_complete_sent_ || !selected_) {
                res.note = "session_not_in_world";
                return res;
            }
            const auto account = verified_account();
            const auto role_id = owned_selected();
            res.role_id = role_id;
            const auto prof = recalculate_and_apply_fame(account, role_id, false);
            const auto trees = store_.load_skill_trees(account, role_id, prof.level);
            const auto eff_fame = prof.fame;
            const auto eff_max_fame = std::max(prof.fame, prof.max_fame);
            const bool is_all = (scope.empty() || scope == "all");

            if (is_all || scope == "items") {
                emit_avatar_bag(account, role_id);
                res.pushed.push_back("noti13_avatar_bag");
                emit_inventory_refresh(account, role_id);
                res.pushed.push_back("noti13_bag");
                send(14, native_dungeon::encode_gold_inventory_update(prof.gold), 0);
                res.pushed.push_back("noti14_gold");
                try {
                    const auto wf = build_full_worn_frames(account, role_id);
                    for (const auto& f : wf) emit_(f);
                    if (!wf.empty()) res.pushed.push_back("noti14_worn");
                } catch (...) {}
            }
            if (is_all || scope == "profile") {
                send(37, native_dungeon::encode_experience_noti37(
                    prof.level, prof.exp, trees[0].sp, trees[1].sp, trees[0].tp, trees[1].tp), 0);
                res.pushed.push_back("noti37_level_exp_sp");
                if (!is_all) {
                    send(14, native_dungeon::encode_gold_inventory_update(prof.gold), 0);
                    res.pushed.push_back("noti14_gold");
                }
                send(53, native_shop::encode_noti53_cera_balance(prof.cera, true, 1u), 0);
                res.pushed.push_back("noti53_cera");
                send(413, native_shop::encode_noti413_mileage_balance(prof.mileage, 0u), 0);
                res.pushed.push_back("noti413_mileage");
                send(36, native_dungeon::encode_fatigue_noti36(prof.fatigue_used, prof.fatigue_max, prof.fatigue_used), 0);
                res.pushed.push_back("noti36_fatigue");
                const auto base = build_character_base_stats(account, role_id, prof.level);
                send(2, full_actor_addition(role_id, prof.exp, base, eff_fame), 0);
                res.pushed.push_back("noti2_stats");
                send(19, encode_skill_trees(prof.level, trees), 0);
                res.pushed.push_back("noti19_skills");
                if (!is_all) {
                    try {
                        const auto wf = build_full_worn_frames(account, role_id);
                        for (const auto& f : wf) emit_(f);
                        if (!wf.empty()) res.pushed.push_back("noti14_worn");
                    } catch (...) {}
                }
                if (role_id > 0 && role_id < 65535) {
                    send(2257, native_fame::encode_fame_update(
                        static_cast<std::uint16_t>(role_id), eff_fame, eff_max_fame), 0);
                    res.pushed.push_back("noti2257_fame");
                }
                send_quest_lists(account, role_id);
                send_dungeon_permissions();
                res.pushed.push_back("noti342_21_quests");
                res.note = "点券与转职外观若未立即刷新，返回选角重进即生效";
            } else if (scope == "stats") {
                const auto base = build_character_base_stats(account, role_id, prof.level);
                send(2, full_actor_addition(role_id, prof.exp, base, eff_fame), 0);
                res.pushed.push_back("noti2_stats");
                try {
                    const auto wf = build_full_worn_frames(account, role_id);
                    for (const auto& f : wf) emit_(f);
                    if (!wf.empty()) res.pushed.push_back("noti14_worn");
                } catch (...) {}
                if (role_id > 0 && role_id < 65535) {
                    send(2257, native_fame::encode_fame_update(
                        static_cast<std::uint16_t>(role_id), eff_fame, eff_max_fame), 0);
                    res.pushed.push_back("noti2257_fame");
                }
            }
            if (is_all || scope == "quests") {
                if (!is_all) {
                    send_quest_lists(account, role_id);
                    send(14, native_dungeon::encode_gold_inventory_update(prof.gold), 0);
                    send(37, native_dungeon::encode_experience_noti37(
                        prof.level, prof.exp, trees[0].sp, trees[1].sp, trees[0].tp, trees[1].tp), 0);
                }
                send_quest_triggers_291(account, role_id);
                res.pushed.push_back("noti342_21_291_quests");
            }
            if (is_all || scope == "adventure" || scope == "profile") {
                sync_account_achievements(account, role_id, true);
            }
            if (is_all || scope == "adventure") {
                emit_adventure_sync(account, role_id);
                res.pushed.push_back("noti1331_1337_adventure");
            }
            if (scope == "position") {
                if (dungeon_run_) {
                    res.note = "角色正在副本中，回城后生效";
                } else if (const auto saved = store_.native_position(account, role_id)) {
                    const auto role = store_.role(account, role_id);
                    if (role && role->id > 0 && role->id < 65535) {
                        const auto dest_town = static_cast<std::uint32_t>(saved->town);
                        const auto dest_area = static_cast<std::uint32_t>(saved->area);
                        const auto pt = native_world::clamp_to_area(
                            dest_town, dest_area,
                            static_cast<std::uint16_t>(std::max(0, saved->x)),
                            static_cast<std::uint16_t>(std::max(0, saved->y)));
                        position_ = saved;
                        native_entry::State st{role->name, static_cast<std::uint16_t>(role->id), 0,
                                               dest_town, dest_area, pt.x, pt.y, prof.level,
                                               static_cast<byte>(scenario_.channel_id)};
                        st.job = prof.job;
                        st.grow_type = prof.grow_type;
                        st.fame = eff_fame;
                        st.gold = prof.gold;
                        st.cash = prof.cera;
                        send(23, native_entry::user_area(st), 0);
                        send(24, native_entry::town_entry(st), 0);
                        res.pushed.push_back("noti23_24_teleport");
                    }
                }
            }
            std::string pkt_json = "[";
            for (std::size_t i = 0; i < res.pushed.size(); ++i) {
                if (i) pkt_json += ',';
                pkt_json += quoted(res.pushed[i]);
            }
            pkt_json += ']';
            record("gm_live_sync_pushed",
                   "\"character_id\":" + std::to_string(role_id) +
                   ",\"scope\":" + quoted(scope.empty() ? "all" : scope) +
                   ",\"packets\":" + pkt_json);
            res.ok = true;
            return res;
        } catch (...) {
            fault();
            throw;
        }
    }
    void close() noexcept {closed_=true;}
    struct PendingRoom { std::int64_t role,revision; };
    std::optional<PendingRoom> pending_replay_room() const noexcept {
        if(closed_||!scenario_.replay_saved_slayer||!selected_||!bootstrap_||
           room_phase_!=RoomPhase::AwaitingBinding)return std::nullopt;
        return PendingRoom{*selected_,bootstrap_->revision};
    }
    std::optional<PendingRoom> desktop_room_ready() const noexcept {
        return intro_==Intro::SeenBoth ? pending_replay_room() : std::nullopt;
    }
    std::string_view replay_phase() const noexcept {
        switch(room_phase_){
        case RoomPhase::AwaitingBinding:return "awaiting_binding";
        case RoomPhase::AwaitingLoad:return "awaiting_cmd37";
        case RoomPhase::FinishSent:return "noti30_sent";
        case RoomPhase::ClearEnabled:return "noti31_sent";
        case RoomPhase::ResultReceived:return "cmd46_received";
        case RoomPhase::ReturnRequested:return "ack42_sent";
        case RoomPhase::AbandonRequested:return "ack42_abandon_sent";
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
