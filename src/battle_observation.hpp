#pragma once
// Disposable battle QA: short numeric candidates only, never raw payloads.
// The transport checksum is necessary, not proof of a stat or of its cause.
#include <cstdint>
#include <span>
#include <string>
#include <stdexcept>

namespace dfo115::battle_observation {
inline bool shape(std::uint16_t id,std::size_t wire_bytes) noexcept {
    return id==38 && wire_bytes==29;
}
inline std::string numeric_candidates(std::span<const std::uint8_t> checked) {
    if(checked.size()!=16)throw std::invalid_argument("unexpected battle sample length");
    std::string out="[";
    for(std::size_t i=0;i+1<checked.size();++i){
        const auto v=static_cast<unsigned>(checked[i]) |
                    (static_cast<unsigned>(checked[i+1])<<8);
        // Only keep potential near-full meters and small magnitudes. An
        // overlapping match may be entirely incidental. Never store zero,
        // unrelated words, a payload dump, a stable identifier or a pointer.
        const bool meter=v>=1024 && v<=1532;
        const bool small=(i%2==0 && (v>=1 && v<=127));
        if(!meter&&!small)continue;
        if(out.size()!=1)out+=',';
        out+="{\"position\":"+std::to_string(i)+",\"number\":"+std::to_string(v)+"}";
    }
    out+=']';
    return out;
}
}
