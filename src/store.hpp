#pragma once
#include <cstdint>
#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

struct sqlite3;
namespace dfo {
struct Conflict {};
// Only expected move validation failures use this type. SQLite/invariant faults
// remain runtime_error and must not be converted into a normal refusal ACK.
struct NativeInventoryMoveRejected : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct NativeEquipmentRejected : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct LocalRole {
    std::int64_t id;
    std::string name;
    int level;
    int x;
    int y;
};
struct NativePosition {
    int town, area, x, y;
    std::int64_t revision;
};
struct NativeAccountOption {
    int value;
    std::int64_t revision;
};
struct NativeU16Option {
    unsigned index;
    int value;
    std::int64_t revision;
    bool operator==(const NativeU16Option&) const = default;
};
struct NativeCharacterU16Option {
    unsigned group{};
    unsigned index{};
    int value{};
    int revision{};
    bool operator==(const NativeCharacterU16Option&) const = default;
};
struct NativeInventoryItem {
    int slot;
    std::uint32_t template_id,data;
    std::uint16_t durability;
    std::int64_t revision;
    bool operator==(const NativeInventoryItem&) const = default;
};
// All baseline/profile/time inputs are trusted SERVER inputs, never packet HP.
struct NativeConsumableRejected : std::runtime_error { using std::runtime_error::runtime_error; };
struct NativeVitals {
    std::int64_t hp{},hp_max{},mp{},mp_max{},revision{};
    std::string ruleset;
    bool operator==(const NativeVitals&) const = default;
};
// A server-resolved result, never a client-supplied amount or a screen reading.
// Sequence is per (character, prologue attempt, room). Tick and Enter use 0.
struct ReplayBattle {
    // MapHP carries an *absolute* nonlethal room-exit observation.
    // It is not an attack event and never consumes an attack sequence.
    enum class Kind { Enter, Tick, Hit, Cast, MapHP, Ghost, Upper };
    Kind kind{};
    std::int64_t sequence{}, points{};
    // Optional, only set by the room's trusted damage simulation.
    // Zero is a valid monster UID; ordinal=0 means no identified source.
    std::int64_t source{}, ordinal{};
};
struct ReplayRates {
    std::int64_t hp_per_min{},mp_per_min{};
    std::int64_t mp_tenth{}; // optional tenths per minute, preserving integer profiles
    bool operator==(const ReplayRates&) const = default;
};
// Only the isolated solo result reader can supply this measurement.
struct ReplayFinal {
    std::int64_t hp{},mp{},now{},attempt_revision{};
};
// Server timestamp only; this alternative carries no client measurement.
struct ReplayClockClose {
    std::int64_t now{},attempt_revision{};
};
struct BattleResult {
    enum class State { Applied, InsufficientMP, Dead, Cooldown };
    NativeVitals vitals;
    State state{};
    std::int64_t sequence{};
    // Time until the next possible whole resource point or 1s heartbeat.
    std::int64_t recheck_ms=1000;
};
struct BattleRejected : std::runtime_error { using std::runtime_error::runtime_error; };
struct TrustedBaselineVitals { std::int64_t hp{},hp_max{},mp{},mp_max{};std::string ruleset; };
struct TrustedStrawberryProfile {
    bool enabled=false;
    std::int64_t heal_total{},duration_ms{},cooldown_ms{};
    std::string ruleset;
    bool allow_full_hp=false;
};
struct NativeRecovery {
    std::int64_t start_utc_ms{},duration_ms{},total{},applied{},revision{};
    bool operator==(const NativeRecovery&) const = default;
};
struct NativeConsumeResult {
    enum class State { Applied,Replayed,Rejected };
    State state=State::Rejected;
    std::string reason;
    NativeVitals vitals;
    std::optional<NativeInventoryItem> remaining;
    std::optional<NativeRecovery> recovery;
    std::int64_t cooldown_ready_utc_ms{};
};
struct NativeBirthRejected : std::runtime_error { using std::runtime_error::runtime_error; };
struct NativeBirth {
    enum class Stage { Pending=0,Begun=1,Completed=2 };
    int route{};
    Stage stage=Stage::Pending;
    std::int64_t attempts{},revision{};
    std::string attempt_id,clear_event_id;
    bool operator==(const NativeBirth&) const = default;
};
// SERVER clear-verifier output ONLY, not a decoded client claim. Store checks
// attempt/route identity but cannot independently verify a dungeon clear.
// No packet wiring is provided; unconfirmed clears fail closed by default.
struct TrustedNativeBirthClear {
    std::int64_t route{};
    std::string server_attempt_id,server_clear_event_id;
    bool server_confirmed_clear=false;
};
// Issued from the local character selection, never decoded from a combat frame.
struct ReplayActorStart {
    NativeBirth prior;
    NativeVitals saved;
    std::int64_t percent{};
};
std::string secure_token();
class Store final {
public:
    explicit Store(const std::filesystem::path& path);
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    std::int64_t register_account(std::string_view name, std::string_view password);
    std::optional<std::int64_t> authenticate(std::string_view name, std::string_view password);
    std::vector<LocalRole> roles(std::int64_t account);
    std::int64_t create_role(std::int64_t account, std::string_view name);
    bool role_name_exists(std::string_view name);
    std::optional<LocalRole> role(std::int64_t account, std::int64_t id);
    std::optional<LocalRole> checkpoint(std::int64_t account, std::int64_t id, int x, int y);
    // Explicit opt-in migration: HTTP-only stores remain schema 1.
    void enable_native_state();
    std::optional<NativePosition> native_position(std::int64_t account, std::int64_t role);
    NativePosition save_native_position(std::int64_t account, std::int64_t role,
                                       int town, int area, int x, int y);
    void save_tutorial(std::int64_t account, std::int64_t role, unsigned index, bool completed);
    std::vector<unsigned> completed_tutorials(std::int64_t account, std::int64_t role);
    // Account identity must come from the authenticated session, never packet data.
    // Sparse options 0..285 except 263; option198 is boolean, others raw u16.
    // Save returns the complete account snapshot sorted by index, after commit.
    std::vector<NativeU16Option> native_account_u16_options(std::int64_t account);
    std::vector<NativeU16Option> save_native_account_u16_options(
        std::int64_t account, const std::vector<std::pair<unsigned,int>>& values);
    std::vector<NativeCharacterU16Option> native_character_u16_options(
        std::int64_t account, std::int64_t role);
    std::vector<NativeCharacterU16Option> save_native_character_u16_options(
        std::int64_t account, std::int64_t role, unsigned group,
        const std::vector<std::pair<unsigned,int>>& values);
    // Compatibility wrappers; legacy table198 stays synchronized transactionally.
    std::optional<NativeAccountOption> native_account_option198(std::int64_t account);
    NativeAccountOption save_native_account_option198(std::int64_t account, int value);
    // Ordinary space0 only. No automatic item grant, reset, or template inference.
    std::vector<NativeInventoryItem> native_inventory(std::int64_t account,std::int64_t role);
    // Wide signed arguments reject bad caller values before any narrowing.
    NativeInventoryItem put_native_inventory(std::int64_t account,std::int64_t role,
        std::int64_t slot,std::int64_t template_id,std::int64_t data,std::int64_t durability);
    // Minimal full-stack move: only template1000, ordinary unlocked initial
    // consumable page65..104, quantity1..1000/durability0, empty destination.
    // Same-slot requests are rejected. Personal item locks are not modeled;
    // callers must reject nonbaseline protocol requests before invoking this API.
    // No stacking, swapping, splitting, hotbar, currency, equipment or lock state.
    NativeInventoryItem move_native_inventory(std::int64_t account,std::int64_t role,
        std::int64_t source,std::int64_t destination);
    // Restricted plain coat10400 only: equipment14 (schema7), bag9..48, data0,
    // durability1..60. No swapping, item grants, attributes, or lock inference.
    std::vector<NativeInventoryItem> equipment(std::int64_t account,std::int64_t role);
    NativeInventoryItem equip_native_coat(std::int64_t account,std::int64_t role,std::int64_t bag_slot);
    NativeInventoryItem unequip_native_coat(std::int64_t account,std::int64_t role,std::int64_t bag_slot);
    // Isolated, once per sealed clear; never used by a door or an attack.
    std::optional<NativeVitals> enter_replay_town(std::int64_t account,std::int64_t role,const NativeBirth& selected);
    std::optional<NativeVitals> native_vitals(std::int64_t account,std::int64_t role);
    NativeVitals initialize_native_vitals_if_missing(std::int64_t account,std::int64_t role,const TrustedBaselineVitals& baseline);
    NativeVitals refresh_native_recovery(std::int64_t account,std::int64_t role,std::int64_t server_now_utc_ms);
    // Server-only event. Never accept a client supplied HP or damage field.
    BattleResult step_battle(std::int64_t account,std::int64_t role,const NativeBirth& attempt,
        unsigned room,ReplayRates rates,ReplayBattle action,std::int64_t now,const ReplayActorStart* start=nullptr);
    NativeVitals damage_replay_actor(std::int64_t account,std::int64_t role,const NativeBirth& attempt,
        std::int64_t before_revision,std::int64_t loss,std::int64_t now);
    NativeConsumeResult consume_native_strawberry(std::int64_t account,std::int64_t role,
        std::string_view server_session_id,std::uint32_t opaque_token,std::int64_t source_slot,
        const TrustedStrawberryProfile& profile,std::int64_t server_now_utc_ms,
        const NativeBirth* expected_attempt=nullptr);
    // Explicit opt-in creation only. Existing/HTTP roles are never backfilled;
    // missing birth means legacy-untracked, NOT completed. Only route7115.
    std::int64_t create_native_prologue_role(std::int64_t account,std::string_view name,std::int64_t route);
    std::optional<NativeBirth> native_birth(std::int64_t account,std::int64_t role);
    // Isolated 7115 replay only. One base award per role and scenario
    // slot, including after a reconnect or a failed send.
    // The checked first-level door sample has no verified MP component.
    // A ceiling before the first sample is not a measurement of current HP.
    struct EarlyHP {
        std::int64_t attempt{}, room{}, cap{}, ceiling{}, last_exit{-1}, sampled_ms{};
        bool operator==(const EarlyHP&) const = default;
    };
    EarlyHP early_hp(std::int64_t account,std::int64_t role,const NativeBirth& active,unsigned room);
    EarlyHP record_early_hp(std::int64_t account,std::int64_t role,const NativeBirth& active,
                            const EarlyHP& expected,std::int64_t observed,std::int64_t now);
    struct ReplayAward {int delta,total;std::optional<BattleResult> level_entry{};};
    // Two skill trees with independent layouts, not OS key codes. This
    // local replay exposes only the two verified active skills at rank 1.
    struct ReplayBar {
        static constexpr unsigned capacity=14;
        unsigned upper=0,hard=2;
        bool operator==(const ReplayBar&) const = default;
        constexpr bool valid() const {return upper<capacity&&hard<capacity&&upper!=hard;}
        constexpr unsigned skill(unsigned slot) const {
            return slot==upper?46u:slot==hard?5u:0u;
        }
        bool move(unsigned source,unsigned dest){
            if(!valid()||source>=capacity||dest>=capacity||source==dest||!skill(source))return false;
            // Swap two occupied slots or move just the source into an empty one.
            auto change=[=](unsigned x){return x==source?dest:x==dest?source:x;};
            upper=change(upper);hard=change(hard);
            return true;
        }
    };
    using ReplaySlots=std::array<ReplayBar,2>;
    struct SkillTreeError : std::runtime_error { using std::runtime_error::runtime_error; };
    struct SkillProfile {
        std::uint8_t job{};
        std::uint8_t adv{};
        std::uint8_t awakening{};
        bool operator==(const SkillProfile&) const = default;
    };
    struct SkillRow {
        std::uint16_t id{};
        std::uint8_t rank{};
        std::uint16_t slot{65535};
        std::vector<std::uint8_t> commands{};
        bool operator==(const SkillRow&) const = default;
    };
    struct SkillVpIntension {
        std::uint8_t slot{};
        std::uint16_t id{};
        std::uint32_t option{};
        bool operator==(const SkillVpIntension&) const = default;
    };
    struct SkillVpVariation {
        std::uint16_t id{};
        std::uint32_t option{};
        std::uint8_t flag{};
        bool operator==(const SkillVpVariation&) const = default;
    };
    struct SkillVpMutation {
        bool update_intensions{};
        std::vector<SkillVpIntension> intensions;
        bool update_variations{};
        std::vector<SkillVpVariation> variations;
    };
    struct SkillBankState {
        std::uint16_t sp{};
        std::uint16_t tp{};
        std::int64_t revision{};
        std::vector<SkillRow> skills;
        std::uint32_t vp_point{};
        std::vector<SkillVpIntension> vp_intensions{};
        std::vector<SkillVpVariation> vp_variations{};
        bool operator==(const SkillBankState&) const = default;
    };
    using SkillTreePair = std::array<SkillBankState, 2>;
    struct SkillLearnResult {
        SkillTreePair trees;
        std::vector<SkillRow> changed;
    };
    SkillProfile skill_profile(std::int64_t account, std::int64_t role);
    SkillProfile set_skill_profile(std::int64_t account, std::int64_t role, SkillProfile profile);
    SkillTreePair load_skill_trees(std::int64_t account, std::int64_t role, unsigned level);
    SkillLearnResult apply_skill_purchase(std::int64_t account, std::int64_t role, unsigned level,
        std::uint8_t bank, const std::vector<std::tuple<std::uint16_t, std::uint8_t, std::uint8_t>>& entries,
        const SkillVpMutation* vp = nullptr);
    SkillTreePair reset_skill_tree(std::int64_t account, std::int64_t role, unsigned level, std::uint8_t bank);
    SkillTreePair move_skill_slot(std::int64_t account, std::int64_t role, unsigned level,
        std::uint8_t bank, std::uint8_t from, std::uint8_t to);
    SkillTreePair move_skill_slots_batch(std::int64_t account, std::int64_t role, unsigned level,
        std::uint8_t bank, const std::vector<std::pair<std::uint8_t, std::uint8_t>>& moves);
    SkillTreePair save_skill_commands(std::int64_t account, std::int64_t role, unsigned level,
        std::uint8_t bank, const std::map<std::uint16_t, std::vector<std::uint8_t>>& cmds);
    SkillTreePair grant_skill_level_sp(std::int64_t account, std::int64_t role,
        unsigned old_level, unsigned new_level);

