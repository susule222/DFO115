#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace dfo115::native_item_effects {
// Original 2.38.8.22: 145cf9aa0 (derived factors), 147327480
// (add factor-1), 14732b2c0 / 14732c230 (final HP / MP).
// This is NOT a general equipment/skill calculator. The narrow profile below
// requires neutral additional max-HP/MP factors, additions and caps, no context
// scaling, maleSlayer Lv1, and the eight initial skills used by the lab.
// Coefficients 15/500 are read-only runtime confirmed in PID480 r18;
// their PVF tag loader is 145b0fd9a..145b0ff1d. Do not apply the PVP branch.
inline constexpr bool general_equipment_formula_verified = false;
inline constexpr bool strawberry_use_ready = false;

struct Maxima { std::int64_t hp; std::int32_t mp; float hp_factor; float mp_factor; };

struct SlayerLv1TownProjection {
    std::int32_t vitality, spirit, physical_defense, magical_defense;
    Maxima maxima;
};

// Original146727cd0 with a non-null explicit seed pointer. No host/global RNG,
// no implicit item quality assignment. Three uint32 wrapping LCG steps per call.
inline std::uint32_t quality_random_step(std::uint32_t& seed) {
    constexpr std::uint32_t mul=0x41c64e6dU, add=0x3039U;
    const auto a=seed*mul+add;
    const auto b=a*mul+add;
    seed=b*mul+add;
    return (((a>>16)&0x7ffU)<<20) ^ (((b>>16)&0x3ffU)<<10) ^
           ((seed>>16)&0x3ffU);
}

struct StrawberryProfile {
    static constexpr std::uint32_t template_id = 1000;
    static constexpr std::int64_t hp_amount = 60;
    static constexpr std::uint32_t recovery_duration_ms = 1000;
    // PVF source and original r19 item instance agree; item mask1 skips the
    // actor's special modifier. This does not authorize use in town or prove
    // a current-health restore carrier. See item-effects-reference.md.
    static constexpr std::uint32_t pvf_cooldown_ms = 10000;
    static constexpr std::uint32_t pvf_cooltime_group = 0;
};

// Original145bb6b80 arms group-map end=clock+duration;1450f8310
// returns end-clock;1450ffb40 tests >0,145be3d62 blocks another request.
// Host uses a monotonic64 clock, deliberately not a wrapping client DWORD.
// This primitive does not authorize a use or perform the actor cooldown modifier.
inline bool strawberry_cooldown_active(std::uint64_t accepted_at_ms,
                                      std::uint64_t now_ms) {
    if (now_ms < accepted_at_ms)
        throw std::invalid_argument("nonmonotonic cooldown clock");
    return now_ms - accepted_at_ms < StrawberryProfile::pvf_cooldown_ms;
}

// 14614866b -> 146f9ba30: cumulative amount, not an independent heal per tick.
// Timer146f999f0 -> clock146fa3330; clock146fa32a0 consumes WINMM!timeGetTime
// deltas. r19 RPM confirmed all16 scale entries100, multiplied by0.01.
inline std::int64_t strawberry_cumulative_recovery(std::uint64_t elapsed_ms) {
    if (elapsed_ms >= StrawberryProfile::recovery_duration_ms)
        return StrawberryProfile::hp_amount;
    if (elapsed_ms == 0) return 0;
    const float numerator = static_cast<float>(StrawberryProfile::hp_amount) *
                            static_cast<float>(elapsed_ms);
    const float amount = numerator / static_cast<float>(StrawberryProfile::recovery_duration_ms);
    return static_cast<std::int64_t>(amount);
}

// Neutral ordinary HP path only. Stateful caller persists elapsed/cumulative
// independently from HP: capped/wasted healing must not be replayed later.
inline std::int64_t strawberry_hp_after_tick(std::int64_t current,
                                            std::int64_t maximum,
                                            std::uint64_t previous_elapsed_ms,
                                            std::uint64_t elapsed_ms) {
    if (maximum <= 0 || current < 0 || current > maximum ||
        elapsed_ms < previous_elapsed_ms)
        throw std::invalid_argument("unsupported recovery state");
    const auto delta = strawberry_cumulative_recovery(elapsed_ms) -
                       strawberry_cumulative_recovery(previous_elapsed_ms);
    // Avoid overflow and preserve native [0,maxHP] clamp in145d2fc80.
    return current + std::min(delta, maximum - current);
}

