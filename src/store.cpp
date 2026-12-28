#include "store.hpp"
#include "native_options_save.hpp"
#include "native_progression.hpp"
#include "native_replay_profile.hpp"
#include "native_skill_catalog.hpp"
#include "room_events.hpp"
#include "native_item_effects.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <array>
#include <limits>
#include <cmath>
#include <sstream>
#include <iomanip>
#include <stdexcept>
#include <unordered_set>

namespace dfo {
namespace {
constexpr int app_id = 0x44463135;  // DF15, not compatible with US100DB1
constexpr int schema_version = 1;
constexpr std::int64_t iterations = 600000;
using Salt = std::array<unsigned char, 16>;
using Digest = std::array<unsigned char, 32>;

void check_status(NTSTATUS code) {
    if (code < 0) throw std::runtime_error("Windows CNG operation failed");
}

template<std::size_t N> void fill_random(std::array<unsigned char, N>& bytes) {
    check_status(BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()),
                                 BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

Digest derive(std::string_view password, Salt salt, std::int64_t count) {
    BCRYPT_ALG_HANDLE h{};
    check_status(BCryptOpenAlgorithmProvider(&h, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG));
    Digest digest{};
    const auto status = BCryptDeriveKeyPBKDF2(h, reinterpret_cast<PUCHAR>(const_cast<char*>(password.data())),
        static_cast<ULONG>(password.size()), salt.data(), static_cast<ULONG>(salt.size()),
        static_cast<ULONGLONG>(count), digest.data(), static_cast<ULONG>(digest.size()), 0);
    BCryptCloseAlgorithmProvider(h, 0);
    check_status(status);
    return digest;
}

void expect(sqlite3* db, int got, int expected = SQLITE_OK) {
    if (got != expected) throw std::runtime_error("SQLite " + std::to_string(got) + ": " + (db ? sqlite3_errmsg(db) : "no handle"));
}

class Statement final {
public:
    Statement(sqlite3* db, const char* sql): db_(db) {
        expect(db, sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr));
    }
    ~Statement() { sqlite3_finalize(stmt_); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    void number(int i, std::int64_t v) { expect(db_, sqlite3_bind_int64(stmt_, i, v)); }
    void str(int i, std::string_view v) {
        expect(db_, sqlite3_bind_text(stmt_, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT));
    }
    template<std::size_t N> void bind_blob(int i, const std::array<unsigned char, N>& v) {
        expect(db_, sqlite3_bind_blob(stmt_, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT));
    }
    void bind_bytes(int i, const std::vector<std::uint8_t>& v) {
        static constexpr std::uint8_t empty = 0;
        expect(db_, sqlite3_bind_blob(stmt_, i, v.empty() ? &empty : v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT));
    }
    std::int64_t number(int i) const { return sqlite3_column_int64(stmt_, i); }
    std::string str(int i) const {
        const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt_, i));
        if (!text) throw std::runtime_error("unexpected NULL text");
        return {text, static_cast<std::size_t>(sqlite3_column_bytes(stmt_, i))};
    }
    std::vector<std::uint8_t> read_bytes(int i) const {
        const int n = sqlite3_column_bytes(stmt_, i);
        if (n <= 0) return {};
        const auto* bytes = static_cast<const std::uint8_t*>(sqlite3_column_blob(stmt_, i));
        if (!bytes) return {};
        return {bytes, bytes + n};
    }
    template<std::size_t N> void read_blob(int i, std::array<unsigned char, N>& out) const {
        const auto* bytes = static_cast<const unsigned char*>(sqlite3_column_blob(stmt_, i));
        if (!bytes || sqlite3_column_bytes(stmt_, i) != static_cast<int>(N))
            throw std::runtime_error("unexpected credential format");
        std::copy_n(bytes, N, out.begin());
    }
    bool next() {
        const int rc = sqlite3_step(stmt_);
        if (rc == SQLITE_ROW) return true;
        expect(db_, rc, SQLITE_DONE);
        return false;
    }
    void write(bool check_unique = false) {
        const int rc = sqlite3_step(stmt_);
        if (check_unique && rc == SQLITE_CONSTRAINT &&
            sqlite3_extended_errcode(db_) == SQLITE_CONSTRAINT_UNIQUE) throw Conflict{};
        expect(db_, rc, SQLITE_DONE);
    }
private:
    sqlite3* db_;
    sqlite3_stmt* stmt_{};
};

void exec(sqlite3* db, const char* sql) { expect(db, sqlite3_exec(db, sql, nullptr, nullptr, nullptr)); }
std::int64_t one(sqlite3* db, const char* sql) {
    Statement s(db, sql);
    if (!s.next()) throw std::runtime_error("missing SQLite metadata");
    return s.number(0);
}
class Transaction final {
public:
    explicit Transaction(sqlite3* db): db_(db) { exec(db_, "BEGIN IMMEDIATE"); }
    ~Transaction() { if (!committed_) sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr); }
    void commit() { exec(db_, "COMMIT"); committed_ = true; }
private:
    sqlite3* db_;
    bool committed_{};
};

LocalRole read_role(const Statement& q) {
    return {q.number(0), q.str(1), static_cast<int>(q.number(2)),
            static_cast<int>(q.number(3)), static_cast<int>(q.number(4))};
}

std::optional<LocalRole> get_role(sqlite3* db, std::int64_t account, std::int64_t id) {
    Statement q(db, "SELECT id,name,level,x,y FROM characters WHERE account=? AND id=?");
    q.number(1, account);
    q.number(2, id);
    if (!q.next()) return {};
    return read_role(q);
}

