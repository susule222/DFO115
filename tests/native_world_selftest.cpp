#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include "native_session.hpp"

namespace ns = dfo115::native_session;
namespace nl = dfo115::native_login;
namespace gr = dfo115::game_request;
using Bytes = nl::Bytes;
using byte = nl::byte;

static void require(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
static void put16(Bytes& p, std::uint16_t v) { p.push_back(static_cast<byte>(v)); p.push_back(static_cast<byte>(v >> 8)); }
static void put32(Bytes& p, std::uint32_t v) { for (unsigned i = 0; i < 4; ++i) p.push_back(static_cast<byte>(v >> (8 * i))); }
static void put_str(Bytes& p, std::string_view s) { put32(p, static_cast<std::uint32_t>(s.size())); p.insert(p.end(), s.begin(), s.end()); }

static gr::Frame make_req(std::span<const byte> seed, std::uint16_t id, std::uint16_t seq, std::span<const byte> plain) {
    const auto encrypted = nl::crypt(seed, id, plain, true);
    const auto padded = nl::crypt(seed, id, encrypted, false);
    Bytes raw(13 + encrypted.size());
    raw[0] = 1; raw[1] = static_cast<byte>(id); raw[2] = static_cast<byte>(id >> 8);
    dfo115::game_preface::detail::put_u32le(std::span<byte>(raw).subspan(3, 4), static_cast<std::uint32_t>(raw.size()));
    raw[11] = static_cast<byte>(seq); raw[12] = static_cast<byte>(seq >> 8);
    Bytes check{raw[11], raw[12]};
    check.insert(check.end(), padded.begin(), padded.end());
    raw[7] = dfo115::game_preface::checksum(check);
    std::copy(encrypted.begin(), encrypted.end(), raw.begin() + 13);
    return gr::parse_frame(raw);
}

static std::uint16_t pkt_id(const Bytes& raw) {
    return gr::detail::u16le(std::span<const byte>(raw).subspan(1, 2));
}
static Bytes srv_plain(std::span<const byte> seed, const Bytes& raw) {
    return nl::crypt(seed, pkt_id(raw), std::span<const byte>(raw).subspan(16), false);
}

static Bytes area_change_body(std::uint32_t town, std::uint32_t area, std::uint16_t x, std::uint16_t y,
                              byte flag, std::uint32_t prev_town, std::uint16_t prev_area, byte t0 = 0, byte t1 = 0) {
    Bytes p;
    put32(p, town); put32(p, area); put16(p, x); put16(p, y);
    p.push_back(flag); put32(p, prev_town); put16(p, prev_area);
    p.push_back(t0); p.push_back(t1);
    while (p.size() % 8 != 0) p.push_back(0);
    return p;
}

static Bytes move_body(std::uint16_t x, std::uint16_t y) {
    Bytes p; put16(p, x); put16(p, y); p.push_back(5); put16(p, 100); p.push_back(0); return p;
}

int main() {
    try {
    namespace nw = dfo115::native_world;
    const auto* elven = nw::find_area(38, 0);
    const auto* seria = nw::find_area(38, 1);
    const auto* agit = nw::find_area(8, 0);
    require(elven && seria && agit && seria->is_seria_room && !elven->is_seria_room, "core areas");
    require(nw::seria_warp_target(39).has_value() && nw::seria_warp_target(156).has_value(), "warp table");
    const auto clamped = nw::clamp_to_area(38, 1, 0, 0);
    require(nw::in_walkable(*seria, clamped.x, clamped.y), "clamp walkable");

    const auto tmp = std::filesystem::temp_directory_path() / "dfo115_world_selftest.sqlite";
    const auto qtsv = std::filesystem::temp_directory_path() / "dfo115_world_selftest_quests.tsv";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    std::filesystem::remove(qtsv, ec);
    {
        std::ofstream qf(qtsv, std::ios::trunc);
        qf << "Q\t3145\t[epic]\t[meet npc]\t0\t1\t100\t0\t500\t1000\t[all]\t\t\t1000:10\n";
        qf << "Q\t3146\t[epic]\t[meet npc]\t0\t1\t100\t0\t1200\t2000\t[all]\t3145\t\t\n";
    }
    auto qcat = std::make_shared<dfo115::native_quest::Catalog>();
    require(qcat->load_from_file(qtsv), "quest catalog loaded");

    dfo115::game_preface::Seed seed{};
    for (std::size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<byte>(i % 127 + 1);

    // Session 1: Login -> Enter Seria's Room -> Quest -> Guild + Buff -> Leave -> Relogin in Seria's Room
    {
        dfo::Store store(tmp);
        store.enable_native_state();
        const auto acc = store.register_account("worlduser", "WorldPass123!");
        const auto rid = store.create_role(acc, "WorldSlayer");
        store.save_native_position(acc, rid, 38, 0, 585, 220);

        std::vector<Bytes> sent;
        std::vector<std::string> logs;
        ns::Scenario sc{38, 0, 561, 234, {{10, 196, 2670, 142}, {571, 172, 210, 80}}};
        sc.skill_tree_enabled = true;
        sc.full_systems_enabled = true;
        sc.quest_catalog = qcat;
        sc.validate();

        ns::NativeSession s(store, seed,
            [&](std::span<const byte> raw) { sent.emplace_back(raw.begin(), raw.end()); },
            [&](std::string_view j) { logs.emplace_back(j); },
            sc);
        s.start();
        std::uint16_t seq = 0;
        auto cmd = [&](std::uint16_t id, std::span<const byte> body) {
            require(s.receive(make_req(seed, id, seq++, body)), "session alive");
        };
        auto has_pkt = [&](std::size_t from, std::uint16_t id, byte kind) {
            for (std::size_t i = from; i < sent.size(); ++i) {
                if (pkt_id(sent[i]) == id && sent[i][0] == kind) return true;
            }
            return false;
        };

        Bytes pre; put_str(pre, "worlduser"); pre.push_back(0);
        cmd(1554, pre);
        Bytes logp; put_str(logp, "worlduser"); put_str(logp, "WorldPass123!"); logp.resize(logp.size() + 28);
        cmd(1, logp);
        require(s.authenticated(), "auth");

        Bytes sel(16, 0);
        cmd(4, sel);
        s.complete_entry();
        require(has_pkt(0, 342, 0) && has_pkt(0, 21, 0) && has_pkt(0, 205, 0) && has_pkt(0, 345, 0), "entry sync notis");
        bool saw_fame = false;
        for (const auto& f : sent) {
            if (pkt_id(f) == 2 && f[0] == 0) {
                const auto pl = srv_plain(seed, f);
                if (pl.size() >= 5 + 132 && pl[0] == 0) {
                    const auto fame_val = gr::detail::u32le(std::span<const byte>(pl).subspan(5 + 0x80, 4));
                    saw_fame = (fame_val > 0);
                }
            }
        }
        require(saw_fame, "actor_basic encodes nonzero fame at +0x80");

        // Accept quest 3145 (Visit Seria's Room)
        std::size_t mark = sent.size();
        Bytes q31; put16(q31, 31); put16(q31, 3145);
        cmd(31, q31);
        require(has_pkt(mark, 31, 1) && has_pkt(mark, 291, 0) && has_pkt(mark, 21, 0), "quest 3145 accepted");
        {
            const auto qinit = store.load_quests(acc, rid);
            require(qinit.size() == 1 && qinit[0].progress == 1, "quest 3145 initial remaining == 1");
        }

        // Enter Seria's Room (38/0 -> 38/1)
        mark = sent.size();
        cmd(36, area_change_body(38, 1, 559, 230, 0, 38, 0));
        require(has_pkt(mark, 36, 1) && has_pkt(mark, 23, 0) && has_pkt(mark, 24, 0), "entered seria room");
        auto pos = store.native_position(acc, rid);
        require(pos && pos->town == 38 && pos->area == 1, "pos persisted in seria room");
        Bytes q33; put16(q33, 33); put16(q33, 3145);
        cmd(33, q33);
        auto qs = store.load_quests(acc, rid);
        require(qs.size() == 1 && qs[0].progress == 0, "quest settled via CMD 33");

        // Move inside Seria's Room
        cmd(35, move_body(500, 240));
        pos = store.native_position(acc, rid);
        require(pos && pos->x == 500 && pos->y == 240, "move inside seria room persisted");

        // Submit quest 3145 (grants 500 EXP + gold + 10 strawberries)
        mark = sent.size();
        Bytes q34; put16(q34, 34); put16(q34, 3145); put16(q34, 0xffff); put16(q34, 1);
        cmd(34, q34);
        require(has_pkt(mark, 34, 1) && has_pkt(mark, 342, 0) && has_pkt(mark, 13, 0), "quest 3145 finished");
        require(store.load_character_profile(acc, rid).exp == 500, "exp from quest 3145");
        // Accept, settle & submit quest 3146 (1200 EXP -> total 1700 >= 1000 => Lv 2!)
        Bytes q31b; put16(q31b, 31); put16(q31b, 3146);
        cmd(31, q31b);
        Bytes q33b; put16(q33b, 33); put16(q33b, 3146);
        cmd(33, q33b);
        Bytes q34b; put16(q34b, 34); put16(q34b, 3146); put16(q34b, 0xffff); put16(q34b, 1);
        cmd(34, q34b);
        require(store.load_character_profile(acc, rid).level >= 2, "level up from quest 3146");

        // Create guild & activate guild buff
        mark = sent.size();
        Bytes g68; put_str(g68, "SeriaClub");
        cmd(68, g68);
        require(has_pkt(mark, 68, 1) && has_pkt(mark, 70, 0), "guild created");

        mark = sent.size();
        Bytes g753; g753.push_back(1); put32(g753, 55);
        cmd(753, g753);
        require(has_pkt(mark, 753, 1) && has_pkt(mark, 473, 0) && has_pkt(mark, 70, 0), "guild buff activated");

        // Ask Seria return town (CMD 1418)
        mark = sent.size();
        cmd(1418, {});
        require(has_pkt(mark, 1418, 1), "ack 1418 emitted");
        bool saw_38 = false;
        for (std::size_t i = mark; i < sent.size(); ++i) {
            if (pkt_id(sent[i]) == 1418) {
                const auto pl = srv_plain(seed, sent[i]);
                saw_38 = (pl.size() >= 5 && pl[0] == 1 && pl[1] == 38);
            }
        }
        require(saw_38, "ack 1418 returned town 38");

        // Exit Seria's Room -> back to 38/0 saved (585, 220)
        cmd(36, area_change_body(38, 0, 746, 157, 5, 38, 1, 0, 0));
        pos = store.native_position(acc, rid);
        require(pos && pos->town == 38 && pos->area == 0 && pos->x == 585 && pos->y == 220, "returned to saved origin");

        // Re-enter Seria's Room so Session 2 tests relogin directly into 38/1
        cmd(36, area_change_body(38, 1, 559, 230, 0, 38, 0));
    }

    // Session 2: Relogin directly while saved in Seria's Room (38/1)
    {
        dfo::Store store(tmp);
        store.enable_native_state();
        std::vector<Bytes> sent;
        ns::Scenario sc{38, 0, 561, 234, {{10, 196, 2670, 142}}};
        sc.skill_tree_enabled = true;
        sc.full_systems_enabled = true;
        sc.quest_catalog = qcat;
        sc.validate();
        ns::NativeSession s(store, seed,
            [&](std::span<const byte> raw) { sent.emplace_back(raw.begin(), raw.end()); },
            [&](std::string_view) {},
            sc);
        s.start();
        Bytes pre; put_str(pre, "worlduser"); pre.push_back(0);
        require(s.receive(make_req(seed, 1554, 0, pre)), "relogin pre");
        Bytes logp; put_str(logp, "worlduser"); put_str(logp, "WorldPass123!"); logp.resize(logp.size() + 28);
        require(s.receive(make_req(seed, 1, 1, logp)), "relogin auth");
        Bytes sel(16, 0);
        require(s.receive(make_req(seed, 4, 2, sel)), "relogin select inside seria room");
        require(s.position() && s.position()->town == 38 && s.position()->area == 1, "relogin kept 38/1");
    }

    std::filesystem::remove(tmp, ec);
    std::filesystem::remove(qtsv, ec);
    std::cout << "native_world_selftest OK\n";
    return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