inline float pve_core_factor(float effective_core, float limit, float control) {
    if (!std::isfinite(effective_core) || !std::isfinite(limit) ||
        !std::isfinite(control) || limit <= 0 || control <= 0)
        throw std::invalid_argument("unsupported core-factor input");
    const float core = std::max(effective_core, 0.0f);
    const float numerator = limit * core;
    const float denominator = control + core;
    const float factor = numerator / denominator;
    if (!std::isfinite(factor)) throw std::invalid_argument("core-factor overflow");
    // The actual stats operation adds (factor-1) to an initial 1. Preserve
    // these float32 operations rather than silently simplifying them.
    const float delta = std::max(factor, 1.0f) - 1.0f;
    return 1.0f + delta;
}

// Explicitly scope-bound, source-derived baseline. It does not heal a player,
// update persisted HP, infer equipment values, or accept arbitrary character
// contexts. Parent code must enforce the described profile before use.
inline Maxima male_slayer_lv1_neutral_maxima(std::int32_t vitality,std::int32_t spirit) {
    constexpr std::int64_t base_hp = 520;
    constexpr std::int32_t base_mp = 480;
    const float hf = pve_core_factor(static_cast<float>(vitality), 15.0f, 500.0f);
    const float mf = pve_core_factor(static_cast<float>(spirit), 15.0f, 500.0f);
    const double hp = static_cast<double>(base_hp) * static_cast<double>(hf);
    const float mp = static_cast<float>(base_mp) * mf;
    return {static_cast<std::int64_t>(hp), static_cast<std::int32_t>(mp), hf, mf};
}

inline Maxima male_slayer_lv1_neutral_initial_profile() {
    // Wire core1015/985 -> native base i32 101/98; not 101.5/98.5.
    return male_slayer_lv1_neutral_maxima(101,98);
}

// Original neutral maleSlayer Lv1, initial skill511, town38 area0. The worn
// fixture is exactly plain coat10400, seed0, no enhance and full durability60.
// 37 is its confirmed decoded item contribution, not a generic quality
// algorithm. Caller establishes this profile from authoritative rows.
// No current HP/MP, combat authority, new wire fields or equipment mutations.
inline SlayerLv1TownProjection male_slayer_lv1_town_fixture(bool wear_coat10400) {
    const float slot_weight=wear_coat10400?0.3f:0.0f;
    const float weighted_level=0.0f;
    const float vitality_skill511=6.0f*slot_weight+1.2f*weighted_level;
    const std::int32_t vitality=101+static_cast<std::int32_t>(vitality_skill511);
    constexpr std::int32_t spirit=98;
    const float item_physical=wear_coat10400?37.0f:0.0f;
    const auto physical=static_cast<std::int32_t>(5.0f*static_cast<float>(vitality)+item_physical);
    // Neutral this-fixture magic defense is unchanged on both measured states.
    constexpr std::int32_t verified_fixture_magic=490;
    return {vitality,spirit,physical,verified_fixture_magic,male_slayer_lv1_neutral_maxima(vitality,spirit)};
}

// Original getter 14732ad80 physical, 14732a980 magical. Arguments must be
// decoded native components, not guessed PVF/quality values. This helper is
// useful for read-only wear/unwear comparison, not a server gear calculator.
inline std::int32_t defense_from_decoded_components(std::int32_t base,
                                                   float a, float b, float c) {
    if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c))
        throw std::invalid_argument("nonfinite defense component");
    const float ab = b * a;
    const float abc = ab * c;
    const float result = static_cast<float>(std::max(base, 0)) * std::max(abc, 0.0f);
    if (!std::isfinite(result) || result >= 2147483648.0f)
        throw std::invalid_argument("defense overflow");
    return static_cast<std::int32_t>(result);
}
} // namespace dfo115::native_item_effects