    // --- Full systems persistence (world/profile/quest/expert/guild/buff/event/title) ---
    struct WorldAnchor {
        bool has_return{};
        int return_town{}, return_area{}, return_x{}, return_y{};
        int last_seria_town{38}, last_seria_area{1};
    };
    struct CharacterProfile {
        std::uint8_t job{};
        std::uint8_t grow_type{};
        std::uint8_t level{1};
        std::uint64_t exp{};
        std::uint32_t gold{100000};
        std::uint32_t cera{0};
        std::uint32_t fame{};
        std::uint16_t fatigue_used{};
        std::uint16_t fatigue_max{156};
        std::uint8_t active_skill_tree{};
        std::int64_t fatigue_reset_day{0};
        std::uint32_t mileage{10000};
        std::uint32_t max_fame{};
        std::int64_t fame_bonus{0};
        std::int64_t fame_base_calc{-1};
    };
    struct ShopLimitRecord {
        std::uint32_t scope{};
        std::uint32_t goods_no{};
        std::uint32_t bought_count{};
    };
    struct AvatarItemRecord {
        std::uint16_t slot{};
        std::uint32_t template_id{};
        std::uint32_t option_val{};
        std::int64_t expire_unix{};
        std::int64_t revision{};
    };
    struct AdventureProfileRecord {
        std::string club_name{};
        std::uint32_t created_date{20260101u};
        std::uint32_t club_level{1u};
        std::uint64_t club_exp{0u};
        std::uint64_t growth_capsule_exp{0u};
        std::uint32_t growth_capsule_claimed{0u};
        std::array<std::uint32_t, 5> shop_points{2000u, 0u, 0u, 1000u, 0u};
        std::array<std::uint32_t, 5> shop_exps{};
        std::uint32_t honor_rank_id{0u};
        std::uint16_t emblem_frame{0u};
        std::uint8_t emblem_type{0u};
        std::uint32_t main_challenge_id{0u};
        std::int16_t main_challenge_extra{0};
        std::uint32_t optimal_clears{0u};
        std::uint32_t consecutive_days{1u};
        std::string weekly_config_hex;
        std::string squad_blob_hex;
        std::uint32_t last_login_day{0u};
    };
    struct CreatureItemRecord {
        std::uint16_t slot{};
        std::uint32_t template_id{};
        std::string nickname;
        std::uint16_t hunger{100};
        std::uint8_t level{1};
        std::uint32_t exp{};
        std::uint32_t artifact_red{};
        std::uint32_t artifact_blue{};
        std::uint32_t artifact_green{};
        std::int64_t revision{1};
    };
    struct AdventureShopBuyRecord {
        std::uint32_t item_id{};
        std::uint32_t bought_count{};
    };
    struct AdventureCollectionSlotRecord {
        std::uint8_t group_id{};
        std::uint8_t slot_idx{};
        std::uint32_t char_id{};
    };
    struct AdventureAchievementRecord {
        std::uint8_t kind{}; // 0=category, 1=objective
        std::uint32_t id{};
        std::uint32_t tier{};
        std::uint32_t value{};
        std::uint32_t f2{};
        std::uint32_t f3{};
        std::uint32_t f4{};
    };
    struct AdventureCharSummary {
        std::int64_t id{};
        std::string name;
        std::uint8_t level{1};
        std::uint8_t job{};
        std::uint8_t grow_type{};
        std::uint32_t fame{};
        std::uint32_t max_fame{};
    };
    struct CharacterStats {
        bool enabled{};
        std::uint32_t hp_max{5200};
        std::uint32_t mp_max{4800};
        std::uint16_t str{1015}, intl{1015}, vit{985}, spr{985};
        std::int16_t elem_fire{0}, elem_water{0}, elem_light{200}, elem_dark{-200};
        std::uint32_t move_speed{8500};
        std::uint16_t attack_speed{8500}, cast_speed{7000};
        std::int16_t hit_recovery{6000}, jump_power{4300};
        std::int32_t inventory_limit{480000};
    };
    struct QuestRecord {
        std::uint16_t quest_id{};
        std::string status; // "active" or "completed"
        std::uint32_t progress{};
        std::int64_t updated_utc_ms{};
    };
    struct ExpertJobState {
        std::uint8_t job{}; // 0=none, 1=enchanter, 2=alchemist, 3=disassembler, 4=animator
        std::uint8_t level{1};
        std::uint32_t exp{};
        std::uint8_t giveup_count{};
        std::uint32_t shop_level{1};
        std::uint32_t shop_endurance{100};
        std::vector<std::uint32_t> recipes;
        std::vector<std::uint8_t> rarities;
    };
    struct BuffRecord {
        std::uint32_t buff_index{};
        std::uint32_t param0{};
        std::uint32_t param1{};
        std::uint32_t overlap{1};
        std::int64_t expire_unix{}; // 0 = permanent/session
        std::string source;
    };
    struct BuffSwapEntry {
        std::uint16_t skill_id{};
        std::uint16_t slot{};
        std::uint32_t template_id{};
        std::uint32_t extra_data{};
    };
    struct GuildRecord {
        std::uint32_t id{};
        std::string name;
        std::uint8_t level{1};
        std::uint8_t sub_level{};
        std::uint32_t exp{};
        std::uint32_t exp_max{1000};
        std::uint32_t fund{};
        std::uint32_t mileage{};
        std::uint32_t mark{};
        std::string notice;
        std::string promote_msg;
        std::int64_t master_char_id{};
        std::string master_name;
        std::uint8_t join_mode{};
    };
    struct GuildMemberRecord {
        std::uint32_t guild_id{};
        std::int64_t account_id{};
        std::int64_t character_id{};
        std::string char_name;
        std::uint8_t job{};
        std::uint8_t level{1};
        std::uint8_t grade{}; // 0=master, 1=submaster, 2+=member
        std::string memo;
        std::uint32_t coin{};
        std::int64_t attendance_day{};
    };
    struct GuildContentRecord {
        std::uint32_t guild_id{};
        std::uint8_t content_type{};
        std::uint32_t content_id{};
        std::uint8_t flag{};
        std::int64_t expire_unix{};
    };
    struct GuildBoardPost {
        std::int64_t post_id{};
        std::uint32_t guild_id{};
        std::int64_t author_char_id{};
        std::string author_name;
        std::string message;
        std::int64_t created_utc_ms{};
    };
    struct EventStateRecord {
        std::uint16_t event_id{};
        std::string state_json;
        std::int64_t updated_utc_ms{};
    };
    struct TitleBookEntry {
        std::uint32_t quest_id{};
        std::uint32_t tab_idx{};
        std::uint32_t slot_idx{};
        std::uint32_t item_id{};
        std::uint16_t upgrade{};
        std::uint8_t completed{};
    };