void require_account(sqlite3* db, std::int64_t account) {
    if(account<=0)throw std::runtime_error("native option account identity");
    Statement q(db,"SELECT id FROM accounts WHERE id=?");q.number(1,account);
    if(!q.next())throw std::runtime_error("native option account does not exist");
}
void validate_native_options(sqlite3* db) {
    if(one(db,"SELECT count(*) FROM pragma_table_info('native_account_options')")!=3 ||
       one(db,"SELECT count(*) FROM pragma_table_info('native_account_options') WHERE "
              "(name='account' AND type='INTEGER' AND pk=1) OR "
              "(name IN ('option198','revision') AND type='INTEGER' AND pk=0 AND \"notnull\"=1)")!=3 ||
       one(db,"SELECT count(*) FROM pragma_foreign_key_list('native_account_options')")!=1 ||
       one(db,"SELECT count(*) FROM pragma_foreign_key_list('native_account_options') WHERE \"table\"='accounts' AND \"from\"='account' AND \"to\"='id'")!=1)
        throw std::runtime_error("invalid native account options schema");
    if(one(db,"SELECT count(*) FROM native_account_options o LEFT JOIN accounts a ON a.id=o.account "
              "WHERE a.id IS NULL OR o.account<=0 OR typeof(o.option198)!='integer' OR o.option198 NOT IN(0,1) "
              "OR typeof(o.revision)!='integer' OR o.revision<=0")!=0)
        throw std::runtime_error("invalid native account options state");
}
void validate_u16_value(unsigned index,int value) {
    if(index>285||index==263||value<0||value>65535||(index==198&&value>1))
        throw std::runtime_error("unsupported native account u16 option");
}
std::vector<NativeU16Option> read_u16_options(sqlite3* db,std::int64_t account) {
    Statement q(db,"SELECT \"index\",value,revision FROM native_account_u16_options WHERE account=? ORDER BY \"index\"");
    q.number(1,account);std::vector<NativeU16Option> out;
    while(q.next()){
        const auto index=q.number(0),value=q.number(1),revision=q.number(2);
        if(index<0||index>285||value<0||value>65535||revision<1)throw std::runtime_error("invalid stored native u16 option");
        validate_u16_value(static_cast<unsigned>(index),static_cast<int>(value));
        out.push_back({static_cast<unsigned>(index),static_cast<int>(value),revision});
    }
    return out;
}
void validate_native_u16_options(sqlite3* db) {
    if(one(db,"SELECT count(*) FROM pragma_table_info('native_account_u16_options')")!=4 ||
       one(db,"SELECT count(*) FROM pragma_table_info('native_account_u16_options') WHERE type='INTEGER' AND \"notnull\"=1 AND "
              "((name='account' AND pk=1) OR (name='index' AND pk=2) OR (name IN('value','revision') AND pk=0))")!=4 ||
       one(db,"SELECT count(*) FROM pragma_foreign_key_list('native_account_u16_options')")!=1 ||
       one(db,"SELECT count(*) FROM pragma_foreign_key_list('native_account_u16_options') WHERE \"table\"='accounts' AND \"from\"='account' AND \"to\"='id'")!=1)
        throw std::runtime_error("invalid native u16 options schema");
    if(one(db,"SELECT count(*) FROM native_account_u16_options o LEFT JOIN accounts a ON a.id=o.account WHERE a.id IS NULL OR o.account<=0 "
              "OR typeof(o.\"index\")!='integer' OR o.\"index\" NOT BETWEEN 0 AND 285 OR o.\"index\"=263 "
              "OR typeof(o.value)!='integer' OR o.value NOT BETWEEN 0 AND 65535 OR (o.\"index\"=198 AND o.value NOT IN(0,1)) "
              "OR typeof(o.revision)!='integer' OR o.revision<=0")!=0)
        throw std::runtime_error("invalid native u16 options state");
    if(one(db,"SELECT count(*) FROM native_account_options a LEFT JOIN native_account_u16_options u ON a.account=u.account AND u.\"index\"=198 "
              "WHERE u.account IS NULL OR a.option198!=u.value OR a.revision!=u.revision")!=0 ||
       one(db,"SELECT count(*) FROM native_account_u16_options u LEFT JOIN native_account_options a ON a.account=u.account "
              "WHERE u.\"index\"=198 AND a.account IS NULL")!=0)
        throw std::runtime_error("native option198 mirror diverged");
}
void validate_inventory_fields(std::int64_t slot,std::int64_t template_id,std::int64_t data,std::int64_t durability){
    if(slot<1||slot>32767||template_id<1||template_id>4294967295LL||data<0||data>4294967295LL||durability<0||durability>65535)
        throw std::runtime_error("native inventory field bounds");
}
NativeInventoryItem read_inventory_item(const Statement& q){
    const auto slot=q.number(0),id=q.number(1),data=q.number(2),durability=q.number(3),revision=q.number(4);
    validate_inventory_fields(slot,id,data,durability);
    if(revision<1)throw std::runtime_error("invalid native inventory revision");
    return {static_cast<int>(slot),static_cast<std::uint32_t>(id),static_cast<std::uint32_t>(data),static_cast<std::uint16_t>(durability),revision};
}
void validate_native_inventory(sqlite3* db){
    if(one(db,"SELECT count(*) FROM pragma_table_info('native_inventory')")!=6 ||
       one(db,"SELECT count(*) FROM pragma_table_info('native_inventory') WHERE type='INTEGER' AND \"notnull\"=1 AND "
              "((name='role' AND pk=1) OR (name='slot' AND pk=2) OR (name IN('template_id','data','durability','revision') AND pk=0))")!=6 ||
       one(db,"SELECT count(*) FROM pragma_foreign_key_list('native_inventory')")!=1 ||
       one(db,"SELECT count(*) FROM pragma_foreign_key_list('native_inventory') WHERE \"table\"='characters' AND \"from\"='role' AND \"to\"='id'")!=1)
        throw std::runtime_error("invalid native inventory schema");
    if(one(db,"SELECT count(*) FROM native_inventory i LEFT JOIN characters c ON c.id=i.role WHERE c.id IS NULL "
              "OR typeof(i.role)!='integer' OR i.role<=0 OR typeof(i.slot)!='integer' OR i.slot NOT BETWEEN 1 AND 32767 "
              "OR typeof(i.template_id)!='integer' OR i.template_id NOT BETWEEN 1 AND 4294967295 "
              "OR typeof(i.data)!='integer' OR i.data NOT BETWEEN 0 AND 4294967295 "
              "OR typeof(i.durability)!='integer' OR i.durability NOT BETWEEN 0 AND 65535 "
              "OR typeof(i.revision)!='integer' OR i.revision<=0")!=0)
        throw std::runtime_error("invalid native inventory state");
}
bool safe_label(std::string_view s){
    return !s.empty()&&s.size()<=128&&std::all_of(s.begin(),s.end(),[](char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c==':';});
}
void valid_vitals(const NativeVitals& v){
    if(v.hp_max<=0||v.mp_max<=0||v.hp<0||v.hp>v.hp_max||v.mp<0||v.mp>v.mp_max||v.revision<=0||!safe_label(v.ruleset))
        throw std::runtime_error("invalid native vitals");
}
std::int64_t next_revision(std::int64_t r){
    if(r<=0||r==std::numeric_limits<std::int64_t>::max())throw std::runtime_error("native state revision exhausted");
    return r+1;
}
void changed_one(sqlite3* db){if(sqlite3_changes(db)!=1)throw std::runtime_error("native recovery row count");}
void recovery_owned(sqlite3* db,std::int64_t account,std::int64_t role){
    if(one(db,"PRAGMA user_version")<8)throw std::runtime_error("native schema8 required");
    if(account<=0||role<=0||!get_role(db,account,role))throw NativeConsumableRejected("consumable role ownership");
}
std::optional<NativeVitals> read_vitals(sqlite3* db,std::int64_t role){
    Statement q(db,"SELECT hp,hp_max,mp,mp_max,revision,ruleset FROM native_vitals WHERE role=?");q.number(1,role);
    if(!q.next())return {};
    NativeVitals v{q.number(0),q.number(1),q.number(2),q.number(3),q.number(4),q.str(5)};valid_vitals(v);return v;
}
std::optional<NativeRecovery> read_recovery(sqlite3* db,std::int64_t role){
    Statement q(db,"SELECT start_utc_ms,duration_ms,total,applied,revision FROM native_recovery WHERE role=?");q.number(1,role);
    if(!q.next())return {};
    NativeRecovery r{q.number(0),q.number(1),q.number(2),q.number(3),q.number(4)};
    if(r.start_utc_ms<0||r.duration_ms<=0||r.duration_ms>2147483647||r.total<=0||r.total>16777216||r.applied<0||r.applied>r.total||r.revision<=0||r.start_utc_ms>INT64_MAX-r.duration_ms)
        throw std::runtime_error("invalid native recovery");
    return r;
}
struct Cooldown { std::int64_t ready{},revision{};std::string ruleset; };
Cooldown read_cooldown(sqlite3* db,std::int64_t role){
    Statement q(db,"SELECT ready_utc_ms,revision,ruleset FROM native_cooldown WHERE role=?");q.number(1,role);
    if(!q.next())return {};
    Cooldown c{q.number(0),q.number(1),q.str(2)};
    if(c.ready<0||c.revision<=0||!safe_label(c.ruleset))throw std::runtime_error("invalid native cooldown");return c;
}
// The verified cumulative interpolation returns the exact endpoint at
// expiry. An item does not restart its clock when interrupted by a hit.
std::int64_t cumulative_points(const NativeRecovery& r,std::int64_t elapsed){
    if(elapsed>=r.duration_ms)return r.total;
    if(elapsed<=0)return 0;
    volatile float product=static_cast<float>(r.total)*static_cast<float>(elapsed);
    volatile float quotient=product/static_cast<float>(r.duration_ms);
    if(!std::isfinite(quotient))throw std::runtime_error("recovery float overflow");
    return std::min(r.total,static_cast<std::int64_t>(quotient));
}
// Search the same float curve used by the settlement, never a rounded
// points-per-tick rate. Re-evaluate at least once per second.
std::int64_t recovery_wake(const NativeRecovery& r,std::int64_t now){
    if(r.applied==r.total)return 1000;
    const auto elapsed=now-r.start_utc_ms;
    std::int64_t lo=1,hi=std::min<std::int64_t>(1000,r.duration_ms-elapsed);
    if(elapsed<0||hi<1)throw std::runtime_error("unsettled item clock");
    while(lo<hi){
        const auto mid=lo+(hi-lo)/2;
        if(cumulative_points(r,elapsed+mid)>r.applied)hi=mid;else lo=mid+1;
    }
    return lo;
}
NativeVitals refresh_recovery(sqlite3* db,std::int64_t role,std::int64_t now,
                              std::optional<NativeRecovery>* snapshot=nullptr){
    const auto old=read_vitals(db,role);if(!old)throw NativeConsumableRejected("vitals not initialized");
    auto v=*old;
    Statement clock(db,"SELECT last_utc_ms FROM native_vitals WHERE role=?");clock.number(1,role);
    if(!clock.next())throw std::runtime_error("missing vitals clock");
    const auto last=clock.number(0);
    if(now<0||now<last)throw NativeConsumableRejected("server clock rollback");
    if(const auto rr=read_recovery(db,role)){
        auto r=*rr;
        if(now<r.start_utc_ms)throw NativeConsumableRejected("recovery clock rollback");
        const auto elapsed=std::min(now-r.start_utc_ms,r.duration_ms);
        // Explicit float32 stages; applied is scheduled healing, NOT HP gained.
        const auto planned=cumulative_points(r,elapsed);
        if(planned<r.applied)throw std::runtime_error("recovery cumulative regression");
        if(planned>r.applied){
            // Dead roles cannot be resurrected by a previously pending potion.
            if(v.hp>0)v.hp+=std::min(v.hp_max-v.hp,planned-r.applied);
            Statement q(db,"UPDATE native_recovery SET applied=?,revision=? WHERE role=? AND revision=?");
            q.number(1,planned);q.number(2,next_revision(r.revision));q.number(3,role);q.number(4,r.revision);q.write();changed_one(db);
            r.applied=planned;r.revision=next_revision(r.revision);
            if(read_recovery(db,role)!=std::optional<NativeRecovery>(r))throw std::runtime_error("recovery refresh postcondition");
        }
        if(snapshot)*snapshot=r;
    }else if(snapshot)snapshot->reset();
    if(v.hp!=old->hp)v.revision=next_revision(v.revision);
    if(now!=last||v.hp!=old->hp){
        Statement q(db,"UPDATE native_vitals SET hp=?,revision=?,last_utc_ms=? WHERE role=? AND revision=?");
        q.number(1,v.hp);q.number(2,v.revision);q.number(3,now);q.number(4,role);q.number(5,old->revision);q.write();changed_one(db);
    }
    if(read_vitals(db,role)!=std::optional<NativeVitals>(v))throw std::runtime_error("vitals refresh postcondition");
    Statement final_clock(db,"SELECT last_utc_ms FROM native_vitals WHERE role=?");final_clock.number(1,role);
    if(!final_clock.next()||final_clock.number(0)!=now)throw std::runtime_error("vitals clock postcondition");
    return v;
}
std::string encode_receipt(const NativeConsumeResult& r){
    std::ostringstream o;o<<1<<' '<<static_cast<int>(r.state)<<' '<<std::quoted(r.reason)<<' '
      <<r.vitals.hp<<' '<<r.vitals.hp_max<<' '<<r.vitals.mp<<' '<<r.vitals.mp_max<<' '<<r.vitals.revision<<' '<<std::quoted(r.vitals.ruleset)<<' '
      <<r.cooldown_ready_utc_ms<<' '<<(r.remaining?1:0)<<' ';
    if(r.remaining){const auto& i=*r.remaining;o<<i.slot<<' '<<i.template_id<<' '<<i.data<<' '<<i.durability<<' '<<i.revision<<' ';}
    o<<(r.recovery?1:0)<<' ';if(r.recovery){const auto& x=*r.recovery;o<<x.start_utc_ms<<' '<<x.duration_ms<<' '<<x.total<<' '<<x.applied<<' '<<x.revision;}
    return o.str();
}
NativeConsumeResult decode_receipt(const std::string& text){
    if(text.size()>4096)throw std::runtime_error("oversized consumption receipt");
    NativeConsumeResult r;std::istringstream i(text);int format{},state{},has{};
    i>>format>>state>>std::quoted(r.reason)>>r.vitals.hp>>r.vitals.hp_max>>r.vitals.mp>>r.vitals.mp_max>>r.vitals.revision>>std::quoted(r.vitals.ruleset)>>r.cooldown_ready_utc_ms>>has;
    if(format!=1||(state!=0&&state!=2)||r.cooldown_ready_utc_ms<0||(has!=0&&has!=1))throw std::runtime_error("invalid consumption receipt");
    valid_vitals(r.vitals);
    if(has){NativeInventoryItem x{};i>>x.slot>>x.template_id>>x.data>>x.durability>>x.revision;
        validate_inventory_fields(x.slot,x.template_id,x.data,x.durability);if(x.revision<=0)throw std::runtime_error("receipt revision");r.remaining=x;}
    i>>has;if(has!=0&&has!=1)throw std::runtime_error("receipt recovery flag");
    if(has){NativeRecovery x{};i>>x.start_utc_ms>>x.duration_ms>>x.total>>x.applied>>x.revision;
        if(x.start_utc_ms<0||x.duration_ms<=0||x.total<=0||x.applied<0||x.applied>x.total||x.revision<=0)throw std::runtime_error("receipt recovery");r.recovery=x;}
    if(!i)throw std::runtime_error("truncated receipt");i>>std::ws;if(!i.eof())throw std::runtime_error("trailing receipt");
    r.state=NativeConsumeResult::State::Replayed;return r;
}
void validate_native_health(sqlite3* db){
    for(const auto& pair:std::array<std::pair<const char*,int>,4>{{{"native_vitals",8},{"native_recovery",6},{"native_cooldown",4},{"native_consumable_receipts",7}}}){
        const std::string table=pair.first;
        if(one(db,("SELECT count(*) FROM pragma_table_info('"+table+"')").c_str())!=pair.second)
            throw std::runtime_error("invalid native health schema");
        if(one(db,("SELECT count(*) FROM pragma_foreign_key_list('"+table+"') WHERE \"table\"='characters' AND \"from\"='role' AND \"to\"='id'").c_str())!=1)
            throw std::runtime_error("invalid native health foreign key");
        Statement fk(db,("PRAGMA foreign_key_check("+table+")").c_str());if(fk.next())throw std::runtime_error("native health orphan");
    }
    const std::array<std::pair<const char*,const char*>,4> layouts{{
        {"native_vitals","(name='role' AND type='INTEGER' AND pk=1) OR (name IN('hp','hp_max','mp','mp_max','revision','last_utc_ms') AND type='INTEGER' AND pk=0) OR (name='ruleset' AND type='TEXT' AND pk=0)"},
        {"native_recovery","(name='role' AND type='INTEGER' AND pk=1) OR (name IN('start_utc_ms','duration_ms','total','applied','revision') AND type='INTEGER' AND pk=0)"},
        {"native_cooldown","(name='role' AND type='INTEGER' AND pk=1) OR (name IN('ready_utc_ms','revision') AND type='INTEGER' AND pk=0) OR (name='ruleset' AND type='TEXT' AND pk=0)"},
        {"native_consumable_receipts","(name='role' AND type='INTEGER' AND pk=1) OR (name='session_id' AND type='TEXT' AND pk=2) OR (name='token' AND type='INTEGER' AND pk=3) OR (name IN('slot','template_id','committed_utc_ms') AND type='INTEGER' AND pk=0) OR (name='result' AND type='TEXT' AND pk=0)"}
    }};
    for(const auto& [table,condition]:layouts){
        const std::string prefix="SELECT count(*) FROM pragma_table_info('"+std::string(table)+"')";
        if(one(db,(prefix+" WHERE \"notnull\"=1 AND ("+condition+")").c_str())!=one(db,prefix.c_str()))
            throw std::runtime_error("invalid native health column layout");
        Statement info(db,("PRAGMA table_info("+std::string(table)+")").c_str());
        while(info.next()){
            const auto col=info.str(1),type=info.str(2);
            if(one(db,("SELECT count(*) FROM "+std::string(table)+" WHERE typeof(\""+col+"\")!='"+(type=="INTEGER"?"integer":"text")+"'").c_str())!=0)
                throw std::runtime_error("invalid native health storage type");
        }
    }
    Statement v(db,"SELECT role,last_utc_ms FROM native_vitals");while(v.next()){(void)read_vitals(db,v.number(0));if(v.number(1)<0)throw std::runtime_error("invalid vitals clock");}
    Statement r(db,"SELECT role FROM native_recovery");while(r.next()){if(!read_vitals(db,r.number(0)))throw std::runtime_error("recovery without vitals");(void)read_recovery(db,r.number(0));}
    Statement c(db,"SELECT role FROM native_cooldown");while(c.next()){if(!read_vitals(db,c.number(0)))throw std::runtime_error("cooldown without vitals");(void)read_cooldown(db,c.number(0));}
    Statement p(db,"SELECT session_id,token,slot,template_id,result,committed_utc_ms FROM native_consumable_receipts");
    while(p.next()){if(!safe_label(p.str(0))||p.number(1)<0||p.number(1)>4294967295LL||p.number(2)<65||p.number(2)>104||p.number(3)!=1000||p.number(5)<0)throw std::runtime_error("invalid receipt key");(void)decode_receipt(p.str(4));}
}
std::optional<NativeBirth> read_birth(sqlite3* db,std::int64_t role){
    Statement q(db,"SELECT route,stage,attempts,revision,attempt_id,clear_event_id FROM native_birth WHERE role=?");q.number(1,role);
    if(!q.next())return {};
    const auto route=q.number(0),stage=q.number(1),attempts=q.number(2),revision=q.number(3);
    const auto attempt=q.str(4),clear=q.str(5);
    if(route!=7115||stage<0||stage>2||attempts<0||revision<=0||attempts>=revision||
       (stage==0&&(attempts!=0||revision!=1||!attempt.empty()||!clear.empty()))||
       (stage>0&&(attempts==0||!safe_label(attempt)))||
       (stage==1&&!clear.empty())||(stage==2&&!safe_label(clear)))
        throw std::runtime_error("invalid native birth state");
    return NativeBirth{static_cast<int>(route),static_cast<NativeBirth::Stage>(stage),attempts,revision,attempt,clear};
}
void birth_owned(sqlite3* db,std::int64_t account,std::int64_t role){
    if(one(db,"PRAGMA user_version")!=9)throw std::runtime_error("native schema9 required");
    if(account<=0||role<=0||!get_role(db,account,role))throw NativeBirthRejected("birth role ownership");
}
namespace xp7115=dfo115::native_prologue::bootstrap;
NativeBirth replay_owner(sqlite3* db,std::int64_t account,std::int64_t role){
    birth_owned(db,account,role);
    const auto actor=get_role(db,account,role);
    const auto birth=read_birth(db,role);
    if(!actor||actor->name!="LabSlayer9"||actor->level!=1||!birth||birth->route!=7115)
        throw NativeBirthRejected("XP requires the dedicated replay role");
    return *birth;
}
// On R36b saves, the first bank can already have Upper Slash on S.
// Read old rows without migrating or resetting them. A new row is authoritative
// only for its own bank; the other bank may still be using the legacy table.
Store::ReplaySlots read_slots7115(sqlite3* db,std::int64_t role){
    Store::ReplaySlots result{};
    if(one(db,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name='replay_7115_upper'")){
        Statement q(db,"SELECT bank,slot,typeof(bank),typeof(slot) FROM replay_7115_upper WHERE role=? ORDER BY bank");
        q.number(1,role);
        int prev=-1;
        while(q.next()){
            const auto bank=q.number(0),slot=q.number(1);
            if(bank<=prev||bank>1||slot<0||slot>1||q.str(2)!="integer"||q.str(3)!="integer")
                throw std::runtime_error("invalid legacy replay slot");
            prev=static_cast<int>(bank);
            result[static_cast<unsigned>(bank)].upper=static_cast<unsigned>(slot);
        }
    }
    if(one(db,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name='replay_7115_bar'")){
        Statement q(db,"SELECT bank,upper_slot,hard_slot,typeof(bank),typeof(upper_slot),typeof(hard_slot) "
                       "FROM replay_7115_bar WHERE role=? ORDER BY bank");
        q.number(1,role);
        int prev=-1;
        while(q.next()){
            const auto bank=q.number(0),upper=q.number(1),hard=q.number(2);
            if(bank<=prev||bank>1||upper<0||upper>=Store::ReplayBar::capacity||
               hard<0||hard>=Store::ReplayBar::capacity||upper==hard||
               q.str(3)!="integer"||q.str(4)!="integer"||q.str(5)!="integer")
                throw std::runtime_error("invalid replay skill bar");
            prev=static_cast<int>(bank);
            result[static_cast<unsigned>(bank)]={static_cast<unsigned>(upper),static_cast<unsigned>(hard)};
        }
    }
    return result;
}
int replay_total(sqlite3* db,std::int64_t role){
    // Sum the receipts instead of maintaining a second, drift-prone total.
    int seed=0;
    if(one(db,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name='replay_7115_seed'")){
        Statement s(db,"SELECT role,amount,label,typeof(role),typeof(amount) FROM replay_7115_seed");
        if(!s.next()||s.number(0)!=role||s.number(1)!=xp7115::qa_credit||
           s.str(2)!="r38-level-test"||s.str(3)!="integer"||s.str(4)!="integer"||s.next())
            throw std::runtime_error("invalid QA replay balance");
        seed=xp7115::qa_credit;
    }
    Statement q(db,"SELECT slot,amount,typeof(slot),typeof(amount) FROM replay_7115_xp WHERE role=? ORDER BY slot");
    q.number(1,role);
    int previous=-1,total=0,first_room=0;
    while(q.next()){
        const auto slot=q.number(0);
        if(slot<=previous||slot>=xp7115::spawn_count||q.number(1)!=xp7115::base_xp||
           q.str(2)!="integer"||q.str(3)!="integer")
            throw std::runtime_error("invalid replay XP receipt");
        previous=static_cast<int>(slot);
        if(slot<3)++first_room;
        total+=xp7115::base_xp;
    }
    if(seed && first_room!=3)
        throw std::runtime_error("QA replay missing first room");
    return seed+total;
}
void validate_native_birth(sqlite3* db){
    if(one(db,"SELECT count(*) FROM pragma_table_info('native_birth')")!=7||
       one(db,"SELECT count(*) FROM pragma_table_info('native_birth') WHERE \"notnull\"=1 AND ((name='role' AND type='INTEGER' AND pk=1) OR (name IN('route','stage','attempts','revision') AND type='INTEGER' AND pk=0) OR (name IN('attempt_id','clear_event_id') AND type='TEXT' AND pk=0))")!=7||
       one(db,"SELECT count(*) FROM pragma_foreign_key_list('native_birth')")!=1||
       one(db,"SELECT count(*) FROM pragma_foreign_key_list('native_birth') WHERE \"table\"='characters' AND \"from\"='role' AND \"to\"='id'")!=1)
        throw std::runtime_error("invalid native birth schema");
    if(one(db,"SELECT count(*) FROM native_birth WHERE typeof(role)!='integer' OR role<=0 OR typeof(route)!='integer' OR typeof(stage)!='integer' OR typeof(attempts)!='integer' OR typeof(revision)!='integer' OR typeof(attempt_id)!='text' OR typeof(clear_event_id)!='text'")!=0)
        throw std::runtime_error("invalid native birth column type");
    Statement fk(db,"PRAGMA foreign_key_check(native_birth)");if(fk.next())throw std::runtime_error("native birth orphan");
    Statement q(db,"SELECT role FROM native_birth");while(q.next())(void)read_birth(db,q.number(0));
}
void validate_native_equipment(sqlite3* db,int equipment_slot){
    if(equipment_slot!=14&&equipment_slot!=15)throw std::runtime_error("invalid equipment schema slot");
    if(one(db,"SELECT count(*) FROM pragma_table_info('native_equipment')")!=6 ||
       one(db,"SELECT count(*) FROM pragma_table_info('native_equipment') WHERE type='INTEGER' AND \"notnull\"=1 AND "
              "((name='role' AND pk=1) OR (name='slot' AND pk=2) OR (name IN('template_id','data','durability','revision') AND pk=0))")!=6 ||
       one(db,"SELECT count(*) FROM pragma_foreign_key_list('native_equipment')")!=1 ||
       one(db,"SELECT count(*) FROM pragma_foreign_key_list('native_equipment') WHERE \"table\"='characters' AND \"from\"='role' AND \"to\"='id'")!=1)
        throw std::runtime_error("invalid native equipment schema");
    if(one(db,(std::string("SELECT count(*) FROM native_equipment e LEFT JOIN characters c ON c.id=e.role WHERE c.id IS NULL ")
              + "OR typeof(e.role)!='integer' OR e.role<=0 OR typeof(e.slot)!='integer' OR e.slot!=" + std::to_string(equipment_slot) + " "
              "OR typeof(e.template_id)!='integer' OR e.template_id!=10400 OR typeof(e.data)!='integer' OR e.data!=0 "
              "OR typeof(e.durability)!='integer' OR e.durability NOT BETWEEN 1 AND 60 "
              "OR typeof(e.revision)!='integer' OR e.revision<=0").c_str())!=0)
        throw std::runtime_error("invalid native baseline equipment state");
}
NativeInventoryItem transfer_coat(sqlite3* db,std::int64_t account,std::int64_t role,std::int64_t bag_slot,bool wear){
    if(bag_slot<9||bag_slot>48)throw NativeEquipmentRejected("coat bag slot outside initial equipment page");
    Transaction tx(db);
    if(one(db,"PRAGMA user_version")<7)throw std::runtime_error("equipment schema7 migration required");
    if(account<=0||role<=0||!get_role(db,account,role))throw NativeEquipmentRejected("coat role ownership");
    const std::string source_table=wear?"native_inventory":"native_equipment";
    const std::string target_table=wear?"native_equipment":"native_inventory";
    const auto source_slot=wear?bag_slot:14,target_slot=wear?14:bag_slot;
    NativeInventoryItem item{};
    {
        Statement q(db,("SELECT slot,template_id,data,durability,revision FROM "+source_table+" WHERE role=? AND slot=?").c_str());
        q.number(1,role);q.number(2,source_slot);
        if(!q.next())throw NativeEquipmentRejected("coat source missing");
        item=read_inventory_item(q);
    }
    if(item.template_id!=10400||item.data!=0||item.durability<1||item.durability>60)
        throw NativeEquipmentRejected("nonbaseline coat item");
    if(item.revision==std::numeric_limits<std::int64_t>::max())throw std::runtime_error("coat revision exhausted");
    {
        Statement q(db,("SELECT 1 FROM "+target_table+" WHERE role=? AND slot=?").c_str());q.number(1,role);q.number(2,target_slot);
        if(q.next())throw NativeEquipmentRejected("coat destination occupied; swapping unsupported");
    }
    {
        Statement q(db,("INSERT INTO "+target_table+"(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)").c_str());
        q.number(1,role);q.number(2,target_slot);q.number(3,item.template_id);q.number(4,item.data);q.number(5,item.durability);q.number(6,item.revision+1);q.write();
        if(sqlite3_changes(db)!=1)throw std::runtime_error("coat target insertion row count");
    }
    {
        Statement q(db,("DELETE FROM "+source_table+" WHERE role=? AND slot=? AND revision=?").c_str());
        q.number(1,role);q.number(2,source_slot);q.number(3,item.revision);q.write();
        if(sqlite3_changes(db)!=1)throw std::runtime_error("coat source removal row count");
    }
    NativeInventoryItem result{};
    {
        Statement q(db,("SELECT slot,template_id,data,durability,revision FROM "+target_table+" WHERE role=? AND slot=?").c_str());q.number(1,role);q.number(2,target_slot);
        if(!q.next())throw std::runtime_error("coat target missing after transfer");result=read_inventory_item(q);
    }
    {
        Statement q(db,("SELECT 1 FROM "+source_table+" WHERE role=? AND slot=?").c_str());q.number(1,role);q.number(2,source_slot);
        if(q.next())throw std::runtime_error("coat source survived transfer");
    }
    if(result.slot!=target_slot||result.template_id!=item.template_id||result.data!=item.data||result.durability!=item.durability||result.revision!=item.revision+1)
        throw std::runtime_error("coat transfer postcondition failed");
    tx.commit();return result;
}
}

std::string secure_token() {
    Digest random{};
    fill_random(random);
    constexpr std::string_view hex = "0123456789abcdef";
    std::string out;
    out.reserve(random.size() * 2);
    for (const auto b : random) {
        out += hex[b >> 4];
        out += hex[b & 15];
    }
    return out;
}

Store::Store(const std::filesystem::path& path) {
    const auto native = path.u8string();
    try {
        expect(db_, sqlite3_open_v2(reinterpret_cast<const char*>(native.c_str()), &db_,
            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX | SQLITE_OPEN_NOFOLLOW, nullptr));
        expect(db_, sqlite3_busy_timeout(db_, 2500));
        exec(db_, "PRAGMA foreign_keys=ON; PRAGMA synchronous=FULL; PRAGMA trusted_schema=OFF;");
        Transaction tx(db_);
        const auto known = one(db_, "PRAGMA application_id");
        const auto version = one(db_, "PRAGMA user_version");
        if (known == app_id && (version == schema_version || version == 2 || version == 3 || version == 4 || version == 5 || version == 6 || version == 7 || version == 8 || version == 9)) {
            (void)one(db_, "SELECT count(*) FROM accounts");
            (void)one(db_, "SELECT count(*) FROM characters");
            if(version>=2){
                (void)one(db_, "SELECT count(*) FROM native_positions");
                (void)one(db_, "SELECT count(*) FROM native_tutorials");
            }
            if(version>=3)validate_native_options(db_);
            if(version>=4)validate_native_u16_options(db_);
            if(version>=5)validate_native_inventory(db_);
            if(version>=6)validate_native_equipment(db_,version==6?15:14);
            if(version>=8)validate_native_health(db_);
            if(version==9)validate_native_birth(db_);
        } else if (known == 0 && version == 0 &&
                   one(db_, "SELECT count(*) FROM sqlite_master") == 0) {
            exec(db_,
                "CREATE TABLE accounts(id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE COLLATE NOCASE,"
                "salt BLOB NOT NULL CHECK(length(salt)=16),"
                "verifier BLOB NOT NULL CHECK(length(verifier)=32),"
                "rounds INTEGER NOT NULL CHECK(rounds BETWEEN 600000 AND 2000000));"
                "CREATE TABLE characters(id INTEGER PRIMARY KEY, account INTEGER NOT NULL REFERENCES accounts(id),"
                "name TEXT NOT NULL UNIQUE COLLATE NOCASE, level INTEGER NOT NULL DEFAULT 1 CHECK(level=1),"
                "x INTEGER NOT NULL DEFAULT 0 CHECK(x BETWEEN -4096 AND 4096),"
                "y INTEGER NOT NULL DEFAULT 0 CHECK(y BETWEEN -4096 AND 4096));"
                "CREATE INDEX characters_by_account ON characters(account,id);"
                "PRAGMA application_id=1145450805; PRAGMA user_version=1;");
            if (one(db_, "PRAGMA application_id") != app_id || one(db_, "PRAGMA user_version") != schema_version)
                throw std::runtime_error("invalid migration identity");
        } else {
            throw std::runtime_error("not a supported 115US SQLite database; no migration applied");
        }
        tx.commit();
    } catch (...) {
        if (db_) sqlite3_close(db_);
        throw;
    }
}

Store::~Store() { sqlite3_close(db_); }

std::int64_t Store::register_account(std::string_view name, std::string_view password) {
    Salt salt{};
    fill_random(salt);
    const auto digest = derive(password, salt, iterations);
    const std::scoped_lock lock(mu_);
    Statement q(db_, "INSERT INTO accounts(name,salt,verifier,rounds) VALUES(?,?,?,?)");
    q.str(1, name);
    q.bind_blob(2, salt);
    q.bind_blob(3, digest);
    q.number(4, iterations);
    q.write(true);
    return sqlite3_last_insert_rowid(db_);
}

std::optional<std::int64_t> Store::authenticate(std::string_view name, std::string_view password) {
    Salt salt{};
    Digest verifier{};
    std::optional<std::int64_t> id;
    auto rounds = iterations;
    {
        const std::scoped_lock lock(mu_);
        Statement q(db_, "SELECT id,salt,verifier,rounds FROM accounts WHERE name=?");
        q.str(1, name);
        if (q.next()) {
            id = q.number(0);
            q.read_blob(1, salt);
            q.read_blob(2, verifier);
            rounds = q.number(3);
            if (rounds < iterations || rounds > 2000000) throw std::runtime_error("invalid credential rounds");
        }
    }
    const auto attempt = derive(password, salt, rounds);
    unsigned int difference = 0;
    for (std::size_t i = 0; i < verifier.size(); ++i) difference |= attempt[i] ^ verifier[i];
    return difference == 0 ? id : std::nullopt;
}

static std::int64_t account_char_slot_limit_locked(sqlite3* db, std::int64_t account) {
    if (!one(db, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_account_char_slots'")) {
        return 16;
    }
    Statement lq(db, "SELECT slot_limit FROM native_account_char_slots WHERE account_id=?");
    lq.number(1, account);
    if (!lq.next()) return 23;
    return std::clamp<std::int64_t>(lq.number(0), 23, 100);
}

std::vector<LocalRole> Store::roles(std::int64_t account) {
    const std::scoped_lock lock(mu_);
    const auto limit = account_char_slot_limit_locked(db_, account);
    Statement q(db_, "SELECT id,name,level,x,y FROM characters WHERE account=? ORDER BY id LIMIT ?");
    q.number(1, account);
    q.number(2, limit);
    std::vector<LocalRole> result;
    while (q.next()) result.push_back(read_role(q));
    return result;
}

std::int64_t Store::create_role(std::int64_t account, std::string_view name) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    const auto limit = account_char_slot_limit_locked(db_, account);
    Statement count(db_, "SELECT count(*) FROM characters WHERE account=?");
    count.number(1, account);
    if (!count.next() || count.number(0) >= limit) throw Conflict{};
    Statement q(db_, "INSERT INTO characters(account,name) VALUES(?,?)");
    q.number(1, account);
    q.str(2, name);
    q.write(true);
    const auto id = sqlite3_last_insert_rowid(db_);
    tx.commit();
    return id;
}

bool Store::role_name_exists(std::string_view name) {
    const std::scoped_lock lock(mu_);
    Statement q(db_, "SELECT id FROM characters WHERE name=?");
    q.str(1, name);
    return q.next();
}

std::optional<LocalRole> Store::role(std::int64_t account, std::int64_t id) {
    const std::scoped_lock lock(mu_);
    return get_role(db_, account, id);
}

std::optional<LocalRole> Store::checkpoint(std::int64_t account, std::int64_t id, int x, int y) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement q(db_, "UPDATE characters SET x=?,y=? WHERE account=? AND id=?");
    q.number(1, x);
    q.number(2, y);
    q.number(3, account);
    q.number(4, id);
    q.write();
    const auto result = get_role(db_, account, id);
    tx.commit();
    return result;
}

void Store::enable_native_state() {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if(one(db_,"PRAGMA application_id")!=app_id)throw std::runtime_error("native migration identity");
    const auto version=one(db_,"PRAGMA user_version");
    if(version<1||version>9)throw std::runtime_error("unsupported native migration version");
    if(one(db_, "PRAGMA user_version")==1){
        exec(db_,
            "CREATE TABLE native_positions(role INTEGER PRIMARY KEY REFERENCES characters(id),"
            "town INTEGER NOT NULL CHECK(town BETWEEN 1 AND 65535),"
            "area INTEGER NOT NULL CHECK(area BETWEEN 0 AND 65535),"
            "x INTEGER NOT NULL CHECK(x BETWEEN 0 AND 4096),"
            "y INTEGER NOT NULL CHECK(y BETWEEN 0 AND 4096),"
            "revision INTEGER NOT NULL CHECK(revision>0));"
            "CREATE TABLE native_tutorials(role INTEGER NOT NULL REFERENCES characters(id),"
            "guide_index INTEGER NOT NULL CHECK(guide_index BETWEEN 0 AND 100),"
            "completed INTEGER NOT NULL CHECK(completed IN (0,1)),PRIMARY KEY(role,guide_index));"
            "PRAGMA user_version=2;");
    }
    if(one(db_,"PRAGMA user_version")==2){
        exec(db_,
            "CREATE TABLE native_account_options(account INTEGER PRIMARY KEY REFERENCES accounts(id) CHECK(account>0),"
            "option198 INTEGER NOT NULL CHECK(typeof(option198)='integer' AND option198 IN(0,1)),"
            "revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0));"
            "PRAGMA user_version=3;");
    }
    validate_native_options(db_);
    if(one(db_,"PRAGMA user_version")==3){
        exec(db_,
            "CREATE TABLE native_account_u16_options(account INTEGER NOT NULL REFERENCES accounts(id) CHECK(account>0),"
            "\"index\" INTEGER NOT NULL CHECK(typeof(\"index\")='integer' AND \"index\" BETWEEN 0 AND 285 AND \"index\"!=263),"
            "value INTEGER NOT NULL CHECK(typeof(value)='integer' AND value BETWEEN 0 AND 65535 AND (\"index\"!=198 OR value IN(0,1))),"
            "revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),PRIMARY KEY(account,\"index\"));"
            "INSERT INTO native_account_u16_options(account,\"index\",value,revision) SELECT account,198,option198,revision FROM native_account_options;"
            "PRAGMA user_version=4;");
    }
    validate_native_u16_options(db_);
    if(one(db_,"PRAGMA user_version")==4){
        exec(db_,
            "CREATE TABLE native_inventory(role INTEGER NOT NULL REFERENCES characters(id) CHECK(typeof(role)='integer' AND role>0),"
            "slot INTEGER NOT NULL CHECK(typeof(slot)='integer' AND slot BETWEEN 1 AND 32767),"
            "template_id INTEGER NOT NULL CHECK(typeof(template_id)='integer' AND template_id BETWEEN 1 AND 4294967295),"
            "data INTEGER NOT NULL CHECK(typeof(data)='integer' AND data BETWEEN 0 AND 4294967295),"
            "durability INTEGER NOT NULL CHECK(typeof(durability)='integer' AND durability BETWEEN 0 AND 65535),"
            "revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),PRIMARY KEY(role,slot));"
            "PRAGMA user_version=5;");
    }
    validate_native_inventory(db_);
    if(one(db_,"PRAGMA user_version")==5){
        exec(db_,
            "CREATE TABLE native_equipment(role INTEGER NOT NULL REFERENCES characters(id) CHECK(typeof(role)='integer' AND role>0),"
            "slot INTEGER NOT NULL CHECK(typeof(slot)='integer' AND slot=15),"
            "template_id INTEGER NOT NULL CHECK(typeof(template_id)='integer' AND template_id=10400),"
            "data INTEGER NOT NULL CHECK(typeof(data)='integer' AND data=0),"
            "durability INTEGER NOT NULL CHECK(typeof(durability)='integer' AND durability BETWEEN 1 AND 60),"
            "revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),PRIMARY KEY(role,slot));"
            "PRAGMA user_version=6;");
    }
    if(one(db_,"PRAGMA user_version")==6){
        // Schema6 is the historical slot15 candidate. Preserve it until this
        // explicit transactional migration to the observed native slot14.
        validate_native_equipment(db_,15);
        if(one(db_,"PRAGMA foreign_keys")!=1)throw std::runtime_error("equipment migration requires foreign keys");
        const auto old_count=one(db_,"SELECT count(*) FROM native_equipment");
        exec(db_,
            "CREATE TABLE native_equipment_v7(role INTEGER NOT NULL REFERENCES characters(id) CHECK(typeof(role)='integer' AND role>0),"
            "slot INTEGER NOT NULL CHECK(typeof(slot)='integer' AND slot=14),"
            "template_id INTEGER NOT NULL CHECK(typeof(template_id)='integer' AND template_id=10400),"
            "data INTEGER NOT NULL CHECK(typeof(data)='integer' AND data=0),"
            "durability INTEGER NOT NULL CHECK(typeof(durability)='integer' AND durability BETWEEN 1 AND 60),"
            "revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),PRIMARY KEY(role,slot));"
            "INSERT INTO native_equipment_v7(role,slot,template_id,data,durability,revision) "
            "SELECT role,14,template_id,data,durability,revision FROM native_equipment;");
        if(one(db_,"SELECT count(*) FROM native_equipment_v7")!=old_count)
            throw std::runtime_error("equipment migration row count");
        exec(db_,"DROP TABLE native_equipment; ALTER TABLE native_equipment_v7 RENAME TO native_equipment; PRAGMA user_version=7;");
        Statement fk(db_,"PRAGMA foreign_key_check(native_equipment)");
        if(fk.next())throw std::runtime_error("equipment migration foreign key violation");
    }
    validate_native_equipment(db_,14);
    if(one(db_,"PRAGMA user_version")==7){
        exec(db_,
            "CREATE TABLE native_vitals(role INTEGER NOT NULL PRIMARY KEY REFERENCES characters(id) CHECK(role>0),"
            "hp INTEGER NOT NULL,hp_max INTEGER NOT NULL,mp INTEGER NOT NULL,mp_max INTEGER NOT NULL,"
            "ruleset TEXT NOT NULL CHECK(length(ruleset) BETWEEN 1 AND 128),revision INTEGER NOT NULL,last_utc_ms INTEGER NOT NULL,"
            "CHECK(typeof(hp)='integer' AND typeof(hp_max)='integer' AND hp_max>0 AND hp BETWEEN 0 AND hp_max),"
            "CHECK(typeof(mp)='integer' AND typeof(mp_max)='integer' AND mp_max>0 AND mp BETWEEN 0 AND mp_max),"
            "CHECK(typeof(revision)='integer' AND revision>0 AND typeof(last_utc_ms)='integer' AND last_utc_ms>=0));"
            "CREATE TABLE native_recovery(role INTEGER NOT NULL PRIMARY KEY REFERENCES characters(id) CHECK(role>0),"
            "start_utc_ms INTEGER NOT NULL,duration_ms INTEGER NOT NULL,total INTEGER NOT NULL,applied INTEGER NOT NULL,revision INTEGER NOT NULL,"
            "CHECK(typeof(start_utc_ms)='integer' AND start_utc_ms>=0 AND typeof(duration_ms)='integer' AND duration_ms BETWEEN 1 AND 2147483647 AND start_utc_ms<=9223372036854775807-duration_ms),"
            "CHECK(typeof(total)='integer' AND total BETWEEN 1 AND 16777216 AND typeof(applied)='integer' AND applied BETWEEN 0 AND total),"
            "CHECK(typeof(revision)='integer' AND revision>0));"
            "CREATE TABLE native_cooldown(role INTEGER NOT NULL PRIMARY KEY REFERENCES characters(id) CHECK(role>0),"
            "ready_utc_ms INTEGER NOT NULL CHECK(typeof(ready_utc_ms)='integer' AND ready_utc_ms>=0),"
            "ruleset TEXT NOT NULL CHECK(length(ruleset) BETWEEN 1 AND 128),revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0));"
            "CREATE TABLE native_consumable_receipts(role INTEGER NOT NULL REFERENCES characters(id) CHECK(typeof(role)='integer' AND role>0),"
            "session_id TEXT NOT NULL CHECK(length(session_id) BETWEEN 1 AND 128),"
            "token INTEGER NOT NULL CHECK(typeof(token)='integer' AND token BETWEEN 0 AND 4294967295),"
            "slot INTEGER NOT NULL CHECK(typeof(slot)='integer' AND slot BETWEEN 65 AND 104),"
            "template_id INTEGER NOT NULL CHECK(template_id=1000 AND typeof(template_id)='integer'),"
            "result TEXT NOT NULL CHECK(length(result) BETWEEN 1 AND 4096),"
            "committed_utc_ms INTEGER NOT NULL CHECK(typeof(committed_utc_ms)='integer' AND committed_utc_ms>=0),"
            "PRIMARY KEY(role,session_id,token));PRAGMA user_version=8;");
    }
    validate_native_health(db_);
    if(one(db_,"PRAGMA user_version")==8){
        // Never infer completion or retrofit existing roles (including lab
        // roles). Only explicit native creation inserts a pending birth row.
        exec(db_,
            "CREATE TABLE native_birth(role INTEGER NOT NULL PRIMARY KEY REFERENCES characters(id) CHECK(typeof(role)='integer' AND role>0),"
            "route INTEGER NOT NULL CHECK(typeof(route)='integer' AND route=7115),"
            "stage INTEGER NOT NULL CHECK(typeof(stage)='integer' AND stage BETWEEN 0 AND 2),"
            "attempts INTEGER NOT NULL CHECK(typeof(attempts)='integer' AND attempts>=0),"
            "revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0 AND attempts<revision),"
            "attempt_id TEXT NOT NULL CHECK(typeof(attempt_id)='text' AND length(attempt_id)<=128),"
            "clear_event_id TEXT NOT NULL CHECK(typeof(clear_event_id)='text' AND length(clear_event_id)<=128),"
            "CHECK((stage=0 AND attempts=0 AND revision=1 AND attempt_id='' AND clear_event_id='') OR "
            "(stage=1 AND attempts>0 AND length(attempt_id)>0 AND clear_event_id='') OR "
            "(stage=2 AND attempts>0 AND length(attempt_id)>0 AND length(clear_event_id)>0)));"
            "PRAGMA user_version=9;");
    }
    validate_native_birth(db_);
    exec(db_,
        "CREATE TABLE IF NOT EXISTS native_world_state("
        "role INTEGER PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,"
        "has_return INTEGER NOT NULL DEFAULT 0,"
        "return_town INTEGER NOT NULL DEFAULT 38,"
        "return_area INTEGER NOT NULL DEFAULT 0,"
        "return_x INTEGER NOT NULL DEFAULT 561,"
        "return_y INTEGER NOT NULL DEFAULT 234,"
        "last_seria_town INTEGER NOT NULL DEFAULT 38,"
        "last_seria_area INTEGER NOT NULL DEFAULT 1);"
        "CREATE TABLE IF NOT EXISTS native_character_profile("
        "role INTEGER PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,"
        "job INTEGER NOT NULL DEFAULT 0,"
        "grow_type INTEGER NOT NULL DEFAULT 0,"
        "level INTEGER NOT NULL DEFAULT 1,"
        "exp INTEGER NOT NULL DEFAULT 0,"
        "gold INTEGER NOT NULL DEFAULT 100000,"
        "cera INTEGER NOT NULL DEFAULT 0,"
        "fame INTEGER NOT NULL DEFAULT 0,"
        "max_fame INTEGER NOT NULL DEFAULT 0,"
        "fame_bonus INTEGER NOT NULL DEFAULT 0,"
        "fame_base_calc INTEGER NOT NULL DEFAULT -1,"
        "fatigue_used INTEGER NOT NULL DEFAULT 0,"
        "fatigue_max INTEGER NOT NULL DEFAULT 156,"
        "active_skill_tree INTEGER NOT NULL DEFAULT 0,"
        "fatigue_reset_day INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS native_character_stats("
        "role INTEGER PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,"
        "enabled INTEGER NOT NULL DEFAULT 0,"
        "hp_max INTEGER NOT NULL DEFAULT 5200,"
        "mp_max INTEGER NOT NULL DEFAULT 4800,"
        "str INTEGER NOT NULL DEFAULT 1015,"
        "intl INTEGER NOT NULL DEFAULT 1015,"
        "vit INTEGER NOT NULL DEFAULT 985,"
        "spr INTEGER NOT NULL DEFAULT 985,"
        "elem_fire INTEGER NOT NULL DEFAULT 0,"
        "elem_water INTEGER NOT NULL DEFAULT 0,"
        "elem_light INTEGER NOT NULL DEFAULT 200,"
        "elem_dark INTEGER NOT NULL DEFAULT -200,"
        "move_speed INTEGER NOT NULL DEFAULT 8500,"
        "attack_speed INTEGER NOT NULL DEFAULT 8500,"
        "cast_speed INTEGER NOT NULL DEFAULT 7000,"
        "hit_recovery INTEGER NOT NULL DEFAULT 6000,"
        "jump_power INTEGER NOT NULL DEFAULT 4300,"
        "inventory_limit INTEGER NOT NULL DEFAULT 480000);"
        "CREATE TABLE IF NOT EXISTS native_quests("
        "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
        "quest_id INTEGER NOT NULL CHECK(quest_id BETWEEN 1 AND 65534),"
        "status TEXT NOT NULL CHECK(status IN('active','completed')),"
        "progress INTEGER NOT NULL DEFAULT 0,"
        "updated_utc_ms INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(role,quest_id));"
        "CREATE TABLE IF NOT EXISTS native_equipment_any("
        "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
        "slot INTEGER NOT NULL CHECK(slot BETWEEN 1 AND 32767),"
        "template_id INTEGER NOT NULL CHECK(template_id BETWEEN 1 AND 4294967295),"
        "data INTEGER NOT NULL DEFAULT 0,"
        "durability INTEGER NOT NULL DEFAULT 0,"
        "revision INTEGER NOT NULL DEFAULT 1,"
        "PRIMARY KEY(role,slot));"
        "CREATE TABLE IF NOT EXISTS native_expert_job("
        "role INTEGER PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,"
        "job INTEGER NOT NULL DEFAULT 0,"
        "level INTEGER NOT NULL DEFAULT 1,"
        "exp INTEGER NOT NULL DEFAULT 0,"
        "giveup_count INTEGER NOT NULL DEFAULT 0,"
        "shop_level INTEGER NOT NULL DEFAULT 1,"
        "shop_endurance INTEGER NOT NULL DEFAULT 100,"
        "recipes_csv TEXT NOT NULL DEFAULT '',"
        "rarity_csv TEXT NOT NULL DEFAULT '');"
        "CREATE TABLE IF NOT EXISTS native_buffs("
        "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
        "buff_index INTEGER NOT NULL,"
        "param0 INTEGER NOT NULL DEFAULT 0,"
        "param1 INTEGER NOT NULL DEFAULT 0,"
        "overlap INTEGER NOT NULL DEFAULT 1,"
        "expire_unix INTEGER NOT NULL DEFAULT 0,"
        "source TEXT NOT NULL DEFAULT '',"
        "PRIMARY KEY(role,buff_index));"
        "CREATE TABLE IF NOT EXISTS native_character_u16_options("
        "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
        "opt_group INTEGER NOT NULL CHECK(typeof(opt_group)='integer' AND opt_group BETWEEN 3 AND 25),"
        "\"index\" INTEGER NOT NULL CHECK(typeof(\"index\")='integer' AND \"index\" BETWEEN 0 AND 172),"
        "value INTEGER NOT NULL CHECK(typeof(value)='integer' AND value BETWEEN 0 AND 65535),"
        "revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),"
        "PRIMARY KEY(role,opt_group,\"index\"));"
        "CREATE TABLE IF NOT EXISTS native_buff_swap("
        "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
        "skill_id INTEGER NOT NULL,"
        "slot INTEGER NOT NULL,"
        "template_id INTEGER NOT NULL,"
        "extra_data INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(role,skill_id,slot));"
        "CREATE TABLE IF NOT EXISTS native_guilds("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "name TEXT NOT NULL UNIQUE COLLATE NOCASE,"
        "level INTEGER NOT NULL DEFAULT 1,"
        "sub_level INTEGER NOT NULL DEFAULT 0,"
        "exp INTEGER NOT NULL DEFAULT 0,"
        "exp_max INTEGER NOT NULL DEFAULT 1000,"
        "fund INTEGER NOT NULL DEFAULT 0,"
        "mileage INTEGER NOT NULL DEFAULT 0,"
        "mark INTEGER NOT NULL DEFAULT 0,"
        "notice TEXT NOT NULL DEFAULT '',"
        "promote_msg TEXT NOT NULL DEFAULT '',"
        "master_char_id INTEGER NOT NULL,"
        "master_name TEXT NOT NULL DEFAULT '',"
        "join_mode INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS native_guild_members("
        "guild_id INTEGER NOT NULL REFERENCES native_guilds(id) ON DELETE CASCADE,"
        "account_id INTEGER NOT NULL,"
        "character_id INTEGER NOT NULL UNIQUE REFERENCES characters(id) ON DELETE CASCADE,"
        "char_name TEXT NOT NULL,"
        "job INTEGER NOT NULL DEFAULT 0,"
        "level INTEGER NOT NULL DEFAULT 1,"
        "grade INTEGER NOT NULL DEFAULT 2,"
        "memo TEXT NOT NULL DEFAULT '',"
        "coin INTEGER NOT NULL DEFAULT 0,"
        "attendance_day INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(guild_id,character_id));"
        "CREATE TABLE IF NOT EXISTS native_guild_contents("
        "guild_id INTEGER NOT NULL REFERENCES native_guilds(id) ON DELETE CASCADE,"
        "content_type INTEGER NOT NULL,"
        "content_id INTEGER NOT NULL,"
        "flag INTEGER NOT NULL DEFAULT 1,"
        "expire_unix INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(guild_id,content_type,content_id));"
        "CREATE TABLE IF NOT EXISTS native_guild_board("
        "post_id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "guild_id INTEGER NOT NULL REFERENCES native_guilds(id) ON DELETE CASCADE,"
        "author_char_id INTEGER NOT NULL,"
        "author_name TEXT NOT NULL,"
        "message TEXT NOT NULL,"
        "created_utc_ms INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS native_guild_cargo("
        "guild_id INTEGER NOT NULL REFERENCES native_guilds(id) ON DELETE CASCADE,"
        "slot INTEGER NOT NULL,"
        "template_id INTEGER NOT NULL,"
        "data INTEGER NOT NULL DEFAULT 0,"
        "durability INTEGER NOT NULL DEFAULT 0,"
        "revision INTEGER NOT NULL DEFAULT 1,"
        "PRIMARY KEY(guild_id,slot));"
        "CREATE TABLE IF NOT EXISTS native_events("
        "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
        "event_id INTEGER NOT NULL,"
        "state_json TEXT NOT NULL DEFAULT '{}',"
        "updated_utc_ms INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(role,event_id));"
        "CREATE TABLE IF NOT EXISTS native_event_claims("
        "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
        "event_id INTEGER NOT NULL,"
        "reward_idx INTEGER NOT NULL,"
        "claimed_utc_ms INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(role,event_id,reward_idx));"
        "CREATE TABLE IF NOT EXISTS native_titlebook("
        "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
        "quest_id INTEGER NOT NULL,"
        "tab_idx INTEGER NOT NULL DEFAULT 0,"
        "slot_idx INTEGER NOT NULL DEFAULT 0,"
        "item_id INTEGER NOT NULL DEFAULT 0,"
        "upgrade INTEGER NOT NULL DEFAULT 0,"
        "completed INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(role,quest_id));"
        "CREATE TABLE IF NOT EXISTS native_seen_cinematics("
        "account INTEGER NOT NULL REFERENCES accounts(id),"
        "cinematic_id INTEGER NOT NULL,"
        "PRIMARY KEY(account,cinematic_id));"
        "CREATE TABLE IF NOT EXISTS native_story_digest("
        "role INTEGER NOT NULL PRIMARY KEY REFERENCES characters(id),"
        "seen_level INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE IF NOT EXISTS native_quest_alarms("
        "role INTEGER NOT NULL PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,"
        "alarms_csv TEXT NOT NULL DEFAULT '');"
    );
    {
        bool has_cera = false, has_mileage = false;
        Statement ti(db_, "PRAGMA table_info(native_character_profile)");
        while (ti.next()) {
            const auto col = ti.str(1);
            if (col == "cera") has_cera = true;
            else if (col == "mileage") has_mileage = true;
        }
        if (!has_cera) {
            exec(db_, "ALTER TABLE native_character_profile ADD COLUMN cera INTEGER NOT NULL DEFAULT 0;");
        }
        if (!has_mileage) {
            exec(db_, "ALTER TABLE native_character_profile ADD COLUMN mileage INTEGER NOT NULL DEFAULT 10000;");
        }
    }
    exec(db_,
        "CREATE TABLE IF NOT EXISTS native_shop_limits("
        "account_id INTEGER NOT NULL,"
        "role_id INTEGER NOT NULL,"
        "scope INTEGER NOT NULL,"
        "goods_no INTEGER NOT NULL,"
        "bought_count INTEGER NOT NULL,"
        "updated_utc_ms INTEGER NOT NULL,"
        "PRIMARY KEY(account_id,role_id,scope,goods_no));"
        "CREATE TABLE IF NOT EXISTS native_avatar_inventory("
        "account_id INTEGER NOT NULL,"
        "role_id INTEGER NOT NULL,"
        "slot INTEGER NOT NULL,"
        "template_id INTEGER NOT NULL,"
        "option_val INTEGER NOT NULL DEFAULT 0,"
        "expire_unix INTEGER NOT NULL DEFAULT 0,"
        "revision INTEGER NOT NULL DEFAULT 1,"
        "PRIMARY KEY(account_id,role_id,slot));"
        "CREATE TABLE IF NOT EXISTS native_worn_avatars("
        "account_id INTEGER NOT NULL,"
        "role_id INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
        "slot INTEGER NOT NULL CHECK(slot BETWEEN 0 AND 49),"
        "template_id INTEGER NOT NULL CHECK(template_id BETWEEN 1 AND 4294967295),"
        "option_val INTEGER NOT NULL DEFAULT 0,"
        "expire_unix INTEGER NOT NULL DEFAULT 0,"
        "revision INTEGER NOT NULL DEFAULT 1,"
        "PRIMARY KEY(account_id,role_id,slot));"
        "CREATE TABLE IF NOT EXISTS native_adventure_profile("
        "account_id INTEGER PRIMARY KEY,"
        "club_name TEXT NOT NULL,"
        "created_date INTEGER NOT NULL,"
        "club_level INTEGER NOT NULL,"
        "club_exp INTEGER NOT NULL,"
        "growth_capsule_exp INTEGER NOT NULL,"
        "growth_capsule_claimed INTEGER NOT NULL,"
        "shop0_pts INTEGER NOT NULL,"
        "shop0_exp INTEGER NOT NULL,"
        "shop1_pts INTEGER NOT NULL,"
        "shop1_exp INTEGER NOT NULL,"
        "shop2_pts INTEGER NOT NULL,"
        "shop2_exp INTEGER NOT NULL,"
        "shop3_pts INTEGER NOT NULL,"
        "shop3_exp INTEGER NOT NULL,"
        "shop4_pts INTEGER NOT NULL,"
        "shop4_exp INTEGER NOT NULL,"
        "honor_rank_id INTEGER NOT NULL,"
        "emblem_frame INTEGER NOT NULL,"
        "emblem_type INTEGER NOT NULL,"
        "main_challenge_id INTEGER NOT NULL,"
        "main_challenge_extra INTEGER NOT NULL,"
        "optimal_clears INTEGER NOT NULL,"
        "consecutive_days INTEGER NOT NULL,"
        "weekly_config_hex TEXT NOT NULL,"
        "squad_blob_hex TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS native_adventure_shop_buys("
        "account_id INTEGER NOT NULL,"
        "item_id INTEGER NOT NULL,"
        "bought_count INTEGER NOT NULL,"
        "PRIMARY KEY(account_id,item_id));"
        "CREATE TABLE IF NOT EXISTS native_adventure_collection("
        "account_id INTEGER NOT NULL,"
        "group_id INTEGER NOT NULL,"
        "slot_idx INTEGER NOT NULL,"
        "char_id INTEGER NOT NULL,"
        "PRIMARY KEY(account_id,group_id,slot_idx));"
        "CREATE TABLE IF NOT EXISTS native_adventure_achievements("
        "account_id INTEGER NOT NULL,"
        "kind INTEGER NOT NULL,"
        "ach_id INTEGER NOT NULL,"
        "tier INTEGER NOT NULL,"
        "value INTEGER NOT NULL,"
        "f2 INTEGER NOT NULL,"
        "f3 INTEGER NOT NULL,"
        "f4 INTEGER NOT NULL,"
        "PRIMARY KEY(account_id,kind,ach_id));"
        "CREATE TABLE IF NOT EXISTS native_account_char_slots("
        "account_id INTEGER PRIMARY KEY,"
        "slot_limit INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS native_account_contracts("
        "account INTEGER NOT NULL,"
        "contract_type INTEGER NOT NULL,"
        "expire_unix INTEGER NOT NULL,"
        "updated_utc_ms INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(account,contract_type));"
        "CREATE TABLE IF NOT EXISTS native_dungeon_records("
        "role INTEGER NOT NULL,"
        "dungeon_id INTEGER NOT NULL,"
        "difficulty INTEGER NOT NULL,"
        "best_ms INTEGER NOT NULL,"
        "best_grade INTEGER NOT NULL DEFAULT 8,"
        "best_rank_pct INTEGER NOT NULL DEFAULT 0,"
        "best_score INTEGER NOT NULL DEFAULT 0,"
        "clear_count INTEGER NOT NULL DEFAULT 0,"
        "updated_utc_ms INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(role,dungeon_id,difficulty));"
        "CREATE TABLE IF NOT EXISTS native_creature_inventory("
        "account_id INTEGER NOT NULL,"
        "role_id INTEGER NOT NULL,"
        "slot INTEGER NOT NULL,"
        "template_id INTEGER NOT NULL,"
        "nickname TEXT NOT NULL DEFAULT '',"
        "hunger INTEGER NOT NULL DEFAULT 100,"
        "level INTEGER NOT NULL DEFAULT 1,"
        "exp INTEGER NOT NULL DEFAULT 0,"
        "artifact_red INTEGER NOT NULL DEFAULT 0,"
        "artifact_blue INTEGER NOT NULL DEFAULT 0,"
        "artifact_green INTEGER NOT NULL DEFAULT 0,"
        "revision INTEGER NOT NULL DEFAULT 1,"
        "PRIMARY KEY(account_id,role_id,slot));"
        "CREATE TABLE IF NOT EXISTS native_worn_creatures("
        "account_id INTEGER NOT NULL,"
        "role_id INTEGER NOT NULL,"
        "slot INTEGER NOT NULL,"
        "template_id INTEGER NOT NULL,"
        "nickname TEXT NOT NULL DEFAULT '',"
        "hunger INTEGER NOT NULL DEFAULT 100,"
        "level INTEGER NOT NULL DEFAULT 1,"
        "exp INTEGER NOT NULL DEFAULT 0,"
        "artifact_red INTEGER NOT NULL DEFAULT 0,"
        "artifact_blue INTEGER NOT NULL DEFAULT 0,"
        "artifact_green INTEGER NOT NULL DEFAULT 0,"
        "revision INTEGER NOT NULL DEFAULT 1,"
        "PRIMARY KEY(account_id,role_id,slot));"
        "CREATE TABLE IF NOT EXISTS native_personal_safe("
        "role_id INTEGER NOT NULL,"
        "slot INTEGER NOT NULL,"
        "template_id INTEGER NOT NULL,"
        "data INTEGER NOT NULL DEFAULT 0,"
        "durability INTEGER NOT NULL DEFAULT 0,"
        "revision INTEGER NOT NULL DEFAULT 1,"
        "PRIMARY KEY(role_id,slot));"
        "CREATE TABLE IF NOT EXISTS native_account_vault("
        "account_id INTEGER NOT NULL,"
        "slot INTEGER NOT NULL,"
        "template_id INTEGER NOT NULL,"
        "data INTEGER NOT NULL DEFAULT 0,"
        "durability INTEGER NOT NULL DEFAULT 0,"
        "revision INTEGER NOT NULL DEFAULT 1,"
        "PRIMARY KEY(account_id,slot));"
    );
    auto has_col = [&](const char* table, const char* col) -> bool {
        const std::string sql = std::string("PRAGMA table_info(") + table + ")";
        Statement ti(db_, sql.c_str());
        while (ti.next()) {
            if (ti.str(1) == col) return true;
        }
        return false;
    };
    if (!has_col("native_adventure_shop_buys", "ym")) {
        exec(db_, "ALTER TABLE native_adventure_shop_buys ADD COLUMN ym INTEGER NOT NULL DEFAULT 0;");
    }
    if (!has_col("native_adventure_profile", "last_login_day")) {
        exec(db_, "ALTER TABLE native_adventure_profile ADD COLUMN last_login_day INTEGER NOT NULL DEFAULT 0;");
    }
    tx.commit();
}

std::optional<NativePosition> Store::native_position(std::int64_t account,std::int64_t role) {
    const std::scoped_lock lock(mu_);
    Statement q(db_,"SELECT p.town,p.area,p.x,p.y,p.revision FROM native_positions p JOIN characters c ON c.id=p.role WHERE c.account=? AND c.id=?");
    q.number(1,account);q.number(2,role);
    if(!q.next())return {};
    return NativePosition{static_cast<int>(q.number(0)),static_cast<int>(q.number(1)),static_cast<int>(q.number(2)),static_cast<int>(q.number(3)),q.number(4)};
}

NativePosition Store::save_native_position(std::int64_t account,std::int64_t role,int town,int area,int x,int y) {
    if(town<1||town>65535||area<0||area>65535||x<0||x>4096||y<0||y>4096)
        throw std::runtime_error("native position bounds");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if(!get_role(db_,account,role))throw std::runtime_error("native role ownership");
    Statement q(db_,"INSERT INTO native_positions(role,town,area,x,y,revision) VALUES(?,?,?,?,?,1) ON CONFLICT(role) DO UPDATE SET town=excluded.town,area=excluded.area,x=excluded.x,y=excluded.y,revision=native_positions.revision+1");
    q.number(1,role);q.number(2,town);q.number(3,area);q.number(4,x);q.number(5,y);q.write();
    Statement legacy(db_,"UPDATE characters SET x=?,y=? WHERE id=? AND account=?");
    legacy.number(1,x);legacy.number(2,y);legacy.number(3,role);legacy.number(4,account);legacy.write();
    Statement rev(db_,"SELECT revision FROM native_positions WHERE role=?");rev.number(1,role);
    if(!rev.next())throw std::runtime_error("missing native position");
    NativePosition result{town,area,x,y,rev.number(0)};
    tx.commit();return result;
}

void Store::save_tutorial(std::int64_t account,std::int64_t role,unsigned index,bool completed){
    if(index>=101)throw std::runtime_error("native tutorial index");
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    if(!get_role(db_,account,role))throw std::runtime_error("tutorial role ownership");
    Statement q(db_,"INSERT INTO native_tutorials(role,guide_index,completed) VALUES(?,?,?) ON CONFLICT(role,guide_index) DO UPDATE SET completed=excluded.completed");
    q.number(1,role);q.number(2,index);q.number(3,completed?1:0);q.write();tx.commit();
}
std::vector<unsigned> Store::completed_tutorials(std::int64_t account,std::int64_t role){
    const std::scoped_lock lock(mu_);
    if(!get_role(db_,account,role))throw std::runtime_error("tutorial role ownership");
    Statement q(db_,"SELECT guide_index FROM native_tutorials WHERE role=? AND completed=1 ORDER BY guide_index");q.number(1,role);
    std::vector<unsigned> out;while(q.next())out.push_back(static_cast<unsigned>(q.number(0)));return out;
}

std::optional<NativeAccountOption> Store::native_account_option198(std::int64_t account){
    for(const auto& option:native_account_u16_options(account))
        if(option.index==198)return NativeAccountOption{option.value,option.revision};
    return {};
}
NativeAccountOption Store::save_native_account_option198(std::int64_t account,int value){
    for(const auto& option:save_native_account_u16_options(account,{{198,value}}))
        if(option.index==198)return NativeAccountOption{option.value,option.revision};
    throw std::runtime_error("native option198 save missing row");
}
std::vector<NativeU16Option> Store::native_account_u16_options(std::int64_t account){
    const std::scoped_lock lock(mu_);require_account(db_,account);
    return read_u16_options(db_,account);
}
std::vector<NativeU16Option> Store::save_native_account_u16_options(
    std::int64_t account,const std::vector<std::pair<unsigned,int>>& values){
    if(values.empty()||values.size()>285)throw std::runtime_error("native u16 option batch size");
    std::array<bool,286> seen{};
    for(const auto& [index,value]:values){
        validate_u16_value(index,value);
        if(seen[index])throw std::runtime_error("duplicate native u16 option index");
        seen[index]=true;
    }
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    require_account(db_,account);
    for(const auto& [index,value]:values){
        Statement q(db_,"INSERT INTO native_account_u16_options(account,\"index\",value,revision) VALUES(?,?,?,1) "
                        "ON CONFLICT(account,\"index\") DO UPDATE SET value=excluded.value,revision=native_account_u16_options.revision+1 "
                        "WHERE native_account_u16_options.value!=excluded.value");
        q.number(1,account);q.number(2,index);q.number(3,value);q.write();
        if(index==198){
            Statement mirror(db_,"INSERT INTO native_account_options(account,option198,revision) "
                                 "SELECT account,value,revision FROM native_account_u16_options WHERE account=? AND \"index\"=198 "
                                 "ON CONFLICT(account) DO UPDATE SET option198=excluded.option198,revision=excluded.revision");
            mirror.number(1,account);mirror.write();
        }
    }
    const auto out=read_u16_options(db_,account);
    tx.commit();return out;
}
std::vector<NativeCharacterU16Option> Store::native_character_u16_options(
    std::int64_t account,std::int64_t role){
    const std::scoped_lock lock(mu_);
    if(account<=0||role<=0||!get_role(db_,account,role))
        throw std::runtime_error("native character option role ownership");
    Statement q(db_,"SELECT opt_group,\"index\",value,revision FROM native_character_u16_options "
                    "WHERE role=? ORDER BY opt_group,\"index\"");
    q.number(1,role);
    std::vector<NativeCharacterU16Option> out;
    while(q.next()){
        const auto grp=q.number(0),idx=q.number(1),val=q.number(2),rev=q.number(3);
        const auto cap=dfo115::native_options_save::character_group_capacity(static_cast<std::uint8_t>(grp));
        if(grp<3||grp>25||cap==0||idx<0||idx>=cap||val<0||val>65535||rev<1)
            throw std::runtime_error("invalid stored native character u16 option");
        out.push_back({static_cast<unsigned>(grp),static_cast<unsigned>(idx),
                       static_cast<int>(val),static_cast<int>(rev)});
    }
    return out;
}
std::vector<NativeCharacterU16Option> Store::save_native_character_u16_options(
    std::int64_t account,std::int64_t role,unsigned group,
    const std::vector<std::pair<unsigned,int>>& values){
    const auto cap=group<=255?dfo115::native_options_save::character_group_capacity(static_cast<std::uint8_t>(group)):std::uint16_t{0};
    if(cap==0||values.empty()||values.size()>cap)
        throw std::runtime_error("native character u16 option group or batch size");
    std::array<bool,173> seen{};
    for(const auto& [index,value]:values){
        if(index>=cap||value<0||value>65535||seen[index])
            throw std::runtime_error("unsupported or duplicate native character u16 option");
        seen[index]=true;
    }
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    if(account<=0||role<=0||!get_role(db_,account,role))
        throw std::runtime_error("native character option role ownership");
    for(const auto& [index,value]:values){
        Statement q(db_,"INSERT INTO native_character_u16_options(role,opt_group,\"index\",value,revision) VALUES(?,?,?,?,1) "
                        "ON CONFLICT(role,opt_group,\"index\") DO UPDATE SET value=excluded.value,"
                        "revision=native_character_u16_options.revision+1 "
                        "WHERE native_character_u16_options.value!=excluded.value");
        q.number(1,role);q.number(2,group);q.number(3,index);q.number(4,value);q.write();
    }
    Statement rq(db_,"SELECT opt_group,\"index\",value,revision FROM native_character_u16_options "
                     "WHERE role=? ORDER BY opt_group,\"index\"");
    rq.number(1,role);
    std::vector<NativeCharacterU16Option> out;
    while(rq.next()){
        const auto grp=rq.number(0),idx=rq.number(1),val=rq.number(2),rev=rq.number(3);
        out.push_back({static_cast<unsigned>(grp),static_cast<unsigned>(idx),
                       static_cast<int>(val),static_cast<int>(rev)});
    }
    tx.commit();return out;
}
std::vector<NativeInventoryItem> Store::native_inventory(std::int64_t account,std::int64_t role){
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    if(account<=0||role<=0||!get_role(db_,account,role))throw std::runtime_error("native inventory role ownership");
    Statement q(db_,"SELECT slot,template_id,data,durability,revision FROM native_inventory WHERE role=? ORDER BY slot");q.number(1,role);
    std::vector<NativeInventoryItem> out;while(q.next())out.push_back(read_inventory_item(q));
    tx.commit();return out;
}
NativeInventoryItem Store::put_native_inventory(std::int64_t account,std::int64_t role,
    std::int64_t slot,std::int64_t template_id,std::int64_t data,std::int64_t durability){
    validate_inventory_fields(slot,template_id,data,durability);
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    if(account<=0||role<=0||!get_role(db_,account,role))throw std::runtime_error("native inventory role ownership");
    Statement q(db_,"INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,1) "
                    "ON CONFLICT(role,slot) DO UPDATE SET template_id=excluded.template_id,data=excluded.data,durability=excluded.durability,revision=native_inventory.revision+1 "
                    "WHERE native_inventory.template_id!=excluded.template_id OR native_inventory.data!=excluded.data OR native_inventory.durability!=excluded.durability");
    q.number(1,role);q.number(2,slot);q.number(3,template_id);q.number(4,data);q.number(5,durability);q.write();
    Statement result(db_,"SELECT slot,template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");result.number(1,role);result.number(2,slot);
    if(!result.next())throw std::runtime_error("native inventory save missing row");
    const auto out=read_inventory_item(result);tx.commit();return out;
}
NativeInventoryItem Store::move_native_inventory(std::int64_t account,std::int64_t role,
    std::int64_t source,std::int64_t destination){
    // Fixed initial unlocked consumable page. Expanded/locked slots and other
    // page types are not modeled or inferred from numeric item fields.
    if(source<65||source>104||destination<65||destination>104||source==destination)
        throw NativeInventoryMoveRejected("native inventory move unsupported slot or same slot");
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    if(account<=0||role<=0||!get_role(db_,account,role))throw NativeInventoryMoveRejected("native inventory move role ownership");
    NativeInventoryItem item{};
    {
        Statement from(db_,"SELECT slot,template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");
        from.number(1,role);from.number(2,source);
        if(!from.next())throw NativeInventoryMoveRejected("native inventory move source missing");
        item=read_inventory_item(from);
    }
    if(item.template_id!=1000||item.data<1||item.data>1000||item.durability!=0)
        throw NativeInventoryMoveRejected("native inventory move nonbaseline item");
    if(item.revision==std::numeric_limits<std::int64_t>::max())throw std::runtime_error("native inventory revision exhausted");
    {
        Statement target(db_,"SELECT 1 FROM native_inventory WHERE role=? AND slot=?");target.number(1,role);target.number(2,destination);
        if(target.next())throw NativeInventoryMoveRejected("native inventory move destination occupied");
    }
    Statement move(db_,"UPDATE native_inventory SET slot=?,revision=revision+1 WHERE role=? AND slot=? AND revision=?");
    move.number(1,destination);move.number(2,role);move.number(3,source);move.number(4,item.revision);move.write();
    if(sqlite3_changes(db_)!=1)throw std::runtime_error("native inventory move changed unexpected row count");
    NativeInventoryItem out{};
    {
        Statement result(db_,"SELECT slot,template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");result.number(1,role);result.number(2,destination);
        if(!result.next())throw std::runtime_error("native inventory move result missing");
        out=read_inventory_item(result);
    }
    if(out.slot!=destination||out.template_id!=item.template_id||out.data!=item.data||out.durability!=item.durability||out.revision!=item.revision+1)
        throw std::runtime_error("native inventory move postcondition failed");
    tx.commit();return out;
}
std::vector<NativeInventoryItem> Store::equipment(std::int64_t account,std::int64_t role){
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    if(one(db_,"PRAGMA user_version")<7)throw std::runtime_error("equipment schema7 migration required");
    if(account<=0||role<=0||!get_role(db_,account,role))throw NativeEquipmentRejected("equipment role ownership");
    Statement q(db_,"SELECT slot,template_id,data,durability,revision FROM native_equipment WHERE role=? ORDER BY slot");q.number(1,role);
    std::vector<NativeInventoryItem> out;
    while(q.next()){
        auto item=read_inventory_item(q);
        if(item.slot!=14||item.template_id!=10400||item.data!=0||item.durability<1||item.durability>60)
            throw std::runtime_error("invalid stored baseline equipment");
        out.push_back(item);
    }
    tx.commit();return out;
}
NativeInventoryItem Store::equip_native_coat(std::int64_t account,std::int64_t role,std::int64_t bag_slot){
    const std::scoped_lock lock(mu_);return transfer_coat(db_,account,role,bag_slot,true);
}
NativeInventoryItem Store::unequip_native_coat(std::int64_t account,std::int64_t role,std::int64_t bag_slot){
    const std::scoped_lock lock(mu_);return transfer_coat(db_,account,role,bag_slot,false);
}
// The completed solo replay initializes a fresh actor on a new town login.
// This is a local lifecycle policy, not a claim of a per-hit damage message.
// Keep the sealed dungeon result and the new actor's starting state separate.
std::optional<NativeVitals> Store::enter_replay_town(std::int64_t account,std::int64_t role,
                                                     const NativeBirth& selected){
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if(role!=1||selected.stage!=NativeBirth::Stage::Completed||selected.revision<2||
       replay_owner(db_,account,role)!=selected||
       selected.clear_event_id!="clear-7115-"+selected.attempt_id)
        throw BattleRejected("town replay not completed");
    const auto attempt=selected.revision-1;
    // Historical saves lacking a sealed result are not eligible for a refill.
    if(one(db_,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name IN("
               "'replay_7115_result_vitals','replay_7115_vital_events','replay_7115_xp')")!=3||
       xp7115::replay_level(replay_total(db_,role))!=2)return {};
    if(one(db_,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name='replay_7115_town_entry'")){
        Statement prior(db_,"SELECT 1 FROM replay_7115_town_entry WHERE role=? AND attempt=?");
        prior.number(1,role);prior.number(2,attempt);
        if(prior.next())return {};
    }
    auto v=read_vitals(db_,role);
    if(!v||v->ruleset!="r41-lv2-coat-7115"||v->hp_max!=1532||v->mp_max!=1319||v->hp==0)return {};
    if(const auto pending=read_recovery(db_,role);pending&&pending->total!=pending->applied)return {};
    {
        Statement gear(db_,"SELECT slot,template_id,data,durability FROM native_equipment WHERE role=?");
        gear.number(1,role);
        if(!gear.next()||gear.number(0)!=14||gear.number(1)!=10400||gear.number(2)!=0||
           gear.number(3)!=60||gear.next())return {};
    }
    {
        // Both the settlement and the most recent server event must agree
        // with the current revision. Never erase an intervening action.
        Statement q(db_,"SELECT e.revision,r.hp,r.mp FROM replay_7115_result_vitals r "
            "JOIN native_positions p ON p.role=r.role AND p.town=38 AND p.area=0 "
            "JOIN replay_7115_vital_events e ON e.role=r.role AND e.attempt=r.attempt "
            "AND e.room=r.room AND e.ms=r.ms AND e.hp=r.hp AND e.mp=r.mp "
            "WHERE r.role=? AND r.attempt=? AND r.room=3 AND r.pending_heal=0 "
            "AND e.kind='result_vitals' AND e.outcome='applied' AND e.id=("
            "SELECT MAX(id) FROM replay_7115_vital_events WHERE role=r.role)");
        q.number(1,role);q.number(2,attempt);
        if(!q.next()||q.number(0)!=v->revision||q.number(1)!=v->hp||q.number(2)!=v->mp||q.next())return {};
    }
    const auto old=*v;
    if(old.hp!=old.hp_max||old.mp!=old.mp_max){
        v->hp=v->hp_max;v->mp=v->mp_max;v->revision=next_revision(old.revision);
        Statement u(db_,"UPDATE native_vitals SET hp=hp_max,mp=mp_max,revision=? WHERE role=? AND revision=?");
        u.number(1,v->revision);u.number(2,role);u.number(3,old.revision);u.write();changed_one(db_);
    }
    exec(db_,"CREATE TABLE IF NOT EXISTS replay_7115_town_entry("
        "role INTEGER NOT NULL,attempt INTEGER NOT NULL,revision_before INTEGER NOT NULL,"
        "hp_before INTEGER NOT NULL,mp_before INTEGER NOT NULL,revision_after INTEGER NOT NULL,"
        "hp INTEGER NOT NULL,mp INTEGER NOT NULL,PRIMARY KEY(role,attempt),"
        "FOREIGN KEY(role,attempt) REFERENCES replay_7115_result_vitals(role,attempt),"
        "CHECK(hp_before>0 AND mp_before>=0 AND hp>=hp_before AND mp>=mp_before),"
        "CHECK(revision_after=revision_before+(hp!=hp_before OR mp!=mp_before)))");
    Statement receipt(db_,"INSERT INTO replay_7115_town_entry("
        "role,attempt,revision_before,hp_before,mp_before,revision_after,hp,mp) VALUES(?,?,?,?,?,?,?,?)");
    receipt.number(1,role);receipt.number(2,attempt);receipt.number(3,old.revision);
    receipt.number(4,old.hp);receipt.number(5,old.mp);receipt.number(6,v->revision);
    receipt.number(7,v->hp);receipt.number(8,v->mp);receipt.write();changed_one(db_);
    if(read_vitals(db_,role)!=v)throw BattleRejected("town entry postcondition");
    tx.commit();return v;
}

std::optional<NativeVitals> Store::native_vitals(std::int64_t account,std::int64_t role){
    const std::scoped_lock lock(mu_);Transaction tx(db_);recovery_owned(db_,account,role);
    const auto out=read_vitals(db_,role);tx.commit();return out;
}
NativeVitals Store::initialize_native_vitals_if_missing(std::int64_t account,std::int64_t role,const TrustedBaselineVitals& b){
    if(b.hp_max<=0||b.mp_max<=0||b.hp<0||b.hp>b.hp_max||b.mp<0||b.mp>b.mp_max||!safe_label(b.ruleset))
        throw NativeConsumableRejected("invalid trusted baseline");
    const std::scoped_lock lock(mu_);Transaction tx(db_);recovery_owned(db_,account,role);
    if(const auto v=read_vitals(db_,role)){
        if(v->hp_max!=b.hp_max||v->mp_max!=b.mp_max||v->ruleset!=b.ruleset)throw NativeConsumableRejected("baseline ruleset or maxima changed");
        tx.commit();return *v;
    }
    Statement q(db_,"INSERT INTO native_vitals(role,hp,hp_max,mp,mp_max,ruleset,revision,last_utc_ms) VALUES(?,?,?,?,?,?,1,0)");
    q.number(1,role);q.number(2,b.hp);q.number(3,b.hp_max);q.number(4,b.mp);q.number(5,b.mp_max);q.str(6,b.ruleset);q.write();changed_one(db_);
    NativeVitals out{b.hp,b.hp_max,b.mp,b.mp_max,1,b.ruleset};
    if(read_vitals(db_,role)!=std::optional<NativeVitals>(out))throw std::runtime_error("vitals initialization postcondition");
    tx.commit();return out;
}
NativeVitals Store::refresh_native_recovery(std::int64_t account,std::int64_t role,std::int64_t now){
    const std::scoped_lock lock(mu_);Transaction tx(db_);recovery_owned(db_,account,role);
    const auto out=refresh_recovery(db_,role,now);tx.commit();return out;
}

namespace {
using I64=std::int64_t;
struct RoomClock {
    I64 attempt{},room{},seq{},ms{},hp_rem{},mp_rem{};
    ReplayRates rates{};
    bool operator==(const RoomClock&)const=default;
};
constexpr I64 minute_ms=60000;
std::optional<RoomClock> read_battle_clock(sqlite3* db,I64 id){
    Statement s(db,"SELECT attempt,room,seq,ms,hp_rem,mp_rem,hp_rate,mp_rate,mp_tenth "
                   "FROM replay_7115_combat WHERE role=?");
    s.number(1,id);
    if(!s.next())return {};
    RoomClock c{s.number(0),s.number(1),s.number(2),s.number(3),
        s.number(4),s.number(5),{s.number(6),s.number(7),s.number(8)}};
    if(c.attempt<=0||c.room<0||c.room>3||c.seq<0||c.ms<0||c.hp_rem<0||c.hp_rem>=minute_ms||
       c.mp_rem<0||c.rates.mp_tenth<0||c.rates.mp_tenth>9||
       c.mp_rem>=minute_ms*(c.rates.mp_tenth?10:1)||s.next())throw std::runtime_error("invalid persisted combat clock");
    return c;
}
// The remainder is measured in points * milliseconds per minute. Never bank
// unused recovery at cap. Maxima have been checked against the fixture first.
void recover_points(I64& value,I64 limit,I64& rem,I64 per_min,I64 elapsed,I64 scale=1){
    const auto missing=limit-value;
    if(missing==0){rem=0;return;}
    if(per_min==0)return;
    const auto denominator=minute_ms*scale;
    const auto to_cap=missing*denominator-rem;
    if(elapsed>=(to_cap+per_min-1)/per_min){value=limit;rem=0;return;}
    const auto earned=elapsed*per_min+rem;
    value+=earned/denominator;rem=earned%denominator;
}
}
BattleResult Store::step_battle(I64 account,I64 role,const NativeBirth& attempt,
                               unsigned room,ReplayRates rates,ReplayBattle op,I64 now,const ReplayActorStart* start){
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    const auto out=step_battle_locked(account,role,attempt,room,rates,op,now,nullptr,start);
    tx.commit();
    return out;
}
BattleResult Store::step_battle_locked(I64 account,I64 role,const NativeBirth& attempt,
                               unsigned room,ReplayRates rates,ReplayBattle op,I64 now,const ReplayFinal* end,
                               const ReplayActorStart* start,BattleEntry entry){
    using K=ReplayBattle::Kind;
    namespace events=dfo115::room_events;
    if(end&&(op.kind!=K::Tick||room!=3||end->attempt_revision!=attempt.revision||
             end->hp<=0||end->hp>1532||end->mp<0||end->mp>1319||
             rates!=ReplayRates{0,events::coated_lv2_mp_per_min,0}))
        throw BattleRejected("invalid final measurement");
    const bool ghost=op.kind==K::Ghost;
    const bool upper=op.kind==K::Upper;
    const bool action=op.kind==K::Hit||op.kind==K::Cast||ghost;
    if((ghost&&op.points!=events::ghost_cost)||
       ((ghost||upper)&&rates!=ReplayRates{0,events::coated_lv2_mp_per_min,0})||
       ((op.source!=0||op.ordinal!=0)&&
        (op.kind!=K::Hit||op.source<0||op.source>65535||op.ordinal<=0)))
        throw BattleRejected("invalid battle source or skill");
    const bool check_hp=op.kind==K::MapHP;
    if((!action&&!check_hp&&!upper&&op.kind!=K::Tick&&op.kind!=K::Enter)||now<0||room>3||
       (check_hp&&(op.sequence!=0||op.points<=0||room>=3||rates.hp_per_min!=0))||
       rates.mp_tenth<0||rates.mp_tenth>9||rates.hp_per_min<0||rates.mp_per_min<0||rates.hp_per_min>1000000||rates.mp_per_min>1000000||
       (action?(op.sequence<=0||op.points<=0):(!check_hp&&(op.sequence!=0||op.points!=0))))
        throw BattleRejected("invalid battle parameters");
    if(role!=1||attempt.stage!=NativeBirth::Stage::Begun||attempt.route!=7115||
       replay_owner(db_,account,role)!=attempt||xp7115::replay_level(replay_total(db_,role))!=2)
        throw BattleRejected("inactive battle");
    const auto before=read_vitals(db_,role);
    if(!before||before->ruleset!="r41-lv2-coat-7115"||before->hp_max!=1532||before->mp_max!=1319||
       (op.kind==K::Cast&&op.points>before->mp_max)||(op.kind==K::Hit&&op.points>before->hp_max))
        throw BattleRejected("unsupported profile or amount");
    {
        Statement gear(db_,"SELECT slot,template_id,data,durability FROM native_equipment WHERE role=?");
        gear.number(1,role);
        if(!gear.next()||gear.number(0)!=14||gear.number(1)!=10400||gear.number(2)!=0||
           gear.number(3)!=60||gear.next())throw BattleRejected("gear changed");
    }
    if(op.kind==K::Enter){
        // Only an explicitly enabled replay can create this auxiliary table.
        exec(db_,"CREATE TABLE IF NOT EXISTS replay_7115_combat("
            "role INTEGER PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,"
            "attempt INTEGER NOT NULL,room INTEGER NOT NULL,seq INTEGER NOT NULL,ms INTEGER NOT NULL,"
            "hp_rem INTEGER NOT NULL,mp_rem INTEGER NOT NULL,hp_rate INTEGER NOT NULL,mp_rate INTEGER NOT NULL,"
            "mp_tenth INTEGER NOT NULL DEFAULT 0)");
        // A previous isolated fixture may carry an old whole-rate clock.
        // Migrate only upon entering a replay; existing remainders keep their units.
        if(!one(db_,"SELECT count(*) FROM pragma_table_info('replay_7115_combat') WHERE name='mp_tenth'"))
            exec(db_,"ALTER TABLE replay_7115_combat ADD COLUMN mp_tenth INTEGER NOT NULL DEFAULT 0");
    }else if(!one(db_,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name='replay_7115_combat'"))
        throw BattleRejected("battle not opened");
    const auto old=read_battle_clock(db_,role);
    RoomClock c{};
    // Only credit_replay_spawn can enter a later room without a previous
    // Lv2 clock. It owns the same transaction and just inserted the XP row.
    const bool crossing=entry==BattleEntry::LevelCrossing;
    if(crossing&&(old||start||end||op.kind!=K::Enter||before->revision!=1||
                  before->hp!=before->hp_max||before->mp!=before->mp_max||
                  rates!=ReplayRates{0,events::coated_lv2_mp_per_min,0}))
        throw BattleRejected("invalid first level clock");
    if(old&&now<old->ms)throw BattleRejected("battle clock rollback");
    if(op.kind==K::Enter){
        if(old&&old->attempt==attempt.revision){
            if(old->room+1!=room||old->rates!=rates)throw BattleRejected("invalid room transition");
            c=*old;
        }else if((room!=0&&!crossing)||(old&&old->attempt>attempt.revision))throw BattleRejected("expected first room");
        // Loading screens and time spent offline cannot grant passive points.
        c.attempt=attempt.revision;c.room=room;c.seq=0;c.ms=now;c.rates=rates;
    }else{
        if(!old||old->attempt!=attempt.revision||old->room!=room||old->rates!=rates)
            throw BattleRejected("stale room, attempt or rates");
        c=*old;
        if(action&&(c.seq==INT64_MAX||op.sequence!=c.seq+1))
            throw BattleRejected("duplicate or out of order");
    }
    // This journal is local to the isolated replay. A door measurement is
    // absolute, a hit is a delta, and a monster death never calls this API.
    // Persist item healing, passive points, and the final operation separately.
    if(op.kind==K::Enter){
        exec(db_,"CREATE TABLE IF NOT EXISTS replay_7115_vital_events("
             "id INTEGER PRIMARY KEY,role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
             "attempt INTEGER NOT NULL,room INTEGER NOT NULL,ms INTEGER NOT NULL,seq INTEGER NOT NULL,"
             "kind TEXT NOT NULL,outcome TEXT NOT NULL,source INTEGER NOT NULL,ordinal INTEGER NOT NULL,"
             "hp_before INTEGER NOT NULL,mp_before INTEGER NOT NULL,item_hp INTEGER NOT NULL,item_mp INTEGER NOT NULL,"
             "passive_hp INTEGER NOT NULL,passive_mp INTEGER NOT NULL,action_hp INTEGER NOT NULL,action_mp INTEGER NOT NULL,"
             "hp INTEGER NOT NULL,mp INTEGER NOT NULL,revision INTEGER NOT NULL,"
             "CHECK(hp_before+item_hp+passive_hp+action_hp=hp),"
             "CHECK(mp_before+item_mp+passive_mp+action_mp=mp))");
        exec(db_,"CREATE INDEX IF NOT EXISTS replay_7115_ghost_ms ON replay_7115_vital_events"
             "(role,attempt,ms) WHERE kind='ghost' AND outcome='applied'");
        exec(db_,"CREATE UNIQUE INDEX IF NOT EXISTS replay_7115_source_hit ON replay_7115_vital_events"
             "(role,attempt,room,source,ordinal) WHERE kind='hit' AND ordinal>0");
    }
    // A new actor is distinct from a resource tick, checkpoint or consumable.
    // Cross-check the previous attempt, last *committed* resource event and
    // revision before starting from the same full profile as the client.
    auto origin=*before;
    if(start){
        const auto& prior=start->prior;
        if(op.kind!=K::Enter||room!=0||end||start->percent!=100||start->saved!=*before||
           prior.stage!=NativeBirth::Stage::Begun||prior.route!=attempt.route||
           prior.attempt_id.empty()||prior.attempt_id==attempt.attempt_id||
           prior.revision<=0||prior.revision!=attempt.revision-1||
           prior.attempts<=0||prior.attempts!=attempt.attempts-1||
           rates!=ReplayRates{0,events::coated_lv2_mp_per_min,0})
            throw BattleRejected("stale or unsupported actor initialization");
        const auto potion=read_recovery(db_,role);
        if(old&&old->attempt==prior.revision&&old->rates==rates&&before->hp>0&&
           (!potion||potion->applied==potion->total)&&
           (before->hp<before->hp_max||before->mp<before->mp_max)){
            Statement last(db_,"SELECT id,attempt,room,seq,ms,hp,mp,revision FROM replay_7115_vital_events"
                               " WHERE role=? ORDER BY id DESC LIMIT 1");
            last.number(1,role);
            if(last.next()&&last.number(1)==old->attempt&&last.number(2)==old->room&&
               last.number(3)==old->seq&&last.number(4)<=old->ms&&last.number(5)==before->hp&&
               last.number(6)==before->mp&&last.number(7)==before->revision){
                origin.hp=origin.hp_max*start->percent/100;
                origin.mp=origin.mp_max*start->percent/100;
                exec(db_,"CREATE TABLE IF NOT EXISTS replay_7115_actor_start("
                     "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
                     "attempt INTEGER NOT NULL,old_attempt INTEGER NOT NULL CHECK(old_attempt=attempt-1),"
                     "old_event INTEGER NOT NULL UNIQUE REFERENCES replay_7115_vital_events(id),"
                     "ms INTEGER NOT NULL,percent INTEGER NOT NULL CHECK(percent=100),"
                     "hp_before INTEGER NOT NULL CHECK(hp_before>0),mp_before INTEGER NOT NULL,"
                     "revision_before INTEGER NOT NULL,hp INTEGER NOT NULL,mp INTEGER NOT NULL,"
                     "revision_after INTEGER NOT NULL CHECK(revision_after=revision_before+1),"
                     "PRIMARY KEY(role,attempt))");
                Statement receipt(db_,"INSERT INTO replay_7115_actor_start("
                     "role,attempt,old_attempt,old_event,ms,percent,hp_before,mp_before,revision_before,hp,mp,revision_after)"
                     " VALUES(?,?,?,?,?,?,?,?,?,?,?,?)");
                receipt.number(1,role);receipt.number(2,c.attempt);receipt.number(3,old->attempt);
                receipt.number(4,last.number(0));receipt.number(5,now);receipt.number(6,start->percent);
                receipt.number(7,before->hp);receipt.number(8,before->mp);receipt.number(9,before->revision);
                receipt.number(10,origin.hp);receipt.number(11,origin.mp);receipt.number(12,next_revision(before->revision));
                receipt.write();changed_one(db_);
            }
        }
    }
    bool cooling=false;
    if(ghost){
        // The current attempt survives doors and process restarts. Only a
        // successfully debited cast starts cooldown. Rejection never extends it.
        Statement q(db_,"SELECT ms FROM replay_7115_vital_events WHERE role=? AND attempt=?"
                    " AND kind='ghost' AND outcome='applied' ORDER BY ms DESC LIMIT 1");
        q.number(1,role);q.number(2,attempt.revision);
        if(q.next()){
            const auto prior=q.number(0);
            if(prior<0||prior>now)throw BattleRejected("invalid cast clock");
            cooling=now-prior<events::ghost_cooldown_ms;
        }
    }
    if(op.ordinal>0){
        Statement q(db_,"SELECT max(ordinal) FROM replay_7115_vital_events WHERE role=? AND attempt=?"
                    " AND room=? AND kind='hit' AND source=? AND ordinal>0");
        q.number(1,role);q.number(2,attempt.revision);q.number(3,room);q.number(4,op.source);
        if(!q.next()||q.number(0)!=op.ordinal-1)throw BattleRejected("stale source ordinal");
    }
    // The timer can expire in a frame that arrived between service polls.
    // Settle inside this transaction before testing the absolute checkpoint.
    // Any refusal rolls back both the timer and the checkpoint together.
    std::optional<NativeRecovery> recovery;
    auto v=refresh_recovery(db_,role,now,&recovery);
    const auto stored=v;
    if(origin!=*before){
        if(stored!=*before)throw BattleRejected("unexpected recovery at actor start");
        v=origin;
    }
    const auto settled=v;
    if(check_hp){
        if(settled.hp<=0||op.points>settled.hp||
           (recovery&&recovery->applied!=recovery->total))
            throw BattleRejected("inconsistent HP checkpoint");
        exec(db_,"CREATE TABLE IF NOT EXISTS replay_7115_hp_checkpoints("
            "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
            "attempt INTEGER NOT NULL,room INTEGER NOT NULL,ms INTEGER NOT NULL,"
            "previous INTEGER NOT NULL,observed INTEGER NOT NULL,prior_rev INTEGER NOT NULL,"
            "PRIMARY KEY(role,attempt,room),CHECK(observed>0 AND observed<=previous))");
        Statement once(db_,"INSERT OR IGNORE INTO replay_7115_hp_checkpoints"
            "(role,attempt,room,ms,previous,observed,prior_rev) VALUES(?,?,?,?,?,?,?)");
        once.number(1,role);once.number(2,attempt.revision);once.number(3,room);once.number(4,now);
        once.number(5,settled.hp);once.number(6,op.points);once.number(7,settled.revision);
        once.write();
        if(sqlite3_changes(db_)!=1)throw BattleRejected("HP checkpoint exists");
    }
    // Pending item effects and passive regeneration precede this event. One
    // transaction also covers the durable sequence watermark for failed casts.
    const auto elapsed=now-c.ms;
    c.ms=now;
    if(v.hp>0){
        recover_points(v.hp,v.hp_max,c.hp_rem,rates.hp_per_min,elapsed);
        const I64 scale=rates.mp_tenth?10:1;
        recover_points(v.mp,v.mp_max,c.mp_rem,rates.mp_per_min*scale+rates.mp_tenth,elapsed,scale);
    }
    const auto passive=v;
    if(check_hp){v.hp=op.points;c.hp_rem=0;}
    // End-of-room observations cannot award points, clear a room, or be
    // used as individual damage / spell reports. Apply independently:
    // e.g. a timing difference on MP must not lose a valid HP decrease.
    if(end){
        const bool healing=recovery && recovery->applied!=recovery->total;
        if(v.hp>0){
            if(!healing&&end->hp<v.hp){v.hp=end->hp;c.hp_rem=0;}
            if(end->mp<v.mp){v.mp=end->mp;c.mp_rem=0;}
        }
        exec(db_,"CREATE TABLE IF NOT EXISTS replay_7115_result_vitals("
            "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
            "attempt INTEGER NOT NULL,room INTEGER NOT NULL CHECK(room=3),ms INTEGER NOT NULL,"
            "reported_hp INTEGER NOT NULL CHECK(reported_hp BETWEEN 1 AND 1532),"
            "reported_mp INTEGER NOT NULL CHECK(reported_mp BETWEEN 0 AND 1319),"
            "settled_hp INTEGER NOT NULL,settled_mp INTEGER NOT NULL,"
            "hp INTEGER NOT NULL CHECK(hp BETWEEN 0 AND settled_hp),"
            "mp INTEGER NOT NULL CHECK(mp BETWEEN 0 AND settled_mp),"
            "pending_heal INTEGER NOT NULL CHECK(pending_heal IN(0,1)),"
            "PRIMARY KEY(role,attempt))");
        Statement s(db_,"INSERT INTO replay_7115_result_vitals("
            "role,attempt,room,ms,reported_hp,reported_mp,settled_hp,settled_mp,hp,mp,pending_heal)"
            " VALUES(?,?,?,?,?,?,?,?,?,?,?)");
        s.number(1,role);s.number(2,c.attempt);s.number(3,room);s.number(4,now);
        s.number(5,end->hp);s.number(6,end->mp);s.number(7,passive.hp);s.number(8,passive.mp);
        s.number(9,v.hp);s.number(10,v.mp);s.number(11,healing?1:0);
        s.write();changed_one(db_);
    }

    auto outcome=BattleResult::State::Applied;
    if(action){
        c.seq=op.sequence;
        if(v.hp==0)outcome=BattleResult::State::Dead;
        else if(cooling)outcome=BattleResult::State::Cooldown;
        else if(op.kind==K::Hit)v.hp-=std::min(v.hp,op.points);
        else if(v.mp<op.points)outcome=BattleResult::State::InsufficientMP;
        else v.mp-=op.points;
    }
    if(v.hp==0)c.hp_rem=c.mp_rem=0;
    if(v.hp!=stored.hp||v.mp!=stored.mp){
        v.revision=next_revision(stored.revision);
        Statement q(db_,"UPDATE native_vitals SET hp=?,mp=?,revision=? WHERE role=? AND revision=?");
        q.number(1,v.hp);q.number(2,v.mp);q.number(3,v.revision);q.number(4,role);q.number(5,stored.revision);
        q.write();changed_one(db_);
    }
    if(!old||c!=*old){
        Statement write(db_,old?
            "UPDATE replay_7115_combat SET attempt=?,room=?,seq=?,ms=?,hp_rem=?,mp_rem=?,hp_rate=?,mp_rate=?,mp_tenth=? WHERE role=?":
            "INSERT INTO replay_7115_combat(attempt,room,seq,ms,hp_rem,mp_rem,hp_rate,mp_rate,mp_tenth,role) VALUES(?,?,?,?,?,?,?,?,?,?)");
        write.number(1,c.attempt);write.number(2,c.room);write.number(3,c.seq);write.number(4,c.ms);
        write.number(5,c.hp_rem);write.number(6,c.mp_rem);write.number(7,rates.hp_per_min);
        write.number(8,rates.mp_per_min);write.number(9,rates.mp_tenth);write.number(10,role);write.write();changed_one(db_);
    }
    if(end||op.kind!=K::Tick||before->revision!=v.revision){
        const auto category=crossing?"level_entry":end?"result_vitals":ghost?"ghost":upper?"upper":check_hp?"map_hp":op.kind==K::Hit?"hit":
            op.kind==K::Cast?"cast":op.kind==K::Enter?"enter":"regen";
        const auto state=outcome==BattleResult::State::Dead||((upper||end)&&v.hp==0)?"dead":
            outcome==BattleResult::State::InsufficientMP?"insufficient":
            outcome==BattleResult::State::Cooldown?"cooldown":"applied";
        Statement j(db_,"INSERT INTO replay_7115_vital_events("
                    "role,attempt,room,ms,seq,kind,outcome,source,ordinal,hp_before,mp_before,item_hp,item_mp,"
                    "passive_hp,passive_mp,action_hp,action_mp,hp,mp,revision)"
                    " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
        j.number(1,role);j.number(2,c.attempt);j.number(3,c.room);j.number(4,now);j.number(5,c.seq);
        j.str(6,category);j.str(7,state);j.number(8,op.source);j.number(9,op.ordinal);
        j.number(10,origin.hp);j.number(11,origin.mp);
        j.number(12,settled.hp-origin.hp);j.number(13,settled.mp-origin.mp);
        j.number(14,passive.hp-settled.hp);j.number(15,passive.mp-settled.mp);
        j.number(16,v.hp-passive.hp);j.number(17,v.mp-passive.mp);
        j.number(18,v.hp);j.number(19,v.mp);j.number(20,v.revision);
        j.write();changed_one(db_);
    }
    if(read_vitals(db_,role)!=v||read_battle_clock(db_,role)!=c)
        throw std::runtime_error("combat postcondition");
    // Keep the same fractional units as recover_points(). An intervening
    // hit, cast or map observation must not defer the next earned point.
    I64 due=recovery?recovery_wake(*recovery,now):1000;
    auto schedule=[&](I64 value,I64 cap,I64 rem,I64 rate,I64 scale){
        if(v.hp<=0||value>=cap||rate<=0)return;
        const I64 wait=(minute_ms*scale-rem+rate-1)/rate;
        due=std::min(due,wait);
    };
    schedule(v.hp,v.hp_max,c.hp_rem,rates.hp_per_min,1);
    const I64 units=rates.mp_tenth?10:1;
    schedule(v.mp,v.mp_max,c.mp_rem,rates.mp_per_min*units+rates.mp_tenth,units);
    return {v,outcome,c.seq,due};
}

// The revision guards against duplicate delivery, even across a restart.
// Settle elapsed healing first so a later hit cannot reclaim capped healing.
NativeVitals Store::damage_replay_actor(std::int64_t account,std::int64_t role,
    const NativeBirth& attempt,std::int64_t before_revision,std::int64_t loss,std::int64_t now){
    const std::scoped_lock lock(mu_);Transaction tx(db_);recovery_owned(db_,account,role);
    if(attempt.route!=7115||attempt.stage!=NativeBirth::Stage::Begun||read_birth(db_,role)!=attempt)
        throw NativeConsumableRejected("not the active prologue attempt");
    const auto prev=read_vitals(db_,role);
    if(!prev||prev->revision!=before_revision||prev->hp<=0||loss<=0||loss>prev->hp_max)
        throw NativeConsumableRejected("stale or invalid damage");
    auto v=refresh_recovery(db_,role,now);
    const auto rev=v.revision;
    v.hp-=std::min(loss,v.hp);v.revision=next_revision(rev);
    Statement q(db_,"UPDATE native_vitals SET hp=?,revision=? WHERE role=? AND revision=?");
    q.number(1,v.hp);q.number(2,v.revision);q.number(3,role);q.number(4,rev);q.write();changed_one(db_);
    if(read_vitals(db_,role)!=v)throw std::runtime_error("damage postcondition");
    tx.commit();return v;
}
NativeConsumeResult Store::consume_native_strawberry(std::int64_t account,std::int64_t role,
    std::string_view session,std::uint32_t token,std::int64_t slot,const TrustedStrawberryProfile& p,std::int64_t now,const NativeBirth* expected_attempt){
    if(!safe_label(session)||slot<65||slot>104)throw NativeConsumableRejected("invalid consumable operation identity or slot");
    const std::scoped_lock lock(mu_);Transaction tx(db_);recovery_owned(db_,account,role);
    if(expected_attempt&&(expected_attempt->route!=7115||expected_attempt->stage!=NativeBirth::Stage::Begun||
        read_birth(db_,role)!=*expected_attempt))throw NativeConsumableRejected("inactive consumable attempt");
    {
        Statement q(db_,"SELECT slot,template_id,result FROM native_consumable_receipts WHERE role=? AND session_id=? AND token=?");
        q.number(1,role);q.str(2,session);q.number(3,token);
        if(q.next()){
            if(q.number(0)!=slot||q.number(1)!=1000)throw NativeConsumableRejected("consumable operation key reused");
            auto out=decode_receipt(q.str(2));tx.commit();return out;
        }
    }
    NativeConsumeResult out;out.vitals=refresh_recovery(db_,role,now);out.recovery=read_recovery(db_,role);
    auto cooldown=read_cooldown(db_,role);out.cooldown_ready_utc_ms=cooldown.ready;
    {
        Statement q(db_,"SELECT slot,template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");
        q.number(1,role);q.number(2,slot);if(q.next())out.remaining=read_inventory_item(q);
    }
    if(!p.enabled)out.reason="profile_disabled";
    else if(!safe_label(p.ruleset)||p.heal_total<=0||p.heal_total>16777216||p.duration_ms<=0||p.duration_ms>2147483647||p.cooldown_ms<0)
        throw NativeConsumableRejected("invalid trusted strawberry profile");
    else if(out.vitals.hp<=0)out.reason="dead_role";
    else if(!out.remaining)out.reason="source_missing";
    else if(out.remaining->template_id!=1000||out.remaining->data<1||out.remaining->data>1000||out.remaining->durability!=0)out.reason="nonbaseline_source";
    else if(cooldown.revision&&cooldown.ruleset!=p.ruleset)out.reason="cooldown_profile_mismatch";
    else if(out.recovery&&out.recovery->applied<out.recovery->total)out.reason="active_recovery";
    else if(now<cooldown.ready)out.reason="cooldown_active";
    else if(!p.allow_full_hp&&out.vitals.hp==out.vitals.hp_max)out.reason="full_hp";
    else {
        if(now>INT64_MAX-p.duration_ms||now>INT64_MAX-p.cooldown_ms)throw std::runtime_error("consumable UTC overflow");
        const auto old=*out.remaining;
        if(old.revision==INT64_MAX)throw std::runtime_error("consumable inventory revision exhausted");
        if(old.data==1){
            Statement q(db_,"DELETE FROM native_inventory WHERE role=? AND slot=? AND revision=?");
            q.number(1,role);q.number(2,slot);q.number(3,old.revision);q.write();changed_one(db_);out.remaining.reset();
        }else{
            Statement q(db_,"UPDATE native_inventory SET data=?,revision=? WHERE role=? AND slot=? AND revision=?");
            q.number(1,old.data-1);q.number(2,next_revision(old.revision));q.number(3,role);q.number(4,slot);q.number(5,old.revision);q.write();changed_one(db_);
            out.remaining->data--;out.remaining->revision++;
        }
        const NativeRecovery r{now,p.duration_ms,p.heal_total,0,out.recovery?next_revision(out.recovery->revision):1};
        Statement recovery(db_,"INSERT INTO native_recovery(role,start_utc_ms,duration_ms,total,applied,revision) VALUES(?,?,?,?,0,?) ON CONFLICT(role) DO UPDATE SET start_utc_ms=excluded.start_utc_ms,duration_ms=excluded.duration_ms,total=excluded.total,applied=0,revision=excluded.revision");
        recovery.number(1,role);recovery.number(2,r.start_utc_ms);recovery.number(3,r.duration_ms);recovery.number(4,r.total);recovery.number(5,r.revision);recovery.write();changed_one(db_);out.recovery=r;
        cooldown.ready=now+p.cooldown_ms;cooldown.revision=cooldown.revision?next_revision(cooldown.revision):1;cooldown.ruleset=p.ruleset;
        Statement cd(db_,"INSERT INTO native_cooldown(role,ready_utc_ms,ruleset,revision) VALUES(?,?,?,?) ON CONFLICT(role) DO UPDATE SET ready_utc_ms=excluded.ready_utc_ms,ruleset=excluded.ruleset,revision=excluded.revision");
        cd.number(1,role);cd.number(2,cooldown.ready);cd.str(3,cooldown.ruleset);cd.number(4,cooldown.revision);cd.write();changed_one(db_);
        out.cooldown_ready_utc_ms=cooldown.ready;out.state=NativeConsumeResult::State::Applied;out.reason="pending_recovery";
    }
    // Both successful and expected refusal receipts are durable. Session must
    // never emit consume ACK for State::Replayed; no cross-session guarantee.
    const auto encoded=encode_receipt(out);
    Statement receipt(db_,"INSERT INTO native_consumable_receipts(role,session_id,token,slot,template_id,result,committed_utc_ms) VALUES(?,?,?,?,1000,?,?)");
    receipt.number(1,role);receipt.str(2,session);receipt.number(3,token);receipt.number(4,slot);receipt.str(5,encoded);receipt.number(6,now);receipt.write();changed_one(db_);
    std::optional<NativeInventoryItem> actual;
    Statement inv(db_,"SELECT slot,template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");inv.number(1,role);inv.number(2,slot);if(inv.next())actual=read_inventory_item(inv);
    const auto actual_cd=read_cooldown(db_,role);
    if(actual!=out.remaining||read_recovery(db_,role)!=out.recovery||read_vitals(db_,role)!=std::optional<NativeVitals>(out.vitals)||actual_cd.ready!=out.cooldown_ready_utc_ms||actual_cd.revision!=cooldown.revision||actual_cd.ruleset!=cooldown.ruleset)
        throw std::runtime_error("consumable transaction postcondition");
    Statement verify(db_,"SELECT result,slot,template_id,committed_utc_ms FROM native_consumable_receipts WHERE role=? AND session_id=? AND token=?");verify.number(1,role);verify.str(2,session);verify.number(3,token);
    if(!verify.next()||verify.str(0)!=encoded||verify.number(1)!=slot||verify.number(2)!=1000||verify.number(3)!=now)throw std::runtime_error("receipt postcondition");
    tx.commit();return out;
}

std::int64_t Store::create_native_prologue_role(std::int64_t account,std::string_view name,std::int64_t route){
    if(route!=7115)throw NativeBirthRejected("unsupported native prologue route");
    if(name.empty()||name.size()>64||name.find('\0')!=std::string_view::npos)throw NativeBirthRejected("invalid native role name");
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    if(one(db_,"PRAGMA user_version")!=9)throw std::runtime_error("native schema9 required");
    Statement owner(db_,"SELECT 1 FROM accounts WHERE id=?");owner.number(1,account);
    if(account<=0||!owner.next())throw NativeBirthRejected("birth account identity");
    Statement count(db_,"SELECT count(*) FROM characters WHERE account=?");count.number(1,account);
    if(!count.next()||count.number(0)>=16)throw Conflict{};
    Statement role(db_,"INSERT INTO characters(account,name) VALUES(?,?)");role.number(1,account);role.str(2,name);role.write(true);changed_one(db_);
    const auto id=sqlite3_last_insert_rowid(db_);
    Statement birth(db_,"INSERT INTO native_birth(role,route,stage,attempts,revision,attempt_id,clear_event_id) VALUES(?,7115,0,0,1,'','')");birth.number(1,id);birth.write();changed_one(db_);
    const NativeBirth expected{7115,NativeBirth::Stage::Pending,0,1,"",""};
    const auto created=get_role(db_,account,id);
    if(read_birth(db_,id)!=std::optional<NativeBirth>(expected)||!created||created->name!=name||created->level!=1||created->x!=0||created->y!=0)
        throw std::runtime_error("native creation postcondition");
    tx.commit();return id;
}
Store::ReplaySlots Store::replay_slots(std::int64_t account,std::int64_t role){
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    (void)replay_owner(db_,account,role);
    auto result=read_slots7115(db_,role);
    tx.commit();return result;
}
std::optional<Store::ReplayBar> Store::move_replay_skill(std::int64_t account,std::int64_t role,
        const NativeBirth& active,unsigned bank,unsigned source,unsigned dest,ReplayBar expected){
    ReplayBar changed=expected;
    if(bank>=ReplaySlots{}.size()||!changed.move(source,dest))return std::nullopt;
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    if(active.stage!=NativeBirth::Stage::Begun||replay_owner(db_,account,role)!=active)return std::nullopt;
    auto bars=read_slots7115(db_,role);
    if(bars[bank]!=expected)return std::nullopt;
    // A single row prevents transient duplicate slots and half-applied swaps.
    static_assert(ReplayBar::capacity==14);
    exec(db_,"CREATE TABLE IF NOT EXISTS replay_7115_bar("
             "role INTEGER NOT NULL REFERENCES native_birth(role),"
             "bank INTEGER NOT NULL CHECK(bank IN(0,1)),"
             "upper_slot INTEGER NOT NULL CHECK(typeof(upper_slot)='integer' AND upper_slot BETWEEN 0 AND 13),"
             "hard_slot INTEGER NOT NULL CHECK(typeof(hard_slot)='integer' AND hard_slot BETWEEN 0 AND 13),"
             "CHECK(upper_slot<>hard_slot),PRIMARY KEY(role,bank))");
    Statement put(db_,"INSERT INTO replay_7115_bar(role,bank,upper_slot,hard_slot) VALUES(?,?,?,?) "
                      "ON CONFLICT(role,bank) DO UPDATE SET upper_slot=excluded.upper_slot,hard_slot=excluded.hard_slot");
    put.number(1,role);put.number(2,bank);put.number(3,changed.upper);put.number(4,changed.hard);put.write();
    bars[bank]=changed;
    if(read_slots7115(db_,role)!=bars)throw std::runtime_error("replay bar write mismatch");
    tx.commit();return changed;
}
int Store::replay_experience(std::int64_t account,std::int64_t role){
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    (void)replay_owner(db_,account,role);
    const auto total=one(db_,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name='replay_7115_xp'")
        ?replay_total(db_,role):0;
    tx.commit();return total;
}
namespace {
Store::EarlyHP early_hp_locked(sqlite3* db,I64 account,I64 role,const NativeBirth& active,unsigned room) {
    if(role!=1||room>=xp7115::rosters.size()||active.stage!=NativeBirth::Stage::Begun||
       replay_owner(db,account,role)!=active||read_vitals(db,role)||read_recovery(db,role))
        throw BattleRejected("inactive early HP profile");
    if(one(db,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name='replay_7115_xp'")&&
       xp7115::replay_level(replay_total(db,role))!=1)
        throw BattleRejected("early HP ended on level change");
    Statement coat(db,"SELECT slot,template_id,data,durability FROM native_equipment WHERE role=?");
    coat.number(1,role);
    if(!coat.next()||coat.number(0)!=14||coat.number(1)!=10400||coat.number(2)!=0||
       coat.number(3)!=60||coat.next())throw BattleRejected("early HP equipment changed");
    const auto cap=dfo115::native_item_effects::slayer_town_fixture(1,true).maxima.hp;
    Store::EarlyHP out{active.revision,static_cast<I64>(room),cap,cap};
    if(!one(db,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name='replay_7115_early_hp'"))return out;
    Statement q(db,"SELECT room,ms,cap,prior_limit,hp FROM replay_7115_early_hp WHERE role=? AND attempt=? ORDER BY room");
    q.number(1,role);q.number(2,active.revision);
    while(q.next()){
        if(q.number(0)<=out.last_exit||q.number(0)>=out.room||q.number(1)<out.sampled_ms||
           q.number(2)!=cap||q.number(3)!=out.ceiling||q.number(4)<=0||q.number(4)>out.ceiling)
            throw BattleRejected("inconsistent early HP chain");
        out.last_exit=q.number(0);out.sampled_ms=q.number(1);out.ceiling=q.number(4);
    }
    return out;
}
}
Store::EarlyHP Store::early_hp(I64 account,I64 role,const NativeBirth& active,unsigned room){
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    const auto out=early_hp_locked(db_,account,role,active,room);
    tx.commit();return out;
}
Store::EarlyHP Store::record_early_hp(I64 account,I64 role,const NativeBirth& active,
                                     const EarlyHP& expected,I64 observed,I64 now){
    if(expected.room<0||expected.room>2||observed<=0||now<0)
        throw BattleRejected("unsupported early checkpoint");
    const auto room=static_cast<unsigned>(expected.room);
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    const auto old=early_hp_locked(db_,account,role,active,room);
    if(old!=expected||observed>old.ceiling||now<old.sampled_ms)
        throw BattleRejected("stale or increasing early HP");
    // The session has also verified that every issued monster in this room
    // was reported during this attempt. Historical XP alone is never a door.
    if(!one(db_,"SELECT count(*) FROM sqlite_master WHERE type='table' AND name='replay_7115_xp'"))
        throw BattleRejected("early room lacks receipts");
    const auto count=xp7115::first_uid(static_cast<std::uint8_t>(room+1));
    Statement receipts(db_,"SELECT count(*) FROM replay_7115_xp WHERE role=? AND slot>=0 AND slot<?");
    receipts.number(1,role);receipts.number(2,count);
    if(!receipts.next()||receipts.number(0)!=count)throw BattleRejected("early room receipts incomplete");
    exec(db_,"CREATE TABLE IF NOT EXISTS replay_7115_early_hp("
             "role INTEGER NOT NULL REFERENCES native_birth(role),attempt INTEGER NOT NULL CHECK(attempt>0),"
             "room INTEGER NOT NULL CHECK(room BETWEEN 0 AND 2),ms INTEGER NOT NULL CHECK(ms>=0),"
             "cap INTEGER NOT NULL CHECK(cap>0),prior_limit INTEGER NOT NULL CHECK(prior_limit BETWEEN 1 AND cap),"
             "hp INTEGER NOT NULL CHECK(hp BETWEEN 1 AND prior_limit),PRIMARY KEY(role,attempt,room))");
    Statement add(db_,"INSERT INTO replay_7115_early_hp(role,attempt,room,ms,cap,prior_limit,hp) VALUES(?,?,?,?,?,?,?)");
    add.number(1,role);add.number(2,active.revision);add.number(3,old.room);add.number(4,now);
    add.number(5,old.cap);add.number(6,old.ceiling);add.number(7,observed);add.write();changed_one(db_);
    const auto next=early_hp_locked(db_,account,role,active,room+1);
    if(next.last_exit!=old.room||next.ceiling!=observed||next.sampled_ms!=now)
        throw std::runtime_error("early HP readback mismatch");
    tx.commit();return next;
}
Store::ReplayAward Store::credit_replay_spawn(std::int64_t account,std::int64_t role,
                                             const NativeBirth& active,std::uint8_t room,std::uint16_t uid,
                                             std::optional<std::int64_t> level_clock){
    const auto first=xp7115::first_uid(room);
    if(uid<first||static_cast<std::size_t>(uid-first)>=xp7115::rosters[room].size())
        throw NativeBirthRejected("XP slot outside current map");
    const std::scoped_lock lock(mu_);Transaction tx(db_);
    if(active.stage!=NativeBirth::Stage::Begun||replay_owner(db_,account,role)!=active)
        throw NativeBirthRejected("stale XP attempt");
    // Do not migrate ordinary databases. This optional replay-only table is
    // created by the first validated spawn report, never at service startup.
    exec(db_,"CREATE TABLE IF NOT EXISTS replay_7115_xp("
             "role INTEGER NOT NULL REFERENCES native_birth(role),"
             "slot INTEGER NOT NULL CHECK(typeof(slot)='integer' AND slot BETWEEN 0 AND 15),"
             "revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),"
             "amount INTEGER NOT NULL CHECK(amount=30),PRIMARY KEY(role,slot))");
    const int before=replay_total(db_,role);
    Statement add(db_,"INSERT INTO replay_7115_xp(role,slot,revision,amount) "
                      "SELECT ?,?,?,? WHERE NOT EXISTS(SELECT 1 FROM replay_7115_xp WHERE role=? AND slot=?)");
    add.number(1,role);add.number(2,uid);add.number(3,active.revision);
    add.number(4,xp7115::base_xp);add.number(5,role);add.number(6,uid);add.write();
    const int delta=sqlite3_changes(db_)?xp7115::base_xp:0;
    const int total=replay_total(db_,role);
    if(total!=before+delta)throw std::runtime_error("replay XP commit mismatch");
    ReplayAward award{delta,total};
    if(level_clock&&delta==xp7115::base_xp&&role==1&&xp7115::replay_level(before)==1&&
       xp7115::replay_level(total)==2){
        // Never grant health from a kill. Only an absent Lv2 profile can
        // start here, when the verified growth sheet replaces the Lv1 actor.
        Statement gear(db_,"SELECT slot,template_id,data,durability FROM native_equipment WHERE role=?");
        gear.number(1,role);
        if(gear.next()&&gear.number(0)==14&&gear.number(1)==10400&&gear.number(2)==0&&
           gear.number(3)==60&&!gear.next()){
            if(read_vitals(db_,role)||read_recovery(db_,role))
                throw BattleRejected("unexpected resources before first level crossing");
            const auto profile=dfo115::native_item_effects::slayer_town_fixture(2,true).maxima;
            if(dfo115::native_baseline::slayer_unadvanced_stats(2).base_percent!=100)
                throw BattleRejected("unverified growth projection");
            recovery_owned(db_,account,role);
            Statement create(db_,"INSERT INTO native_vitals(role,hp,hp_max,mp,mp_max,ruleset,revision,last_utc_ms)"
                                 " VALUES(?1,?2,?2,?3,?3,'r41-lv2-coat-7115',1,0)");
            create.number(1,role);create.number(2,profile.hp);create.number(3,profile.mp);
            create.write();changed_one(db_);
            const ReplayRates rates{0,dfo115::room_events::coated_lv2_mp_per_min,0};
            award.level_entry=step_battle_locked(account,role,active,room,rates,
                {ReplayBattle::Kind::Enter,0,0},*level_clock,nullptr,nullptr,BattleEntry::LevelCrossing);
        }
    }
    tx.commit();return award;
}
std::optional<NativeBirth> Store::native_birth(std::int64_t account,std::int64_t role){
    const std::scoped_lock lock(mu_);Transaction tx(db_);birth_owned(db_,account,role);
    const auto out=read_birth(db_,role);tx.commit();return out;
}
NativeBirth Store::begin_native_birth(std::int64_t account,std::int64_t role,std::string_view attempt,std::int64_t expected_revision){
    if(!safe_label(attempt)||expected_revision<=0)throw NativeBirthRejected("invalid birth attempt identity");
    const std::scoped_lock lock(mu_);Transaction tx(db_);birth_owned(db_,account,role);
    const auto old=read_birth(db_,role);if(!old)throw NativeBirthRejected("legacy untracked birth");
    if(old->stage==NativeBirth::Stage::Completed)throw NativeBirthRejected("birth already completed");
    if(old->stage==NativeBirth::Stage::Begun&&old->attempt_id==attempt){tx.commit();return *old;}
    if(old->revision!=expected_revision)throw NativeBirthRejected("stale birth attempt revision");
    auto out=*old;out.stage=NativeBirth::Stage::Begun;out.attempt_id=attempt;
    out.revision=next_revision(old->revision);
    if(old->attempts==INT64_MAX)throw std::runtime_error("birth attempts exhausted");
    out.attempts=old->attempts+1;
    Statement q(db_,"UPDATE native_birth SET stage=1,attempts=?,revision=?,attempt_id=? WHERE role=? AND revision=?");
    q.number(1,out.attempts);q.number(2,out.revision);q.str(3,out.attempt_id);q.number(4,role);q.number(5,old->revision);q.write();changed_one(db_);
    if(read_birth(db_,role)!=std::optional<NativeBirth>(out))throw std::runtime_error("birth begin postcondition");
    tx.commit();return out;
}
NativeBirth Store::complete_native_birth(std::int64_t account,std::int64_t role,const TrustedNativeBirthClear& clear,
                                         std::optional<ReplayFinal> end,std::optional<ReplayClockClose> clock_only){
    if(!clear.server_confirmed_clear||clear.route!=7115||!safe_label(clear.server_attempt_id)||!safe_label(clear.server_clear_event_id))
        throw NativeBirthRejected("unconfirmed or invalid server prologue clear");
    const std::scoped_lock lock(mu_);Transaction tx(db_);birth_owned(db_,account,role);
    const auto old=read_birth(db_,role);if(!old)throw NativeBirthRejected("legacy untracked birth");
    if(old->route!=clear.route||old->attempt_id!=clear.server_attempt_id)throw NativeBirthRejected("clear does not match active birth attempt");
    if(old->stage==NativeBirth::Stage::Completed){
        if(old->clear_event_id!=clear.server_clear_event_id)throw NativeBirthRejected("different completed clear event");
        // Idempotent retry MUST NOT teleport a role that has since moved.
        tx.commit();return *old;
    }
    if(old->stage!=NativeBirth::Stage::Begun)throw NativeBirthRejected("birth not begun");
    // Only after validated attempt identity and the idempotent retry path.
    // No nested transaction: a failed position/clear update also rolls back
    // the measurement, the passive clock and both journal entries.
    if(end||clock_only){
        if(clock_only&&(end||clock_only->attempt_revision!=old->revision))
            throw BattleRejected("ambiguous or stale end clock");
        const ReplayRates profile{0,dfo115::room_events::coated_lv2_mp_per_min,0};
        const auto stop=end?end->now:clock_only->now;
        (void)step_battle_locked(account,role,*old,3,profile,{ReplayBattle::Kind::Tick,0,0},
                                 stop,end?&*end:nullptr);
    }
    std::int64_t position_revision=1;
    {
        Statement q(db_,"SELECT revision FROM native_positions WHERE role=?");q.number(1,role);
        if(q.next())position_revision=next_revision(q.number(0));
    }
    // Source-confirmed normal Swordman7115 exit; NEVER packet coordinates.
    Statement pos(db_,"INSERT INTO native_positions(role,town,area,x,y,revision) VALUES(?,38,0,1677,222,?) ON CONFLICT(role) DO UPDATE SET town=38,area=0,x=1677,y=222,revision=excluded.revision");
    pos.number(1,role);pos.number(2,position_revision);pos.write();changed_one(db_);
    Statement character(db_,"UPDATE characters SET x=1677,y=222 WHERE id=? AND account=?");character.number(1,role);character.number(2,account);character.write();changed_one(db_);
    auto out=*old;out.stage=NativeBirth::Stage::Completed;out.clear_event_id=clear.server_clear_event_id;out.revision=next_revision(old->revision);
    Statement birth(db_,"UPDATE native_birth SET stage=2,revision=?,clear_event_id=? WHERE role=? AND revision=?");
    birth.number(1,out.revision);birth.str(2,out.clear_event_id);birth.number(3,role);birth.number(4,old->revision);birth.write();changed_one(db_);
    Statement verify(db_,"SELECT town,area,x,y,revision FROM native_positions WHERE role=?");verify.number(1,role);
    const auto final_role=get_role(db_,account,role);
    if(!verify.next()||verify.number(0)!=38||verify.number(1)!=0||verify.number(2)!=1677||verify.number(3)!=222||verify.number(4)!=position_revision||
       !final_role||final_role->x!=1677||final_role->y!=222||read_birth(db_,role)!=std::optional<NativeBirth>(out))
        throw std::runtime_error("birth completion postcondition");
    tx.commit();return out;
}

namespace {
void ensure_skill_tree_tables(sqlite3* db) {
    exec(db, "CREATE TABLE IF NOT EXISTS native_skill_profiles("
             "role INTEGER PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,"
             "job INTEGER NOT NULL CHECK(job BETWEEN 0 AND 17),"
             "adv INTEGER NOT NULL CHECK(adv BETWEEN 0 AND 5),"
             "awakening INTEGER NOT NULL CHECK(awakening BETWEEN 0 AND 3))");
    exec(db, "CREATE TABLE IF NOT EXISTS native_skill_trees("
             "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
             "bank INTEGER NOT NULL CHECK(bank IN(0,1)),"
             "sp INTEGER NOT NULL CHECK(sp BETWEEN 0 AND 65535),"
             "tp INTEGER NOT NULL CHECK(tp BETWEEN 0 AND 65535),"
             "revision INTEGER NOT NULL CHECK(revision>0),"
             "PRIMARY KEY(role,bank))");
    exec(db, "CREATE TABLE IF NOT EXISTS native_skill_entries("
             "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
             "bank INTEGER NOT NULL CHECK(bank IN(0,1)),"
             "skill_id INTEGER NOT NULL CHECK(skill_id BETWEEN 1 AND 65534),"
             "rank INTEGER NOT NULL CHECK(rank BETWEEN 1 AND 255),"
             "slot INTEGER NOT NULL CHECK((slot BETWEEN 0 AND 254) OR slot=65535),"
             "commands BLOB NOT NULL,"
             "PRIMARY KEY(role,bank,skill_id))");
    exec(db, "CREATE TABLE IF NOT EXISTS native_skill_vp("
             "role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,"
             "bank INTEGER NOT NULL CHECK(bank IN(0,1)),"
             "kind INTEGER NOT NULL CHECK(kind IN(0,1)),"
             "idx INTEGER NOT NULL CHECK(idx BETWEEN 0 AND 4),"
             "skill_id INTEGER NOT NULL CHECK(skill_id BETWEEN 1 AND 65534),"
             "opt INTEGER NOT NULL,"
             "flag INTEGER NOT NULL DEFAULT 0,"
             "PRIMARY KEY(role,bank,kind,idx))");
}

void check_skill_owner(sqlite3* db, std::int64_t account, std::int64_t role) {
    if (!get_role(db, account, role)) throw Store::SkillTreeError("role ownership mismatch");
}

Store::SkillProfile skill_profile_from_character(std::uint8_t job, std::uint8_t grow_type) {
    return {
        std::min<std::uint8_t>(job, 17u),
        std::min<std::uint8_t>(static_cast<std::uint8_t>(grow_type & 0x0fu), 5u),
        std::min<std::uint8_t>(static_cast<std::uint8_t>((grow_type >> 4) & 0x03u), 3u)
    };
}

Store::SkillProfile read_skill_profile_locked(sqlite3* db, std::int64_t role) {
    if (one(db, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_skill_profiles'")) {
        Statement q(db, "SELECT job,adv,awakening FROM native_skill_profiles WHERE role=?");
        q.number(1, role);
        if (q.next()) {
            return {
                static_cast<std::uint8_t>(q.number(0)),
                static_cast<std::uint8_t>(q.number(1)),
                static_cast<std::uint8_t>(q.number(2))
            };
        }
    }
    if (one(db, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_character_profile'")) {
        Statement q(db, "SELECT job,grow_type FROM native_character_profile WHERE role=?");
        q.number(1, role);
        if (q.next()) {
            return skill_profile_from_character(
                static_cast<std::uint8_t>(std::max<std::int64_t>(0, q.number(0))),
                static_cast<std::uint8_t>(std::max<std::int64_t>(0, q.number(1))));
        }
    }
    return Store::SkillProfile{0, 0, 0};
}

int compute_rank_sp_cost(const dfo115::native_skill_catalog::SkillDef& def,
                         const Store::SkillProfile& profile, int target_rank) {
    namespace cat = dfo115::native_skill_catalog;
    int price = (target_rank == 1) ? def.cost_first : def.cost_next;
    if (cat::is_steal_skill(def, profile.adv, profile.awakening) && def.steal_pct > 0) {
        const int scaled = static_cast<int>(static_cast<float>(def.steal_pct) * 0.01f * static_cast<float>(price));
        price = scaled < 1 ? 1 : scaled;
    }
    return price;
}

std::uint32_t compute_spent_sp(const Store::SkillProfile& profile,
                               const std::vector<Store::SkillRow>& skills) {
    namespace cat = dfo115::native_skill_catalog;
    std::map<std::uint16_t, std::uint8_t> floor_ranks;
    for (const auto& [sid, rank] : cat::initial_skills(profile.job, profile.adv))
        floor_ranks[sid] = rank;
    std::uint32_t spent = 0;
    for (const auto& row : skills) {
        const auto* def = cat::find_skill(profile.job, row.id);
        if (!def) continue;
        const int floor_lv = floor_ranks.contains(row.id) ? static_cast<int>(floor_ranks[row.id]) : 0;
        for (int lv = floor_lv + 1; lv <= static_cast<int>(row.rank); ++lv) {
            const int price = compute_rank_sp_cost(*def, profile, lv);
            if (price > 0) spent += static_cast<std::uint32_t>(price);
        }
    }
    return spent;
}

std::uint32_t compute_vp_point(const Store::SkillProfile& profile, unsigned level, std::size_t var_count) {
    if (var_count == 0 && level < 115 && profile.awakening < 3) return 0u;
    return var_count >= 5 ? 0u : static_cast<std::uint32_t>(5u - var_count);
}

Store::SkillBankState make_default_skill_bank(sqlite3* db, std::int64_t role, unsigned bank,
                                              const Store::SkillProfile& profile, unsigned level) {
    namespace cat = dfo115::native_skill_catalog;
    Store::SkillBankState state{};
    state.sp = cat::cumulative_sp(level);
    state.tp = 0;
    state.revision = 1;
    state.vp_point = compute_vp_point(profile, level, 0);
    std::array<bool, 256> used{};
    // Preserve legacy replay_7115_bar hotbar slots for Male Slayer if present.
    std::optional<Store::ReplayBar> legacy_bar;
    if (profile.job == 0 && bank < 2) {
        try {
            if (one(db, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='replay_7115_bar'")) {
                const auto bars = read_slots7115(db, role);
                legacy_bar = bars[bank];
            } else {
                legacy_bar = Store::ReplayBar{};
            }
        } catch (...) {
            legacy_bar = Store::ReplayBar{};
        }
    }
    const auto grants = cat::initial_skills(profile.job, profile.adv);
    auto alloc_slot = [&](bool prefer_bar) -> std::uint16_t {
        if (prefer_bar) {
            for (unsigned s = 0; s < 14; ++s) {
                if (!used[s]) { used[s] = true; return static_cast<std::uint16_t>(s); }
            }
        }
        for (unsigned s = 14; s < 255; ++s) {
            if (!used[s]) { used[s] = true; return static_cast<std::uint16_t>(s); }
        }
        return 65535;
    };
    if (legacy_bar) {
        used[legacy_bar->upper] = true;
        used[legacy_bar->hard] = true;
    }
    for (const auto& [sid, rank] : grants) {
        std::uint16_t slot = 65535;
        if (legacy_bar && sid == 46) slot = static_cast<std::uint16_t>(legacy_bar->upper);
        else if (legacy_bar && sid == 5) slot = static_cast<std::uint16_t>(legacy_bar->hard);
        else if (const auto* def = cat::find_skill(profile.job, sid); def && def->active()) {
            // Put non-preset active starter skills on book/hotbar cleanly (exclude SkillPreset 452/etc).
            const bool is_common_utility = (sid == 169 || sid == 190 || sid == 452 || sid == 504 || sid == 505);
            slot = is_common_utility ? std::uint16_t{65535} : alloc_slot(!legacy_bar.has_value());
        }
        state.skills.push_back({sid, rank, slot, {}});
    }
    return state;
}

void write_skill_bank_locked(sqlite3* db, std::int64_t role, unsigned bank, const Store::SkillBankState& state) {
    Statement hdr(db, "INSERT INTO native_skill_trees(role,bank,sp,tp,revision) VALUES(?,?,?,?,?) "
                      "ON CONFLICT(role,bank) DO UPDATE SET sp=excluded.sp,tp=excluded.tp,revision=excluded.revision");
    hdr.number(1, role); hdr.number(2, bank); hdr.number(3, state.sp); hdr.number(4, state.tp); hdr.number(5, state.revision);
    hdr.write();
    Statement del(db, "DELETE FROM native_skill_entries WHERE role=? AND bank=?");
    del.number(1, role); del.number(2, bank); del.write();
    for (const auto& row : state.skills) {
        Statement ins(db, "INSERT INTO native_skill_entries(role,bank,skill_id,rank,slot,commands) VALUES(?,?,?,?,?,?)");
        ins.number(1, role); ins.number(2, bank); ins.number(3, row.id);
        ins.number(4, row.rank); ins.number(5, row.slot); ins.bind_bytes(6, row.commands);
        ins.write();
    }
    Statement del_vp(db, "DELETE FROM native_skill_vp WHERE role=? AND bank=?");
    del_vp.number(1, role); del_vp.number(2, bank); del_vp.write();
    for (const auto& vi : state.vp_intensions) {
        Statement ins(db, "INSERT INTO native_skill_vp(role,bank,kind,idx,skill_id,opt,flag) VALUES(?,?,0,?,?,?,0)");
        ins.number(1, role); ins.number(2, bank); ins.number(3, vi.slot);
        ins.number(4, vi.id); ins.number(5, vi.option);
        ins.write();
    }
    for (std::size_t i = 0; i < state.vp_variations.size() && i < 5; ++i) {
        const auto& vv = state.vp_variations[i];
        Statement ins(db, "INSERT INTO native_skill_vp(role,bank,kind,idx,skill_id,opt,flag) VALUES(?,?,1,?,?,?,?)");
        ins.number(1, role); ins.number(2, bank); ins.number(3, static_cast<std::int64_t>(i));
        ins.number(4, vv.id); ins.number(5, vv.option); ins.number(6, vv.flag);
        ins.write();
    }
}

Store::SkillBankState load_or_init_skill_bank_locked(sqlite3* db, std::int64_t role, unsigned bank,
                                                     const Store::SkillProfile& profile, unsigned level) {
    namespace cat = dfo115::native_skill_catalog;
    ensure_skill_tree_tables(db);
    Statement q(db, "SELECT sp,tp,revision FROM native_skill_trees WHERE role=? AND bank=?");
    q.number(1, role); q.number(2, bank);
    if (!q.next()) {
        auto fresh = make_default_skill_bank(db, role, bank, profile, level);
        write_skill_bank_locked(db, role, bank, fresh);
        return fresh;
    }
    Store::SkillBankState out{};
    out.sp = static_cast<std::uint16_t>(q.number(0));
    out.tp = static_cast<std::uint16_t>(q.number(1));
    out.revision = q.number(2);
    Statement rows(db, "SELECT skill_id,rank,slot,commands FROM native_skill_entries WHERE role=? AND bank=? ORDER BY skill_id");
    rows.number(1, role); rows.number(2, bank);
    while (rows.next()) {
        out.skills.push_back({
            static_cast<std::uint16_t>(rows.number(0)),
            static_cast<std::uint8_t>(rows.number(1)),
            static_cast<std::uint16_t>(rows.number(2)),
            rows.read_bytes(3)
        });
    }
    Statement vp_rows(db, "SELECT kind,idx,skill_id,opt,flag FROM native_skill_vp WHERE role=? AND bank=? ORDER BY kind,idx");
    vp_rows.number(1, role); vp_rows.number(2, bank);
    while (vp_rows.next()) {
        const auto kind = vp_rows.number(0);
        const auto idx = vp_rows.number(1);
        const auto sid = static_cast<std::uint16_t>(vp_rows.number(2));
        const auto opt = static_cast<std::uint32_t>(vp_rows.number(3));
        const auto flag = static_cast<std::uint8_t>(vp_rows.number(4));
        if (kind == 0 && idx <= 2) {
            out.vp_intensions.push_back({static_cast<std::uint8_t>(idx), sid, opt});
        } else if (kind == 1 && out.vp_variations.size() < 5) {
            out.vp_variations.push_back({sid, opt, flag});
        }
    }
    out.vp_point = compute_vp_point(profile, level, out.vp_variations.size());
    const auto total_earned = static_cast<std::uint32_t>(cat::cumulative_sp(level));
    const auto spent = compute_spent_sp(profile, out.skills);
    if (static_cast<std::uint32_t>(out.sp) + spent < total_earned) {
        const auto reconciled = total_earned - spent;
        out.sp = static_cast<std::uint16_t>(reconciled > 65535u ? 65535u : reconciled);
        out.revision = next_revision(out.revision);
        Statement upd(db, "UPDATE native_skill_trees SET sp=?,revision=? WHERE role=? AND bank=?");
        upd.number(1, out.sp); upd.number(2, out.revision);
        upd.number(3, role); upd.number(4, bank);
        upd.write();
    }
    return out;
}

Store::SkillTreePair load_both_skill_banks_locked(sqlite3* db, std::int64_t role,
                                                  const Store::SkillProfile& profile, unsigned level) {
    return {
        load_or_init_skill_bank_locked(db, role, 0, profile, level),
        load_or_init_skill_bank_locked(db, role, 1, profile, level)
    };
}
} // namespace

Store::SkillProfile Store::skill_profile(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_); Transaction tx(db_);
    check_skill_owner(db_, account, role);
    const auto out = read_skill_profile_locked(db_, role);
    tx.commit();
    return out;
}

Store::SkillProfile Store::set_skill_profile(std::int64_t account, std::int64_t role, SkillProfile profile) {
    if (profile.job > 17 || profile.adv > 5 || profile.awakening > 3)
        throw SkillTreeError("invalid skill profile");
    const std::scoped_lock lock(mu_); Transaction tx(db_);
    check_skill_owner(db_, account, role);
    ensure_skill_tree_tables(db_);
    Statement q(db_, "INSERT INTO native_skill_profiles(role,job,adv,awakening) VALUES(?,?,?,?) "
                     "ON CONFLICT(role) DO UPDATE SET job=excluded.job,adv=excluded.adv,awakening=excluded.awakening");
    q.number(1, role); q.number(2, profile.job); q.number(3, profile.adv); q.number(4, profile.awakening);
    q.write();
    tx.commit();
    return profile;
}

Store::SkillTreePair Store::load_skill_trees(std::int64_t account, std::int64_t role, unsigned level) {
    if (level < 1 || level > 115) throw SkillTreeError("invalid skill owner level");
    const std::scoped_lock lock(mu_); Transaction tx(db_);
    check_skill_owner(db_, account, role);
    const auto profile = read_skill_profile_locked(db_, role);
    auto out = load_both_skill_banks_locked(db_, role, profile, level);
    tx.commit();
    return out;
}

Store::SkillLearnResult Store::apply_skill_purchase(
    std::int64_t account, std::int64_t role, unsigned level, std::uint8_t bank,
    const std::vector<std::tuple<std::uint16_t, std::uint8_t, std::uint8_t>>& entries,
    const SkillVpMutation* vp) {
    namespace cat = dfo115::native_skill_catalog;
    const bool has_vp = vp && (vp->update_intensions || vp->update_variations);
    if (level < 1 || level > 115 || bank > 1 || (entries.empty() && !has_vp))
        throw SkillTreeError("invalid skill purchase arguments");
    const std::scoped_lock lock(mu_); Transaction tx(db_);
    check_skill_owner(db_, account, role);
    const auto profile = read_skill_profile_locked(db_, role);
    auto trees = load_both_skill_banks_locked(db_, role, profile, level);
    auto& tree = trees[bank];

    std::map<std::uint16_t, std::uint8_t> floor_ranks;
    for (const auto& [sid, rank] : cat::initial_skills(profile.job, profile.adv))
        floor_ranks[sid] = rank;

    std::map<std::uint16_t, std::uint8_t> known;
    std::map<std::uint16_t, std::uint16_t> slots;
    std::map<std::uint16_t, std::vector<std::uint8_t>> cmds;
    for (const auto& r : tree.skills) {
        known[r.id] = r.rank;
        slots[r.id] = r.slot;
        cmds[r.id] = r.commands;
    }

    int sp = static_cast<int>(tree.sp);
    std::map<std::uint16_t, bool> seen;
    std::vector<std::uint16_t> newly_learned;
    std::vector<std::uint16_t> changed_ids;
    std::vector<std::size_t> refund_indices;
    std::vector<std::size_t> learn_indices;
    changed_ids.reserve(entries.size());

    // Pre-validate all entries and partition refunds before learns so mixed
    // batches (e.g. Auto-Allocate / refund+learn at SP=0) succeed cleanly.
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& [sid, refund, delta] = entries[i];
        if (sid == 0 || sid == 0xffff || delta == 0 || refund > 1 || seen[sid])
            throw SkillTreeError("invalid skill mutation entry");
        if (!cat::find_skill(profile.job, sid))
            throw SkillTreeError("skill not in job catalog");
        seen[sid] = true;
        changed_ids.push_back(sid);
        if (refund == 1) refund_indices.push_back(i);
        else learn_indices.push_back(i);
    }

    // Pass 1: Process all refunds first to free SP.
    for (const auto idx : refund_indices) {
        const auto& [sid, refund, delta] = entries[idx];
        const auto* def = cat::find_skill(profile.job, sid);
        const int cur = known.contains(sid) ? static_cast<int>(known[sid]) : 0;
        const int floor_lv = floor_ranks.contains(sid) ? static_cast<int>(floor_ranks[sid]) : 0;
        const int target = cur - static_cast<int>(delta);
        if (target < floor_lv || target < 0)
            throw SkillTreeError("cannot refund below initial skill rank");
        for (int lv = cur; lv > target; --lv) {
            sp += compute_rank_sp_cost(*def, profile, lv);
            if (sp > 65535) throw SkillTreeError("SP refund overflow");
        }
        if (target == 0) {
            known.erase(sid);
            slots.erase(sid);
            cmds.erase(sid);
        } else {
            known[sid] = static_cast<std::uint8_t>(target);
        }
    }

    // Pass 2: Process all learns/upgrades (prerequisites checked in Pass 3 so
    // batches where pre_id > id succeed regardless of wire sort order).
    for (const auto idx : learn_indices) {
        const auto& [sid, refund, delta] = entries[idx];
        const auto* def = cat::find_skill(profile.job, sid);
        const int cur = known.contains(sid) ? static_cast<int>(known[sid]) : 0;
        const int target = cur + static_cast<int>(delta);
        if (target > 255) throw SkillTreeError("skill rank overflow");
        if (!def->has_cost() || !cat::eligible(*def, profile.adv, profile.awakening))
            throw SkillTreeError("skill rank ineligible or prerequisite unmet");
        const int limit = cat::max_rank_for(*def, profile.adv, profile.awakening);
        if (limit <= 0 || target > limit)
            throw SkillTreeError("skill rank ineligible or prerequisite unmet");
        for (int lv = cur + 1; lv <= target; ++lv) {
            if (static_cast<int>(level) < cat::required_level_for(*def, profile.adv, profile.awakening, lv))
                throw SkillTreeError("skill rank ineligible or prerequisite unmet");
            sp -= compute_rank_sp_cost(*def, profile, lv);
            if (sp < 0) throw SkillTreeError("not enough SP");
        }
        if (cur == 0 && target > 0) newly_learned.push_back(sid);
        known[sid] = static_cast<std::uint8_t>(target);
        if (!slots.contains(sid)) slots[sid] = 65535;
    }

    // Pass 3: Post-mutation prerequisite check across the full final skill state.
    for (const auto& [sid, rank] : known) {
        if (rank == 0) continue;
        const auto* def = cat::find_skill(profile.job, sid);
        if (!def) continue;
        if (floor_ranks.contains(sid) && rank <= floor_ranks[sid]) continue;
        for (std::size_t i = 0; i < 2; ++i) {
            if (def->pre_id[i] == 0) continue;
            const auto it = known.find(def->pre_id[i]);
            if (it == known.end() || it->second < def->pre_lv[i])
                throw SkillTreeError("skill prerequisite unmet");
        }
    }

    // Pass 4: Validate and apply VP evolution (intension) & enhancement (variation).
    if (vp && vp->update_intensions) {
        if (vp->intensions.size() > 3) throw SkillTreeError("too many VP intensions");
        std::array<bool, 3> used_vp_slots{};
        std::map<std::uint16_t, bool> used_vp_ids;
        for (const auto& vi : vp->intensions) {
            if (vi.slot > 2 || used_vp_slots[vi.slot] || vi.id == 0 || vi.id == 0xffff ||
                used_vp_ids[vi.id] || (vi.option != 1 && vi.option != 2) ||
                !known.contains(vi.id) || known[vi.id] == 0)
                throw SkillTreeError("invalid VP intension entry");
            used_vp_slots[vi.slot] = true;
            used_vp_ids[vi.id] = true;
        }
        tree.vp_intensions = vp->intensions;
    }
    if (vp && vp->update_variations) {
        if (vp->variations.size() > 5) throw SkillTreeError("too many VP variations");
        std::map<std::uint16_t, bool> used_var_ids;
        for (const auto& vv : vp->variations) {
            if (vv.id == 0 || vv.id == 0xffff || used_var_ids[vv.id] ||
                (vv.option != 1 && vv.option != 2) ||
                !known.contains(vv.id) || known[vv.id] == 0)
                throw SkillTreeError("invalid VP variation entry");
            used_var_ids[vv.id] = true;
        }
        tree.vp_variations = vp->variations;
    }
    std::erase_if(tree.vp_intensions, [&](const SkillVpIntension& vi) {
        return !known.contains(vi.id) || known[vi.id] == 0;
    });
    std::erase_if(tree.vp_variations, [&](const SkillVpVariation& vv) {
        return !known.contains(vv.id) || known[vv.id] == 0;
    });
    tree.vp_point = compute_vp_point(profile, level, tree.vp_variations.size());

    // Auto-slot newly learned active skills into free hotbar slots 0..13 (or book 14..254).
    std::array<bool, 256> used{};
    for (const auto& [sid, sl] : slots) {
        if (sl < 255) used[sl] = true;
    }
    for (const auto sid : newly_learned) {
        const auto* def = cat::find_skill(profile.job, sid);
        if (!def || !def->active()) continue;
        if (slots[sid] < 14) continue;
        std::uint16_t assigned = 65535;
        for (unsigned s = 0; s < 14; ++s) {
            if (!used[s]) { used[s] = true; assigned = static_cast<std::uint16_t>(s); break; }
        }
        if (assigned == 65535) {
            for (unsigned s = 14; s < 255; ++s) {
                if (!used[s]) { used[s] = true; assigned = static_cast<std::uint16_t>(s); break; }
            }
        }
        slots[sid] = assigned;
    }

    tree.sp = static_cast<std::uint16_t>(sp);
    tree.revision = next_revision(tree.revision);
    tree.skills.clear();
    for (const auto& [sid, rank] : known) {
        if (rank == 0) continue;
        tree.skills.push_back({sid, rank, slots.contains(sid) ? slots[sid] : std::uint16_t{65535},
                               cmds.contains(sid) ? cmds[sid] : std::vector<std::uint8_t>{}});
    }
    write_skill_bank_locked(db_, role, bank, tree);

    std::vector<SkillRow> changed;
    changed.reserve(changed_ids.size());
    for (const auto sid : changed_ids) {
        if (known.contains(sid) && known[sid] > 0) {
            changed.push_back({sid, known[sid], slots.contains(sid) ? slots[sid] : std::uint16_t{65535},
                               cmds.contains(sid) ? cmds[sid] : std::vector<std::uint8_t>{}});
        } else {
            changed.push_back({sid, 0, 65535, {}});
        }
    }
    tx.commit();
    return {trees, changed};
}

Store::SkillTreePair Store::reset_skill_tree(std::int64_t account, std::int64_t role, unsigned level, std::uint8_t bank) {
    if (level < 1 || level > 115 || bank > 1) throw SkillTreeError("invalid skill reset arguments");
    const std::scoped_lock lock(mu_); Transaction tx(db_);
    check_skill_owner(db_, account, role);
    const auto profile = read_skill_profile_locked(db_, role);
    auto trees = load_both_skill_banks_locked(db_, role, profile, level);
    const auto next_rev = next_revision(trees[bank].revision);
    trees[bank] = make_default_skill_bank(db_, role, bank, profile, level);
    trees[bank].revision = next_rev;
    write_skill_bank_locked(db_, role, bank, trees[bank]);
    tx.commit();
    return trees;
}

Store::SkillTreePair Store::move_skill_slot(std::int64_t account, std::int64_t role, unsigned level,
                                            std::uint8_t bank, std::uint8_t from, std::uint8_t to) {
    namespace cat = dfo115::native_skill_catalog;
    if (level < 1 || level > 115 || bank > 1 || from == 255 || from == to)
        throw SkillTreeError("invalid skill slot move arguments");
    const std::scoped_lock lock(mu_); Transaction tx(db_);
    check_skill_owner(db_, account, role);
    const auto profile = read_skill_profile_locked(db_, role);
    auto trees = load_both_skill_banks_locked(db_, role, profile, level);
    auto& tree = trees[bank];
    SkillRow* src_row = nullptr;
    for (auto& r : tree.skills) {
        if (r.slot == from) { src_row = &r; break; }
    }
    if (!src_row) throw SkillTreeError("source skill slot is empty");
    if (const auto* def = cat::find_skill(profile.job, src_row->id); def && !def->active())
        throw SkillTreeError("passive skill cannot occupy shortcut");
    if (to == 255) {
        src_row->slot = 65535;
    } else {
        SkillRow* dst_row = nullptr;
        for (auto& r : tree.skills) {
            if (r.slot == to) { dst_row = &r; break; }
        }
        if (dst_row) {
            if (const auto* def = cat::find_skill(profile.job, dst_row->id); def && !def->active())
                throw SkillTreeError("passive skill cannot occupy shortcut");
            dst_row->slot = from;
        }
        src_row->slot = to;
    }
    tree.revision = next_revision(tree.revision);
    write_skill_bank_locked(db_, role, bank, tree);
    tx.commit();
    return trees;
}

Store::SkillTreePair Store::move_skill_slots_batch(std::int64_t account, std::int64_t role, unsigned level,
                                                   std::uint8_t bank, const std::vector<std::pair<std::uint8_t, std::uint8_t>>& moves) {
    namespace cat = dfo115::native_skill_catalog;
    if (level < 1 || level > 115 || bank > 1 || moves.empty() || moves.size() > 64)
        throw SkillTreeError("invalid skill batch move arguments");
    const std::scoped_lock lock(mu_); Transaction tx(db_);
    check_skill_owner(db_, account, role);
    const auto profile = read_skill_profile_locked(db_, role);
    auto trees = load_both_skill_banks_locked(db_, role, profile, level);
    auto& tree = trees[bank];
    for (const auto& [from, to] : moves) {
        if (from == 255 || from == to)
            throw SkillTreeError("invalid skill slot move arguments");
        SkillRow* src_row = nullptr;
        for (auto& r : tree.skills) {
            if (r.slot == from) { src_row = &r; break; }
        }
        if (!src_row) throw SkillTreeError("source skill slot is empty");
        if (const auto* def = cat::find_skill(profile.job, src_row->id); def && !def->active())
            throw SkillTreeError("passive skill cannot occupy shortcut");
        if (to == 255) {
            src_row->slot = 65535;
        } else {
            SkillRow* dst_row = nullptr;
            for (auto& r : tree.skills) {
                if (r.slot == to) { dst_row = &r; break; }
            }
            if (dst_row) {
                if (const auto* def = cat::find_skill(profile.job, dst_row->id); def && !def->active())
                    throw SkillTreeError("passive skill cannot occupy shortcut");
                dst_row->slot = from;
            }
            src_row->slot = to;
        }
    }
    tree.revision = next_revision(tree.revision);
    write_skill_bank_locked(db_, role, bank, tree);
    tx.commit();
    return trees;
}

Store::SkillTreePair Store::save_skill_commands(std::int64_t account, std::int64_t role, unsigned level,
                                                std::uint8_t bank, const std::map<std::uint16_t, std::vector<std::uint8_t>>& cmds) {
    if (level < 1 || level > 115 || bank > 1) throw SkillTreeError("invalid skill command arguments");
    const std::scoped_lock lock(mu_); Transaction tx(db_);
    check_skill_owner(db_, account, role);
    const auto profile = read_skill_profile_locked(db_, role);
    auto trees = load_both_skill_banks_locked(db_, role, profile, level);
    auto& tree = trees[bank];
    for (const auto& [sid, seq] : cmds) {
        auto it = std::find_if(tree.skills.begin(), tree.skills.end(), [&](const SkillRow& r) { return r.id == sid; });
        if (it == tree.skills.end()) throw SkillTreeError("custom command for unlearned skill");
        it->commands = seq;
    }
    tree.revision = next_revision(tree.revision);
    write_skill_bank_locked(db_, role, bank, tree);
    tx.commit();
    return trees;
}

Store::SkillTreePair Store::grant_skill_level_sp(std::int64_t account, std::int64_t role,
                                                 unsigned old_level, unsigned new_level) {
    namespace cat = dfo115::native_skill_catalog;
    if (old_level < 1 || new_level <= old_level || new_level > 115)
        throw SkillTreeError("invalid skill SP level range");
    const std::scoped_lock lock(mu_); Transaction tx(db_);
    check_skill_owner(db_, account, role);
    const auto profile = read_skill_profile_locked(db_, role);
    auto trees = load_both_skill_banks_locked(db_, role, profile, old_level);
    std::uint32_t gain = 0;
    for (unsigned lv = old_level + 1; lv <= new_level; ++lv) gain += cat::sp_for_level(lv);
    for (unsigned bank = 0; bank < 2; ++bank) {
        const auto next = static_cast<std::uint32_t>(trees[bank].sp) + gain;
        trees[bank].sp = static_cast<std::uint16_t>(next > 65535u ? 65535u : next);
        trees[bank].revision = next_revision(trees[bank].revision);
        write_skill_bank_locked(db_, role, bank, trees[bank]);
    }
    tx.commit();
    return trees;
}

namespace {
std::int64_t now_utc_ms_store() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
std::string join_u32_csv(const std::vector<std::uint32_t>& v) {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i) out += ',';
        out += std::to_string(v[i]);
    }
    return out;
}
std::vector<std::uint32_t> split_u32_csv(std::string_view s) {
    std::vector<std::uint32_t> out;
    std::size_t pos = 0;
    while (pos < s.size()) {
        const auto comma = s.find(',', pos);
        const auto part = s.substr(pos, comma == std::string_view::npos ? s.size() - pos : comma - pos);
        if (!part.empty()) {
            try { out.push_back(static_cast<std::uint32_t>(std::stoul(std::string(part)))); } catch (...) {}
        }
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }
    return out;
}
std::string join_u8_csv(const std::vector<std::uint8_t>& v) {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i) out += ',';
        out += std::to_string(static_cast<unsigned>(v[i]));
    }
    return out;
}
std::vector<std::uint8_t> split_u8_csv(std::string_view s) {
    std::vector<std::uint8_t> out;
    for (const auto x : split_u32_csv(s)) {
        if (x <= 255) out.push_back(static_cast<std::uint8_t>(x));
    }
    return out;
}
Store::GuildRecord read_guild_row(Statement& q) {
    Store::GuildRecord g;
    g.id = static_cast<std::uint32_t>(q.number(0));
    g.name = q.str(1);
    g.level = static_cast<std::uint8_t>(q.number(2));
    g.sub_level = static_cast<std::uint8_t>(q.number(3));
    g.exp = static_cast<std::uint32_t>(q.number(4));
    g.exp_max = static_cast<std::uint32_t>(q.number(5));
    g.fund = static_cast<std::uint32_t>(q.number(6));
    g.mileage = static_cast<std::uint32_t>(q.number(7));
    g.mark = static_cast<std::uint32_t>(q.number(8));
    g.notice = q.str(9);
    g.promote_msg = q.str(10);
    g.master_char_id = q.number(11);
    g.master_name = q.str(12);
    g.join_mode = static_cast<std::uint8_t>(q.number(13));
    return g;
}
} // namespace

Store::WorldAnchor Store::load_world_anchor(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT has_return,return_town,return_area,return_x,return_y,last_seria_town,last_seria_area "
                     "FROM native_world_state WHERE role=?");
    q.number(1, role);
    if (!q.next()) return {};
    WorldAnchor a;
    a.has_return = q.number(0) != 0;
    a.return_town = static_cast<int>(q.number(1));
    a.return_area = static_cast<int>(q.number(2));
    a.return_x = static_cast<int>(q.number(3));
    a.return_y = static_cast<int>(q.number(4));
    a.last_seria_town = static_cast<int>(q.number(5));
    a.last_seria_area = static_cast<int>(q.number(6));
    return a;
}

void Store::save_world_anchor(std::int64_t account, std::int64_t role, const WorldAnchor& a) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "INSERT INTO native_world_state(role,has_return,return_town,return_area,return_x,return_y,last_seria_town,last_seria_area) "
                     "VALUES(?,?,?,?,?,?,?,?) ON CONFLICT(role) DO UPDATE SET "
                     "has_return=excluded.has_return,return_town=excluded.return_town,return_area=excluded.return_area,"
                     "return_x=excluded.return_x,return_y=excluded.return_y,"
                     "last_seria_town=excluded.last_seria_town,last_seria_area=excluded.last_seria_area");
    q.number(1, role);
    q.number(2, a.has_return ? 1 : 0);
    q.number(3, a.return_town);
    q.number(4, a.return_area);
    q.number(5, a.return_x);
    q.number(6, a.return_y);
    q.number(7, a.last_seria_town);
    q.number(8, a.last_seria_area);
    q.write();
    tx.commit();
}

namespace {
std::int64_t current_fatigue_day_key() {
    const auto now_sec = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    // Daily reset at 06:00 UTC+8 (22:00 UTC)
    return (now_sec + 8 * 3600 - 6 * 3600) / 86400;
}
} // namespace

Store::CharacterProfile Store::load_character_profile(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    const auto r = get_role(db_, account, role);
    if (!r) throw std::runtime_error("role ownership mismatch");
    bool has_cera = false, has_fp_day = false, has_mileage = false;
    bool has_max_fame = false, has_fame_bonus = false, has_fame_base_calc = false;
    {
        Statement ti(db_, "PRAGMA table_info(native_character_profile)");
        while (ti.next()) {
            const auto col = ti.str(1);
            if (col == "cera") has_cera = true;
            else if (col == "fatigue_reset_day") has_fp_day = true;
            else if (col == "mileage") has_mileage = true;
            else if (col == "max_fame") has_max_fame = true;
            else if (col == "fame_bonus") has_fame_bonus = true;
            else if (col == "fame_base_calc") has_fame_base_calc = true;
        }
    }
    if (!has_fp_day) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN fatigue_reset_day INTEGER NOT NULL DEFAULT 0;");
    }
    if (!has_mileage) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN mileage INTEGER NOT NULL DEFAULT 10000;");
    }
    if (!has_max_fame) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN max_fame INTEGER NOT NULL DEFAULT 0;");
    }
    if (!has_fame_bonus) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN fame_bonus INTEGER NOT NULL DEFAULT 0;");
    }
    if (!has_fame_base_calc) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN fame_base_calc INTEGER NOT NULL DEFAULT -1;");
    }
    const auto today = current_fatigue_day_key();
    Statement q(db_, has_cera
        ? "SELECT job,grow_type,level,exp,gold,fame,fatigue_used,fatigue_max,active_skill_tree,cera,fatigue_reset_day,mileage,max_fame,fame_bonus,fame_base_calc FROM native_character_profile WHERE role=?"
        : "SELECT job,grow_type,level,exp,gold,fame,fatigue_used,fatigue_max,active_skill_tree,0,fatigue_reset_day,mileage,max_fame,fame_bonus,fame_base_calc FROM native_character_profile WHERE role=?");
    q.number(1, role);
    if (!q.next()) {
        CharacterProfile p;
        p.level = static_cast<std::uint8_t>(std::clamp(r->level, 1, 115));
        p.fatigue_reset_day = today;
        return p;
    }
    auto fp_used = static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(6), 0, 65535));
    auto fp_max = static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(7), 0, 65535));
    if (fp_max == 0) fp_max = 156;
    auto fp_day = q.number(10);
    if (fp_day != today) {
        if (fp_used > 0) fp_used = 0;
        fp_day = today;
        Statement upd(db_, "UPDATE native_character_profile SET fatigue_used=?,fatigue_reset_day=? WHERE role=?");
        upd.number(1, fp_used);
        upd.number(2, fp_day);
        upd.number(3, role);
        upd.write();
    }
    const auto fame_val = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(5)));
    const auto max_fame_val = std::max(fame_val, static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(12))));
    const auto lv_val = static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(2), 1, 115));
    auto exp_val = static_cast<std::uint64_t>(std::max<std::int64_t>(0, q.number(3)));
    if (lv_val >= dfo115::native_progression::max_level_115) {
        exp_val = dfo115::native_progression::max_exp_115;
    } else {
        const auto min_e = dfo115::native_progression::min_exp_for_level_115(lv_val);
        if (exp_val < min_e) exp_val = min_e;
        if (exp_val > dfo115::native_progression::max_exp_115) exp_val = dfo115::native_progression::max_exp_115;
    }
    return {
        static_cast<std::uint8_t>(q.number(0)),
        static_cast<std::uint8_t>(q.number(1)),
        lv_val,
        exp_val,
        static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(4))),
        static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(9))),
        fame_val,
        fp_used,
        fp_max,
        static_cast<std::uint8_t>(q.number(8) ? 1 : 0),
        fp_day,
        static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(11))),
        max_fame_val,
        q.number(13),
        q.number(14)
    };
}

