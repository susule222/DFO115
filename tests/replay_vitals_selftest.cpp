// A fixed offline replay. Never takes a database path or uses a live service.
#include "../src/store.hpp"
#include "../src/room_events.hpp"
#include "../src/native_item_effects.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>
namespace {
using K=dfo::ReplayBattle::Kind;
using S=dfo::BattleResult::State;
using I=std::int64_t;
constexpr I t=1800000000000LL; // synthetic server clock, not a client timestamp
constexpr dfo::ReplayRates rates{60,120}; // test values, not content balance
void check(bool x,const char* message){if(!x)throw std::runtime_error(message);}
template<class F>void reject(F f){
    try{f();}catch(const dfo::BattleRejected&){return;}
    throw std::runtime_error("invalid event was accepted");
}
}
int main(int argc,char** argv)try{
    check(argc==2,"expected start/resume/relogin/bounds");
    const std::string_view mode(argv[1]);
    const auto file=std::filesystem::current_path()/"r43-test.sqlite";
    check(std::filesystem::is_regular_file(file)&&!std::filesystem::is_symlink(file)&&
          std::filesystem::hard_link_count(file)==1,"requires independent offline copy");
    dfo::Store db(file);
    if(mode=="first54"||mode=="resume54"||mode=="reset54"||mode=="seed54"||
       mode=="changed54"||mode=="advance54"){
        const auto birth=db.native_birth(1,1).value();
        const auto monitor=[&](unsigned r){return db.early_hp(1,1,birth,r);};
        const auto ahead=[&](const auto& state,I hp,I time){
            return db.record_early_hp(1,1,birth,state,hp,time);
        };
        if(mode=="changed54"){
            reject([&]{monitor(1);});
            std::cout<<"R54 changed profile refused\n";return 0;
        }
        if(mode=="reset54"){
            const auto next=db.begin_native_birth(1,1,"qa54-restart",birth.revision);
            const auto now=db.early_hp(1,1,next,0);
            check(now.ceiling==1321&&now.last_exit==-1,"R54 old damage on fresh actor");
            reject([&]{monitor(1);});
            std::cout<<"R54 prior attempt not current\n";return 0;
        }
        if(mode=="resume54"||mode=="advance54"){
            const auto old=monitor(1);
            check(old.last_exit==0&&old.sampled_ms==t&&old.ceiling==1309,"R54 reopen");
            if(mode=="advance54"){
                const auto a=db.credit_replay_spawn(1,1,birth,1,3,t+1);
                check(a.total==1020&&a.level_entry&&a.level_entry->vitals.hp==1532,
                      "R54 did not switch profiles");
                reject([&]{ahead(old,1300,t+2);});
                reject([&]{monitor(2);});
                check(db.native_vitals(1,1)->hp==1532,"R54 stale correction after level");
                std::cout<<"R54 growth supersedes early HP without a second damage debit\n";return 0;
            }
            reject([&]{ahead(old,1308,t+1);}); // no second room receipts yet
            for(unsigned i=3;i<6;i++)db.credit_replay_spawn(1,1,birth,1,static_cast<std::uint16_t>(i),t+1);
            check(monitor(1)==old,"R54 monster deaths mutated HP");
            reject([&]{ahead(old,1310,t+2);});
            reject([&]{ahead(old,1308,t-1);});
            auto wrong=old;wrong.ceiling=1321;
            reject([&]{ahead(wrong,1308,t+2);});
            const auto same=ahead(old,1309,t+2);
            check(same==monitor(2)&&same.last_exit==1,"R54 equal checkpoint");
            for(unsigned i=6;i<11;i++)db.credit_replay_spawn(1,1,birth,2,static_cast<std::uint16_t>(i),t+3);
            const auto last=ahead(same,1277,t+4);
            check(last==monitor(3)&&last.ceiling==1277,"R54 third door");
            reject([&]{ahead(last,1270,t+5);});
            check(!db.native_vitals(1,1),"R54 MP has no source at a door");
            std::cout<<"R54 resumed 1309 1309 1277; no hits inferred\n";return 0;
        }
        check(db.replay_experience(1,1)==(mode=="first54"?90:990),"R54 fixture XP");
        const auto state=monitor(0);
        check(state.last_exit==-1&&state.ceiling==1321&&state.cap==1321,"R54 entry cap");
        reject([&]{ahead(state,0,t);});
        reject([&]{ahead(state,1322,t);});
        reject([&]{ahead(state,-1,t);});
        auto stale=state;stale.attempt++;
        reject([&]{ahead(stale,1309,t);});
        const auto next=ahead(state,1309,t);
        reject([&]{ahead(state,1308,t+1);});
        check(next==monitor(1)&&next.ceiling==1309&&!db.native_vitals(1,1),"R54 committed first door");
        std::cout<<"R54 first exit 1309 / 1321 (synthetic)\n";return 0;
    }
    if(mode=="level53"||mode=="resume53"||mode=="clock53"){
        const dfo::ReplayRates profile{0,dfo115::room_events::coated_lv2_mp_per_min,0};
        check(db.role(1,1).value().name=="LabSlayer9"&&db.equipment(1,1).size()==1,"R53 expected replay");
        auto active=db.native_birth(1,1).value();
        const auto hp=[&](){return db.native_vitals(1,1);};
        if(mode!="resume53"){
            check(db.replay_experience(1,1)==990&&active.revision==10&&!hp(),"R53 seed");
            active=db.begin_native_birth(1,1,"r53-offline-growth",active.revision);
            auto old=db.credit_replay_spawn(1,1,active,0,2,t);
            check(!old.delta&&!old.level_entry&&!hp(),"R53 replayed XP started clock");
            const auto earned=db.credit_replay_spawn(1,1,active,1,3,mode=="clock53"?-1:t);
            check(earned.delta==30&&earned.total==1020&&earned.level_entry&&
                  earned.level_entry->sequence==0&&hp()==earned.level_entry->vitals,"R53 missing atomic entry");
            const auto paid=db.step_battle(1,1,active,1,profile,{K::Ghost,1,dfo115::room_events::ghost_cost},t);
            check(paid.vitals.mp==1300&&paid.vitals.hp==1532,"R53 paid");
            const auto hurt=db.step_battle(1,1,active,1,profile,{K::Hit,2,7,4,1},t+100);
            check(hurt.vitals.hp==1525&&hurt.vitals.mp==1300,"R53 simulated hit");
        }else{
            check(active.revision==11&&db.replay_experience(1,1)==1020&&hp()&&
                  hp()->hp==1525&&hp()->mp==1300,"R53 restart");
            const auto before=hp();
            const auto prior=db.credit_replay_spawn(1,1,active,1,3,t+200);
            check(prior.delta==0&&!prior.level_entry&&hp()==before,"R53 death retried on reopen");
            reject([&]{db.step_battle(1,1,active,1,profile,{K::Enter},t+300);});
            reject([&]{db.step_battle(1,1,active,3,profile,{K::Enter},t+300);});
            reject([&]{db.step_battle(1,1,active,1,profile,{K::Hit,3,7,4,1},t+300);});
            check(hp()==before,"R53 replay altered HP");
            const auto res=db.step_battle(1,1,active,1,profile,{K::Tick},t+1429);
            check(res.vitals.hp==1525&&res.vitals.mp==1301,"R53 timer across restart");
        }
        std::cout<<"R53 "<<mode<<" "<<hp()->hp<<" "<<hp()->mp<<" rev="<<hp()->revision<<" synthetic\n";
        return 0;
    }
    check(db.replay_experience(1,1)==1080&&db.equipment(1,1).size()==1,"unexpected role");
    auto attempt=db.native_birth(1,1).value();
    auto hp=[&](){return db.native_vitals(1,1).value();};
    auto step=[&](K kind,I seq,I amount,I offset,unsigned room=0u){
        return db.step_battle(1,1,attempt,room,rates,{kind,seq,amount},t+offset);
    };
    auto expect=[&](I h,I m){const auto v=hp();check(v.hp==h&&v.mp==m,"unexpected HP or MP");};
    // Two measured, integrity-checked numeric projections only. The skill
    // times are not measurements of the first tick or of the cap time.
    if(mode=="start52"||mode=="dead52"||mode=="pending52"||mode=="legacy52"||
       mode=="no_proof52"||mode=="aborted52"||mode=="retry52"){
        const dfo::ReplayRates measured{0,dfo115::room_events::coated_lv2_mp_per_min,0};
        check(db.role(1,1).value().name=="LabSlayer9","wrong test character");
        const bool dead=mode=="dead52",retry=mode=="retry52";
        if(dead){
            db.step_battle(1,1,attempt,0,measured,{K::Hit,10,1516},t-1);
            expect(0,1319); // long gap, passive MP was settled before the fatal hit
        }else expect(1516,1196);
        auto old=attempt;
        if(!retry){
            check(attempt.revision==19,"wrong starting revision");
            attempt=db.begin_native_birth(1,1,"start52-selected",old.revision);
        }else{
            check(attempt.revision==20&&attempt.attempt_id=="start52-selected","wrong retry");
            --old.revision;--old.attempts;old.attempt_id="regen-fixture-51b";
        }
        const dfo::ReplayActorStart proof{old,hp(),100};
        auto enter=[&](const dfo::ReplayActorStart* p){
            return db.step_battle(1,1,attempt,0,measured,{K::Enter,0,0},t,p);
        };
        auto bad=proof;bad.percent=99;reject([&]{enter(&bad);});
        bad=proof;bad.prior.attempt_id=attempt.attempt_id;reject([&]{enter(&bad);});
        bad=proof;--bad.saved.revision;reject([&]{enter(&bad);});
        check(hp()==proof.saved,"invalid start changed resources");
        (void)enter(mode=="no_proof52"?nullptr:&proof);
        check(mode!="aborted52","fault not injected");
        if(dead)expect(0,1319);
        else if(mode=="pending52"||mode=="no_proof52"||mode=="legacy52")expect(1516,1196);
        else expect(1532,1319);
        const auto checked=hp();
        reject([&]{enter(&proof);});
        reject([&]{db.step_battle(1,1,attempt,1,measured,{K::Enter,0,0},t+1,&proof);});
        check(hp()==checked,"duplicate start changed resources");
    }else if(mode=="q45"||mode=="a45"){
        namespace ev=dfo115::room_events;
        check(db.role(1,1).value().name=="LabSlayer9","not the isolated fixture");
        const dfo::ReplayRates profile{0,dfo115::room_events::coated_lv2_mp_per_min,0};
        auto apply=[&](K kind,I seq,I points,I at){
            return db.step_battle(1,1,attempt,0,profile,{kind,seq,points},t+at);
        };
        if(mode=="q45"){
            expect(1532,1319);
            check(attempt.revision==17,"unexpected baseline");
            attempt=db.begin_native_birth(1,1,"r45b-test-local",attempt.revision);
            apply(K::Enter,0,0,0);
            check(ev::classify({0,5,6000,0,1,0})==ev::Action::Ghost,"Q profile");
            apply(K::Cast,1,ev::ghost_cost,0);
            expect(1532,1300);
        }else{
            check(attempt.attempt_id=="r45b-test-local","not a closed Q checkpoint");
            expect(1532,1300);
            reject([&]{apply(K::Cast,1,ev::ghost_cost,0);});
            check(apply(K::Tick,0,0,1428).recheck_ms==1,"next MP point due in one millisecond");expect(1532,1300);
            apply(K::Tick,0,0,1429);expect(1532,1301);
            apply(K::Tick,0,0,21715);expect(1532,1315); // old rate would already be full
            check(apply(K::Tick,0,0,27142).recheck_ms==1,"last MP point pending");expect(1532,1318);
            apply(K::Tick,0,0,27143);expect(1532,1319);
            check(ev::classify({0,46,2000,0,1,0})==ev::Action::FreeUpper,"A profile");
            check(apply(K::Tick,0,0,45408).sequence==1,"A is not a paid cast");
            expect(1532,1319);
        }
    }else if(mode=="control52"){
        // Test-only prior injury; not a new client-originated damage event.
        namespace ev=dfo115::room_events;
        check(db.role(1,1).value().name=="LabSlayer9"&&attempt.revision==19&&
              attempt.attempt_id=="regen-fixture-51b","expected isolated prior-actor fixture");
        expect(1532,1196);
        const auto hit=db.step_battle(1,1,attempt,0,{0,ev::coated_lv2_mp_per_min,0},
                                      {K::Hit,9,16,0,1},1797435342000LL);
        check(hit.state==S::Applied,"control hit");
        expect(1516,1196);
    }else if(mode=="regen51b"){
        namespace ev=dfo115::room_events;
        // A reproducible depleted-MP fixture, never an input to an active game.
        check(db.role(1,1).value().name=="LabSlayer9"&&attempt.revision==18,"expected R45 clone");
        expect(1532,1319);
        const dfo::ReplayRates profile{0,ev::coated_lv2_mp_per_min,0};
        constexpr I epoch=1797435300000LL;
        attempt=db.begin_native_birth(1,1,"regen-fixture-51b",attempt.revision);
        db.step_battle(1,1,attempt,0,profile,{K::Enter,0,0},epoch);
        for(I n=1;n<=8;++n){
            auto x=db.step_battle(1,1,attempt,0,profile,{K::Ghost,n,ev::ghost_cost},
                                  epoch+(n-1)*ev::ghost_cooldown_ms);
            check(x.state==S::Applied,"control cast");
        }
        expect(1532,1196);
    }else if(mode=="start51"||mode=="deadline51"||mode=="guard51"||
             mode=="blend51"||mode=="resume51"||mode=="lethal51"){
        namespace ev=dfo115::room_events;
        using P=dfo115::native_item_effects::StrawberryProfile;
        const dfo::ReplayRates live{0,ev::coated_lv2_mp_per_min,0};
        auto at=[&](I ms,dfo::ReplayBattle op,unsigned room=0u){
            return db.step_battle(1,1,attempt,room,live,op,t+ms);
        };
        if(mode=="start51"){
            expect(1532,1319);
            check(attempt.revision==18,"wrong R51 seed");
            attempt=db.begin_native_birth(1,1,"r51-potion",attempt.revision);
            at(0,{K::Enter,0,0});at(0,{K::Ghost,1,19});
            at(429,{K::Hit,2,80,0,1});expect(1452,1300);
            const dfo::TrustedStrawberryProfile berry{true,P::hp_amount,P::recovery_duration_ms,
                P::pvf_cooldown_ms,"r41-lv2-coat-7115",false};
            const auto use=db.consume_native_strawberry(1,1,"r51-potion",1,65,berry,t+429,&attempt);
            check(use.state==dfo::NativeConsumeResult::State::Applied&&db.native_inventory(1,1).empty(),
                  "R51 consume once");
        }else if(mode=="guard51"){
            const auto old=hp();expect(1452,1300);
            reject([&]{at(1428,{K::MapHP,0,1441});}); // still in flight
            reject([&]{at(1429,{K::MapHP,0,1513});}); // even including the berry
            check(hp()==old,"rejected measurement must not spend recovery");
        }else if(mode=="deadline51"){
            // Deliberately no idle timer between the item and the exit.
            expect(1452,1300);
            const auto m=at(1429,{K::MapHP,0,1505});
            check(m.sequence==2,"checkpoint not an attack");
            expect(1505,1301);
            reject([&]{at(1429,{K::MapHP,0,1504});});
        }else if(mode=="blend51"){
            expect(1452,1300);
            const auto impact=at(929,{K::Hit,3,7,1,1});expect(1475,1300);
            check(impact.recheck_ms==17,"potion must not wait for the slower MP clock");
            reject([&]{at(929,{K::Hit,4,7,1,1});});
            at(945,{K::Tick,0,0});expect(1475,1300);
            at(946,{K::Tick,0,0});expect(1476,1300);
            at(1429,{K::MapHP,0,1505});expect(1505,1301);
        }else if(mode=="lethal51"){
            at(929,{K::Hit,3,1500,1,1});expect(0,1300);
            reject([&]{at(1429,{K::MapHP,0,1505});});
            at(6429,{K::Tick,0,0});expect(0,1300);
        }else{
            expect(1505,1301);
            at(10000,{K::Enter,0,0},1);expect(1505,1301);
            at(11428,{K::Upper,0,0},1);expect(1505,1301);
            at(11429,{K::Tick,0,0},1);expect(1505,1302);
            at(11429,{K::Hit,1,9,3,1},1);expect(1496,1302);
        }
    }else if(mode=="town50"||mode=="skip50"||mode=="stale50"||mode=="race50"){
        const auto before=hp();
        if(mode=="stale50"){
            auto stale=attempt;
            ++stale.revision;
            reject([&]{(void)db.enter_replay_town(1,1,stale);});
            if(attempt.stage!=dfo::NativeBirth::Stage::Completed)
                reject([&]{(void)db.enter_replay_town(1,1,attempt);});
            check(before==hp(),"stale room modified vitals");
        }else{
            const auto entry=db.enter_replay_town(1,1,attempt);
            if(mode=="town50"){
                auto want=before;
                if(want.hp!=want.hp_max||want.mp!=want.mp_max)++want.revision;
                want.hp=want.hp_max;want.mp=want.mp_max;
                check(entry==want&&hp()==want,"incorrect town initialization");
                check(!db.enter_replay_town(1,1,attempt)&&hp()==want,"duplicate town initialization");
            }else if(mode=="race50"){
                check(hp().hp==1532&&hp().mp==1319,"race did not converge");
            }else check(!entry&&hp()==before,"ineligible restore");
        }
        check(db.native_birth(1,1)==attempt,"birth changed");
    }else if(mode=="clock55"||mode=="resume55"){
        check(db.role(1,1).value().name=="LabSlayer9","unexpected test role");
        const dfo::TrustedNativeBirthClear proof{7115,"r49-solo","clear-7115-r49-solo",true};
        auto close=[&](I n,I elapsed){
            return db.complete_native_birth(1,1,proof,std::nullopt,dfo::ReplayClockClose{t+elapsed,n});
        };
        if(mode=="clock55"){
            expect(1525,1300);
            check(attempt.revision==19&&attempt.stage==dfo::NativeBirth::Stage::Begun,"R55 attempt");
            const auto before=hp();
            reject([&]{close(18,1429);});
            reject([&]{close(19,-1);});
            reject([&]{db.complete_native_birth(1,1,proof,dfo::ReplayFinal{1,0,t+1429,19},
                                               dfo::ReplayClockClose{t+1429,19});});
            check(hp()==before&&db.native_birth(1,1)==attempt,"R55 rejected close mutated state");
            const auto done=close(19,1429);
            check(done.revision==20&&done.stage==dfo::NativeBirth::Stage::Completed,"R55 clear");
        }else{
            const auto before=hp();
            check(attempt.revision==20&&attempt.stage==dfo::NativeBirth::Stage::Completed,"R55 reopen");
            check(close(19,60000)==attempt&&hp()==before,"R55 credited repeated close");
        }
        expect(1525,1301);
    }else if(mode=="spawn49"||mode=="end49"||mode=="grant49"||mode=="drain49"||mode=="resume49"){
        namespace ev=dfo115::room_events;
        check(db.role(1,1).value().name=="LabSlayer9","unexpected test role");
        const dfo::TrustedNativeBirthClear proof{7115,"r49-solo","clear-7115-r49-solo",true};
        auto finish=[&](I h,I m,I revision,I offset=1429){
            return db.complete_native_birth(1,1,proof,dfo::ReplayFinal{h,m,t+offset,revision});
        };
        if(mode=="spawn49"){
            expect(1532,1319);
            check(attempt.revision==18,"R49 start");
            attempt=db.begin_native_birth(1,1,proof.server_attempt_id,attempt.revision);
            auto tick=[&](unsigned x,dfo::ReplayBattle op){
                return db.step_battle(1,1,attempt,x,{0,ev::coated_lv2_mp_per_min,0},op,t);
            };
            tick(0,{K::Enter});
            reject([&]{finish(1470,1300,attempt.revision);}); // not the final room
            reject([&]{db.complete_native_birth(1,1,proof,std::nullopt,
                                                 dfo::ReplayClockClose{t+1429,attempt.revision});});
            for(unsigned x=1;x<=3;++x)tick(x,{K::Enter});
            tick(3,{K::Ghost,1,19});
            tick(3,{K::Hit,2,7,11,1});
            expect(1525,1300);
        }else if(mode=="resume49"){
            expect(1516,1300);
            const auto original=hp();
            check(attempt.stage==dfo::NativeBirth::Stage::Completed,"R49 not persisted");
            check(finish(1,0,attempt.revision-1)==attempt&&hp()==original,"R49 duplicate after restart");
        }else{
            const auto n=attempt.revision;
            check(n==19&&attempt.attempt_id==proof.server_attempt_id,"wrong R49 attempt");
            expect(1525,1300);
            reject([&]{finish(1516,1300,n-1);});
            reject([&]{finish(0,0,n);});
            reject([&]{finish(1533,0,n);});
            reject([&]{finish(1516,-1,n);});
            reject([&]{finish(1516,1320,n);});
            reject([&]{finish(1516,1300,n,-1);});
            check(db.native_birth(1,1)==attempt,"invalid results already cleared");
            expect(1525,1300);
            const auto done=mode=="grant49"?finish(1532,1319,n):
                            mode=="drain49"?finish(1520,0,n):finish(1516,1300,n);
            check(done.stage==dfo::NativeBirth::Stage::Completed&&done.revision==n+1,"R49 incomplete");
            if(mode=="grant49")expect(1525,1301);
            else if(mode=="drain49")expect(1520,0);
            else expect(1516,1300);
            const auto original=hp();
            check(finish(1,0,n)==done&&hp()==original,"duplicate clear");
        }
    }else if(mode=="begin48"||mode=="door48"||mode=="resume48"||mode=="after48"){
        namespace ev=dfo115::room_events;
        check(db.role(1,1).value().name=="LabSlayer9","unexpected test role");
        auto run=[&](unsigned room,I ms,dfo::ReplayBattle op){
            return db.step_battle(1,1,attempt,room,{0,ev::coated_lv2_mp_per_min,0},op,t+ms);
        };
        if(mode=="begin48"){
            expect(1532,1319);
            check(attempt.revision==18,"wrong baseline");
            attempt=db.begin_native_birth(1,1,"r48-local-test",attempt.revision);
            run(0,0,{K::Enter,0,0});
            reject([&]{run(0,0,{K::Ghost,1,18});});
            check(run(0,0,{K::Ghost,1,19}).state==S::Applied,"first cast");
            expect(1532,1300);
        }else if(mode=="door48"){
            check(attempt.attempt_id=="r48-local-test","missing first phase");
            expect(1532,1300);
            reject([&]{run(0,1429,{K::Hit,2,7,0,2});});
            run(0,1429,{K::Hit,2,7,0,1});expect(1525,1301);
            reject([&]{run(0,1429,{K::Hit,3,7,0,1});});
            reject([&]{run(0,1429,{K::Upper,0,0,1,1});});
            run(0,1430,{K::MapHP,0,1516});expect(1516,1301);
            run(1,1430,{K::Enter,0,0});
        }else if(mode=="resume48"){
            check(attempt.attempt_id=="r48-local-test","missing room change");
            expect(1516,1301);
            check(run(1,1430,{K::Upper,0,0}).sequence==0,"upper debit");
            check(run(1,5999,{K::Ghost,1,19}).state==S::Cooldown,"cooldown through door");
            expect(1516,1304);
            check(run(1,6000,{K::Ghost,2,19}).state==S::Applied,"cooldown did not expire");
            expect(1516,1285);
        }else{
            expect(1516,1285);
            reject([&]{run(1,6001,{K::Ghost,2,19});});
            run(1,6001,{K::Hit,3,4,3,1});expect(1512,1285);
            run(1,60000,{K::Tick,0,0});expect(1512,1319);
        }
    }else if(mode=="map46"){
        expect(1532,1319);
        check(db.role(1,1).value().name=="LabSlayer9","not the local QA fixture");
        attempt=db.begin_native_birth(1,1,"r46-map-test",attempt.revision);
        auto mapstep=[&](K kind,I seq,I points,I delta,unsigned room=0u){
            return db.step_battle(1,1,attempt,room,{0,dfo115::room_events::coated_lv2_mp_per_min,0},{kind,seq,points},t+delta);
        };
        mapstep(K::Enter,0,0,0);
        mapstep(K::Cast,1,19,10);
        expect(1532,1300);
        reject([&]{mapstep(K::MapHP,0,0,11);});
        reject([&]{mapstep(K::MapHP,0,1533,11);});
        reject([&]{mapstep(K::MapHP,0,1516,11,1);});
        reject([&]{mapstep(K::MapHP,1,1516,11);});
        const auto done=mapstep(K::MapHP,0,1516,1439);
        check(done.sequence==1,"not an attack ordinal");
        expect(1516,1301);
        reject([&]{mapstep(K::MapHP,0,1512,1440);});
        expect(1516,1301);
    }else if(mode=="resume46"){
        check(attempt.attempt_id=="r46-map-test","not checkpointed");
        expect(1516,1301);
        auto mapstep=[&](K k,I value,I delta,unsigned room){
            return db.step_battle(1,1,attempt,room,{0,dfo115::room_events::coated_lv2_mp_per_min,0},{k,0,value},t+delta);
        };
        reject([&]{mapstep(K::MapHP,1499,1440,0);});
        mapstep(K::Enter,0,50000,1);
        expect(1516,1301);
        reject([&]{mapstep(K::MapHP,1532,50001,1);});
        reject([&]{mapstep(K::MapHP,1414,50001,0);});
        mapstep(K::MapHP,1516,50002,1);
        expect(1516,1301);
    }else if(mode=="start"){
        expect(1532,1319);
        check(attempt.attempt_id!="r43-test-start","test already started");
        attempt=db.begin_native_birth(1,1,"r43-test-start",attempt.revision);
        step(K::Enter,0,0,0);
        step(K::Tick,0,0,900); // fractional time at cap cannot be saved
        step(K::Hit,1,80,900);
        step(K::Cast,2,24,900);
        expect(1452,1295);
        step(K::Tick,0,0,1399);expect(1452,1295);
        step(K::Tick,0,0,1400);expect(1452,1296);
        reject([&]{step(K::Hit,1,80,1400);});
        reject([&]{step(K::Cast,2,24,1400);});
        reject([&]{step(K::Cast,4,24,1400);});
        reject([&]{step(K::Tick,0,0,1399);});
        reject([&]{step(K::Enter,0,0,1499);});
        reject([&]{step(K::Hit,3,1,1400,1);});
        expect(1452,1296);
    }else if(mode=="resume"){
        check(attempt.attempt_id=="r43-test-start","not at restart point");
        expect(1452,1296);
        reject([&]{step(K::Cast,2,24,1400);});
        step(K::Tick,0,0,1900);expect(1453,1297);
        using P=dfo115::native_item_effects::StrawberryProfile;
        const dfo::TrustedStrawberryProfile berry{true,P::hp_amount,P::recovery_duration_ms,
            P::pvf_cooldown_ms,"r41-lv2-coat-7115",false};
        auto use=[&](){return db.consume_native_strawberry(1,1,"r43-test-use",1,65,berry,t+1900,&attempt);};
        check(use().state==dfo::NativeConsumeResult::State::Applied,"berry rejected");
        check(use().state==dfo::NativeConsumeResult::State::Replayed,"duplicate berry");
        check(db.native_inventory(1,1).empty(),"last berry");
        step(K::Tick,0,0,2400);expect(1483,1298);
        step(K::Hit,3,10,2400);expect(1473,1298);
        step(K::Tick,0,0,2900);expect(1504,1299);
        const auto saved=hp();
        step(K::Tick,0,0,2900);
        check(hp()==saved,"same tick twice");
    }else if(mode=="relogin"){
        expect(1504,1299);
        const auto prev=attempt;
        attempt=db.begin_native_birth(1,1,"r43-test-return",attempt.revision);
        step(K::Enter,0,0,602900);expect(1504,1299);
        reject([&]{db.step_battle(1,1,prev,0,rates,{K::Hit,4,8},t+602900);});
        step(K::Tick,0,0,603900);expect(1505,1301);
        check(db.native_inventory(1,1).empty(),"item returned on login");
    }else if(mode=="bounds"){
        check(attempt.attempt_id=="r43-test-return","bounds require relogin");
        reject([&]{step(K::Hit,1,0,604000);});
        reject([&]{step(K::Cast,1,-1,604000);});
        reject([&]{step(K::Hit,1,1533,604000);});
        reject([&]{db.step_battle(1,1,attempt,0,{60,121},{K::Tick,0,0},t+604000);});
        const auto denied=step(K::Cast,1,1319,604000);
        check(denied.state==S::InsufficientMP,"overspent MP");
        step(K::Tick,0,0,703900);expect(1532,1319);
        reject([&]{step(K::Cast,1,1319,703900);}); // rejection also advances the watermark
        reject([&]{step(K::Enter,0,0,703900,2);});
        step(K::Enter,0,0,703900,1);
        reject([&]{step(K::Hit,2,8,703900);});
        step(K::Cast,1,1319,703900,1);
        step(K::Hit,2,1532,703900,1);expect(0,0);
        check(step(K::Cast,3,1,703900,1).state==S::Dead,"dead actor");
        step(K::Tick,0,0,803900,1);expect(0,0);
    }else throw std::runtime_error("unknown mode");
    const auto v=hp();
    check(db.replay_experience(1,1)==1080,"XP changed");
    std::cout<<"{\"phase\":\""<<mode<<"\",\"hp\":"<<v.hp<<",\"mp\":"<<v.mp
        <<",\"xp\":1080,\"revision\":"<<v.revision<<",\"synthetic\":true}\n";
    return 0;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}
