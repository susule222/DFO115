#include "native_baseline.hpp"
#include "native_dungeon.hpp"
#include "native_progression.hpp"
#include "native_quest.hpp"
#include "native_session.hpp"
#include "native_shop.hpp"
#include "native_skill_catalog.hpp"
#include "store.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;
namespace gr = dfo115::game_request;
namespace nl = dfo115::native_login;
namespace gp = dfo115::game_preface;
namespace ns = dfo115::native_session;
namespace np = dfo115::native_progression;
namespace nq = dfo115::native_quest;
namespace nd = dfo115::native_dungeon;
namespace nsh = dfo115::native_shop;
namespace nb = dfo115::native_baseline;

void require(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(std::string("FAIL: ") + msg);
}

void put16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v));
    out.push_back(static_cast<byte>(v >> 8));
}
void put32(Bytes& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
void put_str(Bytes& out, std::string_view s) {
    put32(out, static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}
std::uint32_t u32(const Bytes& p, std::size_t off) {
    return static_cast<std::uint32_t>(p[off]) | (static_cast<std::uint32_t>(p[off + 1]) << 8) |
           (static_cast<std::uint32_t>(p[off + 2]) << 16) | (static_cast<std::uint32_t>(p[off + 3]) << 24);
}
std::uint64_t u64(const Bytes& p, std::size_t off) {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[off + i]) << (8 * i);
    return v;
}

gr::Frame make_req(std::span<const byte> seed, std::uint16_t id, std::uint16_t seq, std::span<const byte> plain) {
    const auto enc = nl::crypt(seed, id, plain, true);
    const auto pad = nl::crypt(seed, id, enc, false);
    Bytes raw(13 + enc.size());
    raw[0] = 1;
    raw[1] = static_cast<byte>(id);
    raw[2] = static_cast<byte>(id >> 8);
    gp::detail::put_u32le(std::span<byte>(raw).subspan(3, 4), static_cast<std::uint32_t>(raw.size()));
    raw[11] = static_cast<byte>(seq);
    raw[12] = static_cast<byte>(seq >> 8);
    Bytes chk{raw[11], raw[12]};
    chk.insert(chk.end(), pad.begin(), pad.end());
    raw[7] = gp::checksum(chk);
    std::copy(enc.begin(), enc.end(), raw.begin() + 13);
    return gr::parse_frame(raw);
}

std::uint16_t pkt_id(const Bytes& raw) {
    return gr::detail::u16le(std::span<const byte>(raw).subspan(1, 2));
}
byte pkt_kind(const Bytes& raw) { return raw[0]; }
Bytes pkt_plain(std::span<const byte> seed, const Bytes& raw) {
    return nl::crypt(seed, pkt_id(raw), std::span<const byte>(raw).subspan(16), false);
}

struct Captured {
    std::vector<Bytes> frames;
    std::vector<std::string> logs;
    void clear() { frames.clear(); logs.clear(); }
    const Bytes* last(std::uint16_t id, byte kind, std::size_t from = 0) const {
        for (std::size_t i = frames.size(); i > from; --i) {
            if (pkt_id(frames[i - 1]) == id && pkt_kind(frames[i - 1]) == kind) return &frames[i - 1];
        }
        return nullptr;
    }
    bool has(std::uint16_t id, byte kind, std::size_t from = 0) const { return last(id, kind, from) != nullptr; }
};

std::filesystem::path find_runtime_native() {
    std::filesystem::path p = std::filesystem::current_path();
    for (int i = 0; i < 6; ++i) {
        const auto cand = p / "runtime" / "native";
        if (std::filesystem::exists(cand / "quests_115us.tsv")) return cand;
        if (!p.has_parent_path()) break;
        p = p.parent_path();
    }
    return "runtime/native";
}
} // namespace