Store::CharacterProfile Store::save_character_profile(std::int64_t account, std::int64_t role, const CharacterProfile& p) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    bool has_cera = false, has_fp_day = false, has_mileage = false;
    bool has_max_fame = false, has_fame_bonus = false, has_fame_base_calc = false;
    {
        Statement ti(db_, "PRAGMA table_info(native_character_profile)");
        while (ti.next()) {
            const auto col = ti.str(1);
            if (col == "cera") has_cera = true;
            else if (col == "fatigue_reset_day") has_fp_day = true;
            else if (col == "mileage") has_mileage = true;
            else if (col == "max_fame") has_max_fame = true;
            else if (col == "fame_bonus") has_fame_bonus = true;
            else if (col == "fame_base_calc") has_fame_base_calc = true;
        }
    }
    if (!has_cera) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN cera INTEGER NOT NULL DEFAULT 0;");
    }
    if (!has_fp_day) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN fatigue_reset_day INTEGER NOT NULL DEFAULT 0;");
    }
    if (!has_mileage) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN mileage INTEGER NOT NULL DEFAULT 10000;");
    }
    if (!has_max_fame) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN max_fame INTEGER NOT NULL DEFAULT 0;");
    }
    if (!has_fame_bonus) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN fame_bonus INTEGER NOT NULL DEFAULT 0;");
    }
    if (!has_fame_base_calc) {
        exec(db_, "ALTER TABLE native_character_profile ADD COLUMN fame_base_calc INTEGER NOT NULL DEFAULT -1;");
    }
    const auto lv = static_cast<std::uint8_t>(std::clamp<int>(p.level, 1, 115));
    const std::uint16_t fp_max = p.fatigue_max == 0 ? std::uint16_t{156} : p.fatigue_max;
    const std::uint16_t fp_used = std::min<std::uint16_t>(p.fatigue_used, fp_max);
    const std::int64_t fp_day = p.fatigue_reset_day > 0 ? p.fatigue_reset_day : current_fatigue_day_key();
    const auto max_fame_val = std::max(p.fame, p.max_fame);
    bool had_prev = false;
    std::uint8_t prev_job = 0, prev_grow_type = 0, prev_level = 1;
    {
        Statement prev_q(db_, "SELECT job,grow_type,level FROM native_character_profile WHERE role=?");
        prev_q.number(1, role);
        if (prev_q.next()) {
            had_prev = true;
            prev_job = static_cast<std::uint8_t>(std::max<std::int64_t>(0, prev_q.number(0)));
            prev_grow_type = static_cast<std::uint8_t>(std::max<std::int64_t>(0, prev_q.number(1)));
            prev_level = static_cast<std::uint8_t>(std::clamp<std::int64_t>(prev_q.number(2), 1, 115));
        }
    }
    std::uint64_t eff_exp = p.exp;
    if (lv >= dfo115::native_progression::max_level_115) {
        eff_exp = dfo115::native_progression::max_exp_115;
    } else if (had_prev && lv < prev_level) {
        eff_exp = dfo115::native_progression::clamp_exp_for_level_115(lv, p.exp);
    } else {
        if (eff_exp > dfo115::native_progression::max_exp_115) eff_exp = dfo115::native_progression::max_exp_115;
        const auto min_e = dfo115::native_progression::min_exp_for_level_115(lv);
        if (eff_exp < min_e) eff_exp = min_e;
        if (had_prev && lv > prev_level) {
            const auto max_e = dfo115::native_progression::max_exp_for_level_115(lv);
            if (eff_exp > max_e) eff_exp = max_e;
        }
    }
    Statement q(db_, "INSERT INTO native_character_profile(role,job,grow_type,level,exp,gold,cera,fame,fatigue_used,fatigue_max,active_skill_tree,fatigue_reset_day,mileage,max_fame,fame_bonus,fame_base_calc) "
                     "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(role) DO UPDATE SET "
                     "job=excluded.job,grow_type=excluded.grow_type,level=excluded.level,exp=excluded.exp,"
                     "gold=excluded.gold,cera=excluded.cera,fame=excluded.fame,fatigue_used=excluded.fatigue_used,"
                     "fatigue_max=excluded.fatigue_max,active_skill_tree=excluded.active_skill_tree,fatigue_reset_day=excluded.fatigue_reset_day,mileage=excluded.mileage,"
                     "max_fame=excluded.max_fame,fame_bonus=excluded.fame_bonus,fame_base_calc=excluded.fame_base_calc");
    q.number(1, role);
    q.number(2, p.job);
    q.number(3, p.grow_type);
    q.number(4, lv);
    q.number(5, static_cast<std::int64_t>(eff_exp));
    q.number(6, p.gold);
    q.number(7, p.cera);
    q.number(8, p.fame);
    q.number(9, fp_used);
    q.number(10, fp_max);
    q.number(11, p.active_skill_tree ? 1 : 0);
    q.number(12, fp_day);
    q.number(13, p.mileage);
    q.number(14, max_fame_val);
    q.number(15, p.fame_bonus);
    q.number(16, p.fame_base_calc);
    q.write();

    // Keep native_skill_profiles and native_skill_trees synchronized with job/grow_type/level changes.
    ensure_skill_tree_tables(db_);
    const auto next_sp_prof = skill_profile_from_character(p.job, p.grow_type);
    bool had_skill_prof = false;
    {
        Statement spq(db_, "SELECT 1 FROM native_skill_profiles WHERE role=?");
        spq.number(1, role);
        had_skill_prof = spq.next();
    }
    bool has_trees = false;
    {
        Statement tq(db_, "SELECT 1 FROM native_skill_trees WHERE role=? LIMIT 1");
        tq.number(1, role);
        has_trees = tq.next();
    }
    const bool job_changed = had_prev && (prev_job != p.job);
    const bool grow_changed = had_prev && (prev_grow_type != p.grow_type);
    if (!had_skill_prof || job_changed || grow_changed) {
        Statement spu(db_, "INSERT INTO native_skill_profiles(role,job,adv,awakening) VALUES(?,?,?,?) "
                           "ON CONFLICT(role) DO UPDATE SET job=excluded.job,adv=excluded.adv,awakening=excluded.awakening");
        spu.number(1, role); spu.number(2, next_sp_prof.job);
        spu.number(3, next_sp_prof.adv); spu.number(4, next_sp_prof.awakening);
        spu.write();
    }
    if (has_trees) {
        namespace cat = dfo115::native_skill_catalog;
        if (job_changed) {
            for (unsigned bank = 0; bank < 2; ++bank) {
                std::int64_t next_rev = 1;
                Statement rq(db_, "SELECT revision FROM native_skill_trees WHERE role=? AND bank=?");
                rq.number(1, role); rq.number(2, bank);
                if (rq.next()) next_rev = next_revision(rq.number(0));
                auto fresh = make_default_skill_bank(db_, role, bank, next_sp_prof, lv);
                fresh.revision = next_rev;
                write_skill_bank_locked(db_, role, bank, fresh);
            }
        } else {
            if (had_prev && lv > prev_level) {
                std::uint32_t gain = 0;
                for (unsigned lvl = static_cast<unsigned>(prev_level) + 1; lvl <= lv; ++lvl)
                    gain += cat::sp_for_level(lvl);
                if (gain > 0) {
                    for (unsigned bank = 0; bank < 2; ++bank) {
                        Statement rq(db_, "SELECT sp,revision FROM native_skill_trees WHERE role=? AND bank=?");
                        rq.number(1, role); rq.number(2, bank);
                        if (rq.next()) {
                            const auto next_sp = static_cast<std::uint32_t>(rq.number(0)) + gain;
                            const auto next_rev = next_revision(rq.number(1));
                            Statement upd(db_, "UPDATE native_skill_trees SET sp=?,revision=? WHERE role=? AND bank=?");
                            upd.number(1, static_cast<std::uint16_t>(next_sp > 65535u ? 65535u : next_sp));
                            upd.number(2, next_rev);
                            upd.number(3, role); upd.number(4, bank);
                            upd.write();
                        }
                    }
                }
            } else if (had_prev && lv < prev_level) {
                const auto total_earned = static_cast<std::uint32_t>(cat::cumulative_sp(lv));
                for (unsigned bank = 0; bank < 2; ++bank) {
                    auto tree = load_or_init_skill_bank_locked(db_, role, bank, next_sp_prof, lv);
                    const auto spent = compute_spent_sp(next_sp_prof, tree.skills);
                    const auto target_sp = total_earned > spent ? (total_earned - spent) : 0u;
                    const auto clamped_sp = static_cast<std::uint16_t>(target_sp > 65535u ? 65535u : target_sp);
                    if (tree.sp > clamped_sp) {
                        tree.sp = clamped_sp;
                        tree.revision = next_revision(tree.revision);
                        Statement upd(db_, "UPDATE native_skill_trees SET sp=?,revision=? WHERE role=? AND bank=?");
                        upd.number(1, tree.sp);
                        upd.number(2, tree.revision);
                        upd.number(3, role); upd.number(4, bank);
                        upd.write();
                    }
                }
            }
            if (grow_changed || (!had_prev && (next_sp_prof != Store::SkillProfile{0, 0, 0}))) {
                const auto grants = cat::initial_skills(next_sp_prof.job, next_sp_prof.adv);
                for (unsigned bank = 0; bank < 2; ++bank) {
                    auto tree = load_or_init_skill_bank_locked(db_, role, bank, next_sp_prof, lv);
                    bool modified = false;
                    for (const auto& [sid, rank] : grants) {
                        auto it = std::find_if(tree.skills.begin(), tree.skills.end(),
                                               [&](const SkillRow& r) { return r.id == sid; });
                        if (it == tree.skills.end()) {
                            tree.skills.push_back({sid, rank, 65535, {}});
                            modified = true;
                        } else if (it->rank < rank) {
                            it->rank = rank;
                            modified = true;
                        }
                    }
                    if (modified) {
                        std::sort(tree.skills.begin(), tree.skills.end(),
                                  [](const SkillRow& a, const SkillRow& b) { return a.id < b.id; });
                        tree.revision = next_revision(tree.revision);
                        write_skill_bank_locked(db_, role, bank, tree);
                    }
                }
            }
        }
    }
    if (one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_guild_members'")) {
        Statement gupd(db_, "UPDATE native_guild_members SET level=?,job=? WHERE character_id=?");
        gupd.number(1, lv);
        gupd.number(2, p.job);
        gupd.number(3, role);
        gupd.write();
    }
    tx.commit();
    auto out = p;
    out.level = lv;
    out.exp = eff_exp;
    return out;
}