    WorldAnchor load_world_anchor(std::int64_t account, std::int64_t role);
    void save_world_anchor(std::int64_t account, std::int64_t role, const WorldAnchor& anchor);

    CharacterProfile load_character_profile(std::int64_t account, std::int64_t role);
    CharacterProfile save_character_profile(std::int64_t account, std::int64_t role, const CharacterProfile& profile);
    CharacterStats load_character_stats(std::int64_t account, std::int64_t role);
    CharacterStats save_character_stats(std::int64_t account, std::int64_t role, const CharacterStats& stats);

    std::vector<QuestRecord> load_quests(std::int64_t account, std::int64_t role);
    void accept_quest(std::int64_t account, std::int64_t role, std::uint16_t quest_id, std::uint32_t progress = 0);
    void update_quest_progress(std::int64_t account, std::int64_t role, std::uint16_t quest_id, std::uint32_t progress);
    void abandon_quest(std::int64_t account, std::int64_t role, std::uint16_t quest_id);
    void complete_quest(std::int64_t account, std::int64_t role, std::uint16_t quest_id);
    // Right-side quest tracker pinned IDs (0..4, synced via ACK 4 +206 & CMD 498).
    // Returns nullopt if never saved (caller may auto-populate active side quests).
    std::optional<std::vector<std::uint32_t>> load_quest_alarms(std::int64_t account, std::int64_t role);
    void save_quest_alarms(std::int64_t account, std::int64_t role, const std::vector<std::uint32_t>& ids);

