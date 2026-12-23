#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>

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
inline constexpr std::uint8_t level_for_exp_115(std::uint64_t total_exp) noexcept {
    std::size_t lv = 1;
    while (lv < 115 && (lv - 1) < full_thresholds_115.size() && total_exp >= full_thresholds_115[lv - 1]) {
        ++lv;
    }
    return static_cast<std::uint8_t>(lv);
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