Store::CharacterStats Store::load_character_stats(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_character_stats'"))
        return {};
    Statement q(db_, "SELECT enabled,hp_max,mp_max,str,intl,vit,spr,elem_fire,elem_water,elem_light,elem_dark,"
                     "move_speed,attack_speed,cast_speed,hit_recovery,jump_power,inventory_limit "
                     "FROM native_character_stats WHERE role=?");
    q.number(1, role);
    if (!q.next()) return {};
    CharacterStats s;
    s.enabled = q.number(0) != 0;
    s.hp_max = static_cast<std::uint32_t>(std::max<std::int64_t>(1, q.number(1)));
    s.mp_max = static_cast<std::uint32_t>(std::max<std::int64_t>(1, q.number(2)));
    s.str = static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(3), 0, 65535));
    s.intl = static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(4), 0, 65535));
    s.vit = static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(5), 0, 65535));
    s.spr = static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(6), 0, 65535));
    s.elem_fire = static_cast<std::int16_t>(std::clamp<std::int64_t>(q.number(7), -30000, 30000));
    s.elem_water = static_cast<std::int16_t>(std::clamp<std::int64_t>(q.number(8), -30000, 30000));
    s.elem_light = static_cast<std::int16_t>(std::clamp<std::int64_t>(q.number(9), -30000, 30000));
    s.elem_dark = static_cast<std::int16_t>(std::clamp<std::int64_t>(q.number(10), -30000, 30000));
    s.move_speed = static_cast<std::uint32_t>(std::clamp<std::int64_t>(q.number(11), 0, 100000));
    s.attack_speed = static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(12), 0, 65535));
    s.cast_speed = static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(13), 0, 65535));
    s.hit_recovery = static_cast<std::int16_t>(std::clamp<std::int64_t>(q.number(14), 0, 30000));
    s.jump_power = static_cast<std::int16_t>(std::clamp<std::int64_t>(q.number(15), 0, 30000));
    s.inventory_limit = static_cast<std::int32_t>(std::clamp<std::int64_t>(q.number(16), 0, 999999999));
    return s;
}