    // Account-level character slot capacity (115US base 23, max 100 = 23 + 77 purchasable).
    std::uint16_t load_account_char_slot_limit(std::int64_t account, std::uint16_t default_limit = 23u);
    std::uint16_t save_account_char_slot_limit(std::int64_t account, std::uint16_t slot_limit);
    std::optional<std::uint16_t> expand_account_char_slot_limit(
        std::int64_t account, std::uint16_t delta,
        std::uint16_t base_limit = 23u, std::uint16_t max_limit = 100u);

    // Account-level active contracts / premium services (ACK 4 +17 & NOTI 66 subtype 2).
    struct AccountContract {
        std::uint8_t contract_type{};
        std::int64_t expire_unix{};
    };
    std::vector<AccountContract> load_active_contracts(std::int64_t account, std::int64_t now_unix);
    std::int64_t extend_account_contract(std::int64_t account, std::uint8_t contract_type,
                                         std::int64_t add_seconds, std::int64_t now_unix);

    // Per-character dungeon clear best records (NOTI 34 best_ms / prev_best_ms / improved).
    struct DungeonClearRecord {
        std::uint32_t dungeon_id{};
        std::uint8_t difficulty{};
        std::uint32_t best_ms{};
        std::uint32_t prev_best_ms{};
        std::uint8_t best_grade{8};
        std::uint8_t best_rank_pct{};
        std::uint32_t best_score{};
        std::uint32_t clear_count{};
        bool improved{};
    };
    std::optional<DungeonClearRecord> load_dungeon_record(
        std::int64_t account, std::int64_t role, std::uint32_t dungeon_id, std::uint8_t difficulty);
    DungeonClearRecord record_dungeon_clear(
        std::int64_t account, std::int64_t role, std::uint32_t dungeon_id, std::uint8_t difficulty,
        std::uint32_t elapsed_ms, std::uint8_t grade, std::uint8_t rank_pct,
        std::uint32_t combat_score, std::int64_t now_utc_ms);