int main() {
    try {
        // 1. Unit checks for progression math and job stats
        require(np::max_level_115 == 115u && np::max_exp_115 == 17387361028ULL, "max constants");
        require(np::min_exp_for_level_115(1) == 0ULL, "min exp Lv1");
        require(np::min_exp_for_level_115(100) == 3849658345ULL, "min exp Lv100");
        require(np::min_exp_for_level_115(115) == np::max_exp_115, "min exp Lv115");
        require(np::clamp_exp_for_level_115(100, 0ULL) == 3849658345ULL, "clamp low exp Lv100");
        require(np::clamp_exp_for_level_115(115, 999999999999ULL) == np::max_exp_115, "clamp cap Lv115");

        require(np::monster_kill_exp_115(1, 0, 0, false) == 30ULL, "lv1 normal kill baseline");
        require(np::monster_kill_exp_115(1, 3, 0, false) == 100ULL, "lv1 boss kill baseline");
        require(np::monster_kill_exp_115(1, 0, 0, true) == 15ULL, "lv1 dynamic kill");
        require(np::monster_kill_exp_115(50, 0, 0, false) > 10000ULL, "lv50 kill scales");
        require(np::monster_kill_exp_115(100, 3, 2, false) > np::monster_kill_exp_115(100, 0, 0, false) * 4ULL, "lv100 boss+diff scales");

        const auto clr1 = np::dungeon_clear_exp_115(1, 0, 0);
        require(clr1.base_exp == 120ULL && clr1.score_exp == 40ULL, "lv1 clear baseline");
        const auto clr50 = np::dungeon_clear_exp_115(50, 0, 0);
        require(clr50.base_exp > 500000ULL && clr50.score_exp > 100000ULL, "lv50 clear scales");
        const auto clr100_hi = np::dungeon_clear_exp_115(100, 3, 6);
        const auto clr100_lo = np::dungeon_clear_exp_115(100, 0, 0);
        require(clr100_hi.base_exp > clr100_lo.base_exp && clr100_hi.score_exp > clr100_lo.score_exp, "diff/rank scale clear exp");

        require(np::quest_fallback_exp_115(100, "[epic]", 0) > np::quest_fallback_exp_115(100, "[side]", 0), "epic > side quest exp");
        require(np::quest_fallback_exp_115(100, "[side]", 0) > np::quest_fallback_exp_115(100, "[normaly repeat]", 1), "side > repeat quest exp");

        const auto ce = np::apply_contract_exp_bonus(1000ULL, true, false, true);
        require(ce.bonus_exp == 500ULL && ce.total_exp == 1500ULL, "growth(20%)+neo_plus(30%)=50%");

        const auto st_slayer = nb::character_stats_for_job(0, 0, 50);
        const auto st_slayer_ref = nb::slayer_unadvanced_stats(50);
        require(st_slayer.hp == st_slayer_ref.hp && st_slayer.core == st_slayer_ref.core, "job 0 grow 0 exact baseline");
        const auto st_mage = nb::character_stats_for_job(3, 0, 50);
        require(st_mage.mp > st_slayer.mp && st_mage.core[2] > st_slayer.core[2], "mage higher MP/INT");
        const auto st_awak = nb::character_stats_for_job(0, 0x31, 100);
        require(st_awak.core[0] > nb::slayer_unadvanced_stats(100).core[0], "awakening boosts core stats");

        // 2. Real quest catalog non-zero fallback verification
        const auto rt = find_runtime_native();
        auto qcat = std::make_shared<nq::Catalog>();
        require(qcat->load_from_file(rt / "quests_115us.tsv"), "load quests_115us.tsv");
        require(qcat->size() > 1000, "real quest catalog loaded");
        const auto* q649 = qcat->find(649);
        require(q649 != nullptr && q649->exp_reward > 0ULL, "quest 649 has non-zero fallback exp");
        const auto* q21324 = qcat->find(21324);
        if (q21324) require(q21324->exp_reward > 0ULL, "quest 21324 non-zero exp");

        // 3. Store self-heal, simultaneous grow+level SP, level-down SP reduction, guild sync
        const auto db_path = std::filesystem::temp_directory_path() / "dfo115_progression_selftest.sqlite";
        std::error_code ec;
        std::filesystem::remove(db_path, ec);
        dfo::Store store(db_path);
        store.enable_native_state();
        const auto acc = store.register_account("proguser", "Local-Pass-123!");
        const auto role = store.create_role(acc, "ProgHero");
        auto p0 = store.load_character_profile(acc, role);
        p0.level = 100;
        p0.exp = 0; // intentionally desynced
        p0 = store.save_character_profile(acc, role, p0);
        require(p0.exp == np::min_exp_for_level_115(100), "save heals desynced exp for Lv100");
        const auto trees_init = store.load_skill_trees(acc, role, 100);
        const auto sp100 = trees_init[0].sp;
        require(sp100 == dfo115::native_skill_catalog::cumulative_sp(100), "Lv100 SP initialized");

        // Create guild AFTER reaching Lv100 -> member row must carry Lv100
        const auto g = store.create_guild(acc, role, "ProgGuild", "hi");
        {
            const auto mems = store.load_guild_members(g.id);
            require(mems.size() == 1 && mems[0].level == 100, "guild create stores real profile level 100");
        }

        // Simultaneous grow_type change + level up 100 -> 101: SP granted ONCE
        p0.grow_type = 0x31;
        p0.level = 101;
        p0.exp = np::min_exp_for_level_115(101);
        p0 = store.save_character_profile(acc, role, p0);
        const auto trees_101 = store.load_skill_trees(acc, role, 101);
        require(trees_101[0].sp == sp100 + dfo115::native_skill_catalog::sp_for_level(101),
                "simultaneous grow+level grants SP exactly once");
        require(store.load_guild_members(g.id)[0].level == 101, "guild member level synced to 101");

        // Explicit level-down 101 -> 50 reduces SP and clamps EXP
        p0.level = 50;
        p0.exp = 9999999999ULL;
        p0 = store.save_character_profile(acc, role, p0);
        require(p0.exp <= np::max_exp_for_level_115(50) && p0.exp >= np::min_exp_for_level_115(50),
                "level-down clamps EXP into Lv50 range");
        require(store.load_skill_trees(acc, role, 50)[0].sp <= dfo115::native_skill_catalog::cumulative_sp(50),
                "level-down reduces SP");
        require(store.load_guild_members(g.id)[0].level == 50, "guild member level synced down to 50");

        // Restore Lv100 for session login test + equip a coat so worn refresh is verified
        p0.level = 100;
        p0.exp = np::min_exp_for_level_115(100);
        store.save_character_profile(acc, role, p0);
        const auto coat = store.add_inventory_item(acc, role, 10400u, 1u, 60u);
        store.equip_any_item(acc, role, static_cast<std::uint16_t>(coat.slot), 14u);

        // 4. NativeSession: Lv100 login preserves 64-bit EXP in NOTI 2 mode 1 & emits NOTI 37
        auto dcat = std::make_shared<nd::Catalog>();
        dcat->load_from_file(rt / "dungeons_115us.tsv");
        auto acat = std::make_shared<dfo115::native_adventure::Catalog>();
        ns::Scenario sc{38, 0, 561, 234, {{10, 196, 2670, 142}}};
        sc.full_systems_enabled = true;
        sc.skill_tree_enabled = true;
        sc.dungeon_catalog = dcat;
        sc.quest_catalog = qcat;
        sc.adventure_catalog = acat;

        Captured cap;
        const auto seed = gp::new_seed();
        ns::NativeSession s(store, seed,
            [&](std::span<const byte> f) { cap.frames.emplace_back(f.begin(), f.end()); },
            [&](std::string_view l) { cap.logs.emplace_back(l); },
            sc);
        std::uint16_t seq = 0;
        s.start();
        { Bytes p; put_str(p, "proguser"); p.push_back(0); require(s.receive(make_req(seed, 1554, seq++, p)), "precheck"); }
        { Bytes p; put_str(p, "proguser"); put_str(p, "Local-Pass-123!"); p.resize(p.size() + 28); require(s.receive(make_req(seed, 1, seq++, p)), "login"); }

        // Select role
        cap.clear();
        { Bytes p; put32(p, 0); require(s.receive(make_req(seed, 4, seq++, p)), "select Lv100"); }
        bool found_noti2_full_exp = false;
        for (const auto& f : cap.frames) {
            if (pkt_kind(f) == 0 && pkt_id(f) == 2) {
                const auto pl = pkt_plain(seed, f);
                if (!pl.empty() && pl[0] == 1 && pl.size() >= 265) {
                    const auto wire_exp = u64(pl, 257);
                    if (wire_exp == np::min_exp_for_level_115(100)) found_noti2_full_exp = true;
                }
            }
        }
        require(found_noti2_full_exp, "NOTI 2 mode 1 carries full 64-bit Lv100 EXP (not truncated to Lv40)");

        s.complete_entry();
        const auto* n37_entry = cap.last(37, 0);
        require(n37_entry != nullptr, "entry sync emits NOTI 37");
        {
            const auto pl = pkt_plain(seed, *n37_entry);
            require(pl[0] == 100 && u64(pl, 1) == np::min_exp_for_level_115(100), "entry NOTI 37 exact Lv100 & EXP");
        }

        // 5. Activate Growth (79) + Neo Premium Plus (0x76) contracts, kill & clear in dungeon, verify bonus field in NOTI 37
        const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        store.extend_account_contract(acc, 79u, 86400, now_unix);
        store.extend_account_contract(acc, 0x76u, 86400, now_unix);

        // Submit real quest 649 -> awards scaled fallback EXP + 50% contract bonus
        store.accept_quest(acc, role, 649, 0);
        cap.clear();
        {
            Bytes p; put16(p, 34); put16(p, 649); put16(p, 0); put16(p, 0);
            require(s.receive(make_req(seed, 34, seq++, p)), "CMD 34 quest 649");
        }
        const auto* n37_q = cap.last(37, 0);
        require(n37_q != nullptr, "quest emits NOTI 37");
        require(u32(pkt_plain(seed, *n37_q), 9) > 0u, "NOTI 37 reports contract bonus EXP");

        // 6. Level-Up Ticket (10327304: Lv1..29) refused at Lv100, works at Lv10 via CMD 160 & CMD 510
        const auto tkt = store.add_inventory_item(acc, role, 10327304u, 2u, 0u);
        cap.clear();
        {
            Bytes p; put16(p, static_cast<std::uint16_t>(tkt.slot)); put32(p, 10327304u);
            p.push_back(1); p.push_back(0); p.push_back(0); p.push_back(0);
            require(s.receive(make_req(seed, 160, seq++, p)), "CMD 160 wrong level refused");
        }
        require(cap.last(160, 1) && pkt_plain(seed, *cap.last(160, 1))[0] == 0, "ticket refused at Lv100");
        {
            auto p10 = store.load_character_profile(acc, role);
            p10.level = 10;
            p10.exp = np::min_exp_for_level_115(10);
            store.save_character_profile(acc, role, p10);
        }
        cap.clear();
        {
            Bytes p; put16(p, static_cast<std::uint16_t>(tkt.slot)); put32(p, 10327304u);
            p.push_back(1); p.push_back(0); p.push_back(0); p.push_back(0);
            require(s.receive(make_req(seed, 160, seq++, p)), "CMD 160 ticket Lv10->11");
        }
        require(cap.last(160, 1) && pkt_plain(seed, *cap.last(160, 1))[0] == 1, "ticket accepted at Lv10");
        require(store.load_character_profile(acc, role).level == 11, "ticket leveled up 10->11");
        require(cap.has(2, 0) && cap.has(19, 0) && cap.has(14, 0) && cap.has(21, 0) && cap.has(5, 0),
                "level-up emits NOTI 2, 19, 14 (worn), 21, 5 (dungeon perms)");
        require(store.load_guild_members(g.id)[0].level == 11, "guild member synced to 11");

        // Second ticket via CMD 510 -> Lv11->12
        cap.clear();
        {
            Bytes p; put16(p, static_cast<std::uint16_t>(tkt.slot)); p.push_back(0);
            require(s.receive(make_req(seed, 510, seq++, p)), "CMD 510 ticket Lv11->12");
        }
        require(store.load_character_profile(acc, role).level == 12, "CMD 510 leveled up 11->12");

        // 7. Max level 115 caps EXP & refuses CMD 1491 without consuming capsule EXP
        {
            auto pmax = store.load_character_profile(acc, role);
            pmax.level = 115;
            pmax.exp = np::max_exp_115;
            store.save_character_profile(acc, role, pmax);
            auto adv = store.load_adventure_profile(acc);
            adv.growth_capsule_exp = 2000000ULL;
            store.save_adventure_profile(acc, adv);
        }
        cap.clear();
        {
            Bytes capreq{1};
            require(s.receive(make_req(seed, 1491, seq++, capreq)), "CMD 1491 at Lv115");
        }
        require(cap.last(1491, 1) && pkt_plain(seed, *cap.last(1491, 1))[0] == 0, "CMD 1491 refused at Lv115");
        require(store.load_adventure_profile(acc).growth_capsule_exp == 2000000ULL, "capsule EXP untouched at Lv115");

        s.close();
        std::filesystem::remove(db_path, ec);
        std::cout << "native_progression_selftest: ALL PASS\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << "\n";
        return 1;
    }
}