Store::CharacterStats Store::save_character_stats(std::int64_t account, std::int64_t role, const CharacterStats& s) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    exec(db_,
        "CREATE TABLE IF NOT EXISTS native_character_stats("
        "role INTEGER PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,"
        "enabled INTEGER NOT NULL DEFAULT 0,"
        "hp_max INTEGER NOT NULL DEFAULT 5200,"
        "mp_max INTEGER NOT NULL DEFAULT 4800,"
        "str INTEGER NOT NULL DEFAULT 1015,"
        "intl INTEGER NOT NULL DEFAULT 1015,"
        "vit INTEGER NOT NULL DEFAULT 985,"
        "spr INTEGER NOT NULL DEFAULT 985,"
        "elem_fire INTEGER NOT NULL DEFAULT 0,"
        "elem_water INTEGER NOT NULL DEFAULT 0,"
        "elem_light INTEGER NOT NULL DEFAULT 200,"
        "elem_dark INTEGER NOT NULL DEFAULT -200,"
        "move_speed INTEGER NOT NULL DEFAULT 8500,"
        "attack_speed INTEGER NOT NULL DEFAULT 8500,"
        "cast_speed INTEGER NOT NULL DEFAULT 7000,"
        "hit_recovery INTEGER NOT NULL DEFAULT 6000,"
        "jump_power INTEGER NOT NULL DEFAULT 4300,"
        "inventory_limit INTEGER NOT NULL DEFAULT 480000);");
    Statement q(db_,
        "INSERT INTO native_character_stats(role,enabled,hp_max,mp_max,str,intl,vit,spr,"
        "elem_fire,elem_water,elem_light,elem_dark,move_speed,attack_speed,cast_speed,"
        "hit_recovery,jump_power,inventory_limit) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) "
        "ON CONFLICT(role) DO UPDATE SET enabled=excluded.enabled,hp_max=excluded.hp_max,mp_max=excluded.mp_max,"
        "str=excluded.str,intl=excluded.intl,vit=excluded.vit,spr=excluded.spr,"
        "elem_fire=excluded.elem_fire,elem_water=excluded.elem_water,elem_light=excluded.elem_light,elem_dark=excluded.elem_dark,"
        "move_speed=excluded.move_speed,attack_speed=excluded.attack_speed,cast_speed=excluded.cast_speed,"
        "hit_recovery=excluded.hit_recovery,jump_power=excluded.jump_power,inventory_limit=excluded.inventory_limit");
    q.number(1, role);
    q.number(2, s.enabled ? 1 : 0);
    q.number(3, std::max<std::uint32_t>(1, s.hp_max));
    q.number(4, std::max<std::uint32_t>(1, s.mp_max));
    q.number(5, s.str);
    q.number(6, s.intl);
    q.number(7, s.vit);
    q.number(8, s.spr);
    q.number(9, s.elem_fire);
    q.number(10, s.elem_water);
    q.number(11, s.elem_light);
    q.number(12, s.elem_dark);
    q.number(13, s.move_speed);
    q.number(14, s.attack_speed);
    q.number(15, s.cast_speed);
    q.number(16, s.hit_recovery);
    q.number(17, s.jump_power);
    q.number(18, s.inventory_limit);
    q.write();
    tx.commit();
    return s;
}

std::vector<Store::QuestRecord> Store::load_quests(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT quest_id,status,progress,updated_utc_ms FROM native_quests WHERE role=? ORDER BY quest_id");
    q.number(1, role);
    std::vector<QuestRecord> out;
    while (q.next()) {
        out.push_back({
            static_cast<std::uint16_t>(q.number(0)),
            q.str(1),
            static_cast<std::uint32_t>(q.number(2)),
            q.number(3)
        });
    }
    return out;
}

void Store::accept_quest(std::int64_t account, std::int64_t role, std::uint16_t quest_id, std::uint32_t progress) {
    if (quest_id == 0 || quest_id == 0xffff) throw std::runtime_error("invalid quest id");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "INSERT INTO native_quests(role,quest_id,status,progress,updated_utc_ms) "
                     "VALUES(?,?,'active',?,?) ON CONFLICT(role,quest_id) DO UPDATE SET "
                     "status='active',progress=excluded.progress,updated_utc_ms=excluded.updated_utc_ms");
    q.number(1, role); q.number(2, quest_id); q.number(3, progress); q.number(4, now_utc_ms_store());
    q.write();
    tx.commit();
}

void Store::update_quest_progress(std::int64_t account, std::int64_t role, std::uint16_t quest_id, std::uint32_t progress) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "UPDATE native_quests SET progress=?,updated_utc_ms=? WHERE role=? AND quest_id=? AND status='active'");
    q.number(1, progress); q.number(2, now_utc_ms_store()); q.number(3, role); q.number(4, quest_id);
    q.write();
    tx.commit();
}

void Store::abandon_quest(std::int64_t account, std::int64_t role, std::uint16_t quest_id) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "DELETE FROM native_quests WHERE role=? AND quest_id=? AND status='active'");
    q.number(1, role); q.number(2, quest_id);
    q.write();
    tx.commit();
}

void Store::complete_quest(std::int64_t account, std::int64_t role, std::uint16_t quest_id) {
    if (quest_id == 0 || quest_id == 0xffff) throw std::runtime_error("invalid quest id");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "INSERT INTO native_quests(role,quest_id,status,progress,updated_utc_ms) "
                     "VALUES(?,?,'completed',1,?) ON CONFLICT(role,quest_id) DO UPDATE SET "
                     "status='completed',progress=1,updated_utc_ms=excluded.updated_utc_ms");
    q.number(1, role); q.number(2, quest_id); q.number(3, now_utc_ms_store());
    q.write();
    tx.commit();
}

std::optional<std::vector<std::uint32_t>> Store::load_quest_alarms(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_quest_alarms'")) {
        return std::nullopt;
    }
    Statement q(db_, "SELECT alarms_csv FROM native_quest_alarms WHERE role=?");
    q.number(1, role);
    if (!q.next()) return std::nullopt;
    const auto csv = q.str(0);
    std::vector<std::uint32_t> out;
    std::size_t start = 0;
    while (start < csv.size() && out.size() < 4) {
        const auto comma = csv.find(',', start);
        const auto tok = comma == std::string::npos ? csv.substr(start) : csv.substr(start, comma - start);
        if (!tok.empty()) {
            try {
                const auto v = static_cast<std::uint32_t>(std::stoul(tok));
                if (v > 0 && v < 65535u && std::find(out.begin(), out.end(), v) == out.end()) {
                    out.push_back(v);
                }
            } catch (...) {}
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return out;
}

void Store::save_quest_alarms(std::int64_t account, std::int64_t role, const std::vector<std::uint32_t>& ids) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    exec(db_, "CREATE TABLE IF NOT EXISTS native_quest_alarms("
              "role INTEGER NOT NULL PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,"
              "alarms_csv TEXT NOT NULL DEFAULT '');");
    std::vector<std::uint32_t> clean;
    clean.reserve(4);
    for (const auto id : ids) {
        if (id == 0 || id >= 65535u) continue;
        if (std::find(clean.begin(), clean.end(), id) != clean.end()) continue;
        clean.push_back(id);
        if (clean.size() >= 4) break;
    }
    std::string csv;
    for (std::size_t i = 0; i < clean.size(); ++i) {
        if (i > 0) csv.push_back(',');
        csv += std::to_string(clean[i]);
    }
    Statement q(db_, "INSERT INTO native_quest_alarms(role,alarms_csv) VALUES(?,?) "
                     "ON CONFLICT(role) DO UPDATE SET alarms_csv=excluded.alarms_csv");
    q.number(1, role);
    q.str(2, csv);
    q.write();
    tx.commit();
}