    // Generalized inventory / equipment helpers (preserving legacy coat10400/move APIs above)
    struct InventoryGrantPolicy {
        std::uint16_t slot_min{65};
        std::uint16_t slot_max{104};
        std::uint16_t stack_slot_max{120};
        std::uint32_t stack_limit{1000};
        std::uint16_t durability{0};
        bool stackable{true};
        bool allow_quickslots{false};
    };
    std::vector<NativeInventoryItem> grant_inventory_item(std::int64_t account, std::int64_t role,
        std::uint32_t template_id, std::uint32_t amount, const InventoryGrantPolicy& policy,
        std::uint16_t preferred_slot = 0);
    std::size_t repair_inventory_classification(std::int64_t account, std::int64_t role,
        const std::function<std::optional<InventoryGrantPolicy>(std::uint32_t)>& classify);
    NativeInventoryItem add_inventory_item(std::int64_t account, std::int64_t role,
        std::uint32_t template_id, std::uint32_t amount, std::uint16_t durability = 0, std::uint16_t preferred_slot = 0);
    std::optional<NativeInventoryItem> consume_inventory_item(std::int64_t account, std::int64_t role,
        std::uint16_t slot, std::uint32_t amount);
    void delete_inventory_slot(std::int64_t account, std::int64_t role, std::uint16_t slot);
    NativeInventoryItem move_any_inventory_item(std::int64_t account, std::int64_t role,
        std::uint16_t src_slot, std::uint16_t dst_slot);
    void equip_any_item(std::int64_t account, std::int64_t role, std::uint16_t bag_slot, std::uint16_t equip_slot);
    void unequip_any_item(std::int64_t account, std::int64_t role, std::uint16_t equip_slot, std::uint16_t bag_slot);

