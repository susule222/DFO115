#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace dfo115::native_progression {
// 2.38.8.22 character/exptable.tbl SHA256 187E2CAFC814ED718996A5B5DC07115BE508BB6070C0B41CF65A54E330FB194F
// Only complete tab-delimited cells. The last bound is exclusive: the next
// cell in the retained export is truncated. Never extrapolate a level.
inline constexpr std::array<int,40> thresholds{
    1000,2035,3315,5066,7982,12820,20524,32229,
    48311,70849,101449,141896,194154,276807,469546,675290,
    881496,1116059,1359609,1614832,1888805,2183231,2500586,2911042,
    3323131,3769133,4289216,4873070,5629049,6493138,7405525,8351244,
    9396237,10497742,11673307,12973162,14434030,16010357,17670921,19472549
};
static_assert([]{
    int prev=0;
    for(int t:thresholds){if(t<=prev)return false;prev=t;}
    return true;
}());
inline constexpr std::array<std::uint64_t, 114> full_thresholds_115{
    1000ULL, 2035ULL, 3315ULL, 5066ULL,
    7982ULL, 12820ULL, 20524ULL, 32229ULL,
    48311ULL, 70849ULL, 101449ULL, 141896ULL,
    194154ULL, 276807ULL, 469546ULL, 675290ULL,
    881496ULL, 1116059ULL, 1359609ULL, 1614832ULL,
    1888805ULL, 2183231ULL, 2500586ULL, 2911042ULL,
    3323131ULL, 3769133ULL, 4289216ULL, 4873070ULL,
    5629049ULL, 6493138ULL, 7405525ULL, 8351244ULL,
    9396237ULL, 10497742ULL, 11673307ULL, 12973162ULL,
    14434030ULL, 16010357ULL, 17670921ULL, 19472549ULL,
    21419681ULL, 23437096ULL, 25477242ULL, 27642806ULL,
    29902632ULL, 32380011ULL, 37307246ULL, 42483778ULL,
    47927020ULL, 55378177ULL, 63187798ULL, 71080160ULL,
    79227832ULL, 87716998ULL, 96437482ULL, 105267928ULL,
    114451060ULL, 123978133ULL, 134143501ULL, 144733118ULL,
    155590190ULL, 167054833ULL, 183481206ULL, 200235714ULL,
    218276954ULL, 236717466ULL, 256734939ULL, 277519783ULL,
    299037384ULL, 321451190ULL, 344148159ULL, 367497466ULL,
    391737629ULL, 417271797ULL, 456776356ULL, 498209871ULL,
    540451396ULL, 590028120ULL, 642628550ULL, 699497663ULL,
    766915096ULL, 834545909ULL, 905829162ULL, 979098496ULL,
    1052681128ULL, 1131567279ULL, 1221274854ULL, 1312857883ULL,
    1405126671ULL, 1497791827ULL, 1598192016ULL, 1704971560ULL,
    1825461476ULL, 2023885158ULL, 2328013582ULL, 2673696644ULL,
    3031374450ULL, 3415959739ULL, 3849658345ULL, 4307695522ULL,
    4819922141ULL, 5333885702ULL, 5863322634ULL, 6524095539ULL,
    7220819756ULL, 7918547853ULL, 8687264711ULL, 9654911433ULL,
    10785378357ULL, 12028891973ULL, 13309710998ULL, 14628954594ULL,
    15987775497ULL, 17387361028ULL
};
static_assert([]{
    std::uint64_t prev = 0;
    for (auto t : full_thresholds_115) { if (t <= prev) return false; prev = t; }
    for (std::size_t i = 0; i < thresholds.size(); ++i) {
        if (full_thresholds_115[i] != static_cast<std::uint64_t>(thresholds[i])) return false;
    }
    return true;
}());
inline constexpr std::uint8_t max_level_115 = 115u;
inline constexpr std::uint64_t max_exp_115 = full_thresholds_115.back();