std::vector<NativeInventoryItem> Store::grant_inventory_item(std::int64_t account, std::int64_t role,
    std::uint32_t template_id, std::uint32_t amount, const InventoryGrantPolicy& policy,
    std::uint16_t preferred_slot) {
    if (template_id == 0 || amount == 0)
        throw std::runtime_error("invalid grant_inventory_item args");
    if (policy.slot_min < 1 || policy.slot_max < policy.slot_min || policy.slot_max > 32767)
        throw std::runtime_error("invalid inventory grant slot range");
    const int search_max = static_cast<int>(std::min<std::uint16_t>(32767u, std::max(policy.slot_max, policy.stack_slot_max)));
    const int slot_min = static_cast<int>(policy.slot_min);
    const int slot_max = static_cast<int>(policy.slot_max);
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");

    std::unordered_set<int> used;
    Statement occ(db_, "SELECT slot FROM native_inventory WHERE role=?");
    occ.number(1, role);
    while (occ.next()) {
        used.insert(static_cast<int>(occ.number(0)));
    }

    auto alloc_slot = [&](bool allow_preferred) -> int {
        if (allow_preferred && preferred_slot >= policy.slot_min && preferred_slot <= policy.slot_max) {
            const int pref = static_cast<int>(preferred_slot);
            if (!used.contains(pref)) {
                used.insert(pref);
                return pref;
            }
        }
        for (int s = slot_min; s <= slot_max; ++s) {
            if (!used.contains(s)) {
                used.insert(s);
                return s;
            }
        }
        return 0;
    };

    std::vector<NativeInventoryItem> out;
    if (!policy.stackable) {
        if (amount > 64u)
            throw NativeInventoryMoveRejected("equipment grant amount exceeds tab capacity");
        out.reserve(amount);
        for (std::uint32_t i = 0; i < amount; ++i) {
            const int slot = alloc_slot(i == 0u);
            if (slot == 0)
                throw NativeInventoryMoveRejected("inventory tab full");
            Statement ins(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,0,?,1)");
            ins.number(1, role);
            ins.number(2, slot);
            ins.number(3, template_id);
            ins.number(4, policy.durability);
            ins.write();
            out.push_back({slot, template_id, 0u, policy.durability, 1});
        }
        tx.commit();
        return out;
    }

    const std::uint32_t cap = std::max<std::uint32_t>(1u, policy.stack_limit);
    std::uint32_t remaining = amount;
    struct ExistingStack { int slot; std::uint32_t qty; std::int64_t rev; };
    std::vector<ExistingStack> stacks;
    {
        Statement find_stack(db_, "SELECT slot,data,revision FROM native_inventory "
                                  "WHERE role=? AND template_id=? AND durability=0 AND slot>=? AND slot<=? "
                                  "ORDER BY slot");
        find_stack.number(1, role);
        find_stack.number(2, template_id);
        find_stack.number(3, slot_min);
        find_stack.number(4, search_max);
        while (find_stack.next()) {
            const int s = static_cast<int>(find_stack.number(0));
            const auto d = static_cast<std::uint32_t>(find_stack.number(1));
            const auto r = find_stack.number(2);
            if (d < cap) stacks.push_back({s, d, r});
        }
    }
    for (const auto& st : stacks) {
        if (remaining == 0) break;
        const std::uint32_t room = cap - st.qty;
        const std::uint32_t take = std::min(remaining, room);
        const std::uint32_t next_qty = st.qty + take;
        const std::int64_t next_rev = next_revision(st.rev);
        Statement upd(db_, "UPDATE native_inventory SET data=?,revision=? WHERE role=? AND slot=?");
        upd.number(1, next_qty);
        upd.number(2, next_rev);
        upd.number(3, role);
        upd.number(4, st.slot);
        upd.write();
        out.push_back({st.slot, template_id, next_qty, 0u, next_rev});
        remaining -= take;
    }

    bool first_new = true;
    while (remaining > 0) {
        const int slot = alloc_slot(first_new);
        first_new = false;
        if (slot == 0)
            throw NativeInventoryMoveRejected("inventory tab full");
        const std::uint32_t take = std::min(remaining, cap);
        Statement ins(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,0,1)");
        ins.number(1, role);
        ins.number(2, slot);
        ins.number(3, template_id);
        ins.number(4, take);
        ins.write();
        out.push_back({slot, template_id, take, 0u, 1});
        remaining -= take;
    }
    tx.commit();
    return out;
}

std::size_t Store::repair_inventory_classification(std::int64_t account, std::int64_t role,
    const std::function<std::optional<InventoryGrantPolicy>(std::uint32_t)>& classify) {
    if (!classify) return 0;
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");

    std::vector<NativeInventoryItem> rows;
    std::unordered_set<int> used;
    {
        Statement q(db_, "SELECT slot,template_id,data,durability,revision FROM native_inventory WHERE role=? ORDER BY slot");
        q.number(1, role);
        while (q.next()) {
            const auto item = read_inventory_item(q);
            rows.push_back(item);
            used.insert(item.slot);
        }
    }
    if (rows.empty()) return 0;

    std::size_t repaired = 0;
    for (const auto& item : rows) {
        const auto maybe_pol = classify(item.template_id);
        if (!maybe_pol) continue;
        const auto& pol = *maybe_pol;
        if (pol.slot_min < 1 || pol.slot_max < pol.slot_min || pol.slot_max > 32767) continue;
        const int search_max = static_cast<int>(std::min<std::uint16_t>(32767u, std::max(pol.slot_max, pol.stack_slot_max)));
        const int slot_min = static_cast<int>(pol.slot_min);
        const int slot_max = static_cast<int>(pol.slot_max);
        const bool in_quick = pol.allow_quickslots && item.slot >= 1 && item.slot <= 8;
        const bool in_tab = (item.slot >= slot_min && item.slot <= search_max) || in_quick;

        if (!pol.stackable) {
            const bool bad_data = (item.data != 0u);
            const bool bad_dur = (item.durability == 0u && pol.durability > 0u);
            if (in_tab && !bad_data && !bad_dur) continue;

            const std::uint16_t target_dur = item.durability > 0u ? item.durability : pol.durability;
            const std::int64_t next_rev = next_revision(item.revision);
            if (in_tab && item.data <= 1u) {
                Statement upd(db_, "UPDATE native_inventory SET data=0,durability=?,revision=? WHERE role=? AND slot=?");
                upd.number(1, target_dur);
                upd.number(2, next_rev);
                upd.number(3, role);
                upd.number(4, item.slot);
                upd.write();
                ++repaired;
                continue;
            }

            const std::uint32_t count = (item.data >= 1u && item.data <= 16u) ? item.data : 1u;
            std::vector<int> targets;
            targets.reserve(count);
            auto is_taken = [&](int s) {
                if (s == item.slot) return false; // Will be vacated by this repair.
                if (used.contains(s)) return true;
                return std::find(targets.begin(), targets.end(), s) != targets.end();
            };
            for (std::uint32_t i = 0; i < count; ++i) {
                int picked = 0;
                for (int s = slot_min; s <= slot_max; ++s) {
                    if (!is_taken(s)) { picked = s; break; }
                }
                if (!picked) {
                    for (int s = slot_max + 1; s <= search_max; ++s) {
                        if (!is_taken(s)) { picked = s; break; }
                    }
                }
                if (!picked) break;
                targets.push_back(picked);
            }
            if (targets.size() != count) continue; // Keep original row intact if target tab is completely full.

            Statement del(db_, "DELETE FROM native_inventory WHERE role=? AND slot=?");
            del.number(1, role);
            del.number(2, item.slot);
            del.write();
            used.erase(item.slot);
            for (const int dst : targets) {
                Statement ins(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,0,?,?)");
                ins.number(1, role);
                ins.number(2, dst);
                ins.number(3, item.template_id);
                ins.number(4, target_dur);
                ins.number(5, next_rev);
                ins.write();
                used.insert(dst);
            }
            ++repaired;
            continue;
        }

        if (in_tab) continue;

        const std::uint32_t cap = std::max<std::uint32_t>(1u, pol.stack_limit);
        std::uint32_t remaining = item.data == 0u ? 1u : item.data;
        const std::int64_t next_rev = next_revision(item.revision);

        struct DestStack { int slot; std::uint32_t qty; std::int64_t rev; };
        std::vector<DestStack> dst_stacks;
        std::uint64_t available = 0;
        {
            Statement qd(db_, "SELECT slot,data,revision FROM native_inventory "
                              "WHERE role=? AND template_id=? AND durability=0 AND slot>=? AND slot<=? ORDER BY slot");
            qd.number(1, role);
            qd.number(2, item.template_id);
            qd.number(3, slot_min);
            qd.number(4, search_max);
            while (qd.next()) {
                const int s = static_cast<int>(qd.number(0));
                const auto d = static_cast<std::uint32_t>(qd.number(1));
                const auto r = qd.number(2);
                if (d < cap) {
                    dst_stacks.push_back({s, d, r});
                    available += static_cast<std::uint64_t>(cap - d);
                }
            }
        }
        std::vector<int> new_slots;
        std::uint64_t needed_after_merge = remaining > available ? (remaining - available) : 0;
        if (needed_after_merge > 0) {
            const std::uint64_t slots_needed = (needed_after_merge + cap - 1u) / cap;
            for (int s = slot_min; s <= slot_max && new_slots.size() < slots_needed; ++s) {
                if (!used.contains(s)) new_slots.push_back(s);
            }
            for (int s = slot_max + 1; s <= search_max && new_slots.size() < slots_needed; ++s) {
                if (!used.contains(s)) new_slots.push_back(s);
            }
            if (new_slots.size() < slots_needed) continue; // Keep original row intact if target tab is full.
        }

        Statement del(db_, "DELETE FROM native_inventory WHERE role=? AND slot=?");
        del.number(1, role);
        del.number(2, item.slot);
        del.write();
        used.erase(item.slot);

        for (const auto& st : dst_stacks) {
            if (remaining == 0) break;
            const std::uint32_t take = std::min(remaining, cap - st.qty);
            Statement upd(db_, "UPDATE native_inventory SET data=?,revision=? WHERE role=? AND slot=?");
            upd.number(1, st.qty + take);
            upd.number(2, next_revision(st.rev));
            upd.number(3, role);
            upd.number(4, st.slot);
            upd.write();
            remaining -= take;
        }
        for (const int dst : new_slots) {
            if (remaining == 0) break;
            const std::uint32_t take = std::min(remaining, cap);
            Statement ins(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,0,?)");
            ins.number(1, role);
            ins.number(2, dst);
            ins.number(3, item.template_id);
            ins.number(4, take);
            ins.number(5, next_rev);
            ins.write();
            used.insert(dst);
            remaining -= take;
        }
        ++repaired;
    }

    if (repaired > 0) tx.commit();
    return repaired;
}

NativeInventoryItem Store::add_inventory_item(std::int64_t account, std::int64_t role,
    std::uint32_t template_id, std::uint32_t amount, std::uint16_t durability, std::uint16_t preferred_slot) {
    InventoryGrantPolicy policy{};
    if (durability > 0u) {
        policy.slot_min = 9u;
        policy.slot_max = 48u;
        policy.stack_slot_max = 64u;
        policy.stack_limit = 1u;
        policy.durability = durability;
        policy.stackable = false;
        policy.allow_quickslots = false;
    } else {
        policy.slot_min = 65u;
        policy.slot_max = 104u;
        policy.stack_slot_max = 120u;
        policy.stack_limit = 1000000u;
        policy.durability = 0u;
        policy.stackable = true;
        policy.allow_quickslots = true;
    }
    const auto added = grant_inventory_item(account, role, template_id, amount, policy, preferred_slot);
    if (added.empty()) throw std::runtime_error("grant_inventory_item returned empty");
    return added.front();
}

std::optional<NativeInventoryItem> Store::consume_inventory_item(std::int64_t account, std::int64_t role,
    std::uint16_t slot, std::uint32_t amount) {
    if (slot == 0 || amount == 0) throw NativeConsumableRejected("invalid consume args");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");
    q.number(1, role); q.number(2, slot);
    if (!q.next()) throw NativeConsumableRejected("item not found");
    const auto tpl = static_cast<std::uint32_t>(q.number(0));
    const auto cur = static_cast<std::uint32_t>(q.number(1));
    const auto dur = static_cast<std::uint16_t>(q.number(2));
    const auto rev = q.number(3);
    if (cur < amount) throw NativeConsumableRejected("insufficient quantity");
    if (cur == amount) {
        Statement del(db_, "DELETE FROM native_inventory WHERE role=? AND slot=?");
        del.number(1, role); del.number(2, slot); del.write();
        tx.commit();
        return std::nullopt;
    }
    const auto rem = cur - amount;
    const auto next_rev = next_revision(rev);
    Statement upd(db_, "UPDATE native_inventory SET data=?,revision=? WHERE role=? AND slot=?");
    upd.number(1, rem); upd.number(2, next_rev); upd.number(3, role); upd.number(4, slot); upd.write();
    tx.commit();
    return NativeInventoryItem{static_cast<int>(slot), tpl, rem, dur, next_rev};
}

void Store::delete_inventory_slot(std::int64_t account, std::int64_t role, std::uint16_t slot) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement del(db_, "DELETE FROM native_inventory WHERE role=? AND slot=?");
    del.number(1, role); del.number(2, slot); del.write();
    tx.commit();
}

NativeInventoryItem Store::move_any_inventory_item(std::int64_t account, std::int64_t role,
    std::uint16_t src_slot, std::uint16_t dst_slot) {
    if (src_slot == 0 || dst_slot == 0 || src_slot == dst_slot)
        throw NativeInventoryMoveRejected("invalid inventory move slots");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement qs(db_, "SELECT template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");
    qs.number(1, role); qs.number(2, src_slot);
    if (!qs.next()) throw NativeInventoryMoveRejected("source slot empty");
    const auto s_tpl = static_cast<std::uint32_t>(qs.number(0));
    const auto s_data = static_cast<std::uint32_t>(qs.number(1));
    const auto s_dur = static_cast<std::uint16_t>(qs.number(2));
    const auto s_rev = next_revision(qs.number(3));
    Statement qd(db_, "SELECT template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");
    qd.number(1, role); qd.number(2, dst_slot);
    if (!qd.next()) {
        Statement upd(db_, "UPDATE native_inventory SET slot=?,revision=? WHERE role=? AND slot=?");
        upd.number(1, dst_slot); upd.number(2, s_rev); upd.number(3, role); upd.number(4, src_slot); upd.write();
        tx.commit();
        return {static_cast<int>(dst_slot), s_tpl, s_data, s_dur, s_rev};
    }
    const auto d_tpl = static_cast<std::uint32_t>(qd.number(0));
    const auto d_data = static_cast<std::uint32_t>(qd.number(1));
    const auto d_dur = static_cast<std::uint16_t>(qd.number(2));
    const auto d_rev = next_revision(qd.number(3));
    Statement del(db_, "DELETE FROM native_inventory WHERE role=? AND slot IN(?,?)");
    del.number(1, role); del.number(2, src_slot); del.number(3, dst_slot); del.write();
    Statement ins1(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)");
    ins1.number(1, role); ins1.number(2, dst_slot); ins1.number(3, s_tpl); ins1.number(4, s_data); ins1.number(5, s_dur); ins1.number(6, s_rev); ins1.write();
    Statement ins2(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)");
    ins2.number(1, role); ins2.number(2, src_slot); ins2.number(3, d_tpl); ins2.number(4, d_data); ins2.number(5, d_dur); ins2.number(6, d_rev); ins2.write();
    tx.commit();
    return {static_cast<int>(dst_slot), s_tpl, s_data, s_dur, s_rev};
}

void Store::equip_any_item(std::int64_t account, std::int64_t role, std::uint16_t bag_slot, std::uint16_t equip_slot) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement qb(db_, "SELECT template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");
    qb.number(1, role); qb.number(2, bag_slot);
    if (!qb.next()) throw NativeEquipmentRejected("bag item missing");
    const auto b_tpl = static_cast<std::uint32_t>(qb.number(0));
    const auto b_data = static_cast<std::uint32_t>(qb.number(1));
    const auto b_dur = static_cast<std::uint16_t>(qb.number(2));
    const auto b_rev = next_revision(qb.number(3));
    Statement qe(db_, "SELECT template_id,data,durability,revision FROM native_equipment_any WHERE role=? AND slot=?");
    qe.number(1, role); qe.number(2, equip_slot);
    if (qe.next()) {
        const auto e_tpl = static_cast<std::uint32_t>(qe.number(0));
        const auto e_data = static_cast<std::uint32_t>(qe.number(1));
        const auto e_dur = static_cast<std::uint16_t>(qe.number(2));
        const auto e_rev = next_revision(qe.number(3));
        Statement ub(db_, "UPDATE native_inventory SET template_id=?,data=?,durability=?,revision=? WHERE role=? AND slot=?");
        ub.number(1, e_tpl); ub.number(2, e_data); ub.number(3, e_dur); ub.number(4, e_rev); ub.number(5, role); ub.number(6, bag_slot); ub.write();
    } else {
        Statement db_del(db_, "DELETE FROM native_inventory WHERE role=? AND slot=?");
        db_del.number(1, role); db_del.number(2, bag_slot); db_del.write();
    }
    Statement ue(db_, "INSERT INTO native_equipment_any(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?) "
                      "ON CONFLICT(role,slot) DO UPDATE SET template_id=excluded.template_id,data=excluded.data,durability=excluded.durability,revision=excluded.revision");
    ue.number(1, role); ue.number(2, equip_slot); ue.number(3, b_tpl); ue.number(4, b_data); ue.number(5, b_dur); ue.number(6, b_rev); ue.write();
    tx.commit();
}

void Store::unequip_any_item(std::int64_t account, std::int64_t role, std::uint16_t equip_slot, std::uint16_t bag_slot) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement qe(db_, "SELECT template_id,data,durability,revision FROM native_equipment_any WHERE role=? AND slot=?");
    qe.number(1, role); qe.number(2, equip_slot);
    if (!qe.next()) throw NativeEquipmentRejected("equipped item missing");
    const auto e_tpl = static_cast<std::uint32_t>(qe.number(0));
    const auto e_data = static_cast<std::uint32_t>(qe.number(1));
    const auto e_dur = static_cast<std::uint16_t>(qe.number(2));
    const auto e_rev = next_revision(qe.number(3));
    Statement qb(db_, "SELECT count(*) FROM native_inventory WHERE role=? AND slot=?");
    qb.number(1, role); qb.number(2, bag_slot);
    if (qb.next() && qb.number(0) > 0) throw NativeEquipmentRejected("destination bag slot occupied");
    Statement del(db_, "DELETE FROM native_equipment_any WHERE role=? AND slot=?");
    del.number(1, role); del.number(2, equip_slot); del.write();
    Statement ins(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)");
    ins.number(1, role); ins.number(2, bag_slot); ins.number(3, e_tpl); ins.number(4, e_data); ins.number(5, e_dur); ins.number(6, e_rev); ins.write();
    tx.commit();
}

std::vector<NativeInventoryItem> Store::load_equipment_any(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    std::map<int, NativeInventoryItem> by_slot;
    {
        Statement q(db_, "SELECT slot,template_id,data,durability,revision FROM native_equipment_any WHERE role=? ORDER BY slot");
        q.number(1, role);
        while (q.next()) {
            const int slot = static_cast<int>(q.number(0));
            by_slot[slot] = {slot, static_cast<std::uint32_t>(q.number(1)),
                             static_cast<std::uint32_t>(q.number(2)),
                             static_cast<std::uint16_t>(q.number(3)), q.number(4)};
        }
    }
    {
        Statement q(db_, "SELECT slot,template_id,data,durability,revision FROM native_equipment WHERE role=? ORDER BY slot");
        q.number(1, role);
        while (q.next()) {
            const int slot = static_cast<int>(q.number(0));
            if (by_slot.find(slot) == by_slot.end()) {
                by_slot[slot] = {slot, static_cast<std::uint32_t>(q.number(1)),
                                 static_cast<std::uint32_t>(q.number(2)),
                                 static_cast<std::uint16_t>(q.number(3)), q.number(4)};
            }
        }
    }
    std::vector<NativeInventoryItem> out;
    out.reserve(by_slot.size());
    for (const auto& [_, item] : by_slot) out.push_back(item);
    return out;
}

Store::EquipmentExchangeResult Store::exchange_equipment_any(std::int64_t account, std::int64_t role,
    std::uint16_t bag_slot, std::uint16_t equip_slot) {
    if (bag_slot < 1 || bag_slot > 360 || equip_slot < 1 || equip_slot > 49)
        throw NativeEquipmentRejected("invalid bag or equipment slot");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    bool has_bag = false;
    std::uint32_t b_tpl = 0, b_data = 0;
    std::uint16_t b_dur = 0;
    std::int64_t b_rev = 1;
    {
        Statement qb(db_, "SELECT template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");
        qb.number(1, role); qb.number(2, bag_slot);
        if (qb.next()) {
            has_bag = true;
            b_tpl = static_cast<std::uint32_t>(qb.number(0));
            b_data = static_cast<std::uint32_t>(qb.number(1));
            b_dur = static_cast<std::uint16_t>(qb.number(2));
            b_rev = next_revision(qb.number(3));
        }
    }
    bool has_worn = false;
    bool from_legacy = false;
    std::uint32_t w_tpl = 0, w_data = 0;
    std::uint16_t w_dur = 0;
    std::int64_t w_rev = 1;
    {
        Statement qe(db_, "SELECT template_id,data,durability,revision FROM native_equipment_any WHERE role=? AND slot=?");
        qe.number(1, role); qe.number(2, equip_slot);
        if (qe.next()) {
            has_worn = true;
            w_tpl = static_cast<std::uint32_t>(qe.number(0));
            w_data = static_cast<std::uint32_t>(qe.number(1));
            w_dur = static_cast<std::uint16_t>(qe.number(2));
            w_rev = next_revision(qe.number(3));
        } else if (equip_slot == 14) {
            Statement ql(db_, "SELECT template_id,data,durability,revision FROM native_equipment WHERE role=? AND slot=14");
            ql.number(1, role);
            if (ql.next()) {
                has_worn = true;
                from_legacy = true;
                w_tpl = static_cast<std::uint32_t>(ql.number(0));
                w_data = static_cast<std::uint32_t>(ql.number(1));
                w_dur = static_cast<std::uint16_t>(ql.number(2));
                w_rev = next_revision(ql.number(3));
            }
        }
    }
    if (!has_bag && !has_worn) throw NativeEquipmentRejected("both bag and equip slots empty");
    if (has_bag && one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_worn_avatars'")) {
        Statement cav(db_, "SELECT 1 FROM native_worn_avatars WHERE account_id=? AND role_id=? AND slot=?");
        cav.number(1, account); cav.number(2, role); cav.number(3, equip_slot);
        if (cav.next()) throw NativeEquipmentRejected("equipment slot conflicts with worn avatar");
    }
    if (has_bag && !has_worn) {
        Statement del(db_, "DELETE FROM native_inventory WHERE role=? AND slot=?");
        del.number(1, role); del.number(2, bag_slot); del.write();
        Statement ue(db_, "INSERT INTO native_equipment_any(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?) "
                          "ON CONFLICT(role,slot) DO UPDATE SET template_id=excluded.template_id,data=excluded.data,durability=excluded.durability,revision=excluded.revision");
        ue.number(1, role); ue.number(2, equip_slot); ue.number(3, b_tpl); ue.number(4, b_data); ue.number(5, b_dur); ue.number(6, b_rev); ue.write();
        tx.commit();
        return {EquipmentExchangeResult::Action::Equipped, b_tpl, 0u};
    }
    if (!has_bag && has_worn) {
        if (from_legacy) {
            Statement del(db_, "DELETE FROM native_equipment WHERE role=? AND slot=14");
            del.number(1, role); del.write();
        } else {
            Statement del(db_, "DELETE FROM native_equipment_any WHERE role=? AND slot=?");
            del.number(1, role); del.number(2, equip_slot); del.write();
        }
        Statement ins(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)");
        ins.number(1, role); ins.number(2, bag_slot); ins.number(3, w_tpl); ins.number(4, w_data); ins.number(5, w_dur); ins.number(6, w_rev); ins.write();
        tx.commit();
        return {EquipmentExchangeResult::Action::Unequipped, 0u, w_tpl};
    }
    // Both occupied: swap
    {
        Statement ub(db_, "UPDATE native_inventory SET template_id=?,data=?,durability=?,revision=? WHERE role=? AND slot=?");
        ub.number(1, w_tpl); ub.number(2, w_data); ub.number(3, w_dur); ub.number(4, w_rev); ub.number(5, role); ub.number(6, bag_slot); ub.write();
    }
    if (from_legacy) {
        Statement del(db_, "DELETE FROM native_equipment WHERE role=? AND slot=14");
        del.number(1, role); del.write();
    }
    {
        Statement ue(db_, "INSERT INTO native_equipment_any(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?) "
                          "ON CONFLICT(role,slot) DO UPDATE SET template_id=excluded.template_id,data=excluded.data,durability=excluded.durability,revision=excluded.revision");
        ue.number(1, role); ue.number(2, equip_slot); ue.number(3, b_tpl); ue.number(4, b_data); ue.number(5, b_dur); ue.number(6, b_rev); ue.write();
    }
    tx.commit();
    return {EquipmentExchangeResult::Action::Swapped, b_tpl, w_tpl};
}

void Store::swap_worn_equipment_any(std::int64_t account, std::int64_t role,
    std::uint16_t slot_a, std::uint16_t slot_b) {
    if (slot_a < 1 || slot_a > 49 || slot_b < 1 || slot_b > 49 || slot_a == slot_b)
        throw NativeEquipmentRejected("invalid worn equipment swap slots");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    auto load_slot = [&](std::uint16_t slot, bool& legacy) -> std::optional<NativeInventoryItem> {
        legacy = false;
        Statement q(db_, "SELECT template_id,data,durability,revision FROM native_equipment_any WHERE role=? AND slot=?");
        q.number(1, role); q.number(2, slot);
        if (q.next()) {
            return NativeInventoryItem{static_cast<int>(slot), static_cast<std::uint32_t>(q.number(0)),
                static_cast<std::uint32_t>(q.number(1)), static_cast<std::uint16_t>(q.number(2)),
                next_revision(q.number(3))};
        }
        if (slot == 14) {
            Statement ql(db_, "SELECT template_id,data,durability,revision FROM native_equipment WHERE role=? AND slot=14");
            ql.number(1, role);
            if (ql.next()) {
                legacy = true;
                return NativeInventoryItem{14, static_cast<std::uint32_t>(ql.number(0)),
                    static_cast<std::uint32_t>(ql.number(1)), static_cast<std::uint16_t>(ql.number(2)),
                    next_revision(ql.number(3))};
            }
        }
        return std::nullopt;
    };
    bool leg_a = false, leg_b = false;
    const auto a = load_slot(slot_a, leg_a);
    const auto b = load_slot(slot_b, leg_b);
    if (!a && !b) throw NativeEquipmentRejected("both worn equipment slots empty");
    {
        Statement del(db_, "DELETE FROM native_equipment_any WHERE role=? AND slot IN(?,?)");
        del.number(1, role); del.number(2, slot_a); del.number(3, slot_b); del.write();
    }
    if (leg_a || leg_b) {
        Statement dell(db_, "DELETE FROM native_equipment WHERE role=? AND slot=14");
        dell.number(1, role); dell.write();
    }
    auto insert_at = [&](std::uint16_t slot, const NativeInventoryItem& it) {
        Statement ins(db_, "INSERT INTO native_equipment_any(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)");
        ins.number(1, role); ins.number(2, slot); ins.number(3, it.template_id);
        ins.number(4, it.data); ins.number(5, it.durability); ins.number(6, it.revision); ins.write();
    };
    if (a) insert_at(slot_b, *a);
    if (b) insert_at(slot_a, *b);
    tx.commit();
}

void Store::swap_any_inventory_slots(std::int64_t account, std::int64_t role,
    std::uint16_t slot_a, std::uint16_t slot_b) {
    if (slot_a < 1 || slot_a > 360 || slot_b < 1 || slot_b > 360 || slot_a == slot_b)
        throw NativeInventoryMoveRejected("invalid inventory swap slots");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    auto load_slot = [&](std::uint16_t slot) -> std::optional<NativeInventoryItem> {
        Statement q(db_, "SELECT template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");
        q.number(1, role); q.number(2, slot);
        if (!q.next()) return std::nullopt;
        return NativeInventoryItem{static_cast<int>(slot), static_cast<std::uint32_t>(q.number(0)),
            static_cast<std::uint32_t>(q.number(1)), static_cast<std::uint16_t>(q.number(2)),
            next_revision(q.number(3))};
    };
    const auto a = load_slot(slot_a);
    const auto b = load_slot(slot_b);
    if (!a && !b) throw NativeInventoryMoveRejected("both slots empty");
    {
        Statement del(db_, "DELETE FROM native_inventory WHERE role=? AND slot IN(?,?)");
        del.number(1, role); del.number(2, slot_a); del.number(3, slot_b); del.write();
    }
    auto insert_at = [&](std::uint16_t slot, const NativeInventoryItem& it) {
        Statement ins(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)");
        ins.number(1, role); ins.number(2, slot); ins.number(3, it.template_id);
        ins.number(4, it.data); ins.number(5, it.durability); ins.number(6, it.revision); ins.write();
    };
    if (a) insert_at(slot_b, *a);
    if (b) insert_at(slot_a, *b);
    tx.commit();
}

bool Store::move_or_merge_inventory_slots(std::int64_t account, std::int64_t role,
    std::uint16_t src_slot, std::uint16_t dst_slot, std::uint32_t requested_count,
    std::uint32_t stack_limit) {
    if (src_slot < 1 || src_slot > 360 || dst_slot < 1 || dst_slot > 360 || src_slot == dst_slot)
        throw NativeInventoryMoveRejected("invalid inventory move slots");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    auto load_slot = [&](std::uint16_t slot) -> std::optional<NativeInventoryItem> {
        Statement q(db_, "SELECT template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");
        q.number(1, role); q.number(2, slot);
        if (!q.next()) return std::nullopt;
        return NativeInventoryItem{static_cast<int>(slot), static_cast<std::uint32_t>(q.number(0)),
            static_cast<std::uint32_t>(q.number(1)), static_cast<std::uint16_t>(q.number(2)),
            next_revision(q.number(3))};
    };
    const auto a = load_slot(src_slot);
    const auto b = load_slot(dst_slot);
    if (!a && !b) throw NativeInventoryMoveRejected("both slots empty");
    auto insert_at = [&](std::uint16_t slot, const NativeInventoryItem& it) {
        Statement ins(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)");
        ins.number(1, role); ins.number(2, slot); ins.number(3, it.template_id);
        ins.number(4, it.data); ins.number(5, it.durability); ins.number(6, it.revision); ins.write();
    };
    auto delete_pair = [&]() {
        Statement del(db_, "DELETE FROM native_inventory WHERE role=? AND slot IN(?,?)");
        del.number(1, role); del.number(2, src_slot); del.number(3, dst_slot); del.write();
    };
    if (stack_limit > 1u && a && b && a->template_id == b->template_id && a->durability == 0 && b->durability == 0) {
        const std::uint64_t space_left = b->data < stack_limit ? (static_cast<std::uint64_t>(stack_limit) - b->data) : 0ull;
        const std::uint32_t want = (requested_count > 0u && requested_count < a->data) ? requested_count : a->data;
        const auto moved = static_cast<std::uint32_t>(std::min<std::uint64_t>(want, space_left));
        if (moved > 0u) {
            delete_pair();
            auto dst_after = *b;
            dst_after.data += moved;
            insert_at(dst_slot, dst_after);
            if (a->data > moved) {
                auto src_after = *a;
                src_after.data -= moved;
                insert_at(src_slot, src_after);
            }
            tx.commit();
            return true;
        }
    }
    if (stack_limit > 1u && a && !b && a->durability == 0 && requested_count > 0u && requested_count < a->data) {
        delete_pair();
        auto src_after = *a;
        src_after.data -= requested_count;
        insert_at(src_slot, src_after);
        auto dst_after = *a;
        dst_after.slot = dst_slot;
        dst_after.data = requested_count;
        dst_after.revision = 1;
        insert_at(dst_slot, dst_after);
        tx.commit();
        return true;
    }
    delete_pair();
    if (a) insert_at(dst_slot, *a);
    if (b) insert_at(src_slot, *b);
    tx.commit();
    return false;
}

std::vector<NativeInventoryItem> Store::load_cargo_items(std::int64_t account, std::int64_t role,
    std::uint8_t cargo_space) {
    if (cargo_space != 2u && cargo_space != 0x2du) return {};
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    const bool is_personal = (cargo_space == 2u);
    const char* tbl = is_personal ? "native_personal_safe" : "native_account_vault";
    const char* key_col = is_personal ? "role_id" : "account_id";
    const std::string check_sql = std::string("SELECT count(*) FROM sqlite_master WHERE type='table' AND name='") + tbl + "'";
    if (!one(db_, check_sql.c_str())) {
        return {};
    }
    std::vector<NativeInventoryItem> out;
    const std::string sel_sql = std::string("SELECT slot,template_id,data,durability,revision FROM ") + tbl +
                                " WHERE " + key_col + "=? ORDER BY slot";
    Statement q(db_, sel_sql.c_str());
    q.number(1, is_personal ? role : account);
    while (q.next()) {
        out.push_back({static_cast<int>(q.number(0)), static_cast<std::uint32_t>(q.number(1)),
                       static_cast<std::uint32_t>(q.number(2)), static_cast<std::uint16_t>(q.number(3)),
                       q.number(4)});
    }
    return out;
}

void Store::exchange_bag_and_cargo(std::int64_t account, std::int64_t role,
    std::uint16_t bag_slot, std::uint8_t cargo_space, std::uint16_t cargo_slot, std::uint32_t count) {
    (void)count;
    if (bag_slot < 1 || bag_slot > 360 || (cargo_space != 2u && cargo_space != 0x2du) || cargo_slot < 1 || cargo_slot > 240)
        throw NativeInventoryMoveRejected("invalid bag/cargo exchange slot");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    const bool is_personal = (cargo_space == 2u);
    const char* tbl = is_personal ? "native_personal_safe" : "native_account_vault";
    const char* key_col = is_personal ? "role_id" : "account_id";
    const std::int64_t owner = is_personal ? role : account;
    std::optional<NativeInventoryItem> bag, cargo;
    {
        Statement q(db_, "SELECT template_id,data,durability,revision FROM native_inventory WHERE role=? AND slot=?");
        q.number(1, role); q.number(2, bag_slot);
        if (q.next()) {
            bag = NativeInventoryItem{bag_slot, static_cast<std::uint32_t>(q.number(0)),
                static_cast<std::uint32_t>(q.number(1)), static_cast<std::uint16_t>(q.number(2)),
                next_revision(q.number(3))};
        }
    }
    {
        const std::string sel_sql = std::string("SELECT template_id,data,durability,revision FROM ") + tbl +
                                    " WHERE " + key_col + "=? AND slot=?";
        Statement q(db_, sel_sql.c_str());
        q.number(1, owner); q.number(2, cargo_slot);
        if (q.next()) {
            cargo = NativeInventoryItem{cargo_slot, static_cast<std::uint32_t>(q.number(0)),
                static_cast<std::uint32_t>(q.number(1)), static_cast<std::uint16_t>(q.number(2)),
                next_revision(q.number(3))};
        }
    }
    if (!bag && !cargo) throw NativeInventoryMoveRejected("both bag and cargo slots empty");
    {
        Statement d1(db_, "DELETE FROM native_inventory WHERE role=? AND slot=?");
        d1.number(1, role); d1.number(2, bag_slot); d1.write();
        const std::string del_sql = std::string("DELETE FROM ") + tbl + " WHERE " + key_col + "=? AND slot=?";
        Statement d2(db_, del_sql.c_str());
        d2.number(1, owner); d2.number(2, cargo_slot); d2.write();
    }
    if (cargo) {
        Statement ib(db_, "INSERT INTO native_inventory(role,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)");
        ib.number(1, role); ib.number(2, bag_slot); ib.number(3, cargo->template_id);
        ib.number(4, cargo->data); ib.number(5, cargo->durability); ib.number(6, cargo->revision); ib.write();
    }
    if (bag) {
        const std::string ins_sql = std::string("INSERT INTO ") + tbl + "(" + key_col + ",slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)";
        Statement ic(db_, ins_sql.c_str());
        ic.number(1, owner); ic.number(2, cargo_slot); ic.number(3, bag->template_id);
        ic.number(4, bag->data); ic.number(5, bag->durability); ic.number(6, bag->revision); ic.write();
    }
    tx.commit();
}

void Store::swap_cargo_slots(std::int64_t account, std::int64_t role,
    std::uint8_t cargo_space, std::uint16_t slot_a, std::uint16_t slot_b) {
    if ((cargo_space != 2u && cargo_space != 0x2du) || slot_a < 1 || slot_a > 240 || slot_b < 1 || slot_b > 240 || slot_a == slot_b)
        throw NativeInventoryMoveRejected("invalid cargo swap slots");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    const bool is_personal = (cargo_space == 2u);
    const char* tbl = is_personal ? "native_personal_safe" : "native_account_vault";
    const char* key_col = is_personal ? "role_id" : "account_id";
    const std::int64_t owner = is_personal ? role : account;
    auto load_slot = [&](std::uint16_t slot) -> std::optional<NativeInventoryItem> {
        const std::string sel_sql = std::string("SELECT template_id,data,durability,revision FROM ") + tbl +
                                    " WHERE " + key_col + "=? AND slot=?";
        Statement q(db_, sel_sql.c_str());
        q.number(1, owner); q.number(2, slot);
        if (!q.next()) return std::nullopt;
        return NativeInventoryItem{slot, static_cast<std::uint32_t>(q.number(0)),
            static_cast<std::uint32_t>(q.number(1)), static_cast<std::uint16_t>(q.number(2)),
            next_revision(q.number(3))};
    };
    const auto a = load_slot(slot_a);
    const auto b = load_slot(slot_b);
    if (!a && !b) throw NativeInventoryMoveRejected("both cargo slots empty");
    {
        const std::string del_sql = std::string("DELETE FROM ") + tbl + " WHERE " + key_col + "=? AND slot IN(?,?)";
        Statement del(db_, del_sql.c_str());
        del.number(1, owner); del.number(2, slot_a); del.number(3, slot_b); del.write();
    }
    auto insert_at = [&](std::uint16_t slot, const NativeInventoryItem& it) {
        const std::string ins_sql = std::string("INSERT INTO ") + tbl + "(" + key_col + ",slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,?)";
        Statement ins(db_, ins_sql.c_str());
        ins.number(1, owner); ins.number(2, slot); ins.number(3, it.template_id);
        ins.number(4, it.data); ins.number(5, it.durability); ins.number(6, it.revision); ins.write();
    };
    if (a) insert_at(slot_b, *a);
    if (b) insert_at(slot_a, *b);
    tx.commit();
}

Store::ExpertJobState Store::load_expert_job(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT job,level,exp,giveup_count,shop_level,shop_endurance,recipes_csv,rarity_csv FROM native_expert_job WHERE role=?");
    q.number(1, role);
    if (!q.next()) return {};
    ExpertJobState s;
    s.job = static_cast<std::uint8_t>(q.number(0));
    s.level = static_cast<std::uint8_t>(std::max<std::int64_t>(1, q.number(1)));
    s.exp = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(2)));
    s.giveup_count = static_cast<std::uint8_t>(std::max<std::int64_t>(0, q.number(3)));
    s.shop_level = static_cast<std::uint32_t>(std::max<std::int64_t>(1, q.number(4)));
    s.shop_endurance = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(5)));
    s.recipes = split_u32_csv(q.str(6));
    s.rarities = split_u8_csv(q.str(7));
    return s;
}

void Store::save_expert_job(std::int64_t account, std::int64_t role, const ExpertJobState& s) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "INSERT INTO native_expert_job(role,job,level,exp,giveup_count,shop_level,shop_endurance,recipes_csv,rarity_csv) "
                     "VALUES(?,?,?,?,?,?,?,?,?) ON CONFLICT(role) DO UPDATE SET "
                     "job=excluded.job,level=excluded.level,exp=excluded.exp,giveup_count=excluded.giveup_count,"
                     "shop_level=excluded.shop_level,shop_endurance=excluded.shop_endurance,"
                     "recipes_csv=excluded.recipes_csv,rarity_csv=excluded.rarity_csv");
    q.number(1, role); q.number(2, s.job); q.number(3, s.level); q.number(4, s.exp);
    q.number(5, s.giveup_count); q.number(6, s.shop_level); q.number(7, s.shop_endurance);
    q.str(8, join_u32_csv(s.recipes)); q.str(9, join_u8_csv(s.rarities));
    q.write();
    tx.commit();
}

