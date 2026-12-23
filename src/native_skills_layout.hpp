#pragma once
// 115US 2.38.8.22 NOTI19 pure body encoder; no grant/purchase/ACK/store/network.
// Static generated parsers: top1401a4b50, tree1401a5060, skill1401a4d50.
// See evidence/native-skills115-reference.md for verified fields and limits.
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace dfo115::native_skills {
using byte=std::uint8_t;
using Bytes=std::vector<byte>;
struct Skill { unsigned id,rank,slot=65535; Bytes commands{}; };
struct VpIntension { unsigned slot{},id{},option{}; };
struct VpVariation { unsigned id{},option{},flag{}; };
struct Tree {
    unsigned sp{},tp{},flag{};
    std::vector<Skill> skills;
    unsigned vp_point{};
    std::vector<VpIntension> vp_intensions{};
    std::vector<VpVariation> vp_variations{};
};
namespace detail {
inline void varint(Bytes& out,unsigned value){
    do {const auto part=static_cast<byte>(value&127u);value>>=7;out.push_back(static_cast<byte>(part|(value?128u:0u)));}while(value);
}
inline void scalar(Bytes& out,unsigned field,unsigned value){varint(out,field<<3);varint(out,value);}
inline void nested(Bytes& out,unsigned field,const Bytes& value){
    varint(out,(field<<3)|2);varint(out,static_cast<unsigned>(value.size()));out.insert(out.end(),value.begin(),value.end());
}
}
// Third source cell is NOT a shortcut slot. Its general semantics are not yet
// recovered from115; only the observed condition=1 subset is accepted here.
// All imported skills remain unslotted until caller has115 source-backed slots.
inline std::vector<Skill> initial_skill_rows(std::span<const std::int32_t> cells){
    if(cells.empty()||cells.size()%3||cells.size()>3072)throw std::runtime_error("unsupported initial skill cells");
    std::vector<Skill> out;std::array<bool,65536> seen{};
    for(std::size_t i=0;i<cells.size();i+=3){
        const auto id=cells[i],rank=cells[i+1],condition=cells[i+2];
        if(id<=0||id>=65535||rank<1||rank>255||condition!=1||seen[static_cast<std::size_t>(id)])
            throw std::runtime_error("unsupported initial skill tuple");
        seen[static_cast<std::size_t>(id)]=true;out.push_back({static_cast<unsigned>(id),static_cast<unsigned>(rank),65535});
    }
    return out;
}
// Exactly two tree banks is this baseline's deliberate bound, not a claim that
// the generated protobuf parser itself enforces a two-element count.
inline Bytes skill_info(unsigned level,const std::array<Tree,2>& trees){
    if(level<1||level>115)throw std::runtime_error("unsupported native skill owner level");
    Bytes body;detail::scalar(body,1,level);
    for(const auto& tree:trees){
        if(tree.sp>65535||tree.tp>65535||tree.flag!=0||tree.skills.size()>1024)
            throw std::runtime_error("unsupported native skill tree");
        if(tree.vp_point>65535||tree.vp_intensions.size()>3||tree.vp_variations.size()>5)
            throw std::runtime_error("unsupported native skill VP tree");
        Bytes pb;detail::scalar(pb,1,tree.sp);detail::scalar(pb,2,tree.tp);
        std::array<bool,65536> seen{};std::array<bool,256> slots{};
        for(const auto& skill:tree.skills){
            if(skill.id==0||skill.id>=65535||skill.rank==0||skill.rank>255||seen[skill.id]||
               (skill.slot>255&&skill.slot!=65535))throw std::runtime_error("unsupported learned skill");
            if(skill.slot!=65535){if(slots[skill.slot])throw std::runtime_error("duplicate skill slot");slots[skill.slot]=true;}
            seen[skill.id]=true;Bytes row;
            detail::scalar(row,1,skill.slot);detail::scalar(row,2,skill.id);detail::scalar(row,3,skill.rank);
            for(const auto cmd:skill.commands)detail::scalar(row,4,cmd);
            detail::nested(pb,3,row);
        }
        detail::scalar(pb,4,tree.vp_point); // generated serializer order: field4=vp_point
        for(const auto& vi:tree.vp_intensions){
            if(vi.slot>2||vi.id==0||vi.id>=65535)
                throw std::runtime_error("unsupported native skill VP intension");
            Bytes row;
            detail::scalar(row,1,vi.slot);
            detail::scalar(row,2,vi.id);
            detail::scalar(row,3,vi.option);
            detail::nested(pb,5,row);
        }
        for(const auto& vv:tree.vp_variations){
            if(vv.id==0||vv.id>=65535)
                throw std::runtime_error("unsupported native skill VP variation");
            Bytes row;
            detail::scalar(row,1,vv.id);
            detail::scalar(row,2,vv.option);
            detail::scalar(row,3,vv.flag);
            detail::nested(pb,6,row);
        }
        detail::nested(body,2,pb);
    }
    if(body.size()>65516)throw std::runtime_error("native skills body too large");
    Bytes out;
    for(unsigned shift=0;shift<32;shift+=8)out.push_back(static_cast<byte>(body.size()>>shift));
    out.insert(out.end(),body.begin(),body.end());return out;
}
}