    struct EquipmentExchangeResult {
        enum class Action { Equipped, Unequipped, Swapped };
        Action action{Action::Equipped};
        std::uint32_t worn_template_after{};
        std::uint32_t bag_template_after{};
    };
    std::vector<NativeInventoryItem> load_equipment_any(std::int64_t account, std::int64_t role);
    EquipmentExchangeResult exchange_equipment_any(std::int64_t account, std::int64_t role,
        std::uint16_t bag_slot, std::uint16_t equip_slot);
    void swap_worn_equipment_any(std::int64_t account, std::int64_t role,
        std::uint16_t slot_a, std::uint16_t slot_b);
    void swap_any_inventory_slots(std::int64_t account, std::int64_t role,
        std::uint16_t slot_a, std::uint16_t slot_b);
    // Same-space=0 move supporting stack merge/split when stackable & same template.
    // Returns true if stack counts changed (merge or split), false if plain slot swap.
    bool move_or_merge_inventory_slots(std::int64_t account, std::int64_t role,
        std::uint16_t src_slot, std::uint16_t dst_slot, std::uint32_t requested_count,
        std::uint32_t stack_limit);

    // Personal Safe (space=2) and Account Vault (space=0x2d) persistence.
    std::vector<NativeInventoryItem> load_cargo_items(std::int64_t account, std::int64_t role,
        std::uint8_t cargo_space);
    void exchange_bag_and_cargo(std::int64_t account, std::int64_t role,
        std::uint16_t bag_slot, std::uint8_t cargo_space, std::uint16_t cargo_slot,
        std::uint32_t count = 0);
    void swap_cargo_slots(std::int64_t account, std::int64_t role,
        std::uint8_t cargo_space, std::uint16_t slot_a, std::uint16_t slot_b);

    ExpertJobState load_expert_job(std::int64_t account, std::int64_t role);
    void save_expert_job(std::int64_t account, std::int64_t role, const ExpertJobState& state);

    std::vector<BuffRecord> load_buffs(std::int64_t account, std::int64_t role, std::int64_t now_unix);
    void upsert_buff(std::int64_t account, std::int64_t role, const BuffRecord& buff);
    void remove_buff(std::int64_t account, std::int64_t role, std::uint32_t buff_index);
    std::vector<BuffSwapEntry> load_buff_swap(std::int64_t account, std::int64_t role);
    void save_buff_swap_entry(std::int64_t account, std::int64_t role, const BuffSwapEntry& entry);
    void remove_buff_swap_entry(std::int64_t account, std::int64_t role, std::uint16_t skill_id, std::uint16_t slot);