inline constexpr std::uint8_t level_for_exp_115(std::uint64_t total_exp) noexcept {
    std::size_t lv = 1;
    while (lv < max_level_115 && (lv - 1) < full_thresholds_115.size() && total_exp >= full_thresholds_115[lv - 1]) {
        ++lv;
    }
    return static_cast<std::uint8_t>(lv);
}
inline constexpr std::uint64_t min_exp_for_level_115(std::uint8_t level) noexcept {
    if (level <= 1u) return 0ULL;
    if (level >= max_level_115) return max_exp_115;
    return full_thresholds_115[static_cast<std::size_t>(level) - 2u];
}
inline constexpr std::uint64_t max_exp_for_level_115(std::uint8_t level) noexcept {
    if (level >= max_level_115) return max_exp_115;
    const std::size_t idx = level <= 1u ? 0u : static_cast<std::size_t>(level) - 1u;
    return full_thresholds_115[idx] - 1ULL;
}
inline constexpr std::uint64_t level_span_exp_115(std::uint8_t level) noexcept {
    if (level <= 1u) return full_thresholds_115[0];
    const std::size_t lv = level >= max_level_115 ? 114u : static_cast<std::size_t>(level);
    return full_thresholds_115[lv - 1u] - full_thresholds_115[lv - 2u];
}
inline constexpr std::uint64_t clamp_exp_for_level_115(std::uint8_t level, std::uint64_t exp) noexcept {
    const std::uint8_t lv = level < 1u ? std::uint8_t{1} : (level > max_level_115 ? max_level_115 : level);
    if (lv >= max_level_115) return max_exp_115;
    const std::uint64_t lo = min_exp_for_level_115(lv);
    const std::uint64_t hi = max_exp_for_level_115(lv);
    return exp < lo ? lo : (exp > hi ? hi : exp);
}
inline constexpr std::uint32_t difficulty_exp_pct(std::uint8_t difficulty) noexcept {
    switch (difficulty) {
        case 0: return 100u;
        case 1: return 115u;
        case 2: return 130u;
        case 3: return 150u;
        default: return 175u;
    }
}
inline constexpr std::uint64_t monster_kill_exp_115(std::uint8_t basis_level, std::uint8_t rank,
                                                    std::uint8_t difficulty, bool is_dynamic = false) noexcept {
    const std::uint8_t lv = basis_level < 1u ? std::uint8_t{1} : (basis_level >= max_level_115 ? std::uint8_t{114} : basis_level);
    if (lv == 1u && difficulty == 0u && !is_dynamic) {
        if (rank == 3u || rank == 8u) return 100ULL;
        if (rank == 1u || rank == 2u) return 60ULL;
        return 30ULL;
    }
    const std::uint64_t span = level_span_exp_115(lv);
    const std::uint64_t pm = (lv <= 15u) ? 30ULL : (lv <= 50u ? 6ULL : (lv <= 95u ? 4ULL : 3ULL));
    const std::uint64_t scaled = (span * pm) / 1000ULL;
    const std::uint64_t normal = scaled < 30ULL ? 30ULL : scaled;
    std::uint64_t base = normal;
    if (is_dynamic) {
        const std::uint64_t half = normal / 2ULL;
        base = half < 15ULL ? 15ULL : half;
    } else if (rank == 3u || rank == 8u) {
        base = normal * 4ULL;
    } else if (rank == 1u || rank == 2u) {
        base = normal * 2ULL;
    }
    return (base * difficulty_exp_pct(difficulty)) / 100ULL;
}
struct ClearExpBreakdown {
    std::uint64_t base_exp{};
    std::uint64_t score_exp{};
};
inline constexpr ClearExpBreakdown dungeon_clear_exp_115(std::uint8_t basis_level, std::uint8_t difficulty,
                                                         std::uint8_t rank_point) noexcept {
    const std::uint8_t lv = basis_level < 1u ? std::uint8_t{1} : (basis_level >= max_level_115 ? std::uint8_t{114} : basis_level);
    if (lv == 1u && difficulty == 0u && rank_point == 0u) {
        return {120ULL, 40ULL};
    }
    const std::uint64_t span = level_span_exp_115(lv);
    const std::uint64_t base_pm = (lv <= 15u) ? 120ULL : (lv <= 50u ? 110ULL : (lv <= 95u ? 90ULL : 70ULL));
    const std::uint64_t score_pm = (lv <= 15u) ? 40ULL : (lv <= 50u ? 35ULL : (lv <= 95u ? 30ULL : 25ULL));
    const std::uint64_t diff_pct = difficulty_exp_pct(difficulty);
    const std::uint64_t raw_base = (span * base_pm) / 1000ULL;
    const std::uint64_t base_exp = ((raw_base < 120ULL ? 120ULL : raw_base) * diff_pct) / 100ULL;
    const std::uint64_t raw_score = (span * score_pm) / 1000ULL;
    const std::uint64_t rank_pct = (rank_point <= 6u)
        ? (100ULL + static_cast<std::uint64_t>(rank_point) * 8ULL)
        : (100ULL + (std::min<std::uint64_t>(rank_point, 100ULL) * 56ULL) / 100ULL);
    const std::uint64_t score_exp = ((((raw_score < 40ULL ? 40ULL : raw_score) * diff_pct) / 100ULL) * rank_pct) / 100ULL;
    return {base_exp, score_exp};
}
inline constexpr std::uint64_t quest_fallback_exp_115(std::uint16_t min_level, std::string_view grade,
                                                      std::uint8_t repeatable) noexcept {
    const std::uint8_t lv = min_level < 1u ? std::uint8_t{1}
        : (min_level >= max_level_115 ? std::uint8_t{114} : static_cast<std::uint8_t>(min_level));
    const std::uint64_t span = level_span_exp_115(lv);
    if (repeatable == 1u || repeatable == 2u || grade == "[normaly repeat]" || grade == "[daily]") {
        const std::uint64_t v = (span * 5ULL) / 100ULL;
        return v < 50ULL ? 50ULL : v;
    }
    if (grade == "[epic]") {
        const std::uint64_t v = (span * 25ULL) / 100ULL;
        return v < 250ULL ? 250ULL : v;
    }
    if (grade == "[character]" || grade == "[advancement]" || grade == "[awakening]" || grade == "[special]") {
        const std::uint64_t v = (span * 20ULL) / 100ULL;
        return v < 200ULL ? 200ULL : v;
    }
    const std::uint64_t v = (span * 12ULL) / 100ULL;
    return v < 120ULL ? 120ULL : v;
}
struct ContractExpResult {
    std::uint64_t total_exp{};
    std::uint64_t bonus_exp{};
};
inline constexpr ContractExpResult apply_contract_exp_bonus(std::uint64_t base_exp, bool has_growth_contract,
                                                            bool has_neo_basic, bool has_neo_plus) noexcept {
    const std::uint32_t pct = (has_growth_contract ? 20u : 0u)
                            + (has_neo_plus ? 30u : (has_neo_basic ? 20u : 0u));
    const std::uint64_t bonus = (base_exp * pct) / 100ULL;
    return {base_exp + bonus, bonus};
}
inline constexpr bool supported(unsigned level) noexcept {
    return level>=1 && level<=thresholds.size();
}
struct Progress {std::uint8_t level;int within,required;};
inline constexpr Progress from_total(int total){
    if(total<0||total>=thresholds.back())throw std::runtime_error("missing full experience interval");
    const auto it=std::upper_bound(thresholds.begin(),thresholds.end(),total);
    const int start=it==thresholds.begin()?0:*(it-1);
    return {static_cast<std::uint8_t>(it-thresholds.begin()+1),total-start,*it-start};
}
}
