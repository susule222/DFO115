#include "../src/native_session.hpp"
#include "../src/native_skill_catalog.hpp"
#include <iostream>

namespace nd = dfo115::native_dungeon;
namespace ns = dfo115::native_session;
namespace nl = dfo115::native_login;
namespace gr = dfo115::game_request;
using Bytes = nl::Bytes;
using byte = nl::byte;

namespace {
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
void u32(Bytes& p, std::uint32_t x) {
    for (unsigned i = 0; i < 4; ++i) p.push_back(static_cast<byte>(x >> (8u * i)));
}
void u16(Bytes& p, std::uint16_t x) {
    p.push_back(static_cast<byte>(x));
    p.push_back(static_cast<byte>(x >> 8u));
}
void name(Bytes& p, std::string_view s) {
    u32(p, static_cast<std::uint32_t>(s.size()));
    p.insert(p.end(), s.begin(), s.end());
}
Bytes precheck(std::string_view n) { Bytes p; name(p, n); p.push_back(0); return p; }
Bytes login(std::string_view n, std::string_view pw) { Bytes p; name(p, n); name(p, pw); p.resize(p.size() + 28); return p; }
Bytes select_slot(unsigned slot) { Bytes p; u32(p, slot); return p; }
gr::Frame make_req(std::span<const byte> seed, std::uint16_t id, std::uint16_t seq, std::span<const byte> plain) {
    if (plain.empty() && (id == 475 || id == 132 || id == 42 || id == 69 || id == 70 || id == 2285 || id == 1301)) {
        Bytes raw(13, 0);
        raw[0] = 1;
        raw[1] = static_cast<byte>(id);
        raw[2] = static_cast<byte>(id >> 8u);
        dfo115::game_preface::detail::put_u32le(std::span<byte>(raw).subspan(3, 4), 13u);
        raw[11] = static_cast<byte>(seq);
        raw[12] = static_cast<byte>(seq >> 8u);
        raw[7] = dfo115::game_preface::checksum(std::span<const byte>(raw).subspan(11, 2));
        return gr::parse_frame(raw);
    }
    const auto enc = nl::crypt(seed, id, plain, true);
    const auto pad = nl::crypt(seed, id, enc, false);
    Bytes raw(13 + enc.size(), 0);
    raw[0] = 1;
    raw[1] = static_cast<byte>(id);
    raw[2] = static_cast<byte>(id >> 8u);
    dfo115::game_preface::detail::put_u32le(std::span<byte>(raw).subspan(3, 4), static_cast<std::uint32_t>(raw.size()));
    raw[11] = static_cast<byte>(seq);
    raw[12] = static_cast<byte>(seq >> 8u);
    Bytes check{raw[11], raw[12]};
    check.insert(check.end(), pad.begin(), pad.end());
    raw[7] = dfo115::game_preface::checksum(check);
    std::copy(enc.begin(), enc.end(), raw.begin() + 13);
    return gr::parse_frame(raw);
}
std::uint16_t pkt_id(const Bytes& raw) {
    return gr::detail::u16le(std::span<const byte>(raw).subspan(1, 2));
}
Bytes pkt_plain(std::span<const byte> seed, const Bytes& raw) {
    return nl::crypt(seed, pkt_id(raw), std::span<const byte>(raw).subspan(16), false);
}
bool has_pkt(const std::vector<Bytes>& frames, std::size_t start, byte kind, std::uint16_t id) {
    for (std::size_t i = start; i < frames.size(); ++i) {
        if (frames[i][0] == kind && pkt_id(frames[i]) == id) return true;
    }
    return false;
}
Bytes find_pkt_plain(std::span<const byte> seed, const std::vector<Bytes>& frames, std::size_t start, byte kind, std::uint16_t id) {
    for (std::size_t i = start; i < frames.size(); ++i) {
        if (frames[i][0] == kind && pkt_id(frames[i]) == id) return pkt_plain(seed, frames[i]);
    }
    throw std::runtime_error("expected packet not found");
}
Bytes make_select_dungeon(std::uint32_t dungeon_id, byte diff = 0) {
    Bytes p(26, 0);
    for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<byte>(dungeon_id >> (8u * i));
    p[4] = diff;
    return p;
}
Bytes make_death(std::uint32_t uid) {
    Bytes p(128, 0);
    for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<byte>(uid >> (8u * i));
    p[30] = 1;
    return p;
}
Bytes make_move_map(byte x, byte y) {
    Bytes p(160, 0);
    p[0] = x;
    p[1] = y;
    return p;
}
Bytes make_area_change(std::uint32_t town, std::uint32_t area, std::uint16_t x, std::uint16_t y) {
    Bytes p(24, 0);
    for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<byte>(town >> (8u * i));
    for (unsigned i = 0; i < 4; ++i) p[4 + i] = static_cast<byte>(area >> (8u * i));
    p[8] = static_cast<byte>(x);
    p[9] = static_cast<byte>(x >> 8u);
    p[10] = static_cast<byte>(y);
    p[11] = static_cast<byte>(y >> 8u);
    return p;
}
} // namespace