    std::optional<GuildRecord> load_character_guild(std::int64_t account, std::int64_t role);
    std::optional<GuildRecord> load_guild_by_id(std::uint32_t guild_id);
    std::vector<GuildRecord> search_guilds(std::string_view query, std::size_t limit = 20);
    bool guild_name_exists(std::string_view name);
    GuildRecord create_guild(std::int64_t account, std::int64_t role, std::string_view name, std::string_view notice = "");
    void join_guild(std::int64_t account, std::int64_t role, std::uint32_t guild_id);
    void leave_guild(std::int64_t account, std::int64_t role);
    void disband_guild(std::int64_t account, std::int64_t role, std::uint32_t guild_id);
    void update_guild_notice(std::uint32_t guild_id, std::string_view notice);
    void update_guild_name(std::uint32_t guild_id, std::string_view name);
    void update_guild_member_memo(std::uint32_t guild_id, std::int64_t role, std::string_view memo);
    void donate_guild_fund(std::uint32_t guild_id, std::uint32_t amount);
    std::uint32_t mark_guild_attendance(std::int64_t account, std::int64_t role, std::uint32_t guild_id, std::int64_t day_key);
    std::vector<GuildMemberRecord> load_guild_members(std::uint32_t guild_id);
    std::vector<GuildContentRecord> load_guild_contents(std::uint32_t guild_id);
    void upsert_guild_content(const GuildContentRecord& content);
    std::vector<GuildBoardPost> load_guild_board(std::uint32_t guild_id, std::size_t limit = 20);
    GuildBoardPost add_guild_board_post(std::uint32_t guild_id, std::int64_t role, std::string_view author, std::string_view message);
    void delete_guild_board_post(std::uint32_t guild_id, std::int64_t post_id);
    std::vector<NativeInventoryItem> load_guild_cargo(std::uint32_t guild_id);
    void upsert_guild_cargo(std::uint32_t guild_id, const NativeInventoryItem& item);
    void delete_guild_cargo(std::uint32_t guild_id, std::uint16_t slot);

    std::vector<EventStateRecord> load_events(std::int64_t account, std::int64_t role);
    void save_event_state(std::int64_t account, std::int64_t role, std::uint16_t event_id, std::string_view state_json);
    bool has_event_claim(std::int64_t account, std::int64_t role, std::uint16_t event_id, std::uint32_t reward_idx);
    void record_event_claim(std::int64_t account, std::int64_t role, std::uint16_t event_id, std::uint32_t reward_idx);
    std::vector<std::uint32_t> load_event_claims(std::int64_t account, std::int64_t role, std::uint16_t event_id);

    std::vector<TitleBookEntry> load_titlebook(std::int64_t account, std::int64_t role);
    void upsert_titlebook_entry(std::int64_t account, std::int64_t role, const TitleBookEntry& entry);

    void record_seen_cinematic(std::int64_t account, std::uint16_t cinematic_id);
    std::vector<std::uint16_t> load_seen_cinematics(std::int64_t account);
    std::uint32_t load_story_digest_level(std::int64_t account, std::int64_t role);
    void save_story_digest_level(std::int64_t account, std::int64_t role, std::uint32_t level);

    // Cash Shop / Mileage Shop purchase limits and Avatar Inventory (space=1)
    std::vector<ShopLimitRecord> load_shop_limits(std::int64_t account, std::int64_t role, std::uint32_t scope);
    std::uint32_t get_shop_limit(std::int64_t account, std::int64_t role, std::uint32_t scope, std::uint32_t goods_no);
    std::uint32_t increment_shop_limit(std::int64_t account, std::int64_t role, std::uint32_t scope, std::uint32_t goods_no, std::uint32_t delta);

    std::vector<AvatarItemRecord> load_avatar_inventory(std::int64_t account, std::int64_t role);
    AvatarItemRecord add_avatar_item(std::int64_t account, std::int64_t role, std::uint32_t template_id,
                                     std::uint32_t option_val = 0, std::int64_t expire_unix = 0);
    bool delete_avatar_item(std::int64_t account, std::int64_t role, std::uint16_t slot);
    AvatarItemRecord move_avatar_item(std::int64_t account, std::int64_t role, std::uint16_t src_slot, std::uint16_t dst_slot);
    std::vector<AvatarItemRecord> load_worn_avatars(std::int64_t account, std::int64_t role);
    EquipmentExchangeResult exchange_worn_avatar(std::int64_t account, std::int64_t role,
        std::uint16_t bag_slot, std::uint16_t worn_slot);
    void swap_avatar_bag_slots(std::int64_t account, std::int64_t role,
        std::uint16_t slot_a, std::uint16_t slot_b);
    void swap_worn_avatars(std::int64_t account, std::int64_t role,
        std::uint16_t slot_a, std::uint16_t slot_b);

