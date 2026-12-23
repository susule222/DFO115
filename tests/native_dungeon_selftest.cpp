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
    if (plain.empty() && (id == 475 || id == 132 || id == 42 || id == 69 || id == 70)) {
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

            const auto n34 = nd::encode_play_result_notice(7u, 0, 3, 12345u, 11111u, true, true);
            require(n34.size() == 31 && n34[0] == 0 && n34[6] == 3 && n34[7] == 1 && n34[8] == 1, "NOTI 34 size & header");
            require(gr::detail::u16le(std::span<const byte>(n34).subspan(9, 2)) == 7u, "NOTI 34 actor");
            require(gr::detail::u32le(std::span<const byte>(n34).subspan(1, 4)) == 12345u, "NOTI 34 elapsed");
            require(gr::detail::u32le(std::span<const byte>(n34).subspan(11, 4)) == 11111u, "NOTI 34 best");
            require(gr::detail::u32le(std::span<const byte>(n34).subspan(15, 4)) == 0u, "NOTI 34 improved flag");
            require(gr::detail::u32le(std::span<const byte>(n34).subspan(27, 4)) == 0xffffffffu, "NOTI 34 tail sentinel");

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
            Bytes pr_in(128, 0); pr_in[3] = 1; pr_in[4] = 5; pr_in[10] = 7;
            const auto pr_dec = nd::decode_play_result(pr_in);
            require(pr_dec && pr_dec->parsed_solo && pr_dec->actor == 5 && pr_dec->rank_point == 7, "decode CMD 46 solo");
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
        Bytes pr46(128, 0); pr46[3] = 1; pr46[4] = static_cast<byte>(role_id); pr46[10] = 4;
        require(session.receive(make_req(seed, 46, seq++, pr46)), "CMD 46 result");
        require(has_pkt(sent, mark, 0, 34) && has_pkt(sent, mark, 0, 37) && has_pkt(sent, mark, 0, 35) && has_pkt(sent, mark, 0, 5),
                "NOTI 34 + NOTI 37 + NOTI 35 + NOTI 5");
        const auto n34_live = find_pkt_plain(seed, sent, mark, 0, 34);
        require(n34_live.size() >= 31 && n34_live[6] == 4 && n34_live[7] == 1, "NOTI 34 live rank & all_clear");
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

        std::cout << "native_dungeon_selftest OK (dungeons=" << cat->dungeon_count()
                  << ", maps=" << cat->map_count() << ")\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "native_dungeon_selftest FAIL: " << e.what() << '\n';
        return 1;
    }
}