int main() {
    try {
        // 1. Test wire codec layouts
        {
            const std::array<std::uint32_t, 2> ids{3u, 7115u};
            const auto perm = nd::encode_dungeon_permissions(ids, 4);
            require(perm.size() == 2 + 2 * 5, "NOTI 5 size");
            require(perm[0] == 2 && perm[1] == 0, "NOTI 5 count");
            require(gr::detail::u32le(std::span<const byte>(perm).subspan(2, 4)) == 3u && perm[6] == 4, "NOTI 5 row 0");
            require(gr::detail::u32le(std::span<const byte>(perm).subspan(7, 4)) == 7115u && perm[11] == 4, "NOTI 5 row 1");

            const auto n27 = nd::encode_enter_select_dungeon();
            require(n27.size() == 36, "NOTI 27 size");

            const auto n132 = nd::encode_exit_select_return();
            require(n132.size() == 1 && n132[0] == 0, "NOTI 132 layout");

            const auto n28 = nd::encode_dungeon_info(3u, 1, 0, 3, 0);
            require(n28.size() == 41 && n28[4] == 1 && n28[8] == 3 && n28[9] == 0 && n28[10] == 0xff && n28[11] == 0xff, "NOTI 28 layout");
            require(n28[16] == 0x0c && n28[19] == 0xff && n28[30] == 0xff, "NOTI 28 sentinels");

            std::vector<nd::SpawnedMonster> mons{{4096, 0, 62969u, 3, 0, 100u, false}};
            const auto fresh = nd::encode_start_map_fresh(0, 1, 7u, 58548u, mons);
            require(fresh.size() == 41 + 22 && fresh[31] == 1 && fresh[36] == 1, "NOTI 29 fresh size & mode");

            const auto rev = nd::encode_start_map_revisit(0, 1, 7u);
            require(rev.size() == 34 && rev[31] == 0 && rev[32] == 0 && rev[33] == 0xff, "NOTI 29 revisit size & mode");

            // Settlement & reward codecs (2.38.8.22 verified layouts)
            const auto n115 = nd::encode_boss_check_confirmed(4124u);
            require(n115.size() == 4 && n115[0] == 1 && n115[1] == 1 &&
                    gr::detail::u16le(std::span<const byte>(n115).subspan(2, 2)) == 4124u, "NOTI 115 layout");

            const auto n34 = nd::encode_play_result_notice(7u, 0, 3, 12345u, 11111u, true, true, 12000u, 5u);
            require(n34.size() == 31 && n34[0] == 0 && n34[5] == 5 && n34[6] == 3 && n34[7] == 1 && n34[8] == 1, "NOTI 34 size & header");
            require(gr::detail::u16le(std::span<const byte>(n34).subspan(9, 2)) == 7u, "NOTI 34 actor");
            require(gr::detail::u32le(std::span<const byte>(n34).subspan(1, 4)) == 12345u, "NOTI 34 elapsed");
            require(gr::detail::u32le(std::span<const byte>(n34).subspan(11, 4)) == 11111u, "NOTI 34 best");
            require(gr::detail::u32le(std::span<const byte>(n34).subspan(15, 4)) == 0u, "NOTI 34 improved flag");
            require(gr::detail::u32le(std::span<const byte>(n34).subspan(23, 4)) == 12000u, "NOTI 34 prev_best");
            require(gr::detail::u32le(std::span<const byte>(n34).subspan(27, 4)) == 0xffffffffu, "NOTI 34 tail sentinel");

            // Rank grade mapping & rank-proportional clear EXP scaling
            require(nd::rank_grade_from_percent(99u) == 0u && nd::rank_grade_from_percent(95u) == 0u &&
                    nd::rank_grade_from_percent(90u) == 1u && nd::rank_grade_from_percent(80u) == 2u &&
                    nd::rank_grade_from_percent(65u) == 3u && nd::rank_grade_from_percent(50u) == 4u &&
                    nd::rank_grade_from_percent(30u) == 5u && nd::rank_grade_from_percent(10u) == 6u &&
                    nd::rank_grade_from_percent(0u) == 8u, "rank_grade_from_percent thresholds");
            const auto e_sss = dfo115::native_progression::dungeon_clear_exp_115(12u, 0u, 99u);
            const auto e_s   = dfo115::native_progression::dungeon_clear_exp_115(12u, 0u, 80u);
            const auto e_b   = dfo115::native_progression::dungeon_clear_exp_115(12u, 0u, 50u);
            const auto e_d   = dfo115::native_progression::dungeon_clear_exp_115(12u, 0u, 10u);
            require(e_sss.score_exp > e_s.score_exp && e_s.score_exp > e_b.score_exp && e_b.score_exp > e_d.score_exp,
                    "dungeon_clear_exp_115 scales smoothly by rank percent");

            const auto n35_empty = nd::encode_clear_reward_281(150u, 50u, 190u);
            require(n35_empty.size() == 281, "NOTI 35 empty card size == 281");
            require(gr::detail::u32le(std::span<const byte>(n35_empty).subspan(0, 4)) == 150u, "NOTI 35 base exp");
            require(gr::detail::u32le(std::span<const byte>(n35_empty).subspan(4, 4)) == 50u, "NOTI 35 score exp");
            require(n35_empty[167] == 1, "NOTI 35 window flag");
            require(gr::detail::u32le(std::span<const byte>(n35_empty).subspan(169, 4)) == 190u, "NOTI 35 monster exp");
            require(gr::detail::u32le(std::span<const byte>(n35_empty).subspan(265, 4)) == 0xffffffffu, "NOTI 35 sentinel 265");
            require(gr::detail::u32le(std::span<const byte>(n35_empty).subspan(277, 4)) == 0xffffffffu, "NOTI 35 sentinel 277");

            nd::ClearRewardState cr{};
            cr.base_exp = 150u;
            cr.score_exp = 50u;
            cr.monster_exp = 190u;
            cr.cards[0].push_back({0u, 600u, {}});
            const auto n35_card = nd::encode_clear_reward(cr);
            require(n35_card.size() == 310, "NOTI 35 with 1 card size == 310");
            require(n35_card[131] == 1, "NOTI 35 group 0 slot 0 count");
            require(gr::detail::u32le(std::span<const byte>(n35_card).subspan(132, 4)) == 0u, "NOTI 35 card tpl");
            require(gr::detail::u32le(std::span<const byte>(n35_card).subspan(136, 4)) == 600u, "NOTI 35 card gold");
            require(n35_card[167 + 29] == 1, "NOTI 35 shifted window flag");
            require(gr::detail::u32le(std::span<const byte>(n35_card).subspan(169 + 29, 4)) == 190u, "NOTI 35 shifted monster exp");
            require(gr::detail::u32le(std::span<const byte>(n35_card).subspan(265 + 29, 4)) == 0xffffffffu, "NOTI 35 shifted sentinel 265");
            require(gr::detail::u32le(std::span<const byte>(n35_card).subspan(277 + 29, 4)) == 0xffffffffu, "NOTI 35 shifted sentinel 277");

            // Contract bonus & quest clear EXP offsets
            nd::ClearRewardState cr_full = cr;
            cr_full.contract_bonus_exp = 77u;
            cr_full.quest_base_exp = 1000u;
            cr_full.quest_bonus_exp = 300u;
            const auto n35_full = nd::encode_clear_reward(cr_full);
            require(n35_full[16] == 1 &&
                    gr::detail::u32le(std::span<const byte>(n35_full).subspan(17, 4)) == 77u &&
                    gr::detail::u32le(std::span<const byte>(n35_full).subspan(173 + 29, 4)) == 1000u &&
                    gr::detail::u32le(std::span<const byte>(n35_full).subspan(177 + 29, 4)) == 1300u,
                    "NOTI 35 contract bonus & quest clear EXP offsets");

            const auto a70 = nd::encode_card_layout_ack();
            require(a70.size() == 17 && a70[0] == 1 && gr::detail::u16le(std::span<const byte>(a70).subspan(1, 2)) == 1u, "ACK 70 layout");

            const auto n36 = nd::encode_fatigue_noti36(5u, 156u, 5u);
            require(n36.size() == 10 && gr::detail::u16le(std::span<const byte>(n36).subspan(0, 2)) == 5u &&
                    gr::detail::u16le(std::span<const byte>(n36).subspan(2, 2)) == 156u, "NOTI 36 10-byte layout");

            const auto n37 = nd::encode_experience_noti37(5, 6930ULL, 120u, 120u, 2u, 2u, 0u);
            require(n37.size() == 82 && n37[0] == 5 &&
                    gr::detail::u16le(std::span<const byte>(n37).subspan(13, 2)) == 120u &&
                    gr::detail::u16le(std::span<const byte>(n37).subspan(15, 2)) == 120u &&
                    gr::detail::u16le(std::span<const byte>(n37).subspan(17, 2)) == 2u &&
                    gr::detail::u16le(std::span<const byte>(n37).subspan(19, 2)) == 2u, "NOTI 37 SP/TP layout");
            require(dfo115::native_progression::level_for_exp_115(999ULL) == 1 &&
                    dfo115::native_progression::level_for_exp_115(1000ULL) == 2 &&
                    dfo115::native_progression::level_for_exp_115(17387361028ULL) == 115, "115-level exp table");
            const auto a71 = nd::encode_card_selected(2, -1);
            require(a71.size() == 33 && a71[0] == 1 && a71[1 + 2 * 4] == 0 && a71[1] == 0xff, "ACK 71 layout");
            const auto a72 = nd::encode_settlement_exit_ack(1, 2);
            require(a72.size() == 3 && a72[0] == 1 && a72[1] == 1 && a72[2] == 2, "ACK 72 layout");
            const auto n14 = nd::encode_gold_inventory_update(123456u);
            require(n14.size() == 184 && n14[0] == 0 && n14[1] == 1 && n14[2] == 0, "NOTI 14 header");
            require(gr::detail::u32le(std::span<const byte>(n14).subspan(9, 4)) == 123456u, "NOTI 14 gold value");

            // Decoders
            Bytes bc_in(16, 0); bc_in[0] = 5; bc_in[2] = 0x1c; bc_in[3] = 0x10;
            const auto bc_dec = nd::decode_boss_check(bc_in);
            require(bc_dec && bc_dec->actor == 5 && bc_dec->target == 4124u, "decode CMD 117");
            Bytes pr_in(128, 0);
            pr_in[1] = 0x55; pr_in[2] = 0x01; // style_score = 341
            pr_in[3] = 1; pr_in[4] = 5;
            pr_in[6] = 0xc4; pr_in[7] = 0x8f; // combat_score = 36804
            pr_in[10] = 99;
            const auto pr_dec = nd::decode_play_result(pr_in);
            require(pr_dec && pr_dec->parsed_solo && pr_dec->actor == 5 &&
                    pr_dec->style_score == 0x0155u && pr_dec->combat_score == 36804u &&
                    pr_dec->rank_point == 99, "decode CMD 46 solo fields");
            const auto pr_zero = nd::decode_play_result(Bytes(128, 0));
            require(pr_zero && !pr_zero->parsed_solo, "decode CMD 46 zero fallback");
            Bytes cp_in(8, 0); cp_in[0] = 0; cp_in[1] = 3;
            const auto cp_dec = nd::decode_card_selection(cp_in);
            require(cp_dec && cp_dec->side == 0 && cp_dec->index == 3, "decode CMD 71");
            Bytes se_in(16, 0); se_in[0] = 1; se_in[1] = 0; se_in[2] = 1;
            const auto se_dec = nd::decode_settlement_exit(se_in);
            require(se_dec && se_dec->state == 1 && se_dec->option == 0, "decode CMD 72");
        }

        // 2. Test catalog load from real exported TSV + built-in fallback
        auto cat = std::make_shared<nd::Catalog>();
        const std::filesystem::path tsv("runtime/native/dungeons_115us.tsv");
        if (std::filesystem::is_regular_file(tsv)) {
            require(cat->load_from_file(tsv), "load dungeons_115us.tsv");
            require(cat->dungeon_count() >= 500, "real catalog dungeon count");
            require(cat->map_count() >= 5000, "real catalog map count");
            require(cat->find_dungeon(3u) != nullptr, "MirkWood (3) present");
            require(cat->find_dungeon(7115u) != nullptr, "Prologue (7115) present");
            const auto m53127 = cat->monsters_for_map(53127u);
            require(m53127.size() == 3 && m53127[0].template_id == 62969u, "53127 ground truth");
            const auto m58548 = cat->monsters_for_map(58548u);
            require(!m58548.empty() && m58548[0].template_id == 1u, "58548 ground truth");
            require(!cat->monsters_for_map(58553u).empty(), "58553 ground truth");
        } else {
            cat->add_builtin_7115_fallback();
            require(cat->find_dungeon(7115u) != nullptr, "builtin 7115 present");
        }

        // Load real 115US quest catalog if available
        auto qcat = std::make_shared<dfo115::native_quest::Catalog>();
        const std::filesystem::path qtsv("runtime/native/quests_115us.tsv");
        const bool have_qtsv = std::filesystem::is_regular_file(qtsv);
        if (have_qtsv) {
            require(qcat->load_from_file(qtsv), "load quests_115us.tsv");
            require(qcat->size() >= 1000, "real quest catalog size");
            const auto* q3145 = qcat->find(3145u);
            require(q3145 != nullptr && q3145->type == "[clear map]" && q3145->min_level == 1, "Q3145 real PVF def");
            require(dfo115::native_quest::initial_remaining(*q3145) == 1u, "Q3145 initial remaining == 1");
            require(qcat->job_eligible(*q3145, 0), "Q3145 job eligible for slayer");
        }

        // 3. End-to-end NativeSession full_systems_enabled dungeon lifecycle
        const auto db_path = std::filesystem::temp_directory_path() / "dfo115_dungeon_selftest.sqlite";
        std::error_code ec;
        std::filesystem::remove(db_path, ec);
        struct Cleanup {
            std::filesystem::path p;
            ~Cleanup() { std::error_code e; std::filesystem::remove(p, e); }
        } cleanup{db_path};

        dfo::Store store(db_path);
        store.enable_native_state();
        const auto acc = store.register_account("dgn_tester", "local-Test-password9");
        (void)store.create_role(acc, "DgnHero");

        dfo115::game_preface::Seed seed{};
        for (std::size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<byte>((i % 127) + 1);

        std::vector<Bytes> sent;
        std::vector<std::string> events;
        ns::Scenario sc{38, 0, 561, 234, {{10, 196, 2670, 142}}};
        sc.skill_tree_enabled = true;
        sc.full_systems_enabled = true;
        sc.dungeon_return_debounce_ms = 0;
        sc.dungeon_catalog = cat;
        if (have_qtsv) sc.quest_catalog = qcat;

        ns::NativeSession session(store, seed,
            [&](std::span<const byte> f) { sent.emplace_back(f.begin(), f.end()); },
            [&](std::string_view ev) { events.emplace_back(ev); },
            sc);

        std::uint16_t seq = 0;
        session.start();
        require(session.receive(make_req(seed, 1554, seq++, precheck("dgn_tester"))), "precheck");
        require(session.receive(make_req(seed, 1, seq++, login("dgn_tester", "local-Test-password9"))), "login");
        require(session.receive(make_req(seed, 4, seq++, select_slot(0))), "select");
        const auto mark_entry = sent.size();
        require(session.complete_entry(), "complete_entry");
        require(has_pkt(sent, mark_entry, 0, 5), "NOTI 5 emitted on entry");
        require(has_pkt(sent, mark_entry, 0, 36), "NOTI 36 fatigue emitted on entry");
        require(has_pkt(sent, mark_entry, 0, 291), "NOTI 291 emitted on entry");
        require(!has_pkt(sent, mark_entry, 0, 561), "NOTI 561 must NOT wipe active quests on entry");
        {
            const auto n36e = find_pkt_plain(seed, sent, mark_entry, 0, 36);
            require(n36e.size() >= 10 && gr::detail::u16le(std::span<const byte>(n36e).subspan(0, 2)) == 0u &&
                    gr::detail::u16le(std::span<const byte>(n36e).subspan(2, 2)) == 156u, "entry NOTI 36 0/156");
        }

        // Test CMD 585 isolation (must NOT record seen cinematic)
        {
            Bytes c585(16, 0);
            c585[0] = 131;
            require(session.receive(make_req(seed, 585, seq++, c585)), "CMD 585 observed");
            const auto seen = store.load_seen_cinematics(acc);
            require(std::find(seen.begin(), seen.end(), 131u) == seen.end(), "CMD 585 must NOT write seen_cinematics");
        }

        // Test real quest 3145 non-auto-complete (accept -> premature submit refused)
        auto mark = sent.size();
        if (have_qtsv) {
            mark = sent.size();
            Bytes q31(8, 0); q31[0] = 31; q31[2] = 0x49; q31[3] = 0x0c; // 3145 = 0x0c49
            require(session.receive(make_req(seed, 31, seq++, q31)), "CMD 31 accept 3145");
            const auto ack31 = find_pkt_plain(seed, sent, mark, 1, 31);
            require(ack31[0] == 1 && gr::detail::u32le(std::span<const byte>(ack31).subspan(3, 4)) == 1u, "ACK 31 remaining==1");
            require(has_pkt(sent, mark, 0, 291), "NOTI 291 emitted on accept");

            mark = sent.size();
            Bytes q34(8, 0); q34[0] = 34; q34[2] = 0x49; q34[3] = 0x0c;
            require(session.receive(make_req(seed, 34, seq++, q34)), "CMD 34 premature 3145");
            const auto ack34_ref = find_pkt_plain(seed, sent, mark, 1, 34);
            require(ack34_ref[0] == 0, "ACK 34 must REFUSE incomplete quest 3145");
        }

        // Gate open -> Close via CMD 132 (what live DFO 115US sends on dungeon select 返回城镇)
        mark = sent.size();
        require(session.receive(make_req(seed, 15, seq++, Bytes(4, 0))), "CMD 15 open 1");
        require(has_pkt(sent, mark, 0, 5) && has_pkt(sent, mark, 1, 15) && has_pkt(sent, mark, 0, 27), "NOTI 5 + ACK 15 + NOTI 27");

        mark = sent.size();
        require(session.receive(make_req(seed, 132, seq++, Bytes{})), "CMD 132 exit select");
        require(has_pkt(sent, mark, 0, 132) && has_pkt(sent, mark, 0, 3) && has_pkt(sent, mark, 0, 23) && has_pkt(sent, mark, 0, 24),
                "NOTI 132 + NOTI 3 + NOTI 23 + NOTI 24");
        require(find_pkt_plain(seed, sent, mark, 0, 132)[0] == 0, "NOTI 132 byte0 == 0");
        require(find_pkt_plain(seed, sent, mark, 0, 3)[3] == 0, "NOTI 3 town state == 0");

        // Gate open -> Close via CMD 17 (legacy)
        mark = sent.size();
        require(session.receive(make_req(seed, 15, seq++, Bytes(4, 0))), "CMD 15 open 1b");
        mark = sent.size();
        require(session.receive(make_req(seed, 17, seq++, Bytes{})), "CMD 17 exit select");
        require(has_pkt(sent, mark, 1, 17) && has_pkt(sent, mark, 0, 132) && has_pkt(sent, mark, 0, 23) && has_pkt(sent, mark, 0, 24),
                "ACK 17 + NOTI 132 + NOTI 23 + NOTI 24");

        // Gate open again -> Enter dungeon (CMD 16)
        const std::uint32_t dgn_id = cat->find_dungeon(3u) ? 3u : 7115u;
        const auto* ddef = cat->find_dungeon(dgn_id);
        require(ddef != nullptr, "target dungeon exists");
        const auto* maze = cat->select_maze(*ddef, {});
        require(maze != nullptr && maze->rooms.size() >= 2, "target maze has >= 2 rooms");
        const auto start_room = maze->find_room(maze->start_x, maze->start_y);
        const auto boss_room = maze->find_room(maze->boss_x, maze->boss_y);
        require(start_room != nullptr && boss_room != nullptr, "start and boss rooms");
        const nd::RoomDef* next_room = nullptr;
        for (const auto& r : maze->rooms) {
            if (r.x != start_room->x || r.y != start_room->y) { next_room = &r; break; }
        }
        require(next_room != nullptr, "second room exists");

        mark = sent.size();
        require(session.receive(make_req(seed, 15, seq++, Bytes(4, 0))), "CMD 15 open 2");
        require(has_pkt(sent, mark, 1, 15) && has_pkt(sent, mark, 0, 27), "re-open select");

        mark = sent.size();
        require(session.receive(make_req(seed, 16, seq++, make_select_dungeon(dgn_id, 0))), "CMD 16 enter");
        require(has_pkt(sent, mark, 0, 28) && has_pkt(sent, mark, 1, 16) && has_pkt(sent, mark, 0, 29), "NOTI 28 + ACK 16 + NOTI 29");
        {
            std::size_t idx16 = sent.size(), idx28 = sent.size(), idx29 = sent.size();
            for (std::size_t i = mark; i < sent.size(); ++i) {
                if (sent[i][0] == 1 && pkt_id(sent[i]) == 16 && idx16 == sent.size()) idx16 = i;
                if (sent[i][0] == 0 && pkt_id(sent[i]) == 28 && idx28 == sent.size()) idx28 = i;
                if (sent[i][0] == 0 && pkt_id(sent[i]) == 29 && idx29 == sent.size()) idx29 = i;
            }
            require(idx16 < idx28 && idx28 < idx29, "emit order ACK 16 -> NOTI 28 -> NOTI 29");
        }
        const auto map29_start = find_pkt_plain(seed, sent, mark, 0, 29);
        require(map29_start[31] == 1, "start room is fresh (mode=1)");

        // Load start room (CMD 37) -> must charge 1 FP and send NOTI 36
        mark = sent.size();
        require(session.receive(make_req(seed, 37, seq++, Bytes(16, 0))), "CMD 37 load start");
        require(has_pkt(sent, mark, 1, 37) && has_pkt(sent, mark, 0, 30) && has_pkt(sent, mark, 0, 3) && has_pkt(sent, mark, 0, 36),
                "ACK 37 + NOTI 30 + NOTI 3 + NOTI 36");
        const auto st_in = find_pkt_plain(seed, sent, mark, 0, 3);
        require(st_in[3] == 4, "NOTI 3 enters dungeon state 4");
        {
            const auto n36 = find_pkt_plain(seed, sent, mark, 0, 36);
            require(gr::detail::u16le(std::span<const byte>(n36).subspan(0, 2)) == 1u, "start room charges 1 FP");
        }

        // Kill first monster in start room if any
        if (!cat->monsters_for_map(start_room->map_id).empty()) {
            mark = sent.size();
            require(session.receive(make_req(seed, 39, seq++, make_death(4096u))), "CMD 39 kill 4096");
            require(has_pkt(sent, mark, 1, 39) && has_pkt(sent, mark, 0, 38) && has_pkt(sent, mark, 0, 37), "ACK 39 + NOTI 38 + NOTI 37");
        }

        // Move to next room (CMD 45 fresh) -> charges 2nd FP
        mark = sent.size();
        require(session.receive(make_req(seed, 45, seq++, make_move_map(next_room->x, next_room->y))), "CMD 45 next room");
        require(has_pkt(sent, mark, 1, 45) && has_pkt(sent, mark, 0, 29), "ACK 45 + NOTI 29");
        require(find_pkt_plain(seed, sent, mark, 0, 29)[31] == 1, "next room fresh");

        mark = sent.size();
        require(session.receive(make_req(seed, 37, seq++, Bytes(16, 0))), "CMD 37 load next");
        require(has_pkt(sent, mark, 1, 37) && has_pkt(sent, mark, 0, 30) && has_pkt(sent, mark, 0, 36), "ACK 37 + NOTI 30 + NOTI 36");
        {
            const auto n36 = find_pkt_plain(seed, sent, mark, 0, 36);
            require(gr::detail::u16le(std::span<const byte>(n36).subspan(0, 2)) == 2u, "next room charges 2nd FP");
        }

        // Backtrack to start room (CMD 45 revisit) -> must NOT double-charge FP
        mark = sent.size();
        require(session.receive(make_req(seed, 45, seq++, make_move_map(start_room->x, start_room->y))), "CMD 45 revisit start");
        require(has_pkt(sent, mark, 1, 45) && has_pkt(sent, mark, 0, 29), "ACK 45 + NOTI 29 revisit");
        require(find_pkt_plain(seed, sent, mark, 0, 29)[31] == 0, "revisit room has mode=0");

        mark = sent.size();
        require(session.receive(make_req(seed, 37, seq++, Bytes(16, 0))), "CMD 37 load revisit");
        require(has_pkt(sent, mark, 1, 37) && has_pkt(sent, mark, 0, 30) && !has_pkt(sent, mark, 0, 36), "revisit must NOT charge FP");
        require(store.load_character_profile(acc, store.roles(acc).front().id).fatigue_used == 2u, "FP remains 2 after revisit");

        // Clear flow: CMD 283 (silent) -> CMD 117 boss check -> CMD 46 result -> CMD 69/70/71/72
        {
            const auto ev_mark = events.size();
            require(session.receive(make_req(seed, 283, seq++, Bytes(16, 0))), "CMD 283 silent");
            for (std::size_t i = ev_mark; i < events.size(); ++i) {
                require(events[i].find("post_login_unhandled") == std::string::npos &&
                        events[i].find("system_query_observed") == std::string::npos &&
                        events[i].find("post_login_verified") == std::string::npos,
                        "CMD 283 must be silently absorbed");
            }
        }

        const auto roles = store.roles(acc);
        require(!roles.empty(), "role exists");
        const auto role_id = roles.front().id;
        const auto gold_before = store.load_character_profile(acc, role_id).gold;

        mark = sent.size();
        Bytes bc(12, 0); bc[0] = 1; bc[2] = 0x10; bc[3] = 0x10; // actor=1, target=4112
        require(session.receive(make_req(seed, 117, seq++, bc)), "CMD 117 boss check");
        require(has_pkt(sent, mark, 0, 115) && has_pkt(sent, mark, 0, 31), "NOTI 115 + NOTI 31");
        const auto n115 = find_pkt_plain(seed, sent, mark, 0, 115);
        require(n115[0] == 1 && n115[1] == 1 && n115[2] == 0x10 && n115[3] == 0x10, "NOTI 115 target");

        // Idempotent duplicate CMD 117
        mark = sent.size();
        require(session.receive(make_req(seed, 117, seq++, bc)), "CMD 117 duplicate");
        require(!has_pkt(sent, mark, 0, 115) && !has_pkt(sent, mark, 0, 31), "CMD 117 duplicate must be idempotent");

        mark = sent.size();
        Bytes pr46(128, 0); pr46[3] = 1; pr46[4] = static_cast<byte>(role_id);
        pr46[1] = 0x34; pr46[2] = 0x12; // style_score = 0x1234
        pr46[6] = 0xc4; pr46[7] = 0x8f; // combat_score = 36804 (0x8fc4)
        pr46[10] = 99; // 99% -> SSS (grade 0)
        require(session.receive(make_req(seed, 46, seq++, pr46)), "CMD 46 result");
        require(has_pkt(sent, mark, 0, 34) && has_pkt(sent, mark, 0, 37) && has_pkt(sent, mark, 0, 35) && has_pkt(sent, mark, 0, 5),
                "NOTI 34 + NOTI 37 + NOTI 35 + NOTI 5");
        const auto n34_live = find_pkt_plain(seed, sent, mark, 0, 34);
        require(n34_live.size() >= 31 && n34_live[0] == 0 && n34_live[6] == 99 && n34_live[7] == 1 &&
                gr::detail::u32le(std::span<const byte>(n34_live).subspan(15, 4)) == 0u,
                "NOTI 34 live SSS grade, 99% rank, improved=true on first clear");
        {
            const auto rec1 = store.load_dungeon_record(acc, role_id, dgn_id, 0u);
            require(rec1 && rec1->clear_count == 1u && rec1->best_grade == 0u &&
                    rec1->best_rank_pct == 99u && rec1->best_score == 36804u && rec1->best_ms > 0u,
                    "native_dungeon_records persisted after first clear");
            const auto rec_slow = store.record_dungeon_clear(acc, role_id, dgn_id, 0u, rec1->best_ms + 5000u, 2u, 80u, 10000u, 2000LL);
            require(!rec_slow.improved && rec_slow.best_ms == rec1->best_ms &&
                    rec_slow.prev_best_ms == rec1->best_ms && rec_slow.best_grade == 0u &&
                    rec_slow.best_score == 36804u && rec_slow.clear_count == 2u,
                    "slower clear keeps best record");
            const auto fast_ms = rec1->best_ms > 500u ? rec1->best_ms - 500u : 500u;
            const auto rec_fast = store.record_dungeon_clear(acc, role_id, dgn_id, 0u, fast_ms, 0u, 100u, 40000u, 3000LL);
            require(rec_fast.improved && rec_fast.best_ms == fast_ms &&
                    rec_fast.prev_best_ms == rec1->best_ms && rec_fast.best_rank_pct == 100u &&
                    rec_fast.best_score == 40000u && rec_fast.clear_count == 3u,
                    "faster clear updates best record and prev_best_ms");
        }
        const auto n35_live = find_pkt_plain(seed, sent, mark, 0, 35);
        require(n35_live.size() >= 310 && n35_live[131] == 1, "NOTI 35 live >= 310 bytes with gold card");
        const auto expected_card_gold = gr::detail::u32le(std::span<const byte>(n35_live).subspan(136, 4));
        require(expected_card_gold >= 600u, "NOTI 35 card gold positive");

        mark = sent.size();
        require(session.receive(make_req(seed, 69, seq++, Bytes{})), "CMD 69 card scroll");
        require(has_pkt(sent, mark, 1, 69), "ACK 69");

        mark = sent.size();
        require(session.receive(make_req(seed, 70, seq++, Bytes{})), "CMD 70 card layout");
        require(has_pkt(sent, mark, 1, 70) && find_pkt_plain(seed, sent, mark, 1, 70).size() >= 17, "ACK 70 >= 17 bytes");

        mark = sent.size();
        Bytes cp(8, 0); cp[0] = 0; cp[1] = 2;
        require(session.receive(make_req(seed, 71, seq++, cp)), "CMD 71 card pick");
        require(has_pkt(sent, mark, 0, 14) && has_pkt(sent, mark, 1, 71), "NOTI 14 + ACK 71");
        require(find_pkt_plain(seed, sent, mark, 1, 71).size() >= 33, "ACK 71 >= 33 bytes");
        const auto gold_after_pick = store.load_character_profile(acc, role_id).gold;
        require(gold_after_pick == gold_before + expected_card_gold, "CMD 71 persisted card gold");

        // Test CMD 72 focus only (state=2)
        mark = sent.size();
        Bytes s72_focus(8, 0); s72_focus[0] = 2; s72_focus[1] = 0; s72_focus[2] = 1;
        require(session.receive(make_req(seed, 72, seq++, s72_focus)), "CMD 72 focus");
        require(has_pkt(sent, mark, 1, 72) && !has_pkt(sent, mark, 0, 29) && !has_pkt(sent, mark, 0, 24), "CMD 72 focus emits ACK 72 only");

        // Test CMD 72 retry (state=1, option=0)
        mark = sent.size();
        Bytes s72_retry(8, 0); s72_retry[0] = 1; s72_retry[1] = 0; s72_retry[2] = 1;
        require(session.receive(make_req(seed, 72, seq++, s72_retry)), "CMD 72 retry");
        require(has_pkt(sent, mark, 1, 72) && has_pkt(sent, mark, 0, 28) && has_pkt(sent, mark, 0, 29), "ACK 72 + NOTI 28 + NOTI 29");

        // Clear second run WITHOUT picking card, verify CMD 72 option=2 auto-grants free card
        mark = sent.size();
        require(session.receive(make_req(seed, 117, seq++, bc)), "CMD 117 run 2");
        require(has_pkt(sent, mark, 0, 115) && has_pkt(sent, mark, 0, 31), "NOTI 115 + NOTI 31 run 2");
        mark = sent.size();
        require(session.receive(make_req(seed, 46, seq++, Bytes(128, 0))), "CMD 46 run 2");
        require(has_pkt(sent, mark, 0, 34) && has_pkt(sent, mark, 0, 35), "NOTI 34 + NOTI 35 run 2");

        mark = sent.size();
        Bytes s72(8, 0); s72[0] = 1; s72[1] = 2; s72[2] = 1;
        require(session.receive(make_req(seed, 72, seq++, s72)), "CMD 72 exit town");
        require(has_pkt(sent, mark, 0, 14) && has_pkt(sent, mark, 1, 71) && has_pkt(sent, mark, 1, 72) &&
                has_pkt(sent, mark, 0, 3) && has_pkt(sent, mark, 0, 23) && has_pkt(sent, mark, 0, 24),
                "auto-grant NOTI 14 + ACK 71 + ACK 72 + NOTI 3 + NOTI 23 + NOTI 24");
        require(store.load_character_profile(acc, role_id).gold == gold_after_pick + expected_card_gold,
                "CMD 72 auto-granted unclaimed free card gold");

        // Re-enter and test CMD 43 retry + CMD 42 direct return to town
        mark = sent.size();
        require(session.receive(make_req(seed, 16, seq++, make_select_dungeon(dgn_id, 0))), "CMD 16 re-enter");
        mark = sent.size();
        require(session.receive(make_req(seed, 43, seq++, Bytes{})), "CMD 43 retry");
        require(has_pkt(sent, mark, 1, 43) && has_pkt(sent, mark, 0, 28) && has_pkt(sent, mark, 0, 29), "ACK 43 + NOTI 28 + NOTI 29");

        // Return to town (CMD 42 must directly emit ACK 42 + NOTI 3 + NOTI 23 + NOTI 24)
        mark = sent.size();
        require(session.receive(make_req(seed, 42, seq++, Bytes{})), "CMD 42 return town");
        require(has_pkt(sent, mark, 1, 42) && has_pkt(sent, mark, 0, 3) && has_pkt(sent, mark, 0, 23) && has_pkt(sent, mark, 0, 24),
                "ACK 42 + NOTI 3 + NOTI 23 + NOTI 24");
        require(find_pkt_plain(seed, sent, mark, 0, 3)[3] == 0, "NOTI 3 restores town state 0");

        mark = sent.size();
        require(session.receive(make_req(seed, 36, seq++, make_area_change(38u, 0u, 561, 234))), "CMD 36 town area");
        require(has_pkt(sent, mark, 1, 36) && has_pkt(sent, mark, 0, 23) && has_pkt(sent, mark, 0, 24), "ACK 36 + NOTI 23 + NOTI 24");

        // Verify level-up SP integrity (no double grant, no NOTI 37 SP wipe to 0) and fatigue blocking
        {
            auto p = store.load_character_profile(acc, role_id);
            const auto prev_lv = p.level;
            require(prev_lv >= 1 && prev_lv < 115, "valid level before exp push");
            const auto sp_before = store.load_skill_trees(acc, role_id, prev_lv)[0].sp;
            const auto expected_gain = dfo115::native_skill_catalog::sp_for_level(prev_lv + 1u);
            p.exp = dfo115::native_progression::full_thresholds_115[prev_lv - 1u] - 50ULL;
            p.fatigue_used = p.fatigue_max;
            store.save_character_profile(acc, role_id, p);

            // MirkWood (3) must be BLOCKED with error code 22 when FP == max
            mark = sent.size();
            require(session.receive(make_req(seed, 16, seq++, make_select_dungeon(dgn_id, 0))), "CMD 16 blocked at 0 FP");
            const auto ref16 = find_pkt_plain(seed, sent, mark, 1, 16);
            require(ref16.size() >= 3 && ref16[0] == 0 && gr::detail::u16le(std::span<const byte>(ref16).subspan(1, 2)) == 22u,
                    "ACK 16 fatigue refusal code 22");

            // Prologue 7115 must STILL be allowed (no_fatigue)
            mark = sent.size();
            require(session.receive(make_req(seed, 16, seq++, make_select_dungeon(7115u, 0))), "CMD 16 prologue 7115 allowed at 0 FP");
            require(find_pkt_plain(seed, sent, mark, 1, 16)[0] == 1, "7115 accepted");

            // Clear 7115 -> levels up prev_lv -> prev_lv + 1
            mark = sent.size();
            require(session.receive(make_req(seed, 46, seq++, Bytes(128, 0))), "CMD 46 level up");
            const auto n37_up = find_pkt_plain(seed, sent, mark, 0, 37);
            require(n37_up[0] == prev_lv + 1u, "NOTI 37 level incremented");
            const auto sp0_up = gr::detail::u16le(std::span<const byte>(n37_up).subspan(13, 2));
            const auto sp1_up = gr::detail::u16le(std::span<const byte>(n37_up).subspan(15, 2));
            require(sp0_up == sp_before + expected_gain && sp1_up == sp_before + expected_gain,
                    "NOTI 37 SP granted ONCE (not 0 or doubled)");
            require(has_pkt(sent, mark, 0, 2) && has_pkt(sent, mark, 0, 19) && has_pkt(sent, mark, 0, 21),
                    "level-up emits NOTI 2 + NOTI 19 + NOTI 21");

            // Subsequent kill XP must NOT wipe SP back to 0 in NOTI 37
            mark = sent.size();
            require(session.receive(make_req(seed, 39, seq++, make_death(4096u))), "CMD 39 XP preserves SP");
            const auto n37_keep = find_pkt_plain(seed, sent, mark, 0, 37);
            require(n37_keep[0] == prev_lv + 1u &&
                    gr::detail::u16le(std::span<const byte>(n37_keep).subspan(13, 2)) == sp0_up &&
                    gr::detail::u16le(std::span<const byte>(n37_keep).subspan(15, 2)) == sp1_up,
                    "subsequent NOTI 37 preserves SP");
        }

        // Unit-check exact unpadded encoder sizes against DFO.exe 2.38.8.22
        {
            require(dfo115::native_misc::encode_exit_dialog_ack().size() == 129, "enc ACK 2285 == 129B");
            require(dfo115::native_misc::encode_village_return_ack(1, 0).size() == 9, "enc ACK 1301 == 9B");
            require(dfo115::native_misc::encode_adventure_overview_mode2_ack(1, 1, 1).size() == 16, "enc ACK 1395 mode 2 == 16B");
            require(dfo115::native_misc::encode_adventure_overview_ack(1, 1, 1, 1, "DFO115", 0).size() == 63, "enc ACK 1395 mode 0 == 63B");
            require(dfo115::native_misc::encode_cmd1565_ack({}).size() == 89, "enc ACK 1565 == 89B");
            require(dfo115::native_misc::encode_adventure_collection_empty_ack().size() == 2, "enc ACK 1468 == 2B");
            require(dfo115::native_misc::encode_explorer_club_info_ack(1, 1).size() == 71, "enc ACK 375 == 71B");
            require(dfo115::native_misc::encode_mailbox_open_ack(0).size() == 4, "enc ACK 96 == 4B");
            require(dfo115::native_misc::encode_mailbox_list_empty_noti97().size() == 6, "enc NOTI 97 == 6B");
            require(dfo115::native_misc::encode_new_mail_noti99(0).size() == 2, "enc NOTI 99 == 2B");
            require(dfo115::native_misc::encode_mailbox_receive_empty_ack(0).size() == 6, "enc ACK 95 == 6B");
            require(dfo115::native_misc::encode_mailbox_attachments_empty_ack().size() == 5, "enc ACK 134 == 5B");
            require(dfo115::native_misc::encode_auction_hall_state_noti183(2).size() == 1, "enc NOTI 183 == 1B");
            require(dfo115::native_misc::encode_auction_price_info_ack(0).size() == 65, "enc ACK 182 == 65B");
            require(dfo115::native_misc::encode_auction_search_empty_ack().size() == 7, "enc ACK 186 == 7B");
            require(dfo115::native_misc::encode_auction_seller_empty_ack().size() == 3, "enc ACK 188 == 3B");
            require(dfo115::native_misc::encode_auction_bid_empty_ack().size() == 3, "enc ACK 189 == 3B");
            require(dfo115::native_misc::encode_auction_history_empty_ack().size() == 1, "enc ACK 1839 == 1B");
            require(dfo115::native_misc::encode_titlebook_progress_ack(1).size() == 11, "enc ACK 409 == 11B");
            require(dfo115::native_misc::encode_titlebook_move_refusal(1, 0, 0).size() == 11, "enc ACK 404/405 ref == 11B");
            require(dfo115::native_misc::encode_titlebook_skin_ack(1).size() == 5, "enc ACK 560 == 5B");
            require(dfo115::native_misc::encode_ranking_1498_empty_ack().size() == 137, "enc ACK 1498 == 137B");
            require(dfo115::native_misc::encode_ranking_1499_empty_ack().size() == 6, "enc ACK 1499 == 6B");
            require(dfo115::native_misc::encode_ranking_1500_empty_ack().size() == 161, "enc ACK 1500 == 161B");
            require(dfo115::native_misc::encode_pvp_channel_info_empty_ack().size() == 6, "enc ACK 195 == 6B");
            require(dfo115::native_misc::encode_social_op_ack(3).size() == 2, "enc ACK 62 == 2B");
        }

        // Verify entry sync emitted NOTI 183, NOTI 99, NOTI 1363 (decrypted payloads are block-padded)
        require(has_pkt(sent, 0, 0, 183), "entry sync emits NOTI 183 (auction open)");
        require(has_pkt(sent, 0, 0, 99), "entry sync emits NOTI 99 (new mail count)");
        require(has_pkt(sent, 0, 0, 1363), "entry sync emits NOTI 1363 (club name)");
        {
            const auto n183 = find_pkt_plain(seed, sent, 0, 0, 183);
            require(n183.size() >= 1 && n183[0] == 2, "NOTI 183 silent open = {2}");
            const auto n99 = find_pkt_plain(seed, sent, 0, 0, 99);
            require(n99.size() >= 2 && n99[0] == 0 && n99[1] == 0, "NOTI 99 zero unread");
            const auto n1363 = find_pkt_plain(seed, sent, 0, 0, 1363);
            require(n1363.size() >= 7 && gr::detail::u32le(std::span<const byte>(n1363).subspan(0, 4)) == 0u,
                    "NOTI 1363 fresh account empty club name");
        }

        // Verify Exit dialog (CMD 2285 in-world)
        mark = sent.size();
        require(session.receive(make_req(seed, 2285, seq++, {})), "CMD 2285 in-world");
        {
            const auto a2285 = find_pkt_plain(seed, sent, mark, 1, 2285);
            require(a2285.size() >= 129 && a2285[0] == 1, "ACK 2285 >= 129B with ok=1");
            for (std::size_t i = 1; i < a2285.size(); ++i) require(a2285[i] == 0, "ACK 2285 zero payload");
        }

        // Verify Village Return (CMD 1301)
        mark = sent.size();
        require(session.receive(make_req(seed, 1301, seq++, {})), "CMD 1301 return to village");
        {
            const auto a1301 = find_pkt_plain(seed, sent, mark, 1, 1301);
            require(a1301.size() >= 9 && a1301[0] == 1, "ACK 1301 >= 9B");
            require(gr::detail::u32le(std::span<const byte>(a1301).subspan(1, 4)) >= 1u, "ACK 1301 town >= 1");
        }

        // Verify Adventure Overview (CMD 1395 mode 2 & mode 0)
        {
            Bytes req2;
            u16(req2, static_cast<std::uint16_t>(role_id));
            u32(req2, 2u);
            req2.resize(16, 0);
            mark = sent.size();
            require(session.receive(make_req(seed, 1395, seq++, req2)), "CMD 1395 mode 2");
            const auto a1395_2 = find_pkt_plain(seed, sent, mark, 1, 1395);
            require(a1395_2.size() >= 16 && a1395_2[0] == 1, "ACK 1395 mode 2 size");
            require(gr::detail::u32le(std::span<const byte>(a1395_2).subspan(1, 4)) == 2u, "ACK 1395 mode 2 tag");
            require(a1395_2[5] == 1, "ACK 1395 mode 2 server_id=1");
            require(gr::detail::u32le(std::span<const byte>(a1395_2).subspan(6, 4)) == static_cast<std::uint32_t>(acc), "ACK 1395 mode 2 account");
            require(gr::detail::u16le(std::span<const byte>(a1395_2).subspan(10, 2)) == static_cast<std::uint16_t>(role_id), "ACK 1395 mode 2 actor");

            Bytes req0;
            u16(req0, static_cast<std::uint16_t>(role_id));
            u32(req0, 0u);
            req0.resize(16, 0);
            mark = sent.size();
            require(session.receive(make_req(seed, 1395, seq++, req0)), "CMD 1395 mode 0");
            const auto a1395_0 = find_pkt_plain(seed, sent, mark, 1, 1395);
            require(a1395_0.size() >= 63, "ACK 1395 mode 0 size");
            require(a1395_0[0] == 1 && a1395_0[5] == 1, "ACK 1395 mode 0 ok/server");
            require(gr::detail::u32le(std::span<const byte>(a1395_0).subspan(6, 4)) == static_cast<std::uint32_t>(acc), "ACK 1395 mode 0 account");
            require(gr::detail::u16le(std::span<const byte>(a1395_0).subspan(10, 2)) == static_cast<std::uint16_t>(role_id), "ACK 1395 mode 0 actor");
            require(gr::detail::u32le(std::span<const byte>(a1395_0).subspan(20, 4)) == dfo115::native_adventure::kAdventurerInfoBlobSize, "ACK 1395 mode 0 blob len");
            const std::size_t name_off = 24u + dfo115::native_adventure::kAdventurerInfoBlobSize;
            require(gr::detail::u32le(std::span<const byte>(a1395_0).subspan(name_off, 4)) == 0u, "ACK 1395 mode 0 fresh account empty name len");
        }

        // Verify CMD 1565 sub-query
        {
            Bytes r1565(88, 0);
            r1565[0] = 5;
            mark = sent.size();
            require(session.receive(make_req(seed, 1565, seq++, r1565)), "CMD 1565");
            const auto a1565 = find_pkt_plain(seed, sent, mark, 1, 1565);
            require(a1565.size() >= 89 && a1565[0] == 1 && a1565[1] == 5, "ACK 1565 size & echo");
            require(gr::detail::u32le(std::span<const byte>(a1565).subspan(5, 4)) == 0u, "ACK 1565 result=0");
        }

        // Verify Mailbox (96/97, 95, 134, 135)
        {
            Bytes r96(8, 0); r96[0] = 0;
            mark = sent.size();
            require(session.receive(make_req(seed, 96, seq++, r96)), "CMD 96");
            const auto a96 = find_pkt_plain(seed, sent, mark, 1, 96);
            const auto n97 = find_pkt_plain(seed, sent, mark, 0, 97);
            require(a96.size() >= 4 && a96[0] == 1 && a96[1] == 0, "ACK 96 >= 4B");
            require(n97.size() >= 6 && n97[0] == 0 && n97[1] == 0, "NOTI 97 >= 6B empty");

            mark = sent.size();
            require(session.receive(make_req(seed, 95, seq++, Bytes(8, 0))), "CMD 95");
            const auto a95 = find_pkt_plain(seed, sent, mark, 1, 95);
            require(a95.size() >= 6 && a95[0] == 1, "ACK 95 >= 6B");
            mark = sent.size();
            require(session.receive(make_req(seed, 134, seq++, Bytes(8, 0))), "CMD 134");
            const auto a134 = find_pkt_plain(seed, sent, mark, 1, 134);
            require(a134.size() >= 5 && a134[0] == 1, "ACK 134 >= 5B");
            mark = sent.size();
            require(session.receive(make_req(seed, 135, seq++, Bytes(8, 0))), "CMD 135");
            const auto a135 = find_pkt_plain(seed, sent, mark, 1, 135);
            require(a135.size() >= 3 && a135[0] == 0, "ACK 135 >= 3B refusal");
        }

        // Verify Auction (182, 186, 188, 189, 1839)
        {
            Bytes r182(16, 0);
            r182[0] = 0x34; r182[1] = 0x12;
            mark = sent.size();
            require(session.receive(make_req(seed, 182, seq++, r182)), "CMD 182");
            const auto a182 = find_pkt_plain(seed, sent, mark, 1, 182);
            require(a182.size() >= 65 && a182[0] == 1 &&
                    gr::detail::u32le(std::span<const byte>(a182).subspan(1, 4)) == 0x1234u, "ACK 182 >= 65B with item echo");

            mark = sent.size();
            require(session.receive(make_req(seed, 186, seq++, Bytes(16, 0))), "CMD 186");
            require(find_pkt_plain(seed, sent, mark, 1, 186).size() >= 7, "ACK 186 >= 7B");
            mark = sent.size();
            require(session.receive(make_req(seed, 188, seq++, Bytes(8, 0))), "CMD 188");
            require(find_pkt_plain(seed, sent, mark, 1, 188).size() >= 3, "ACK 188 >= 3B");
            mark = sent.size();
            require(session.receive(make_req(seed, 189, seq++, Bytes(8, 0))), "CMD 189");
            require(find_pkt_plain(seed, sent, mark, 1, 189).size() >= 3, "ACK 189 >= 3B");
            mark = sent.size();
            require(session.receive(make_req(seed, 1839, seq++, Bytes(8, 0))), "CMD 1839");
            const auto a1839 = find_pkt_plain(seed, sent, mark, 1, 1839);
            require(a1839.size() >= 1 && a1839[0] == 1, "ACK 1839 >= 1B");
        }

        // Verify Titlebook (409, 560), Ranking (1498, 1499, 1500), PvP/Collection/Explorer/Social (195, 1468, 375, 62)
        {
            Bytes r409(16, 0);
            r409[0] = 0x7b;
            mark = sent.size();
            require(session.receive(make_req(seed, 409, seq++, r409)), "CMD 409");
            const auto a409 = find_pkt_plain(seed, sent, mark, 1, 409);
            require(a409.size() >= 11 && a409[0] == 1 &&
                    gr::detail::u32le(std::span<const byte>(a409).subspan(1, 4)) == 0x7bu, "ACK 409 >= 11B with quest echo");

            Bytes r560(8, 0);
            r560[0] = 0x55;
            mark = sent.size();
            require(session.receive(make_req(seed, 560, seq++, r560)), "CMD 560");
            const auto a560 = find_pkt_plain(seed, sent, mark, 1, 560);
            require(a560.size() >= 5 && a560[0] == 1 && a560[1] == 0x55, "ACK 560 >= 5B");

            mark = sent.size();
            require(session.receive(make_req(seed, 1498, seq++, Bytes(8, 0))), "CMD 1498");
            require(find_pkt_plain(seed, sent, mark, 1, 1498).size() >= 137, "ACK 1498 >= 137B");
            mark = sent.size();
            require(session.receive(make_req(seed, 1499, seq++, Bytes(8, 0))), "CMD 1499");
            require(find_pkt_plain(seed, sent, mark, 1, 1499).size() >= 6, "ACK 1499 >= 6B");
            mark = sent.size();
            require(session.receive(make_req(seed, 1500, seq++, Bytes(8, 0))), "CMD 1500");
            require(find_pkt_plain(seed, sent, mark, 1, 1500).size() >= 161, "ACK 1500 >= 161B");

            mark = sent.size();
            require(session.receive(make_req(seed, 195, seq++, Bytes(8, 0))), "CMD 195");
            require(find_pkt_plain(seed, sent, mark, 1, 195).size() >= 6, "ACK 195 >= 6B");
            mark = sent.size();
            require(session.receive(make_req(seed, 1468, seq++, Bytes(8, 0))), "CMD 1468");
            require(find_pkt_plain(seed, sent, mark, 1, 1468).size() >= 2, "ACK 1468 >= 2B");
            mark = sent.size();
            require(session.receive(make_req(seed, 375, seq++, Bytes(8, 0))), "CMD 375");
            require(find_pkt_plain(seed, sent, mark, 1, 375).size() >= 71, "ACK 375 >= 71B");
            Bytes r62(8, 0); r62[0] = 3;
            mark = sent.size();
            require(session.receive(make_req(seed, 62, seq++, r62)), "CMD 62");
            const auto a62 = find_pkt_plain(seed, sent, mark, 1, 62);
            require(a62.size() >= 2 && a62[0] == 1 && a62[1] == 3, "ACK 62 >= 2B with op echo");
        }

        // Verify Character Select (CMD 7) -> pre-entry Exit dialog (CMD 2285)
        {
            mark = sent.size();
            require(session.receive(make_req(seed, 7, seq++, Bytes(8, 0))), "CMD 7 char select");
            const auto a7 = find_pkt_plain(seed, sent, mark, 1, 7);
            require(a7.size() >= 5 && a7[0] == 1, "ACK 7 >= 5B");

            mark = sent.size();
            require(session.receive(make_req(seed, 2285, seq++, {})), "CMD 2285 pre-entry");
            const auto a2285_pre = find_pkt_plain(seed, sent, mark, 1, 2285);
            require(a2285_pre.size() >= 129 && a2285_pre[0] == 1, "ACK 2285 pre-entry >= 129B");
        }

            // Verify gate-edge return nudge & CMD 15 debounce in an isolated session
        {
            store.save_native_position(acc, role_id, 38, 2, 115, 274);
            std::vector<Bytes> sent2;
            std::vector<std::string> ev2;
            ns::Scenario sc2{38, 2, 115, 274, {{32, 197, 1080, 150}}};
            sc2.skill_tree_enabled = true;
            sc2.full_systems_enabled = true;
            sc2.dungeon_return_debounce_ms = 800;
            sc2.dungeon_catalog = cat;
            if (have_qtsv) sc2.quest_catalog = qcat;

            ns::NativeSession s2(store, seed,
                [&](std::span<const byte> f) { sent2.emplace_back(f.begin(), f.end()); },
                [&](std::string_view ev) { ev2.emplace_back(ev); },
                sc2);
            std::uint16_t seq2 = 0;
            s2.start();
            require(s2.receive(make_req(seed, 1554, seq2++, precheck("dgn_tester"))), "s2 precheck");
            require(s2.receive(make_req(seed, 1, seq2++, login("dgn_tester", "local-Test-password9"))), "s2 login");
            require(s2.receive(make_req(seed, 4, seq2++, select_slot(0))), "s2 select");
            require(s2.complete_entry(), "s2 complete_entry");

            auto m2 = sent2.size();
            require(s2.receive(make_req(seed, 15, seq2++, Bytes(4, 0))), "s2 CMD 15 open");
            require(has_pkt(sent2, m2, 0, 27), "s2 NOTI 27 emitted on initial CMD 15");

            m2 = sent2.size();
            require(s2.receive(make_req(seed, 132, seq2++, Bytes{})), "s2 CMD 132 exit select");
            require(has_pkt(sent2, m2, 0, 132) && has_pkt(sent2, m2, 0, 24), "s2 NOTI 132 + NOTI 24");
            const auto pos_after = store.native_position(acc, role_id);
            require(pos_after && pos_after->town == 38 && pos_after->area == 2 && pos_after->x == 280,
                    "s2 CMD 132 nudged x from 115 to 280");

            // Immediate residual CMD 15 must be debounced (ACK 15 = {1}, NO NOTI 27)
            m2 = sent2.size();
            require(s2.receive(make_req(seed, 15, seq2++, Bytes(4, 0))), "s2 bounced CMD 15");
            const auto a15_deb = find_pkt_plain(seed, sent2, m2, 1, 15);
            require(a15_deb.size() >= 1 && a15_deb[0] == 1, "s2 debounced ACK 15 == {1}");
            require(!has_pkt(sent2, m2, 0, 27), "s2 debounced CMD 15 must NOT emit NOTI 27");
        }

        // Verify NOTI 29 team / can_pass / spo_flag / spo_index wire encoding & Thunderland map 76131
        {
            const std::array<nd::SpawnedMonster, 1> sm{{
                {4096u, 0u, 109015589u, 5u, 0u, 0u, 1u, 1u, 3u, false}
            }};
            const auto n29 = nd::encode_start_map_fresh(0, 0, 1u, 76131u, sm);
            // prefix(31) + mode(1) + map_id(4) + count(1) = 37; row size = 22
            require(n29.size() == 37 + 22 + 4, "NOTI 29 exact size with 1 monster");
            const std::size_t row = 37;
            require(n29[row + 15] == 1u, "NOTI 29 spo_flag offset +15");
            require(n29[row + 16] == 3u, "NOTI 29 spo_index offset +16");
            require(gr::detail::u32le(std::span<const byte>(n29).subspan(row + 17, 4)) == 0u, "NOTI 29 team offset +17");
            require(n29[row + 21] == 1u, "NOTI 29 can_pass offset +21");

            const auto m76131 = cat->monsters_for_map(76131u);
            if (!m76131.empty()) {
                for (const auto& mon : m76131) {
                    if (mon.template_id == 109015589u) {
                        require(mon.team == 0u && mon.can_pass == 1u, "map 76131 Seria (109015589) must be team=0 can_pass=1");
                    }
                    require(!(mon.team != 0u && mon.can_pass == 0u), "map 76131 must have no blocking hostile enemy");
                }
            }
        }

        // Verify Right-Side Quest Tracker Alarms (ACK 4 +206 & CMD 498)
        if (have_qtsv) {
            // Codec unit checks
            require(!dfo115::native_quest::decode_quest_alarms_498({}).has_value(), "CMD 498 empty rejected");
            require(!dfo115::native_quest::decode_quest_alarms_498(Bytes{5, 0, 0, 0, 0}).has_value(), "CMD 498 count>4 rejected");
            Bytes enc498{2}; u32(enc498, 2109u); u32(enc498, 2109u); enc498.resize(16, 0);
            const auto dec = dfo115::native_quest::decode_quest_alarms_498(enc498);
            require(dec && dec->size() == 1 && (*dec)[0] == 2109u, "CMD 498 dedup + trailing zero pad");

            // Re-login helper -> checks ACK 4 alarm_quests[0] at +206 + overflow*6
            auto verify_ack4_alarm = [&](std::uint32_t slot, std::uint32_t expected0) {
                std::vector<Bytes> sx;
                std::vector<std::string> evx;
                ns::NativeSession s(store, seed,
                    [&](std::span<const byte> f) { sx.emplace_back(f.begin(), f.end()); },
                    [&](std::string_view ev) { evx.emplace_back(ev); },
                    sc);
                std::uint16_t sq = 0;
                s.start();
                require(s.receive(make_req(seed, 1554, sq++, precheck("dgn_tester"))), "alarm precheck");
                require(s.receive(make_req(seed, 1, sq++, login("dgn_tester", "local-Test-password9"))), "alarm login");
                const auto mk = sx.size();
                require(s.receive(make_req(seed, 4, sq++, select_slot(slot))), "alarm select");
                const auto a4 = find_pkt_plain(seed, sx, mk, 1, 4);
                require(a4.size() >= 222, "ACK 4 includes alarm_quests");
                const auto overflow = gr::detail::u32le(std::span<const byte>(a4).subspan(202, 4));
                const std::size_t alarm_off = 206u + static_cast<std::size_t>(overflow) * 6u;
                require(a4.size() >= alarm_off + 16u, "ACK 4 alarm_quests extent");
                require(gr::detail::u32le(std::span<const byte>(a4).subspan(alarm_off, 4)) == expected0,
                        "ACK 4 alarm_quests[0] matches persisted tracker");
            };

            // Legacy role with active non-epic quest 2109 and NO saved native_quest_alarms row
            const auto role2 = store.create_role(acc, "AlarmLegacy");
            store.accept_quest(acc, role2, 2109u, 1u);
            require(!store.load_quest_alarms(acc, role2).has_value(), "legacy role has no saved alarm row");
            verify_ack4_alarm(1u, 2109u);

            // Fresh entered session s3 for role 0 (`session` returned to char select via CMD 7)
            std::vector<Bytes> sent3;
            std::vector<std::string> ev3;
            ns::NativeSession s3(store, seed,
                [&](std::span<const byte> f) { sent3.emplace_back(f.begin(), f.end()); },
                [&](std::string_view ev) { ev3.emplace_back(ev); },
                sc);
            std::uint16_t seq3 = 0;
            s3.start();
            require(s3.receive(make_req(seed, 1554, seq3++, precheck("dgn_tester"))), "s3 precheck");
            require(s3.receive(make_req(seed, 1, seq3++, login("dgn_tester", "local-Test-password9"))), "s3 login");
            require(s3.receive(make_req(seed, 4, seq3++, select_slot(0))), "s3 select");
            require(s3.complete_entry(), "s3 complete_entry");

            // Accept side quest 2109 -> auto-pinned in native_quest_alarms
            Bytes q2109{31, 0}; u16(q2109, 2109u); q2109.resize(16, 0);
            require(s3.receive(make_req(seed, 31, seq3++, q2109)), "CMD 31 accept 2109");
            const auto alarms_after_accept = store.load_quest_alarms(acc, role_id);
            require(alarms_after_accept && std::find(alarms_after_accept->begin(), alarms_after_accept->end(), 2109u) != alarms_after_accept->end(),
                    "accept non-epic 2109 auto-pins to right-side tracker");
            verify_ack4_alarm(0u, 2109u);

            // CMD 498 explicit clear (count=0) persists empty row -> ACK 4 emits 0
            Bytes clear498(16, 0);
            require(s3.receive(make_req(seed, 498, seq3++, clear498)), "CMD 498 clear");
            const auto alarms_cleared = store.load_quest_alarms(acc, role_id);
            require(alarms_cleared && alarms_cleared->empty(), "CMD 498 empty saved as explicit empty");
            verify_ack4_alarm(0u, 0u);

            // CMD 498 re-pin 2109 -> CMD 32 abandon removes it
            Bytes pin498{1}; u32(pin498, 2109u); pin498.resize(16, 0);
            require(s3.receive(make_req(seed, 498, seq3++, pin498)), "CMD 498 re-pin 2109");
            const auto alarms_repinned = store.load_quest_alarms(acc, role_id);
            require(alarms_repinned && alarms_repinned->size() == 1 && (*alarms_repinned)[0] == 2109u,
                    "CMD 498 re-pin persisted");
            Bytes ab2109{32, 0}; u16(ab2109, 2109u); ab2109.resize(16, 0);
            require(s3.receive(make_req(seed, 32, seq3++, ab2109)), "CMD 32 abandon 2109");
            const auto alarms_after_abandon = store.load_quest_alarms(acc, role_id);
            require(alarms_after_abandon && alarms_after_abandon->empty(), "CMD 32 removes abandoned quest from alarms");
        }

        std::cout << "native_dungeon_selftest OK (dungeons=" << cat->dungeon_count()
                  << ", maps=" << cat->map_count() << ")\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "native_dungeon_selftest FAIL: " << e.what() << '\n';
        return 1;
    }
}
