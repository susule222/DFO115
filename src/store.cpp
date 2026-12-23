#include "store.hpp"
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
    std::int64_t number(int i) const { return sqlite3_column_int64(stmt_, i); }
    std::string str(int i) const {
        const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt_, i));
        if (!text) throw std::runtime_error("unexpected NULL text");
        return {text, static_cast<std::size_t>(sqlite3_column_bytes(stmt_, i))};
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
NativeVitals refresh_recovery(sqlite3* db,std::int64_t role,std::int64_t now){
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
        volatile float product=static_cast<float>(r.total)*static_cast<float>(elapsed);
        volatile float quotient=product/static_cast<float>(r.duration_ms);
        if(!std::isfinite(quotient))throw std::runtime_error("recovery float overflow");
        const auto planned=std::min(r.total,static_cast<std::int64_t>(std::floor(quotient)));
        if(planned<r.applied)throw std::runtime_error("recovery cumulative regression");
        if(planned>r.applied){
            // Dead roles cannot be resurrected by a previously pending potion.
            if(v.hp>0)v.hp+=std::min(v.hp_max-v.hp,planned-r.applied);
            Statement q(db,"UPDATE native_recovery SET applied=?,revision=? WHERE role=? AND revision=?");
            q.number(1,planned);q.number(2,next_revision(r.revision));q.number(3,role);q.number(4,r.revision);q.write();changed_one(db);
            r.applied=planned;r.revision=next_revision(r.revision);
            if(read_recovery(db,role)!=std::optional<NativeRecovery>(r))throw std::runtime_error("recovery refresh postcondition");
        }
    }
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

std::vector<LocalRole> Store::roles(std::int64_t account) {
    const std::scoped_lock lock(mu_);
    Statement q(db_, "SELECT id,name,level,x,y FROM characters WHERE account=? ORDER BY id LIMIT 16");
    q.number(1, account);
    std::vector<LocalRole> result;
    while (q.next()) result.push_back(read_role(q));
    return result;
}

std::int64_t Store::create_role(std::int64_t account, std::string_view name) {
    const std::scoped_lock lock(mu_);
    Transaction tx(db_);
    Statement count(db_, "SELECT count(*) FROM characters WHERE account=?");
    count.number(1, account);
    if (!count.next() || count.number(0) >= 16) throw Conflict{};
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
NativeConsumeResult Store::consume_native_strawberry(std::int64_t account,std::int64_t role,
    std::string_view session,std::uint32_t token,std::int64_t slot,const TrustedStrawberryProfile& p,std::int64_t now){
    if(!safe_label(session)||slot<65||slot>104)throw NativeConsumableRejected("invalid consumable operation identity or slot");
    const std::scoped_lock lock(mu_);Transaction tx(db_);recovery_owned(db_,account,role);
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
NativeBirth Store::complete_native_birth(std::int64_t account,std::int64_t role,const TrustedNativeBirthClear& clear){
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

}