    // Creature / Pet Inventory (space=7) and Worn Creatures (space=3)
    std::vector<CreatureItemRecord> load_creature_inventory(std::int64_t account, std::int64_t role);
    CreatureItemRecord add_creature_item(std::int64_t account, std::int64_t role, std::uint32_t template_id,
                                         std::string_view nickname = "");
    bool delete_creature_item(std::int64_t account, std::int64_t role, std::uint16_t slot);
    void swap_creature_bag_slots(std::int64_t account, std::int64_t role,
        std::uint16_t slot_a, std::uint16_t slot_b);
    std::vector<CreatureItemRecord> load_worn_creatures(std::int64_t account, std::int64_t role);
    EquipmentExchangeResult exchange_worn_creature(std::int64_t account, std::int64_t role,
        std::uint16_t bag_slot, std::uint16_t worn_slot);
    std::optional<CreatureItemRecord> feed_creature(std::int64_t account, std::int64_t role,
        std::uint8_t space, std::uint16_t slot, std::uint16_t delta_hunger);
    bool rename_creature(std::int64_t account, std::int64_t role,
        std::uint8_t space, std::uint16_t slot, std::string_view nickname);

    // Account-level Explorer Club / Adventure Club persistence
    AdventureProfileRecord load_adventure_profile(std::int64_t account);
    void save_adventure_profile(std::int64_t account, const AdventureProfileRecord& rec);
    bool adventure_club_name_exists(std::string_view name, std::int64_t exclude_account = 0);
    std::vector<AdventureShopBuyRecord> load_adventure_shop_buys(std::int64_t account, std::uint32_t current_ym = 0);
    std::uint32_t increment_adventure_shop_buy(std::int64_t account, std::uint32_t item_id, std::uint32_t delta, std::uint32_t current_ym = 0);
    std::vector<AdventureCollectionSlotRecord> load_adventure_collection(std::int64_t account);
    void upsert_adventure_collection_slot(std::int64_t account, std::uint8_t group_id, std::uint8_t slot_idx, std::uint32_t char_id);
    void clear_adventure_collection_slot(std::int64_t account, std::uint8_t slot_idx,
        std::optional<std::uint8_t> group_id = std::nullopt);
    std::vector<AdventureAchievementRecord> load_adventure_achievements(std::int64_t account);
    void upsert_adventure_achievement(std::int64_t account, const AdventureAchievementRecord& rec);
    void upsert_adventure_achievements(std::int64_t account, const std::vector<AdventureAchievementRecord>& recs);
    struct AccountAchievementMetrics {
        std::vector<AdventureCharSummary> chars;
        std::vector<std::uint16_t> completed_quest_ids;
        std::uint32_t total_completed_quests{};
        std::unordered_map<std::uint8_t, std::uint32_t> max_expert_job_level;
        std::uint32_t expert_job_master_count{};
        std::vector<std::uint32_t> owned_title_ids;
        std::uint32_t ranked_accounts{};
        std::uint32_t higher_ranked_accounts{};
    };
    AccountAchievementMetrics load_account_achievement_metrics(std::int64_t account);
    std::vector<AdventureCharSummary> load_account_char_summaries(std::int64_t account);

    ReplaySlots replay_slots(std::int64_t account,std::int64_t role);
    std::optional<ReplayBar> move_replay_skill(std::int64_t account,std::int64_t role,
        const NativeBirth& active,unsigned bank,unsigned source,unsigned dest,ReplayBar expected);
    int replay_experience(std::int64_t account,std::int64_t role);
    ReplayAward credit_replay_spawn(std::int64_t account,std::int64_t role,
                                   const NativeBirth& active,std::uint8_t room,std::uint16_t uid,
                                   std::optional<std::int64_t> level_clock=std::nullopt);
    NativeBirth begin_native_birth(std::int64_t account,std::int64_t role,
        std::string_view server_attempt_id,std::int64_t expected_revision);
    NativeBirth complete_native_birth(std::int64_t account,std::int64_t role,const TrustedNativeBirthClear& clear,
                                      std::optional<ReplayFinal> end=std::nullopt,
                                      std::optional<ReplayClockClose> clock_only=std::nullopt);
private:
    enum class BattleEntry { Ordinary, LevelCrossing };
    // Caller holds the mutex and owns the surrounding write transaction.
    BattleResult step_battle_locked(std::int64_t account,std::int64_t role,const NativeBirth& attempt,
        unsigned room,ReplayRates rates,ReplayBattle action,std::int64_t now,const ReplayFinal* end,
        const ReplayActorStart* start=nullptr,BattleEntry entry=BattleEntry::Ordinary);
    sqlite3* db_{};
    std::mutex mu_;
};
}
