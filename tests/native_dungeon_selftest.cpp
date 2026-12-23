#include "../src/native_session.hpp"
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
    if (id == 475) {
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
        ns::Scenario sc{38, 0, 561, 234, {{10, 196, 2670, 142}}};
        sc.skill_tree_enabled = true;
        sc.full_systems_enabled = true;
        sc.dungeon_catalog = cat;

        ns::NativeSession session(store, seed,
            [&](std::span<const byte> f) { sent.emplace_back(f.begin(), f.end()); },
            [&](std::string_view) {},
            sc);

        std::uint16_t seq = 0;
        session.start();
        require(session.receive(make_req(seed, 1554, seq++, precheck("dgn_tester"))), "precheck");
        require(session.receive(make_req(seed, 1, seq++, login("dgn_tester", "local-Test-password9"))), "login");
        require(session.receive(make_req(seed, 4, seq++, select_slot(0))), "select");
        const auto mark_entry = sent.size();
        require(session.complete_entry(), "complete_entry");
        require(has_pkt(sent, mark_entry, 0, 5), "NOTI 5 emitted on entry");

        // Gate open -> Close (CMD 17)
        auto mark = sent.size();
        require(session.receive(make_req(seed, 15, seq++, Bytes(4, 0))), "CMD 15 open 1");
        require(has_pkt(sent, mark, 0, 5) && has_pkt(sent, mark, 1, 15) && has_pkt(sent, mark, 0, 27), "NOTI 5 + ACK 15 + NOTI 27");

        mark = sent.size();
        require(session.receive(make_req(seed, 17, seq++, Bytes{})), "CMD 17 exit select");
        require(has_pkt(sent, mark, 1, 17) && has_pkt(sent, mark, 0, 132), "ACK 17 + NOTI 132");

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

        // Load start room (CMD 37)
        mark = sent.size();
        require(session.receive(make_req(seed, 37, seq++, Bytes(16, 0))), "CMD 37 load start");
        require(has_pkt(sent, mark, 1, 37) && has_pkt(sent, mark, 0, 30) && has_pkt(sent, mark, 0, 3), "ACK 37 + NOTI 30 + NOTI 3");
        const auto st_in = find_pkt_plain(seed, sent, mark, 0, 3);
        require(st_in[3] == 4, "NOTI 3 enters dungeon state 4");

        // Kill first monster in start room if any
        if (!cat->monsters_for_map(start_room->map_id).empty()) {
            mark = sent.size();
            require(session.receive(make_req(seed, 39, seq++, make_death(4096u))), "CMD 39 kill 4096");
            require(has_pkt(sent, mark, 1, 39) && has_pkt(sent, mark, 0, 38) && has_pkt(sent, mark, 0, 37), "ACK 39 + NOTI 38 + NOTI 37");
        }

        // Move to next room (CMD 45 fresh)
        mark = sent.size();
        require(session.receive(make_req(seed, 45, seq++, make_move_map(next_room->x, next_room->y))), "CMD 45 next room");
        require(has_pkt(sent, mark, 1, 45) && has_pkt(sent, mark, 0, 29), "ACK 45 + NOTI 29");
        require(find_pkt_plain(seed, sent, mark, 0, 29)[31] == 1, "next room fresh");

        mark = sent.size();
        require(session.receive(make_req(seed, 37, seq++, Bytes(16, 0))), "CMD 37 load next");
        require(has_pkt(sent, mark, 1, 37) && has_pkt(sent, mark, 0, 30), "ACK 37 + NOTI 30");

        // Backtrack to start room (CMD 45 revisit)
        mark = sent.size();
        require(session.receive(make_req(seed, 45, seq++, make_move_map(start_room->x, start_room->y))), "CMD 45 revisit start");
        require(has_pkt(sent, mark, 1, 45) && has_pkt(sent, mark, 0, 29), "ACK 45 + NOTI 29 revisit");
        require(find_pkt_plain(seed, sent, mark, 0, 29)[31] == 0, "revisit room has mode=0");

        mark = sent.size();
        require(session.receive(make_req(seed, 37, seq++, Bytes(16, 0))), "CMD 37 load revisit");
        require(has_pkt(sent, mark, 1, 37) && has_pkt(sent, mark, 0, 30), "revisit load ok");

        // Clear flow: CMD 475 -> CMD 46 -> CMD 42 -> CMD 36
        mark = sent.size();
        require(session.receive(make_req(seed, 475, seq++, Bytes{})), "CMD 475 clear enable");
        require(has_pkt(sent, mark, 0, 31), "NOTI 31");

        mark = sent.size();
        require(session.receive(make_req(seed, 46, seq++, Bytes(128, 0))), "CMD 46 result");
        require(has_pkt(sent, mark, 0, 37) && has_pkt(sent, mark, 0, 5), "NOTI 37 + NOTI 5 clear update");

        // Test CMD 43 retry before returning to town
        mark = sent.size();
        require(session.receive(make_req(seed, 43, seq++, Bytes{})), "CMD 43 retry");
        require(has_pkt(sent, mark, 1, 43) && has_pkt(sent, mark, 0, 28) && has_pkt(sent, mark, 0, 29), "ACK 43 + NOTI 28 + NOTI 29");

        // Return to town (CMD 42 -> CMD 36)
        mark = sent.size();
        require(session.receive(make_req(seed, 42, seq++, Bytes{})), "CMD 42 return town");
        require(has_pkt(sent, mark, 1, 42) && has_pkt(sent, mark, 0, 3), "ACK 42 + NOTI 3");
        require(find_pkt_plain(seed, sent, mark, 0, 3)[3] == 0, "NOTI 3 restores town state 0");

        mark = sent.size();
        require(session.receive(make_req(seed, 36, seq++, make_area_change(38u, 0u, 561, 234))), "CMD 36 town area");
        require(has_pkt(sent, mark, 1, 36) && has_pkt(sent, mark, 0, 23) && has_pkt(sent, mark, 0, 24), "ACK 36 + NOTI 23 + NOTI 24");

        std::cout << "native_dungeon_selftest OK (dungeons=" << cat->dungeon_count()
                  << ", maps=" << cat->map_count() << ")\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "native_dungeon_selftest FAIL: " << e.what() << '\n';
        return 1;
    }
}