std::vector<Store::BuffRecord> Store::load_buffs(std::int64_t account, std::int64_t role, std::int64_t now_unix) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement del(db_, "DELETE FROM native_buffs WHERE role=? AND expire_unix>0 AND expire_unix<=?");
    del.number(1, role); del.number(2, now_unix); del.write();
    Statement q(db_, "SELECT buff_index,param0,param1,overlap,expire_unix,source FROM native_buffs WHERE role=? ORDER BY buff_index");
    q.number(1, role);
    std::vector<BuffRecord> out;
    while (q.next()) {
        out.push_back({
            static_cast<std::uint32_t>(q.number(0)),
            static_cast<std::uint32_t>(q.number(1)),
            static_cast<std::uint32_t>(q.number(2)),
            static_cast<std::uint32_t>(q.number(3)),
            q.number(4),
            q.str(5)
        });
    }
    return out;
}

void Store::upsert_buff(std::int64_t account, std::int64_t role, const BuffRecord& b) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "INSERT INTO native_buffs(role,buff_index,param0,param1,overlap,expire_unix,source) "
                     "VALUES(?,?,?,?,?,?,?) ON CONFLICT(role,buff_index) DO UPDATE SET "
                     "param0=excluded.param0,param1=excluded.param1,overlap=excluded.overlap,"
                     "expire_unix=excluded.expire_unix,source=excluded.source");
    q.number(1, role); q.number(2, b.buff_index); q.number(3, b.param0);
    q.number(4, b.param1); q.number(5, b.overlap); q.number(6, b.expire_unix); q.str(7, b.source);
    q.write();
    tx.commit();
}

void Store::remove_buff(std::int64_t account, std::int64_t role, std::uint32_t buff_index) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement del(db_, "DELETE FROM native_buffs WHERE role=? AND buff_index=?");
    del.number(1, role); del.number(2, buff_index); del.write();
    tx.commit();
}

std::vector<Store::BuffSwapEntry> Store::load_buff_swap(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT skill_id,slot,template_id,extra_data FROM native_buff_swap WHERE role=? ORDER BY skill_id,slot");
    q.number(1, role);
    std::vector<BuffSwapEntry> out;
    while (q.next()) {
        out.push_back({
            static_cast<std::uint16_t>(q.number(0)),
            static_cast<std::uint16_t>(q.number(1)),
            static_cast<std::uint32_t>(q.number(2)),
            static_cast<std::uint32_t>(q.number(3))
        });
    }
    return out;
}

void Store::save_buff_swap_entry(std::int64_t account, std::int64_t role, const BuffSwapEntry& e) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "INSERT INTO native_buff_swap(role,skill_id,slot,template_id,extra_data) "
                     "VALUES(?,?,?,?,?) ON CONFLICT(role,skill_id,slot) DO UPDATE SET "
                     "template_id=excluded.template_id,extra_data=excluded.extra_data");
    q.number(1, role); q.number(2, e.skill_id); q.number(3, e.slot);
    q.number(4, e.template_id); q.number(5, e.extra_data);
    q.write();
    tx.commit();
}

void Store::remove_buff_swap_entry(std::int64_t account, std::int64_t role, std::uint16_t skill_id, std::uint16_t slot) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "DELETE FROM native_buff_swap WHERE role=? AND skill_id=? AND slot=?");
    q.number(1, role); q.number(2, skill_id); q.number(3, slot); q.write();
    tx.commit();
}

std::optional<Store::GuildRecord> Store::load_character_guild(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT g.id,g.name,g.level,g.sub_level,g.exp,g.exp_max,g.fund,g.mileage,g.mark,g.notice,g.promote_msg,g.master_char_id,g.master_name,g.join_mode "
                     "FROM native_guilds g JOIN native_guild_members m ON m.guild_id=g.id WHERE m.character_id=?");
    q.number(1, role);
    if (!q.next()) return std::nullopt;
    return read_guild_row(q);
}

std::optional<Store::GuildRecord> Store::load_guild_by_id(std::uint32_t guild_id) {
    const std::scoped_lock lock(mu_);
    Statement q(db_, "SELECT id,name,level,sub_level,exp,exp_max,fund,mileage,mark,notice,promote_msg,master_char_id,master_name,join_mode "
                     "FROM native_guilds WHERE id=?");
    q.number(1, guild_id);
    if (!q.next()) return std::nullopt;
    return read_guild_row(q);
}

std::vector<Store::GuildRecord> Store::search_guilds(std::string_view query, std::size_t limit) {
    const std::scoped_lock lock(mu_);
    const std::string pat = "%" + std::string(query) + "%";
    Statement q(db_, "SELECT id,name,level,sub_level,exp,exp_max,fund,mileage,mark,notice,promote_msg,master_char_id,master_name,join_mode "
                     "FROM native_guilds WHERE name LIKE ? ORDER BY level DESC, exp DESC, id ASC LIMIT ?");
    q.str(1, pat); q.number(2, static_cast<std::int64_t>(std::clamp<std::size_t>(limit, 1, 100)));
    std::vector<GuildRecord> out;
    while (q.next()) out.push_back(read_guild_row(q));
    return out;
}

bool Store::guild_name_exists(std::string_view name) {
    const std::scoped_lock lock(mu_);
    Statement q(db_, "SELECT count(*) FROM native_guilds WHERE name=?");
    q.str(1, name);
    return q.next() && q.number(0) > 0;
}

Store::GuildRecord Store::create_guild(std::int64_t account, std::int64_t role, std::string_view name, std::string_view notice) {
    if (name.empty() || name.size() > 48) throw std::runtime_error("invalid guild name");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    const auto r = get_role(db_, account, role);
    if (!r) throw std::runtime_error("role ownership mismatch");
    Statement ins(db_, "INSERT INTO native_guilds(name,notice,master_char_id,master_name) VALUES(?,?,?,?)");
    ins.str(1, name); ins.str(2, notice); ins.number(3, role); ins.str(4, r->name);
    ins.write(true);
    const auto gid = static_cast<std::uint32_t>(sqlite3_last_insert_rowid(db_));
    std::int64_t mem_job = 0, mem_level = r->level;
    if (one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_character_profile'")) {
        Statement pq(db_, "SELECT job,level FROM native_character_profile WHERE role=?");
        pq.number(1, role);
        if (pq.next()) {
            mem_job = std::max<std::int64_t>(0, pq.number(0));
            mem_level = std::clamp<std::int64_t>(pq.number(1), 1, 115);
        }
    }
    Statement mem(db_, "INSERT INTO native_guild_members(guild_id,account_id,character_id,char_name,job,level,grade) VALUES(?,?,?,?,?,?,0)");
    mem.number(1, gid); mem.number(2, account); mem.number(3, role); mem.str(4, r->name);
    mem.number(5, mem_job); mem.number(6, mem_level); mem.write();
    Statement sel(db_, "SELECT id,name,level,sub_level,exp,exp_max,fund,mileage,mark,notice,promote_msg,master_char_id,master_name,join_mode FROM native_guilds WHERE id=?");
    sel.number(1, gid);
    if (!sel.next()) throw std::runtime_error("guild insert readback failed");
    auto out = read_guild_row(sel);
    tx.commit();
    return out;
}

void Store::join_guild(std::int64_t account, std::int64_t role, std::uint32_t guild_id) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    const auto r = get_role(db_, account, role);
    if (!r) throw std::runtime_error("role ownership mismatch");
    std::int64_t mem_job = 0, mem_level = r->level;
    if (one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_character_profile'")) {
        Statement pq(db_, "SELECT job,level FROM native_character_profile WHERE role=?");
        pq.number(1, role);
        if (pq.next()) {
            mem_job = std::max<std::int64_t>(0, pq.number(0));
            mem_level = std::clamp<std::int64_t>(pq.number(1), 1, 115);
        }
    }
    Statement mem(db_, "INSERT INTO native_guild_members(guild_id,account_id,character_id,char_name,job,level,grade) VALUES(?,?,?,?,?,?,2)");
    mem.number(1, guild_id); mem.number(2, account); mem.number(3, role); mem.str(4, r->name);
    mem.number(5, mem_job); mem.number(6, mem_level); mem.write(true);
    tx.commit();
}

void Store::leave_guild(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement del(db_, "DELETE FROM native_guild_members WHERE account_id=? AND character_id=?");
    del.number(1, account); del.number(2, role); del.write();
    tx.commit();
}

void Store::disband_guild(std::int64_t account, std::int64_t role, std::uint32_t guild_id) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement chk(db_, "SELECT master_char_id FROM native_guilds WHERE id=?");
    chk.number(1, guild_id);
    if (!chk.next() || chk.number(0) != role) throw std::runtime_error("only guild master can disband");
    Statement del(db_, "DELETE FROM native_guilds WHERE id=?");
    del.number(1, guild_id); del.write();
    tx.commit();
}

void Store::update_guild_notice(std::uint32_t guild_id, std::string_view notice) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement upd(db_, "UPDATE native_guilds SET notice=? WHERE id=?");
    upd.str(1, notice); upd.number(2, guild_id); upd.write();
    tx.commit();
}

void Store::update_guild_name(std::uint32_t guild_id, std::string_view name) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement upd(db_, "UPDATE native_guilds SET name=? WHERE id=?");
    upd.str(1, name); upd.number(2, guild_id); upd.write(true);
    tx.commit();
}

void Store::update_guild_member_memo(std::uint32_t guild_id, std::int64_t role, std::string_view memo) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement upd(db_, "UPDATE native_guild_members SET memo=? WHERE guild_id=? AND character_id=?");
    upd.str(1, memo); upd.number(2, guild_id); upd.number(3, role); upd.write();
    tx.commit();
}

void Store::donate_guild_fund(std::uint32_t guild_id, std::uint32_t amount) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement upd(db_, "UPDATE native_guilds SET fund=fund+?,exp=exp+? WHERE id=?");
    upd.number(1, amount); upd.number(2, amount / 100); upd.number(3, guild_id); upd.write();
    tx.commit();
}

std::uint32_t Store::mark_guild_attendance(std::int64_t account, std::int64_t role, std::uint32_t guild_id, std::int64_t day_key) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT coin,attendance_day FROM native_guild_members WHERE guild_id=? AND character_id=?");
    q.number(1, guild_id); q.number(2, role);
    if (!q.next()) throw std::runtime_error("not a guild member");
    auto coins = static_cast<std::uint32_t>(q.number(0));
    const auto last_day = q.number(1);
    if (last_day != day_key) {
        coins += 10;
        Statement upd(db_, "UPDATE native_guild_members SET coin=?,attendance_day=? WHERE guild_id=? AND character_id=?");
        upd.number(1, coins); upd.number(2, day_key); upd.number(3, guild_id); upd.number(4, role); upd.write();
    }
    tx.commit();
    return coins;
}

std::vector<Store::GuildMemberRecord> Store::load_guild_members(std::uint32_t guild_id) {
    const std::scoped_lock lock(mu_);
    Statement q(db_, "SELECT guild_id,account_id,character_id,char_name,job,level,grade,memo,coin,attendance_day "
                     "FROM native_guild_members WHERE guild_id=? ORDER BY grade ASC, character_id ASC");
    q.number(1, guild_id);
    std::vector<GuildMemberRecord> out;
    while (q.next()) {
        out.push_back({
            static_cast<std::uint32_t>(q.number(0)),
            q.number(1), q.number(2), q.str(3),
            static_cast<std::uint8_t>(q.number(4)),
            static_cast<std::uint8_t>(q.number(5)),
            static_cast<std::uint8_t>(q.number(6)),
            q.str(7),
            static_cast<std::uint32_t>(q.number(8)),
            q.number(9)
        });
    }
    return out;
}

std::vector<Store::GuildContentRecord> Store::load_guild_contents(std::uint32_t guild_id) {
    const std::scoped_lock lock(mu_);
    Statement q(db_, "SELECT guild_id,content_type,content_id,flag,expire_unix FROM native_guild_contents WHERE guild_id=? ORDER BY content_type,content_id");
    q.number(1, guild_id);
    std::vector<GuildContentRecord> out;
    while (q.next()) {
        out.push_back({
            static_cast<std::uint32_t>(q.number(0)),
            static_cast<std::uint8_t>(q.number(1)),
            static_cast<std::uint32_t>(q.number(2)),
            static_cast<std::uint8_t>(q.number(3)),
            q.number(4)
        });
    }
    return out;
}

void Store::upsert_guild_content(const GuildContentRecord& c) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement q(db_, "INSERT INTO native_guild_contents(guild_id,content_type,content_id,flag,expire_unix) "
                     "VALUES(?,?,?,?,?) ON CONFLICT(guild_id,content_type,content_id) DO UPDATE SET "
                     "flag=excluded.flag,expire_unix=excluded.expire_unix");
    q.number(1, c.guild_id); q.number(2, c.content_type); q.number(3, c.content_id);
    q.number(4, c.flag); q.number(5, c.expire_unix); q.write();
    tx.commit();
}

std::vector<Store::GuildBoardPost> Store::load_guild_board(std::uint32_t guild_id, std::size_t limit) {
    const std::scoped_lock lock(mu_);
    Statement q(db_, "SELECT post_id,guild_id,author_char_id,author_name,message,created_utc_ms "
                     "FROM native_guild_board WHERE guild_id=? ORDER BY post_id DESC LIMIT ?");
    q.number(1, guild_id); q.number(2, static_cast<std::int64_t>(std::clamp<std::size_t>(limit, 1, 100)));
    std::vector<GuildBoardPost> out;
    while (q.next()) {
        out.push_back({q.number(0), static_cast<std::uint32_t>(q.number(1)), q.number(2), q.str(3), q.str(4), q.number(5)});
    }
    return out;
}

Store::GuildBoardPost Store::add_guild_board_post(std::uint32_t guild_id, std::int64_t role, std::string_view author, std::string_view message) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    const auto ts = now_utc_ms_store();
    Statement ins(db_, "INSERT INTO native_guild_board(guild_id,author_char_id,author_name,message,created_utc_ms) VALUES(?,?,?,?,?)");
    ins.number(1, guild_id); ins.number(2, role); ins.str(3, author); ins.str(4, message); ins.number(5, ts); ins.write();
    const auto pid = sqlite3_last_insert_rowid(db_);
    tx.commit();
    return {pid, guild_id, role, std::string(author), std::string(message), ts};
}

void Store::delete_guild_board_post(std::uint32_t guild_id, std::int64_t post_id) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement del(db_, "DELETE FROM native_guild_board WHERE guild_id=? AND post_id=?");
    del.number(1, guild_id); del.number(2, post_id); del.write();
    tx.commit();
}

std::vector<NativeInventoryItem> Store::load_guild_cargo(std::uint32_t guild_id) {
    const std::scoped_lock lock(mu_);
    Statement q(db_, "SELECT slot,template_id,data,durability,revision FROM native_guild_cargo WHERE guild_id=? ORDER BY slot");
    q.number(1, guild_id);
    std::vector<NativeInventoryItem> out;
    while (q.next()) {
        out.push_back({static_cast<int>(q.number(0)), static_cast<std::uint32_t>(q.number(1)),
                       static_cast<std::uint32_t>(q.number(2)), static_cast<std::uint16_t>(q.number(3)), q.number(4)});
    }
    return out;
}

void Store::upsert_guild_cargo(std::uint32_t guild_id, const NativeInventoryItem& item) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement q(db_, "INSERT INTO native_guild_cargo(guild_id,slot,template_id,data,durability,revision) VALUES(?,?,?,?,?,1) "
                     "ON CONFLICT(guild_id,slot) DO UPDATE SET template_id=excluded.template_id,data=excluded.data,"
                     "durability=excluded.durability,revision=native_guild_cargo.revision+1");
    q.number(1, guild_id); q.number(2, item.slot); q.number(3, item.template_id);
    q.number(4, item.data); q.number(5, item.durability); q.write();
    tx.commit();
}

void Store::delete_guild_cargo(std::uint32_t guild_id, std::uint16_t slot) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement del(db_, "DELETE FROM native_guild_cargo WHERE guild_id=? AND slot=?");
    del.number(1, guild_id); del.number(2, slot); del.write();
    tx.commit();
}

std::vector<Store::EventStateRecord> Store::load_events(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT event_id,state_json,updated_utc_ms FROM native_events WHERE role=? ORDER BY event_id");
    q.number(1, role);
    std::vector<EventStateRecord> out;
    while (q.next()) {
        out.push_back({static_cast<std::uint16_t>(q.number(0)), q.str(1), q.number(2)});
    }
    return out;
}

void Store::save_event_state(std::int64_t account, std::int64_t role, std::uint16_t event_id, std::string_view state_json) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "INSERT INTO native_events(role,event_id,state_json,updated_utc_ms) VALUES(?,?,?,?) "
                     "ON CONFLICT(role,event_id) DO UPDATE SET state_json=excluded.state_json,updated_utc_ms=excluded.updated_utc_ms");
    q.number(1, role); q.number(2, event_id); q.str(3, state_json); q.number(4, now_utc_ms_store()); q.write();
    tx.commit();
}

bool Store::has_event_claim(std::int64_t account, std::int64_t role, std::uint16_t event_id, std::uint32_t reward_idx) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT count(*) FROM native_event_claims WHERE role=? AND event_id=? AND reward_idx=?");
    q.number(1, role); q.number(2, event_id); q.number(3, reward_idx);
    return q.next() && q.number(0) > 0;
}

void Store::record_event_claim(std::int64_t account, std::int64_t role, std::uint16_t event_id, std::uint32_t reward_idx) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "INSERT INTO native_event_claims(role,event_id,reward_idx,claimed_utc_ms) VALUES(?,?,?,?) "
                     "ON CONFLICT(role,event_id,reward_idx) DO UPDATE SET claimed_utc_ms=excluded.claimed_utc_ms");
    q.number(1, role); q.number(2, event_id); q.number(3, reward_idx); q.number(4, now_utc_ms_store()); q.write();
    tx.commit();
}

std::vector<std::uint32_t> Store::load_event_claims(std::int64_t account, std::int64_t role, std::uint16_t event_id) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT reward_idx FROM native_event_claims WHERE role=? AND event_id=? ORDER BY reward_idx");
    q.number(1, role); q.number(2, event_id);
    std::vector<std::uint32_t> out;
    while (q.next()) out.push_back(static_cast<std::uint32_t>(q.number(0)));
    return out;
}

std::vector<Store::TitleBookEntry> Store::load_titlebook(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT quest_id,tab_idx,slot_idx,item_id,upgrade,completed FROM native_titlebook WHERE role=? ORDER BY quest_id");
    q.number(1, role);
    std::vector<TitleBookEntry> out;
    while (q.next()) {
        out.push_back({
            static_cast<std::uint32_t>(q.number(0)),
            static_cast<std::uint32_t>(q.number(1)),
            static_cast<std::uint32_t>(q.number(2)),
            static_cast<std::uint32_t>(q.number(3)),
            static_cast<std::uint16_t>(q.number(4)),
            static_cast<std::uint8_t>(q.number(5))
        });
    }
    return out;
}

void Store::upsert_titlebook_entry(std::int64_t account, std::int64_t role, const TitleBookEntry& e) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "INSERT INTO native_titlebook(role,quest_id,tab_idx,slot_idx,item_id,upgrade,completed) VALUES(?,?,?,?,?,?,?) "
                     "ON CONFLICT(role,quest_id) DO UPDATE SET tab_idx=excluded.tab_idx,slot_idx=excluded.slot_idx,"
                     "item_id=excluded.item_id,upgrade=excluded.upgrade,completed=excluded.completed");
    q.number(1, role); q.number(2, e.quest_id); q.number(3, e.tab_idx); q.number(4, e.slot_idx);
    q.number(5, e.item_id); q.number(6, e.upgrade); q.number(7, e.completed); q.write();
    tx.commit();
}

void Store::record_seen_cinematic(std::int64_t account, std::uint16_t cinematic_id) {
    if (cinematic_id >= 40000) throw std::runtime_error("cinematic id out of range");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement q(db_, "INSERT OR IGNORE INTO native_seen_cinematics(account,cinematic_id) VALUES(?,?)");
    q.number(1, account); q.number(2, cinematic_id); q.write();
    tx.commit();
}

std::vector<std::uint16_t> Store::load_seen_cinematics(std::int64_t account) {
    const std::scoped_lock lock(mu_);
    Statement q(db_, "SELECT cinematic_id FROM native_seen_cinematics WHERE account=? ORDER BY cinematic_id");
    q.number(1, account);
    std::vector<std::uint16_t> out;
    while (q.next()) out.push_back(static_cast<std::uint16_t>(q.number(0)));
    return out;
}

std::uint32_t Store::load_story_digest_level(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT seen_level FROM native_story_digest WHERE role=?");
    q.number(1, role);
    if (!q.next()) return 0;
    return static_cast<std::uint32_t>(q.number(0));
}

void Store::save_story_digest_level(std::int64_t account, std::int64_t role, std::uint32_t level) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "INSERT INTO native_story_digest(role,seen_level) VALUES(?,?) "
                     "ON CONFLICT(role) DO UPDATE SET seen_level=MAX(seen_level,excluded.seen_level)");
    q.number(1, role); q.number(2, level); q.write();
    tx.commit();
}

std::vector<Store::ShopLimitRecord> Store::load_shop_limits(std::int64_t account, std::int64_t role, std::uint32_t scope) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT scope,goods_no,bought_count FROM native_shop_limits WHERE account_id=? AND role_id=? AND scope=? ORDER BY goods_no");
    q.number(1, account); q.number(2, role); q.number(3, scope);
    std::vector<ShopLimitRecord> out;
    while (q.next()) {
        out.push_back({
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(0))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(1))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(2)))
        });
    }
    return out;
}

std::uint32_t Store::get_shop_limit(std::int64_t account, std::int64_t role, std::uint32_t scope, std::uint32_t goods_no) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT bought_count FROM native_shop_limits WHERE account_id=? AND role_id=? AND scope=? AND goods_no=?");
    q.number(1, account); q.number(2, role); q.number(3, scope); q.number(4, goods_no);
    if (!q.next()) return 0;
    return static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(0)));
}

std::uint32_t Store::increment_shop_limit(std::int64_t account, std::int64_t role, std::uint32_t scope, std::uint32_t goods_no, std::uint32_t delta) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    Statement q(db_, "INSERT INTO native_shop_limits(account_id,role_id,scope,goods_no,bought_count,updated_utc_ms) "
                     "VALUES(?,?,?,?,?,?) ON CONFLICT(account_id,role_id,scope,goods_no) DO UPDATE SET "
                     "bought_count=bought_count+excluded.bought_count,updated_utc_ms=excluded.updated_utc_ms");
    q.number(1, account); q.number(2, role); q.number(3, scope); q.number(4, goods_no);
    q.number(5, delta); q.number(6, now); q.write();
    Statement sel(db_, "SELECT bought_count FROM native_shop_limits WHERE account_id=? AND role_id=? AND scope=? AND goods_no=?");
    sel.number(1, account); sel.number(2, role); sel.number(3, scope); sel.number(4, goods_no);
    if (!sel.next()) throw std::runtime_error("missing shop limit after upsert");
    const auto out = static_cast<std::uint32_t>(std::max<std::int64_t>(0, sel.number(0)));
    tx.commit();
    return out;
}

std::vector<Store::AvatarItemRecord> Store::load_avatar_inventory(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement q(db_, "SELECT slot,template_id,option_val,expire_unix,revision FROM native_avatar_inventory WHERE account_id=? AND role_id=? ORDER BY slot");
    q.number(1, account); q.number(2, role);
    std::vector<AvatarItemRecord> out;
    while (q.next()) {
        out.push_back({
            static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(0), 1, 0x7fff)),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(1))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(2))),
            q.number(3),
            q.number(4)
        });
    }
    return out;
}

Store::AvatarItemRecord Store::add_avatar_item(std::int64_t account, std::int64_t role, std::uint32_t template_id,
                                               std::uint32_t option_val, std::int64_t expire_unix) {
    if (template_id == 0) throw std::runtime_error("avatar template_id must be nonzero");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    std::vector<bool> used(512, false);
    {
        Statement q(db_, "SELECT slot FROM native_avatar_inventory WHERE account_id=? AND role_id=?");
        q.number(1, account); q.number(2, role);
        while (q.next()) {
            const auto s = q.number(0);
            if (s >= 1 && s < static_cast<std::int64_t>(used.size())) used[static_cast<std::size_t>(s)] = true;
        }
    }
    std::uint16_t free_slot = 0;
    for (std::uint16_t s = 1; s < 512; ++s) {
        if (!used[s]) { free_slot = s; break; }
    }
    if (free_slot == 0) throw std::runtime_error("avatar inventory full");
    Statement ins(db_, "INSERT INTO native_avatar_inventory(account_id,role_id,slot,template_id,option_val,expire_unix,revision) VALUES(?,?,?,?,?,?,1)");
    ins.number(1, account); ins.number(2, role); ins.number(3, free_slot);
    ins.number(4, template_id); ins.number(5, option_val); ins.number(6, expire_unix);
    ins.write();
    tx.commit();
    return {free_slot, template_id, option_val, expire_unix, 1};
}

bool Store::delete_avatar_item(std::int64_t account, std::int64_t role, std::uint16_t slot) {
    if (slot == 0) return false;
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement del(db_, "DELETE FROM native_avatar_inventory WHERE account_id=? AND role_id=? AND slot=?");
    del.number(1, account); del.number(2, role); del.number(3, slot);
    del.write();
    const bool deleted = sqlite3_changes(db_) > 0;
    tx.commit();
    return deleted;
}

Store::AvatarItemRecord Store::move_avatar_item(std::int64_t account, std::int64_t role, std::uint16_t src_slot, std::uint16_t dst_slot) {
    if (src_slot == 0 || dst_slot == 0 || src_slot == dst_slot || dst_slot > 0x7fff)
        throw std::runtime_error("invalid avatar move slot");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement sel(db_, "SELECT template_id,option_val,expire_unix,revision FROM native_avatar_inventory WHERE account_id=? AND role_id=? AND slot=?");
    sel.number(1, account); sel.number(2, role); sel.number(3, src_slot);
    if (!sel.next()) throw std::runtime_error("avatar source slot empty");
    const auto tmpl = static_cast<std::uint32_t>(sel.number(0));
    const auto opt = static_cast<std::uint32_t>(sel.number(1));
    const auto exp = sel.number(2);
    const auto rev = sel.number(3) + 1;
    Statement dst(db_, "SELECT 1 FROM native_avatar_inventory WHERE account_id=? AND role_id=? AND slot=?");
    dst.number(1, account); dst.number(2, role); dst.number(3, dst_slot);
    if (dst.next()) throw std::runtime_error("avatar destination occupied");
    Statement upd(db_, "UPDATE native_avatar_inventory SET slot=?,revision=? WHERE account_id=? AND role_id=? AND slot=?");
    upd.number(1, dst_slot); upd.number(2, rev); upd.number(3, account); upd.number(4, role); upd.number(5, src_slot);
    upd.write();
    tx.commit();
    return {dst_slot, tmpl, opt, exp, rev};
}

std::vector<Store::AvatarItemRecord> Store::load_worn_avatars(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    std::vector<AvatarItemRecord> out;
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_worn_avatars'")) {
        return out;
    }
    Statement q(db_, "SELECT slot,template_id,option_val,expire_unix,revision FROM native_worn_avatars WHERE account_id=? AND role_id=? ORDER BY slot");
    q.number(1, account); q.number(2, role);
    while (q.next()) {
        out.push_back({
            static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(0), 0, 49)),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(1))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(2))),
            q.number(3),
            q.number(4)
        });
    }
    return out;
}

Store::EquipmentExchangeResult Store::exchange_worn_avatar(std::int64_t account, std::int64_t role,
    std::uint16_t bag_slot, std::uint16_t worn_slot) {
    if (bag_slot < 1 || bag_slot > 511 || worn_slot > 49)
        throw NativeEquipmentRejected("invalid avatar bag or worn slot");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    std::optional<AvatarItemRecord> bag, worn;
    {
        Statement q(db_, "SELECT template_id,option_val,expire_unix,revision FROM native_avatar_inventory WHERE account_id=? AND role_id=? AND slot=?");
        q.number(1, account); q.number(2, role); q.number(3, bag_slot);
        if (q.next()) {
            bag = AvatarItemRecord{bag_slot, static_cast<std::uint32_t>(q.number(0)),
                static_cast<std::uint32_t>(q.number(1)), q.number(2), next_revision(q.number(3))};
        }
    }
    {
        Statement q(db_, "SELECT template_id,option_val,expire_unix,revision FROM native_worn_avatars WHERE account_id=? AND role_id=? AND slot=?");
        q.number(1, account); q.number(2, role); q.number(3, worn_slot);
        if (q.next()) {
            worn = AvatarItemRecord{worn_slot, static_cast<std::uint32_t>(q.number(0)),
                static_cast<std::uint32_t>(q.number(1)), q.number(2), next_revision(q.number(3))};
        }
    }
    if (!bag && !worn) throw NativeEquipmentRejected("both avatar bag and worn slots empty");
    if (bag && one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_equipment_any'")) {
        Statement ceq(db_, "SELECT 1 FROM native_equipment_any WHERE role=? AND slot=?");
        ceq.number(1, role); ceq.number(2, worn_slot);
        if (ceq.next()) throw NativeEquipmentRejected("avatar slot conflicts with worn equipment");
    }
    if (bag && !worn) {
        Statement del(db_, "DELETE FROM native_avatar_inventory WHERE account_id=? AND role_id=? AND slot=?");
        del.number(1, account); del.number(2, role); del.number(3, bag_slot); del.write();
        Statement ins(db_, "INSERT INTO native_worn_avatars(account_id,role_id,slot,template_id,option_val,expire_unix,revision) VALUES(?,?,?,?,?,?,?) "
                           "ON CONFLICT(account_id,role_id,slot) DO UPDATE SET template_id=excluded.template_id,option_val=excluded.option_val,expire_unix=excluded.expire_unix,revision=excluded.revision");
        ins.number(1, account); ins.number(2, role); ins.number(3, worn_slot);
        ins.number(4, bag->template_id); ins.number(5, bag->option_val); ins.number(6, bag->expire_unix); ins.number(7, bag->revision); ins.write();
        tx.commit();
        return {EquipmentExchangeResult::Action::Equipped, bag->template_id, 0u};
    }
    if (!bag && worn) {
        Statement del(db_, "DELETE FROM native_worn_avatars WHERE account_id=? AND role_id=? AND slot=?");
        del.number(1, account); del.number(2, role); del.number(3, worn_slot); del.write();
        Statement ins(db_, "INSERT INTO native_avatar_inventory(account_id,role_id,slot,template_id,option_val,expire_unix,revision) VALUES(?,?,?,?,?,?,?)");
        ins.number(1, account); ins.number(2, role); ins.number(3, bag_slot);
        ins.number(4, worn->template_id); ins.number(5, worn->option_val); ins.number(6, worn->expire_unix); ins.number(7, worn->revision); ins.write();
        tx.commit();
        return {EquipmentExchangeResult::Action::Unequipped, 0u, worn->template_id};
    }
    // Both occupied: swap
    {
        Statement ub(db_, "UPDATE native_avatar_inventory SET template_id=?,option_val=?,expire_unix=?,revision=? WHERE account_id=? AND role_id=? AND slot=?");
        ub.number(1, worn->template_id); ub.number(2, worn->option_val); ub.number(3, worn->expire_unix); ub.number(4, worn->revision);
        ub.number(5, account); ub.number(6, role); ub.number(7, bag_slot); ub.write();
    }
    {
        Statement uw(db_, "INSERT INTO native_worn_avatars(account_id,role_id,slot,template_id,option_val,expire_unix,revision) VALUES(?,?,?,?,?,?,?) "
                          "ON CONFLICT(account_id,role_id,slot) DO UPDATE SET template_id=excluded.template_id,option_val=excluded.option_val,expire_unix=excluded.expire_unix,revision=excluded.revision");
        uw.number(1, account); uw.number(2, role); uw.number(3, worn_slot);
        uw.number(4, bag->template_id); uw.number(5, bag->option_val); uw.number(6, bag->expire_unix); uw.number(7, bag->revision); uw.write();
    }
    tx.commit();
    return {EquipmentExchangeResult::Action::Swapped, bag->template_id, worn->template_id};
}

void Store::swap_avatar_bag_slots(std::int64_t account, std::int64_t role,
    std::uint16_t slot_a, std::uint16_t slot_b) {
    if (slot_a < 1 || slot_a > 511 || slot_b < 1 || slot_b > 511 || slot_a == slot_b)
        throw NativeInventoryMoveRejected("invalid avatar bag swap slots");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    auto load_slot = [&](std::uint16_t slot) -> std::optional<AvatarItemRecord> {
        Statement q(db_, "SELECT template_id,option_val,expire_unix,revision FROM native_avatar_inventory WHERE account_id=? AND role_id=? AND slot=?");
        q.number(1, account); q.number(2, role); q.number(3, slot);
        if (!q.next()) return std::nullopt;
        return AvatarItemRecord{slot, static_cast<std::uint32_t>(q.number(0)),
            static_cast<std::uint32_t>(q.number(1)), q.number(2), next_revision(q.number(3))};
    };
    const auto a = load_slot(slot_a);
    const auto b = load_slot(slot_b);
    if (!a && !b) throw NativeInventoryMoveRejected("both avatar bag slots empty");
    {
        Statement del(db_, "DELETE FROM native_avatar_inventory WHERE account_id=? AND role_id=? AND slot IN(?,?)");
        del.number(1, account); del.number(2, role); del.number(3, slot_a); del.number(4, slot_b); del.write();
    }
    auto insert_at = [&](std::uint16_t slot, const AvatarItemRecord& it) {
        Statement ins(db_, "INSERT INTO native_avatar_inventory(account_id,role_id,slot,template_id,option_val,expire_unix,revision) VALUES(?,?,?,?,?,?,?)");
        ins.number(1, account); ins.number(2, role); ins.number(3, slot);
        ins.number(4, it.template_id); ins.number(5, it.option_val); ins.number(6, it.expire_unix); ins.number(7, it.revision); ins.write();
    };
    if (a) insert_at(slot_b, *a);
    if (b) insert_at(slot_a, *b);
    tx.commit();
}

void Store::swap_worn_avatars(std::int64_t account, std::int64_t role,
    std::uint16_t slot_a, std::uint16_t slot_b) {
    if (slot_a > 49 || slot_b > 49 || slot_a == slot_b)
        throw NativeEquipmentRejected("invalid worn avatar swap slots");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    auto load_slot = [&](std::uint16_t slot) -> std::optional<AvatarItemRecord> {
        Statement q(db_, "SELECT template_id,option_val,expire_unix,revision FROM native_worn_avatars WHERE account_id=? AND role_id=? AND slot=?");
        q.number(1, account); q.number(2, role); q.number(3, slot);
        if (!q.next()) return std::nullopt;
        return AvatarItemRecord{slot, static_cast<std::uint32_t>(q.number(0)),
            static_cast<std::uint32_t>(q.number(1)), q.number(2), next_revision(q.number(3))};
    };
    const auto a = load_slot(slot_a);
    const auto b = load_slot(slot_b);
    if (!a && !b) throw NativeEquipmentRejected("both worn avatar slots empty");
    {
        Statement del(db_, "DELETE FROM native_worn_avatars WHERE account_id=? AND role_id=? AND slot IN(?,?)");
        del.number(1, account); del.number(2, role); del.number(3, slot_a); del.number(4, slot_b); del.write();
    }
    auto insert_at = [&](std::uint16_t slot, const AvatarItemRecord& it) {
        Statement ins(db_, "INSERT INTO native_worn_avatars(account_id,role_id,slot,template_id,option_val,expire_unix,revision) VALUES(?,?,?,?,?,?,?)");
        ins.number(1, account); ins.number(2, role); ins.number(3, slot);
        ins.number(4, it.template_id); ins.number(5, it.option_val); ins.number(6, it.expire_unix); ins.number(7, it.revision); ins.write();
    };
    if (a) insert_at(slot_b, *a);
    if (b) insert_at(slot_a, *b);
    tx.commit();
}

std::vector<Store::CreatureItemRecord> Store::load_creature_inventory(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    std::vector<CreatureItemRecord> out;
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_creature_inventory'")) {
        return out;
    }
    Statement q(db_, "SELECT slot,template_id,nickname,hunger,level,exp,artifact_red,artifact_blue,artifact_green,revision "
                     "FROM native_creature_inventory WHERE account_id=? AND role_id=? ORDER BY slot");
    q.number(1, account); q.number(2, role);
    while (q.next()) {
        out.push_back({
            static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(0), 1, 511)),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(1))),
            q.str(2),
            static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(3), 0, 100)),
            static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(4), 1, 255)),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(5))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(6))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(7))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(8))),
            q.number(9)
        });
    }
    return out;
}

Store::CreatureItemRecord Store::add_creature_item(std::int64_t account, std::int64_t role,
    std::uint32_t template_id, std::string_view nickname) {
    if (template_id == 0) throw std::runtime_error("creature template_id must be nonzero");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    std::vector<bool> used(256, false);
    {
        Statement q(db_, "SELECT slot FROM native_creature_inventory WHERE account_id=? AND role_id=?");
        q.number(1, account); q.number(2, role);
        while (q.next()) {
            const auto s = q.number(0);
            if (s >= 1 && s < static_cast<std::int64_t>(used.size())) used[static_cast<std::size_t>(s)] = true;
        }
    }
    std::uint16_t free_slot = 0;
    for (std::uint16_t s = 1; s < 256; ++s) {
        if (!used[s]) { free_slot = s; break; }
    }
    if (free_slot == 0) throw std::runtime_error("creature inventory full");
    Statement ins(db_, "INSERT INTO native_creature_inventory(account_id,role_id,slot,template_id,nickname,hunger,level,exp,artifact_red,artifact_blue,artifact_green,revision) "
                       "VALUES(?,?,?,?,?,100,1,0,0,0,0,1)");
    ins.number(1, account); ins.number(2, role); ins.number(3, free_slot);
    ins.number(4, template_id); ins.str(5, nickname);
    ins.write();
    tx.commit();
    return {free_slot, template_id, std::string(nickname), 100, 1, 0, 0, 0, 0, 1};
}

bool Store::delete_creature_item(std::int64_t account, std::int64_t role, std::uint16_t slot) {
    if (slot == 0) return false;
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    Statement del(db_, "DELETE FROM native_creature_inventory WHERE account_id=? AND role_id=? AND slot=?");
    del.number(1, account); del.number(2, role); del.number(3, slot);
    del.write();
    const bool deleted = sqlite3_changes(db_) > 0;
    tx.commit();
    return deleted;
}

