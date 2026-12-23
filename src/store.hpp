#pragma once
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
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
    std::optional<NativeVitals> native_vitals(std::int64_t account,std::int64_t role);
    NativeVitals initialize_native_vitals_if_missing(std::int64_t account,std::int64_t role,const TrustedBaselineVitals& baseline);
    NativeVitals refresh_native_recovery(std::int64_t account,std::int64_t role,std::int64_t server_now_utc_ms);
    NativeConsumeResult consume_native_strawberry(std::int64_t account,std::int64_t role,
        std::string_view server_session_id,std::uint32_t opaque_token,std::int64_t source_slot,
        const TrustedStrawberryProfile& profile,std::int64_t server_now_utc_ms);
    // Explicit opt-in creation only. Existing/HTTP roles are never backfilled;
    // missing birth means legacy-untracked, NOT completed. Only route7115.
    std::int64_t create_native_prologue_role(std::int64_t account,std::string_view name,std::int64_t route);
    std::optional<NativeBirth> native_birth(std::int64_t account,std::int64_t role);
    NativeBirth begin_native_birth(std::int64_t account,std::int64_t role,
        std::string_view server_attempt_id,std::int64_t expected_revision);
    NativeBirth complete_native_birth(std::int64_t account,std::int64_t role,const TrustedNativeBirthClear& clear);
private:
    sqlite3* db_{};
    std::mutex mu_;
};
}
