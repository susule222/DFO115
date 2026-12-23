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