void Store::swap_creature_bag_slots(std::int64_t account, std::int64_t role,
    std::uint16_t slot_a, std::uint16_t slot_b) {
    if (slot_a < 1 || slot_a > 255 || slot_b < 1 || slot_b > 255 || slot_a == slot_b)
        throw NativeInventoryMoveRejected("invalid creature bag swap slots");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    auto load_slot = [&](std::uint16_t slot) -> std::optional<CreatureItemRecord> {
        Statement q(db_, "SELECT template_id,nickname,hunger,level,exp,artifact_red,artifact_blue,artifact_green,revision "
                         "FROM native_creature_inventory WHERE account_id=? AND role_id=? AND slot=?");
        q.number(1, account); q.number(2, role); q.number(3, slot);
        if (!q.next()) return std::nullopt;
        return CreatureItemRecord{slot, static_cast<std::uint32_t>(q.number(0)), q.str(1),
            static_cast<std::uint16_t>(q.number(2)), static_cast<std::uint8_t>(q.number(3)),
            static_cast<std::uint32_t>(q.number(4)), static_cast<std::uint32_t>(q.number(5)),
            static_cast<std::uint32_t>(q.number(6)), static_cast<std::uint32_t>(q.number(7)),
            next_revision(q.number(8))};
    };
    const auto a = load_slot(slot_a);
    const auto b = load_slot(slot_b);
    if (!a && !b) throw NativeInventoryMoveRejected("both creature bag slots empty");
    {
        Statement del(db_, "DELETE FROM native_creature_inventory WHERE account_id=? AND role_id=? AND slot IN(?,?)");
        del.number(1, account); del.number(2, role); del.number(3, slot_a); del.number(4, slot_b); del.write();
    }
    auto insert_at = [&](std::uint16_t slot, const CreatureItemRecord& c) {
        Statement ins(db_, "INSERT INTO native_creature_inventory(account_id,role_id,slot,template_id,nickname,hunger,level,exp,artifact_red,artifact_blue,artifact_green,revision) "
                           "VALUES(?,?,?,?,?,?,?,?,?,?,?,?)");
        ins.number(1, account); ins.number(2, role); ins.number(3, slot); ins.number(4, c.template_id);
        ins.str(5, c.nickname); ins.number(6, c.hunger); ins.number(7, c.level); ins.number(8, c.exp);
        ins.number(9, c.artifact_red); ins.number(10, c.artifact_blue); ins.number(11, c.artifact_green);
        ins.number(12, c.revision); ins.write();
    };
    if (a) insert_at(slot_b, *a);
    if (b) insert_at(slot_a, *b);
    tx.commit();
}

std::vector<Store::CreatureItemRecord> Store::load_worn_creatures(std::int64_t account, std::int64_t role) {
    const std::scoped_lock lock(mu_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    std::vector<CreatureItemRecord> out;
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_worn_creatures'")) {
        return out;
    }
    Statement q(db_, "SELECT slot,template_id,nickname,hunger,level,exp,artifact_red,artifact_blue,artifact_green,revision "
                     "FROM native_worn_creatures WHERE account_id=? AND role_id=? ORDER BY slot");
    q.number(1, account); q.number(2, role);
    while (q.next()) {
        out.push_back({
            static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(0), 0, 49)),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(1))),
            q.str(2),
            static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(3), 0, 100)),
            static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(4), 1, 255)),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(5))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(6))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(7))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(8))),
            q.number(9)
        });
    }
    return out;
}

Store::EquipmentExchangeResult Store::exchange_worn_creature(std::int64_t account, std::int64_t role,
    std::uint16_t bag_slot, std::uint16_t worn_slot) {
    if (bag_slot < 1 || bag_slot > 255 || worn_slot > 49)
        throw NativeEquipmentRejected("invalid creature bag or worn slot");
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    std::optional<CreatureItemRecord> bag, worn;
    {
        Statement q(db_, "SELECT template_id,nickname,hunger,level,exp,artifact_red,artifact_blue,artifact_green,revision "
                         "FROM native_creature_inventory WHERE account_id=? AND role_id=? AND slot=?");
        q.number(1, account); q.number(2, role); q.number(3, bag_slot);
        if (q.next()) {
            bag = CreatureItemRecord{bag_slot, static_cast<std::uint32_t>(q.number(0)), q.str(1),
                static_cast<std::uint16_t>(q.number(2)), static_cast<std::uint8_t>(q.number(3)),
                static_cast<std::uint32_t>(q.number(4)), static_cast<std::uint32_t>(q.number(5)),
                static_cast<std::uint32_t>(q.number(6)), static_cast<std::uint32_t>(q.number(7)),
                next_revision(q.number(8))};
        }
    }
    {
        Statement q(db_, "SELECT template_id,nickname,hunger,level,exp,artifact_red,artifact_blue,artifact_green,revision "
                         "FROM native_worn_creatures WHERE account_id=? AND role_id=? AND slot=?");
        q.number(1, account); q.number(2, role); q.number(3, worn_slot);
        if (q.next()) {
            worn = CreatureItemRecord{worn_slot, static_cast<std::uint32_t>(q.number(0)), q.str(1),
                static_cast<std::uint16_t>(q.number(2)), static_cast<std::uint8_t>(q.number(3)),
                static_cast<std::uint32_t>(q.number(4)), static_cast<std::uint32_t>(q.number(5)),
                static_cast<std::uint32_t>(q.number(6)), static_cast<std::uint32_t>(q.number(7)),
                next_revision(q.number(8))};
        }
    }
    if (!bag && !worn) throw NativeEquipmentRejected("both creature bag and worn slots empty");
    {
        Statement del_bag(db_, "DELETE FROM native_creature_inventory WHERE account_id=? AND role_id=? AND slot=?");
        del_bag.number(1, account); del_bag.number(2, role); del_bag.number(3, bag_slot); del_bag.write();
        Statement dw(db_, "DELETE FROM native_worn_creatures WHERE account_id=? AND role_id=? AND slot=?");
        dw.number(1, account); dw.number(2, role); dw.number(3, worn_slot); dw.write();
    }
    auto ins_row = [&](const char* tbl, std::uint16_t slot, const CreatureItemRecord& c) {
        const std::string ins_sql = std::string("INSERT INTO ") + tbl + "(account_id,role_id,slot,template_id,nickname,hunger,level,exp,artifact_red,artifact_blue,artifact_green,revision) "
                                    "VALUES(?,?,?,?,?,?,?,?,?,?,?,?)";
        Statement ins(db_, ins_sql.c_str());
        ins.number(1, account); ins.number(2, role); ins.number(3, slot); ins.number(4, c.template_id);
        ins.str(5, c.nickname); ins.number(6, c.hunger); ins.number(7, c.level); ins.number(8, c.exp);
        ins.number(9, c.artifact_red); ins.number(10, c.artifact_blue); ins.number(11, c.artifact_green);
        ins.number(12, c.revision); ins.write();
    };
    if (worn) ins_row("native_creature_inventory", bag_slot, *worn);
    if (bag) ins_row("native_worn_creatures", worn_slot, *bag);
    tx.commit();
    if (bag && !worn) return {EquipmentExchangeResult::Action::Equipped, bag->template_id, 0u};
    if (!bag && worn) return {EquipmentExchangeResult::Action::Unequipped, 0u, worn->template_id};
    return {EquipmentExchangeResult::Action::Swapped, bag->template_id, worn->template_id};
}

std::optional<Store::CreatureItemRecord> Store::feed_creature(std::int64_t account, std::int64_t role,
    std::uint8_t space, std::uint16_t slot, std::uint16_t delta_hunger) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    const char* tbl = (space == 3u) ? "native_worn_creatures" : "native_creature_inventory";
    std::optional<CreatureItemRecord> found;
    {
        const std::string sel_sql = std::string("SELECT slot,template_id,nickname,hunger,level,exp,artifact_red,artifact_blue,artifact_green,revision FROM ") +
                                    tbl + " WHERE account_id=? AND role_id=? AND slot=?";
        Statement q(db_, sel_sql.c_str());
        q.number(1, account); q.number(2, role); q.number(3, slot);
        if (q.next()) {
            found = CreatureItemRecord{static_cast<std::uint16_t>(q.number(0)), static_cast<std::uint32_t>(q.number(1)),
                q.str(2), static_cast<std::uint16_t>(q.number(3)), static_cast<std::uint8_t>(q.number(4)),
                static_cast<std::uint32_t>(q.number(5)), static_cast<std::uint32_t>(q.number(6)),
                static_cast<std::uint32_t>(q.number(7)), static_cast<std::uint32_t>(q.number(8)),
                next_revision(q.number(9))};
        }
    }
    if (!found) return std::nullopt;
    found->hunger = static_cast<std::uint16_t>(std::min<std::uint32_t>(100u, found->hunger + delta_hunger));
    const std::string upd_sql = std::string("UPDATE ") + tbl + " SET hunger=?,revision=? WHERE account_id=? AND role_id=? AND slot=?";
    Statement u(db_, upd_sql.c_str());
    u.number(1, found->hunger); u.number(2, found->revision); u.number(3, account); u.number(4, role); u.number(5, slot);
    u.write();
    tx.commit();
    return found;
}

bool Store::rename_creature(std::int64_t account, std::int64_t role,
    std::uint8_t space, std::uint16_t slot, std::string_view nickname) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (!get_role(db_, account, role)) throw std::runtime_error("role ownership mismatch");
    const char* tbl = (space == 3u) ? "native_worn_creatures" : "native_creature_inventory";
    const std::string upd_sql = std::string("UPDATE ") + tbl + " SET nickname=?,revision=revision+1 WHERE account_id=? AND role_id=? AND slot=?";
    Statement u(db_, upd_sql.c_str());
    u.str(1, nickname); u.number(2, account); u.number(3, role); u.number(4, slot);
    u.write();
    const bool ok = sqlite3_changes(db_) > 0;
    tx.commit();
    return ok;
}

Store::AdventureProfileRecord Store::load_adventure_profile(std::int64_t account) {
    const std::scoped_lock lock(mu_);
    AdventureProfileRecord rec{};
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_adventure_profile'")) {
        return rec;
    }
    bool has_last_day = false;
    {
        Statement ti(db_, "PRAGMA table_info(native_adventure_profile)");
        while (ti.next()) if (ti.str(1) == "last_login_day") has_last_day = true;
    }
    Statement q(db_, has_last_day
        ? "SELECT club_name,created_date,club_level,club_exp,growth_capsule_exp,growth_capsule_claimed,"
          "shop0_pts,shop0_exp,shop1_pts,shop1_exp,shop2_pts,shop2_exp,shop3_pts,shop3_exp,shop4_pts,shop4_exp,"
          "honor_rank_id,emblem_frame,emblem_type,main_challenge_id,main_challenge_extra,"
          "optimal_clears,consecutive_days,weekly_config_hex,squad_blob_hex,last_login_day "
          "FROM native_adventure_profile WHERE account_id=?"
        : "SELECT club_name,created_date,club_level,club_exp,growth_capsule_exp,growth_capsule_claimed,"
          "shop0_pts,shop0_exp,shop1_pts,shop1_exp,shop2_pts,shop2_exp,shop3_pts,shop3_exp,shop4_pts,shop4_exp,"
          "honor_rank_id,emblem_frame,emblem_type,main_challenge_id,main_challenge_extra,"
          "optimal_clears,consecutive_days,weekly_config_hex,squad_blob_hex "
          "FROM native_adventure_profile WHERE account_id=?");
    q.number(1, account);
    if (!q.next()) return rec;
    rec.club_name = q.str(0);
    rec.created_date = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(1)));
    rec.club_level = static_cast<std::uint32_t>(std::max<std::int64_t>(1, q.number(2)));
    rec.club_exp = static_cast<std::uint64_t>(std::max<std::int64_t>(0, q.number(3)));
    rec.growth_capsule_exp = static_cast<std::uint64_t>(std::max<std::int64_t>(0, q.number(4)));
    rec.growth_capsule_claimed = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(5)));
    for (int i = 0; i < 5; ++i) {
        rec.shop_points[static_cast<std::size_t>(i)] = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(6 + i * 2)));
        rec.shop_exps[static_cast<std::size_t>(i)] = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(7 + i * 2)));
    }
    rec.honor_rank_id = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(16)));
    rec.emblem_frame = static_cast<std::uint16_t>(std::clamp<std::int64_t>(q.number(17), 0, 65535));
    rec.emblem_type = static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(18), 0, 255));
    rec.main_challenge_id = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(19)));
    rec.main_challenge_extra = static_cast<std::int16_t>(std::clamp<std::int64_t>(q.number(20), -32768, 32767));
    rec.optimal_clears = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(21)));
    rec.consecutive_days = static_cast<std::uint32_t>(std::max<std::int64_t>(1, q.number(22)));
    rec.weekly_config_hex = q.str(23);
    rec.squad_blob_hex = q.str(24);
    if (has_last_day) rec.last_login_day = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(25)));
    return rec;
}

void Store::save_adventure_profile(std::int64_t account, const AdventureProfileRecord& rec) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement q(db_,
        "INSERT INTO native_adventure_profile("
        "account_id,club_name,created_date,club_level,club_exp,growth_capsule_exp,growth_capsule_claimed,"
        "shop0_pts,shop0_exp,shop1_pts,shop1_exp,shop2_pts,shop2_exp,shop3_pts,shop3_exp,shop4_pts,shop4_exp,"
        "honor_rank_id,emblem_frame,emblem_type,main_challenge_id,main_challenge_extra,"
        "optimal_clears,consecutive_days,weekly_config_hex,squad_blob_hex,last_login_day) "
        "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) "
        "ON CONFLICT(account_id) DO UPDATE SET "
        "club_name=excluded.club_name,created_date=excluded.created_date,club_level=excluded.club_level,"
        "club_exp=excluded.club_exp,growth_capsule_exp=excluded.growth_capsule_exp,"
        "growth_capsule_claimed=excluded.growth_capsule_claimed,"
        "shop0_pts=excluded.shop0_pts,shop0_exp=excluded.shop0_exp,"
        "shop1_pts=excluded.shop1_pts,shop1_exp=excluded.shop1_exp,"
        "shop2_pts=excluded.shop2_pts,shop2_exp=excluded.shop2_exp,"
        "shop3_pts=excluded.shop3_pts,shop3_exp=excluded.shop3_exp,"
        "shop4_pts=excluded.shop4_pts,shop4_exp=excluded.shop4_exp,"
        "honor_rank_id=excluded.honor_rank_id,emblem_frame=excluded.emblem_frame,emblem_type=excluded.emblem_type,"
        "main_challenge_id=excluded.main_challenge_id,main_challenge_extra=excluded.main_challenge_extra,"
        "optimal_clears=excluded.optimal_clears,consecutive_days=excluded.consecutive_days,"
        "weekly_config_hex=excluded.weekly_config_hex,squad_blob_hex=excluded.squad_blob_hex,"
        "last_login_day=excluded.last_login_day");
    q.number(1, account);
    q.str(2, rec.club_name);
    q.number(3, rec.created_date);
    q.number(4, std::max<std::uint32_t>(1u, rec.club_level));
    q.number(5, static_cast<std::int64_t>(std::min<std::uint64_t>(rec.club_exp, static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))));
    q.number(6, static_cast<std::int64_t>(std::min<std::uint64_t>(rec.growth_capsule_exp, static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))));
    q.number(7, rec.growth_capsule_claimed);
    for (int i = 0; i < 5; ++i) {
        q.number(8 + i * 2, rec.shop_points[static_cast<std::size_t>(i)]);
        q.number(9 + i * 2, rec.shop_exps[static_cast<std::size_t>(i)]);
    }
    q.number(18, rec.honor_rank_id);
    q.number(19, rec.emblem_frame);
    q.number(20, rec.emblem_type);
    q.number(21, rec.main_challenge_id);
    q.number(22, rec.main_challenge_extra);
    q.number(23, rec.optimal_clears);
    q.number(24, std::max<std::uint32_t>(1u, rec.consecutive_days));
    q.str(25, rec.weekly_config_hex);
    q.str(26, rec.squad_blob_hex);
    q.number(27, rec.last_login_day);
    q.write();
    tx.commit();
}

bool Store::adventure_club_name_exists(std::string_view name, std::int64_t exclude_account) {
    if (name.empty()) return false;
    const std::scoped_lock lock(mu_);
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_adventure_profile'")) {
        return false;
    }
    Statement q(db_, "SELECT 1 FROM native_adventure_profile WHERE club_name!='' AND club_name=? COLLATE NOCASE AND account_id!=? LIMIT 1");
    q.str(1, name);
    q.number(2, exclude_account);
    return q.next();
}

std::vector<Store::AdventureShopBuyRecord> Store::load_adventure_shop_buys(std::int64_t account, std::uint32_t current_ym) {
    const std::scoped_lock lock(mu_);
    std::vector<AdventureShopBuyRecord> out;
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_adventure_shop_buys'")) {
        return out;
    }
    bool has_ym = false;
    {
        Statement ti(db_, "PRAGMA table_info(native_adventure_shop_buys)");
        while (ti.next()) if (ti.str(1) == "ym") has_ym = true;
    }
    Statement q(db_, has_ym
        ? "SELECT item_id,bought_count,ym FROM native_adventure_shop_buys WHERE account_id=? ORDER BY item_id"
        : "SELECT item_id,bought_count,0 FROM native_adventure_shop_buys WHERE account_id=? ORDER BY item_id");
    q.number(1, account);
    while (q.next()) {
        const auto row_ym = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(2)));
        if (current_ym != 0u && row_ym != 0u && row_ym != current_ym) continue;
        out.push_back({
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(0))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(1)))
        });
    }
    return out;
}

std::uint32_t Store::increment_adventure_shop_buy(std::int64_t account, std::uint32_t item_id, std::uint32_t delta, std::uint32_t current_ym) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement q(db_,
        "INSERT INTO native_adventure_shop_buys(account_id,item_id,bought_count,ym) VALUES(?,?,?,?) "
        "ON CONFLICT(account_id,item_id) DO UPDATE SET "
        "bought_count=CASE WHEN (?!=0 AND native_adventure_shop_buys.ym!=0 AND native_adventure_shop_buys.ym!=?) THEN excluded.bought_count ELSE bought_count+excluded.bought_count END, "
        "ym=excluded.ym");
    q.number(1, account); q.number(2, item_id); q.number(3, delta); q.number(4, current_ym);
    q.number(5, current_ym); q.number(6, current_ym);
    q.write();
    Statement sel(db_, "SELECT bought_count FROM native_adventure_shop_buys WHERE account_id=? AND item_id=?");
    sel.number(1, account); sel.number(2, item_id);
    if (!sel.next()) throw std::runtime_error("missing adventure shop buy after upsert");
    const auto out = static_cast<std::uint32_t>(std::max<std::int64_t>(0, sel.number(0)));
    tx.commit();
    return out;
}

std::vector<Store::AdventureCollectionSlotRecord> Store::load_adventure_collection(std::int64_t account) {
    const std::scoped_lock lock(mu_);
    std::vector<AdventureCollectionSlotRecord> out;
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_adventure_collection'")) {
        return out;
    }
    Statement q(db_, "SELECT group_id,slot_idx,char_id FROM native_adventure_collection WHERE account_id=? ORDER BY group_id,slot_idx");
    q.number(1, account);
    while (q.next()) {
        out.push_back({
            static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(0), 0, 255)),
            static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(1), 0, 255)),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(2)))
        });
    }
    return out;
}

void Store::upsert_adventure_collection_slot(std::int64_t account, std::uint8_t group_id, std::uint8_t slot_idx, std::uint32_t char_id) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement q(db_,
        "INSERT INTO native_adventure_collection(account_id,group_id,slot_idx,char_id) VALUES(?,?,?,?) "
        "ON CONFLICT(account_id,group_id,slot_idx) DO UPDATE SET char_id=excluded.char_id");
    q.number(1, account); q.number(2, group_id); q.number(3, slot_idx); q.number(4, char_id); q.write();
    tx.commit();
}

void Store::clear_adventure_collection_slot(std::int64_t account, std::uint8_t slot_idx,
    std::optional<std::uint8_t> group_id) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    if (group_id) {
        Statement q(db_, "DELETE FROM native_adventure_collection WHERE account_id=? AND group_id=? AND slot_idx=?");
        q.number(1, account); q.number(2, *group_id); q.number(3, slot_idx); q.write();
    } else {
        Statement q(db_, "DELETE FROM native_adventure_collection WHERE account_id=? AND slot_idx=?");
        q.number(1, account); q.number(2, slot_idx); q.write();
    }
    tx.commit();
}

std::vector<Store::AdventureAchievementRecord> Store::load_adventure_achievements(std::int64_t account) {
    const std::scoped_lock lock(mu_);
    std::vector<AdventureAchievementRecord> out;
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_adventure_achievements'")) {
        return out;
    }
    Statement q(db_, "SELECT kind,ach_id,tier,value,f2,f3,f4 FROM native_adventure_achievements WHERE account_id=? ORDER BY kind,ach_id");
    q.number(1, account);
    while (q.next()) {
        out.push_back({
            static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(0), 0, 255)),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(1))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(2))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(3))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(4))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(5))),
            static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(6)))
        });
    }
    return out;
}

void Store::upsert_adventure_achievement(std::int64_t account, const AdventureAchievementRecord& rec) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement q(db_,
        "INSERT INTO native_adventure_achievements(account_id,kind,ach_id,tier,value,f2,f3,f4) VALUES(?,?,?,?,?,?,?,?) "
        "ON CONFLICT(account_id,kind,ach_id) DO UPDATE SET "
        "tier=excluded.tier,value=excluded.value,f2=excluded.f2,f3=excluded.f3,f4=excluded.f4");
    q.number(1, account); q.number(2, rec.kind); q.number(3, rec.id); q.number(4, rec.tier);
    q.number(5, rec.value); q.number(6, rec.f2); q.number(7, rec.f3); q.number(8, rec.f4);
    q.write();
    tx.commit();
}

void Store::upsert_adventure_achievements(std::int64_t account, const std::vector<AdventureAchievementRecord>& recs) {
    if (recs.empty()) return;
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    for (const auto& rec : recs) {
        Statement q(db_,
            "INSERT INTO native_adventure_achievements(account_id,kind,ach_id,tier,value,f2,f3,f4) VALUES(?,?,?,?,?,?,?,?) "
            "ON CONFLICT(account_id,kind,ach_id) DO UPDATE SET "
            "tier=excluded.tier,value=excluded.value,f2=excluded.f2,f3=excluded.f3,f4=excluded.f4");
        q.number(1, account); q.number(2, rec.kind); q.number(3, rec.id); q.number(4, rec.tier);
        q.number(5, rec.value); q.number(6, rec.f2); q.number(7, rec.f3); q.number(8, rec.f4);
        q.write();
    }
    tx.commit();
}

Store::AccountAchievementMetrics Store::load_account_achievement_metrics(std::int64_t account) {
    const std::scoped_lock lock(mu_);
    AccountAchievementMetrics m{};
    const bool has_prof = one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_character_profile'") != 0;
    bool has_max_fame = false;
    if (has_prof) {
        Statement ti(db_, "PRAGMA table_info(native_character_profile)");
        while (ti.next()) if (ti.str(1) == "max_fame") has_max_fame = true;
    }
    {
        Statement q(db_, has_prof
            ? (has_max_fame
                ? "SELECT c.id,c.name,COALESCE(p.level,c.level),COALESCE(p.job,0),COALESCE(p.grow_type,0),COALESCE(p.fame,0),COALESCE(p.max_fame,0) "
                  "FROM characters c LEFT JOIN native_character_profile p ON p.role=c.id WHERE c.account=? ORDER BY c.id"
                : "SELECT c.id,c.name,COALESCE(p.level,c.level),COALESCE(p.job,0),COALESCE(p.grow_type,0),COALESCE(p.fame,0),COALESCE(p.fame,0) "
                  "FROM characters c LEFT JOIN native_character_profile p ON p.role=c.id WHERE c.account=? ORDER BY c.id")
            : "SELECT id,name,level,0,0,0,0 FROM characters WHERE account=? ORDER BY id");
        q.number(1, account);
        while (q.next()) {
            const auto fv = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(5)));
            const auto mfv = std::max(fv, static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(6))));
            m.chars.push_back({
                q.number(0),
                q.str(1),
                static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(2), 1, 255)),
                static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(3), 0, 255)),
                static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(4), 0, 255)),
                fv,
                mfv
            });
        }
    }
    if (one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_quests'")) {
        Statement q(db_,
            "SELECT DISTINCT nq.quest_id FROM native_quests nq "
            "INNER JOIN characters c ON c.id=nq.role "
            "WHERE c.account=? AND nq.status='completed'");
        q.number(1, account);
        while (q.next()) {
            const auto qid = q.number(0);
            if (qid > 0 && qid <= 65534) m.completed_quest_ids.push_back(static_cast<std::uint16_t>(qid));
        }
        Statement qc(db_,
            "SELECT count(*) FROM native_quests nq "
            "INNER JOIN characters c ON c.id=nq.role "
            "WHERE c.account=? AND nq.status='completed'");
        qc.number(1, account);
        if (qc.next()) m.total_completed_quests = static_cast<std::uint32_t>(std::max<std::int64_t>(0, qc.number(0)));
    }
    if (one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_expert_job'")) {
        Statement q(db_,
            "SELECT ej.job,ej.level FROM native_expert_job ej "
            "INNER JOIN characters c ON c.id=ej.role "
            "WHERE c.account=? AND ej.job>0");
        q.number(1, account);
        while (q.next()) {
            const auto job = static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(0), 0, 255));
            const auto lv = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(1)));
            auto& cur = m.max_expert_job_level[job];
            if (lv > cur) cur = lv;
            if (lv >= 11u) m.expert_job_master_count += 1u;
        }
    }
    std::unordered_set<std::uint32_t> titles;
    if (one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_titlebook'")) {
        Statement q(db_,
            "SELECT DISTINCT tb.item_id FROM native_titlebook tb "
            "INNER JOIN characters c ON c.id=tb.role "
            "WHERE c.account=? AND tb.item_id>0 AND tb.completed!=0");
        q.number(1, account);
        while (q.next()) {
            const auto tid = q.number(0);
            if (tid > 0) titles.insert(static_cast<std::uint32_t>(tid));
        }
    }
    if (one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_inventory'")) {
        Statement q(db_,
            "SELECT DISTINCT ni.template_id FROM native_inventory ni "
            "INNER JOIN characters c ON c.id=ni.role "
            "WHERE c.account=? AND ni.template_id>0");
        q.number(1, account);
        while (q.next()) {
            const auto tid = q.number(0);
            if (tid > 0) titles.insert(static_cast<std::uint32_t>(tid));
        }
    }
    m.owned_title_ids.assign(titles.begin(), titles.end());
    if (one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_adventure_achievements'")) {
        Statement qr(db_, "SELECT count(*) FROM native_adventure_achievements WHERE kind=0 AND ach_id=1 AND value>0");
        if (qr.next()) m.ranked_accounts = static_cast<std::uint32_t>(std::max<std::int64_t>(0, qr.number(0)));
        std::int64_t my_pts = 0;
        Statement qm(db_, "SELECT value FROM native_adventure_achievements WHERE account_id=? AND kind=0 AND ach_id=1");
        qm.number(1, account);
        if (qm.next()) my_pts = std::max<std::int64_t>(0, qm.number(0));
        if (my_pts > 0) {
            Statement qh(db_, "SELECT count(*) FROM native_adventure_achievements WHERE kind=0 AND ach_id=1 AND value>?");
            qh.number(1, my_pts);
            if (qh.next()) m.higher_ranked_accounts = static_cast<std::uint32_t>(std::max<std::int64_t>(0, qh.number(0)));
        }
    }
    return m;
}

std::vector<Store::AdventureCharSummary> Store::load_account_char_summaries(std::int64_t account) {
    const std::scoped_lock lock(mu_);
    std::vector<AdventureCharSummary> out;
    const bool has_prof = one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_character_profile'") != 0;
    bool has_max_fame = false;
    if (has_prof) {
        Statement ti(db_, "PRAGMA table_info(native_character_profile)");
        while (ti.next()) if (ti.str(1) == "max_fame") has_max_fame = true;
    }
    Statement q(db_, has_prof
        ? (has_max_fame
            ? "SELECT c.id,c.name,COALESCE(p.level,c.level),COALESCE(p.job,0),COALESCE(p.grow_type,0),COALESCE(p.fame,0),COALESCE(p.max_fame,0) "
              "FROM characters c LEFT JOIN native_character_profile p ON p.role=c.id WHERE c.account=? ORDER BY c.id"
            : "SELECT c.id,c.name,COALESCE(p.level,c.level),COALESCE(p.job,0),COALESCE(p.grow_type,0),COALESCE(p.fame,0),COALESCE(p.fame,0) "
              "FROM characters c LEFT JOIN native_character_profile p ON p.role=c.id WHERE c.account=? ORDER BY c.id")
        : "SELECT id,name,level,0,0,0,0 FROM characters WHERE account=? ORDER BY id");
    q.number(1, account);
    while (q.next()) {
        const auto fv = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(5)));
        const auto mfv = std::max(fv, static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(6))));
        out.push_back({
            q.number(0),
            q.str(1),
            static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(2), 1, 255)),
            static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(3), 0, 255)),
            static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(4), 0, 255)),
            fv,
            mfv
        });
    }
    return out;
}

std::uint16_t Store::load_account_char_slot_limit(std::int64_t account, std::uint16_t default_limit) {
    const std::scoped_lock lock(mu_);
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_account_char_slots'")) {
        return default_limit;
    }
    Statement q(db_, "SELECT slot_limit FROM native_account_char_slots WHERE account_id=?");
    q.number(1, account);
    if (!q.next()) return default_limit;
    const auto raw = q.number(0);
    return static_cast<std::uint16_t>(std::clamp<std::int64_t>(raw, default_limit, 100));
}

std::uint16_t Store::save_account_char_slot_limit(std::int64_t account, std::uint16_t slot_limit) {
    const auto clamped = static_cast<std::uint16_t>(std::clamp<int>(slot_limit, 23, 100));
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement q(db_,
        "INSERT INTO native_account_char_slots(account_id,slot_limit) VALUES(?,?) "
        "ON CONFLICT(account_id) DO UPDATE SET slot_limit=excluded.slot_limit");
    q.number(1, account);
    q.number(2, clamped);
    q.write();
    tx.commit();
    return clamped;
}

std::optional<std::uint16_t> Store::expand_account_char_slot_limit(
    std::int64_t account, std::uint16_t delta, std::uint16_t base_limit, std::uint16_t max_limit) {
    if (delta == 0) return std::nullopt;
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    std::uint16_t cur = base_limit;
    if (one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_account_char_slots'")) {
        Statement qr(db_, "SELECT slot_limit FROM native_account_char_slots WHERE account_id=?");
        qr.number(1, account);
        if (qr.next()) {
            cur = static_cast<std::uint16_t>(std::clamp<std::int64_t>(qr.number(0), base_limit, max_limit));
        }
    }
    if (static_cast<std::uint32_t>(cur) + delta > max_limit) return std::nullopt;
    const auto next = static_cast<std::uint16_t>(cur + delta);
    Statement qw(db_,
        "INSERT INTO native_account_char_slots(account_id,slot_limit) VALUES(?,?) "
        "ON CONFLICT(account_id) DO UPDATE SET slot_limit=excluded.slot_limit");
    qw.number(1, account);
    qw.number(2, next);
    qw.write();
    tx.commit();
    return next;
}

std::vector<Store::AccountContract> Store::load_active_contracts(std::int64_t account, std::int64_t now_unix) {
    const std::scoped_lock lock(mu_);
    std::vector<AccountContract> out;
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_account_contracts'")) {
        return out;
    }
    Statement q(db_,
        "SELECT contract_type, expire_unix FROM native_account_contracts "
        "WHERE account=? AND expire_unix>? ORDER BY contract_type ASC");
    q.number(1, account);
    q.number(2, now_unix);
    while (q.next()) {
        const auto ct = q.number(0);
        const auto exp = q.number(1);
        if (ct > 0 && ct <= 255 && exp > now_unix) {
            out.push_back({static_cast<std::uint8_t>(ct), exp});
        }
    }
    return out;
}

std::int64_t Store::extend_account_contract(std::int64_t account, std::uint8_t contract_type,
                                            std::int64_t add_seconds, std::int64_t now_unix) {
    if (contract_type == 0 || add_seconds <= 0) {
        throw std::runtime_error("invalid contract extension parameters");
    }
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    exec(db_,
        "CREATE TABLE IF NOT EXISTS native_account_contracts("
        "account INTEGER NOT NULL,"
        "contract_type INTEGER NOT NULL,"
        "expire_unix INTEGER NOT NULL,"
        "updated_utc_ms INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(account,contract_type));");
    std::int64_t existing = 0;
    {
        Statement qr(db_,
            "SELECT expire_unix FROM native_account_contracts WHERE account=? AND contract_type=?");
        qr.number(1, account);
        qr.number(2, contract_type);
        if (qr.next()) existing = qr.number(0);
    }
    const std::int64_t base = std::max(existing, now_unix);
    constexpr std::int64_t kMaxExpire = 0x7fffffffffffffffLL;
    const std::int64_t next_expire = (base > kMaxExpire - add_seconds) ? kMaxExpire : (base + add_seconds);
    Statement qw(db_,
        "INSERT INTO native_account_contracts(account,contract_type,expire_unix,updated_utc_ms) "
        "VALUES(?,?,?,?) "
        "ON CONFLICT(account,contract_type) DO UPDATE SET "
        "expire_unix=excluded.expire_unix,updated_utc_ms=excluded.updated_utc_ms");
    qw.number(1, account);
    qw.number(2, contract_type);
    qw.number(3, next_expire);
    qw.number(4, now_unix * 1000LL);
    qw.write();
    tx.commit();
    return next_expire;
}

std::optional<Store::DungeonClearRecord> Store::load_dungeon_record(
    std::int64_t account, std::int64_t role, std::uint32_t dungeon_id, std::uint8_t difficulty) {
    const std::scoped_lock lock(mu_);
    if (!one(db_, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_dungeon_records'")) {
        return std::nullopt;
    }
    Statement q(db_,
        "SELECT r.best_ms, r.best_grade, r.best_rank_pct, r.best_score, r.clear_count "
        "FROM native_dungeon_records r JOIN characters c ON c.id=r.role "
        "WHERE c.account=? AND r.role=? AND r.dungeon_id=? AND r.difficulty=?");
    q.number(1, account);
    q.number(2, role);
    q.number(3, static_cast<std::int64_t>(dungeon_id));
    q.number(4, static_cast<std::int64_t>(difficulty));
    if (!q.next()) return std::nullopt;
    DungeonClearRecord out{};
    out.dungeon_id = dungeon_id;
    out.difficulty = difficulty;
    out.best_ms = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(0)));
    out.best_grade = static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(1), 0, 8));
    out.best_rank_pct = static_cast<std::uint8_t>(std::clamp<std::int64_t>(q.number(2), 0, 100));
    out.best_score = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(3)));
    out.clear_count = static_cast<std::uint32_t>(std::max<std::int64_t>(0, q.number(4)));
    return out;
}

Store::DungeonClearRecord Store::record_dungeon_clear(
    std::int64_t account, std::int64_t role, std::uint32_t dungeon_id, std::uint8_t difficulty,
    std::uint32_t elapsed_ms, std::uint8_t grade, std::uint8_t rank_pct,
    std::uint32_t combat_score, std::int64_t now_utc_ms) {
    const std::uint8_t safe_grade = std::min<std::uint8_t>(grade, 8u);
    const std::uint8_t safe_pct = std::min<std::uint8_t>(rank_pct, 100u);
    const std::uint32_t safe_ms = elapsed_ms == 0u ? 1000u : elapsed_ms;
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement own(db_, "SELECT 1 FROM characters WHERE id=? AND account=?");
    own.number(1, role);
    own.number(2, account);
    if (!own.next()) {
        throw std::runtime_error("dungeon record role ownership mismatch");
    }
    exec(db_,
        "CREATE TABLE IF NOT EXISTS native_dungeon_records("
        "role INTEGER NOT NULL,"
        "dungeon_id INTEGER NOT NULL,"
        "difficulty INTEGER NOT NULL,"
        "best_ms INTEGER NOT NULL,"
        "best_grade INTEGER NOT NULL DEFAULT 8,"
        "best_rank_pct INTEGER NOT NULL DEFAULT 0,"
        "best_score INTEGER NOT NULL DEFAULT 0,"
        "clear_count INTEGER NOT NULL DEFAULT 0,"
        "updated_utc_ms INTEGER NOT NULL DEFAULT 0,"
        "PRIMARY KEY(role,dungeon_id,difficulty));");
    bool has_prev = false;
    DungeonClearRecord prev{};
    {
        Statement qr(db_,
            "SELECT best_ms, best_grade, best_rank_pct, best_score, clear_count "
            "FROM native_dungeon_records WHERE role=? AND dungeon_id=? AND difficulty=?");
        qr.number(1, role);
        qr.number(2, static_cast<std::int64_t>(dungeon_id));
        qr.number(3, static_cast<std::int64_t>(difficulty));
        if (qr.next()) {
            has_prev = true;
            prev.best_ms = static_cast<std::uint32_t>(std::max<std::int64_t>(0, qr.number(0)));
            prev.best_grade = static_cast<std::uint8_t>(std::clamp<std::int64_t>(qr.number(1), 0, 8));
            prev.best_rank_pct = static_cast<std::uint8_t>(std::clamp<std::int64_t>(qr.number(2), 0, 100));
            prev.best_score = static_cast<std::uint32_t>(std::max<std::int64_t>(0, qr.number(3)));
            prev.clear_count = static_cast<std::uint32_t>(std::max<std::int64_t>(0, qr.number(4)));
        }
    }
    DungeonClearRecord next{};
    next.dungeon_id = dungeon_id;
    next.difficulty = difficulty;
    if (!has_prev || prev.clear_count == 0u || prev.best_ms == 0u) {
        next.best_ms = safe_ms;
        next.prev_best_ms = 0u;
        next.best_grade = safe_grade;
        next.best_rank_pct = safe_pct;
        next.best_score = combat_score;
        next.clear_count = 1u;
        next.improved = true;
    } else {
        next.prev_best_ms = prev.best_ms;
        next.improved = (safe_ms < prev.best_ms);
        next.best_ms = next.improved ? safe_ms : prev.best_ms;
        next.best_grade = std::min(prev.best_grade, safe_grade);
        next.best_rank_pct = std::max(prev.best_rank_pct, safe_pct);
        next.best_score = std::max(prev.best_score, combat_score);
        next.clear_count = prev.clear_count + 1u;
    }
    Statement qw(db_,
        "INSERT INTO native_dungeon_records(role,dungeon_id,difficulty,best_ms,best_grade,best_rank_pct,best_score,clear_count,updated_utc_ms) "
        "VALUES(?,?,?,?,?,?,?,?,?) "
        "ON CONFLICT(role,dungeon_id,difficulty) DO UPDATE SET "
        "best_ms=excluded.best_ms,best_grade=excluded.best_grade,best_rank_pct=excluded.best_rank_pct,"
        "best_score=excluded.best_score,clear_count=excluded.clear_count,updated_utc_ms=excluded.updated_utc_ms");
    qw.number(1, role);
    qw.number(2, static_cast<std::int64_t>(dungeon_id));
    qw.number(3, static_cast<std::int64_t>(difficulty));
    qw.number(4, static_cast<std::int64_t>(next.best_ms));
    qw.number(5, static_cast<std::int64_t>(next.best_grade));
    qw.number(6, static_cast<std::int64_t>(next.best_rank_pct));
    qw.number(7, static_cast<std::int64_t>(next.best_score));
    qw.number(8, static_cast<std::int64_t>(next.clear_count));
    qw.number(9, now_utc_ms);
    qw.write();
    tx.commit();
    return next;
}

}

