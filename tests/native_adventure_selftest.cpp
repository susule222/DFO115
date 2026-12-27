#include "../src/native_session.hpp"
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace na = dfo115::native_adventure;
namespace ns = dfo115::native_session;
namespace nl = dfo115::native_login;
namespace gr = dfo115::game_request;
using byte = nl::byte;
using Bytes = nl::Bytes;

namespace {
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
void put16(Bytes& p, std::uint16_t v) {
    p.push_back(static_cast<byte>(v & 0xffu));
    p.push_back(static_cast<byte>((v >> 8) & 0xffu));
}
void put32(Bytes& p, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) p.push_back(static_cast<byte>((v >> (i * 8)) & 0xffu));
}
void put_str(Bytes& p, std::string_view s) {
    put32(p, static_cast<std::uint32_t>(s.size()));
    p.insert(p.end(), s.begin(), s.end());
}
gr::Frame make_req(std::span<const byte> seed, std::uint16_t id, std::uint16_t seq, std::span<const byte> plain) {
    const auto enc = nl::crypt(seed, id, plain, true);
    const auto pad = nl::crypt(seed, id, enc, false);
    Bytes raw(13 + enc.size());
    raw[0] = 1;
    raw[1] = static_cast<byte>(id);
    raw[2] = static_cast<byte>(id >> 8);
    dfo115::game_preface::detail::put_u32le(std::span<byte>(raw).subspan(3, 4), static_cast<std::uint32_t>(raw.size()));
    raw[11] = static_cast<byte>(seq);
    raw[12] = static_cast<byte>(seq >> 8);
    Bytes chk{raw[11], raw[12]};
    chk.insert(chk.end(), pad.begin(), pad.end());
    raw[7] = dfo115::game_preface::checksum(chk);
    std::copy(enc.begin(), enc.end(), raw.begin() + 13);
    return gr::parse_frame(raw);
}
Bytes server_plain(std::span<const byte> seed, const Bytes& raw) {
    const auto id = gr::detail::u16le(std::span<const byte>(raw).subspan(1, 2));
    return nl::crypt(seed, id, std::span<const byte>(raw).subspan(16), false);
}
std::uint16_t pkt_id(const Bytes& raw) {
    return gr::detail::u16le(std::span<const byte>(raw).subspan(1, 2));
}
byte pkt_kind(const Bytes& raw) {
    return raw[0];
}
struct Captured {
    std::vector<Bytes> frames;
    std::vector<std::string> logs;
    bool has(std::uint16_t id, byte kind, std::size_t from = 0) const {
        for (std::size_t i = from; i < frames.size(); ++i) {
            if (pkt_id(frames[i]) == id && pkt_kind(frames[i]) == kind) return true;
        }
        return false;
    }
    const Bytes* last(std::uint16_t id, byte kind, std::size_t from = 0) const {
        for (std::size_t i = frames.size(); i > from; --i) {
            if (pkt_id(frames[i - 1]) == id && pkt_kind(frames[i - 1]) == kind) return &frames[i - 1];
        }
        return nullptr;
    }
};
} // namespace

int main() { try {
    // 1. Verify exact 115US (v2.38.8.22) wire struct sizes and sentinel offsets.
    {
        na::OverviewState ov{};
        ov.club_level = 7;
        ov.club_exp = 123456789ull;
        ov.optimal_clears = 12;
        ov.consecutive_days = 3;
        ov.growth_capsule_exp = 2500000ull;
        ov.growth_capsule_claimed = 4;
        ov.club_name = "TestClub";
        ov.shops[0] = {200, 15};
        ov.shops[3] = {900, 0};
        ov.shop_buys.push_back({10327304u, 3u});
        ov.collection.push_back({0, 1, 101, 0, "Hero", 115, 1, 45000});
        ov.achievements.categories.push_back({1, 2, 10});
        ov.achievements.objectives.push_back({5, 1, 2, 3, 4});
        ov.achievements.main_challenge_id = 5;
        ov.achievements.main_challenge_extra = 2;
        ov.achievements.progress_pct = 0.5f;

        const auto entry = na::encode_collection_entry(ov.collection[0]);
        require(entry.size() == 0x34u, "CollectionEntry must be 52 bytes");
        require(entry[0x00] == 0 && entry[0x01] == 1 && entry[0x2a] == 115, "CollectionEntry fields");

        const auto col_blob = na::encode_collection_blob(ov.collection);
        require(col_blob.size() == 0x157cu, "CollectionBlob must be 0x157c bytes");
        require(col_blob[0x1450] == 0 && col_blob[0x1451] == 1 && col_blob[0x1452] == 1, "CollectionBlob flag entry");

        const auto info = na::encode_adventurer_info_blob(ov);
        require(info.size() == 0x2994u, "AdventurerInfo must be 0x2994 bytes");
        require(na::detail::rd32(info, 0x0000u) == 7u, "club_level offset");
        require(na::detail::rd32(info, 0x0008u) == 123456789u, "club_exp offset");
        require(na::detail::rd32(info, 0x0048u) == 200u, "shop0 points offset");
        require(na::detail::rd32(info, 0x0048u + 3u * 8u) == 900u, "shop3 points offset");
        require(na::detail::rd32(info, 0x0070u) == 10327304u && na::detail::rd32(info, 0x0074u) == 3u, "shop buy limit offset");
        require(na::detail::rd32(info, 0x10ecu) == 0xffffffffu && na::detail::rd32(info, 0x10f0u) == 0u, "content counter sentinel -1");
        require(na::detail::rd32(info, 0x1418u + 0x04u) == 101u, "embedded CollectionBlob char_id");

        const auto noti1337 = na::encode_noti1337_level_exp(1, 7, 12345, 500000);
        require(noti1337.size() == 2 + 4 + 24 + 4, "NOTI 1337 size");
        require(na::detail::rd32(noti1337, 2) == 24u, "NOTI 1337 blob len");

        const auto trailer = na::encode_achievements_trailer(ov.achievements);
        // 4 + 12 + 4 + 20 + 4 + 2 + 4 = 50 bytes
        require(trailer.size() == 50u, "115US AchievementsTrailer must use 5-u32 objectives + f32");

        const auto ack2 = na::encode_ack1395_overview(ov, 2u);
        require(ack2.size() == 1 + 4 + 1 + 4 + 2 + 4 + 0x157cu + trailer.size(), "ACK 1395 mode 2 exact length");

        const auto ack0 = na::encode_ack1395_overview(ov, 0u);
        require(ack0[0] == 1 && na::detail::rd32(ack0, 1) == 0u, "ACK 1395 mode 0 header");
        require(ack0.size() > 0x2994u, "ACK 1395 mode 0 contains AdventurerInfo blob");

        const auto t_neg = na::encode_ack1960_server_time(-28800);
        require(t_neg.size() == 5u && t_neg[0] == 1 && na::detail::rd32(t_neg, 1) == 86400u, "ACK 1960 clamps negative time");
        const auto t_hi = na::encode_ack1960_server_time(0x90000000ll);
        require(t_hi.size() == 5u && t_hi[0] == 1 && na::detail::rd32(t_hi, 1) == 0x7fff0000u, "ACK 1960 clamps overflow time");
    }

    // 2. Verify PVF catalog loading if present.
    auto acat = std::make_shared<na::Catalog>();
    const auto lv_path = std::filesystem::path("runtime/native/adventure_levels_115us.tsv");
    const auto sh_path = std::filesystem::path("runtime/native/adventure_shop_115us.tsv");
    const auto ac_path = std::filesystem::path("runtime/native/adventure_achievements_115us.tsv");
    const auto rp_path = std::filesystem::path("runtime/native/adventure_reputations_115us.tsv");
    if (std::filesystem::is_regular_file(lv_path)) {
        require(acat->load_levels(lv_path), "load adventure_levels_115us.tsv");
        require(acat->level_count() >= 50, "at least 50 adventure levels");
    }
    if (std::filesystem::is_regular_file(sh_path)) {
        require(acat->load_shop(sh_path), "load adventure_shop_115us.tsv");
        require(acat->shop_count() >= 20, "at least 20 adventure shop items");
        require(acat->find_shop_item(0, 10327304u) != nullptr, "Honor Crystal shop item 10327304");
        require(acat->find_shop_item(3, 10316361u) != nullptr, "Adventure Coin shop item 10316361");
    }
    if (std::filesystem::is_regular_file(ac_path)) {
        require(acat->load_achievements(ac_path), "load adventure_achievements_115us.tsv");
        require(acat->achievement_count() == 707u, "exact 707 active 115US achievements");
        std::unordered_map<std::uint32_t, std::size_t> by_cat;
        for (const auto& d : acat->achievements()) by_cat[d.category_id]++;
        require(by_cat[100u] == 116u && by_cat[200u] == 55u && by_cat[300u] == 109u &&
                by_cat[400u] == 243u && by_cat[500u] == 184u,
                "exact 5-category counts 116+55+109+243+184");
    }
    if (std::filesystem::is_regular_file(rp_path)) {
        require(acat->load_reputations(rp_path), "load adventure_reputations_115us.tsv");
        require(acat->reputation_count() >= 50u, "at least 50 reputations");
        require(acat->find_reputation(2u) != nullptr && acat->find_reputation(33u) != nullptr, "reputation 2 and 33 exist");
    }

    // 3. End-to-end NativeSession test on a fresh temporary SQLite DB.
    const auto tmp = std::filesystem::temp_directory_path() / "dfo115_adventure_selftest.sqlite";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    struct Cleanup {
        std::filesystem::path p;
        ~Cleanup() { std::error_code e; std::filesystem::remove(p, e); }
    } cleanup{tmp};

    dfo::Store store(tmp);
    store.enable_native_state();
    const auto acc = store.register_account("advuser", "local-Test-password9");
    const auto role = store.create_role(acc, "AdvHero");
    auto adv_init = store.load_adventure_profile(acc);
    adv_init.growth_capsule_exp = 2500000ull; // 2 claimable capsules
    store.save_adventure_profile(acc, adv_init);

    dfo115::game_preface::Seed seed{};
    for (std::size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<byte>(i % 127 + 1);

    ns::Scenario sc{};
    sc.town = 38; sc.area = 0; sc.spawn_x = 700; sc.spawn_y = 220;
    sc.movable = {{0, 0, 2000, 1000}};
    sc.full_systems_enabled = true;
    sc.skill_tree_enabled = true;
    sc.adventure_catalog = acat;

    Captured cap;
    ns::NativeSession session(store, seed,
        [&](std::span<const byte> f) { cap.frames.emplace_back(f.begin(), f.end()); },
        [&](std::string_view l) { cap.logs.emplace_back(l); },
        sc);
    session.start();

    std::uint16_t seq = 0;
    Bytes pre; put_str(pre, "advuser"); pre.push_back(0);
    require(session.receive(make_req(seed, 1554, seq++, pre)), "precheck");
    Bytes lg; put_str(lg, "advuser"); put_str(lg, "local-Test-password9"); lg.resize(lg.size() + 28);
    require(session.receive(make_req(seed, 1, seq++, lg)), "login");

    // Character Select screen (before CMD 4):
    // 1. Request roster (CMD 8) -> NOTI 2 + NOTI 1363 with empty club name (opens UI 0xc95).
    const Bytes roster_req{255, 255, 2, 0, 0, 0, 0, 0};
    std::size_t mark = cap.frames.size();
    require(session.receive(make_req(seed, 8, seq++, roster_req)), "CMD 8 roster");
    require(cap.has(2, 0, mark), "roster NOTI 2");
    {
        const auto* n1363 = cap.last(1363, 0, mark);
        require(n1363 != nullptr, "roster NOTI 1363");
        const auto p = server_plain(seed, *n1363);
        require(p.size() >= 7u && na::detail::rd32(p, 0) == 0u, "new account club name empty");
    }

    // 2. Invalid CMD 1436 (empty & >16 bytes) -> refusal code 0x14.
    {
        mark = cap.frames.size();
        Bytes empty_nm; put_str(empty_nm, "");
        require(session.receive(make_req(seed, 1436, seq++, empty_nm)), "CMD 1436 empty");
        const auto* a = cap.last(1436, 1, mark);
        require(a != nullptr, "ACK 1436 empty refusal");
        const auto p = server_plain(seed, *a);
        require(p.size() >= 3u && p[0] == 0 && na::detail::rd16(p, 1) == 0x14u, "ACK 1436 empty code 0x14");

        mark = cap.frames.size();
        Bytes long_nm; put_str(long_nm, "ThisClubNameIsTooLong123");
        require(session.receive(make_req(seed, 1436, seq++, long_nm)), "CMD 1436 too long");
        const auto* a_long = cap.last(1436, 1, mark);
        require(a_long != nullptr, "ACK 1436 too long refusal");
        const auto pl = server_plain(seed, *a_long);
        require(pl.size() >= 3u && pl[0] == 0 && na::detail::rd16(pl, 1) == 0x14u, "ACK 1436 too long code 0x14");
    }

    // 3. Valid CMD 1436 ("SelectClub") pre-entry.
    {
        mark = cap.frames.size();
        Bytes scn; put_str(scn, "SelectClub");
        require(session.receive(make_req(seed, 1436, seq++, scn)), "CMD 1436 pre-entry");
        const auto* a = cap.last(1436, 1, mark);
        require(a != nullptr, "ACK 1436 pre-entry");
        const auto p = server_plain(seed, *a);
        require(p.size() >= 15u && p[0] == 1 && na::detail::rd32(p, 1) == 10u &&
                std::string(reinterpret_cast<const char*>(p.data() + 5), 10) == "SelectClub",
                "ACK 1436 pre-entry payload");
    }

    // 4. Create club name via CMD 1430 ("SelectClub") pre-entry -> persists, emits NOTI 1363, NO NOTI 1331.
    {
        mark = cap.frames.size();
        Bytes scn; put_str(scn, "SelectClub");
        require(session.receive(make_req(seed, 1430, seq++, scn)), "CMD 1430 pre-entry");
        const auto* a = cap.last(1430, 1, mark);
        require(a != nullptr, "ACK 1430 pre-entry");
        const auto p = server_plain(seed, *a);
        require(p.size() >= 15u && p[0] == 1 && na::detail::rd32(p, 1) == 10u &&
                std::string(reinterpret_cast<const char*>(p.data() + 5), 10) == "SelectClub",
                "ACK 1430 pre-entry payload");
        const auto* n1363 = cap.last(1363, 0, mark);
        require(n1363 != nullptr, "CMD 1430 pre-entry NOTI 1363");
        const auto np = server_plain(seed, *n1363);
        require(np.size() >= 17u && na::detail::rd32(np, 0) == 10u &&
                std::string(reinterpret_cast<const char*>(np.data() + 4), 10) == "SelectClub",
                "NOTI 1363 pre-entry SelectClub");
        require(!cap.has(1331, 0, mark), "CMD 1430 pre-entry must not emit NOTI 1331");
        require(store.load_adventure_profile(acc).club_name == "SelectClub", "pre-entry club name persisted");
    }

    // 5. Re-request roster (CMD 8) -> NOTI 1363 carries persisted "SelectClub".
    {
        mark = cap.frames.size();
        require(session.receive(make_req(seed, 8, seq++, roster_req)), "CMD 8 roster after create");
        const auto* n1363 = cap.last(1363, 0, mark);
        require(n1363 != nullptr, "roster NOTI 1363 after create");
        const auto p = server_plain(seed, *n1363);
        require(p.size() >= 17u && na::detail::rd32(p, 0) == 10u &&
                std::string(reinterpret_cast<const char*>(p.data() + 4), 10) == "SelectClub",
                "roster NOTI 1363 persisted club name");
    }

    // 6. Second account uniqueness check & duplicate refusal code 3.
    {
        const auto acc2 = store.register_account("advuser2", "local-Test-password9");
        require(store.adventure_club_name_exists("SelectClub", acc2), "club name exists for other account");
        require(!store.adventure_club_name_exists("", acc2), "empty club name never collides");
        Captured cap2;
        ns::NativeSession session2(store, seed,
            [&](std::span<const byte> f) { cap2.frames.emplace_back(f.begin(), f.end()); },
            [&](std::string_view l) { cap2.logs.emplace_back(l); },
            sc);
        session2.start();
        std::uint16_t seq2 = 0;
        Bytes pre2; put_str(pre2, "advuser2"); pre2.push_back(0);
        require(session2.receive(make_req(seed, 1554, seq2++, pre2)), "precheck2");
        Bytes lg2; put_str(lg2, "advuser2"); put_str(lg2, "local-Test-password9"); lg2.resize(lg2.size() + 28);
        require(session2.receive(make_req(seed, 1, seq2++, lg2)), "login2");
        std::size_t m2 = cap2.frames.size();
        Bytes dup; put_str(dup, "selectclub");
        require(session2.receive(make_req(seed, 1436, seq2++, dup)), "CMD 1436 duplicate");
        const auto* d1436 = cap2.last(1436, 1, m2);
        require(d1436 != nullptr, "ACK 1436 duplicate");
        const auto p1436 = server_plain(seed, *d1436);
        require(p1436.size() >= 3u && p1436[0] == 0 && na::detail::rd16(p1436, 1) == 3u, "ACK 1436 duplicate code 3");

        m2 = cap2.frames.size();
        require(session2.receive(make_req(seed, 1430, seq2++, dup)), "CMD 1430 duplicate");
        const auto* d1430 = cap2.last(1430, 1, m2);
        require(d1430 != nullptr, "ACK 1430 duplicate");
        const auto p1430 = server_plain(seed, *d1430);
        require(p1430.size() >= 3u && p1430[0] == 0 && na::detail::rd16(p1430, 1) == 3u, "ACK 1430 duplicate code 3");
    }

    // Select character + complete_entry() -> emit_entry_systems_sync must send ACK 1960 before NOTI 2168,
    // plus NOTI 1363, 1331, 1337, 2168.
    mark = cap.frames.size();
    Bytes sel; put32(sel, 0);
    require(session.receive(make_req(seed, 4, seq++, sel)), "select role");
    session.complete_entry();
    auto find_idx = [&](std::uint16_t id, byte kind) -> std::size_t {
        for (std::size_t i = mark; i < cap.frames.size(); ++i) {
            if (pkt_id(cap.frames[i]) == id && pkt_kind(cap.frames[i]) == kind) return i;
        }
        return cap.frames.size();
    };
    const auto idx_1960 = find_idx(1960, 1);
    const auto idx_2168 = find_idx(2168, 0);
    require(idx_1960 < cap.frames.size(), "entry ACK 1960");
    require(cap.has(1363, 0, mark), "entry NOTI 1363");
    require(cap.has(1331, 0, mark), "entry NOTI 1331");
    require(cap.has(1337, 0, mark), "entry NOTI 1337");
    require(idx_2168 < cap.frames.size(), "entry NOTI 2168");
    require(idx_1960 < idx_2168, "ACK 1960 must precede NOTI 2168");
    {
        const auto p1960 = server_plain(seed, cap.frames[idx_1960]);
        require(p1960.size() >= 5u && p1960[0] == 1, "entry ACK 1960 body");
        const auto ts = na::detail::rd32(p1960, 1);
        require(ts >= 86400u && ts <= 0x7fff0000u, "entry ACK 1960 ts range");
    }

    // CMD 1395 mode 2 & mode 0
    mark = cap.frames.size();
    Bytes ov2; put16(ov2, static_cast<std::uint16_t>(role)); put32(ov2, 2u);
    require(session.receive(make_req(seed, 1395, seq++, ov2)), "CMD 1395 mode 2");
    const auto* a2 = cap.last(1395, 1, mark);
    require(a2 != nullptr, "ACK 1395 mode 2 received");
    require(server_plain(seed, *a2).size() >= 1 + 4 + 1 + 4 + 2 + 4 + 0x157cu + 14u, "ACK 1395 mode 2 length");

    mark = cap.frames.size();
    Bytes ov0; put16(ov0, static_cast<std::uint16_t>(role)); put32(ov0, 0u);
    require(session.receive(make_req(seed, 1395, seq++, ov0)), "CMD 1395 mode 0");
    const auto* a0 = cap.last(1395, 1, mark);
    require(a0 != nullptr, "ACK 1395 mode 0 received");
    require(server_plain(seed, *a0).size() >= 0x2994u, "ACK 1395 mode 0 length");

    // CMD 1436 / 1431 / 1430 Club name validate, check, rename
    mark = cap.frames.size();
    Bytes cn; put_str(cn, "MyClub115");
    require(session.receive(make_req(seed, 1436, seq++, cn)), "CMD 1436");
    require(cap.last(1436, 1, mark) != nullptr, "ACK 1436");
    require(session.receive(make_req(seed, 1430, seq++, cn)), "CMD 1430");
    require(store.load_adventure_profile(acc).club_name == "MyClub115", "club name persisted");
    require(cap.has(1363, 0, mark), "rename emitted NOTI 1363");

    // CMD 1406 Explorer Club Shop buy (Honor Crystal shop 0, item 10327304, cost=1, limit=20)
    mark = cap.frames.size();
    Bytes buy; buy.push_back(0); put32(buy, 10327304u); put32(buy, 2u);
    require(session.receive(make_req(seed, 1406, seq++, buy)), "CMD 1406 buy");
    const auto* abuy = cap.last(1406, 1, mark);
    require(abuy != nullptr && server_plain(seed, *abuy)[0] == 1, "ACK 1406 ok");
    require(cap.has(1343, 0, mark), "NOTI 1343 emitted");
    require(cap.has(13, 0, mark), "NOTI 13 bag refresh emitted");
    require(store.load_adventure_profile(acc).shop_points[0] == 1998u, "Honor Crystals deducted");

    // Over-limit refusal (try buying 25 more of limit-20 item)
    mark = cap.frames.size();
    Bytes over; over.push_back(0); put32(over, 10327304u); put32(over, 25u);
    require(session.receive(make_req(seed, 1406, seq++, over)), "CMD 1406 over limit");
    const auto* aover = cap.last(1406, 1, mark);
    require(aover != nullptr && server_plain(seed, *aover)[0] == 0, "over limit refused");

    // CMD 1468 / 1469 / 1470 Character Collection query, update, clear
    mark = cap.frames.size();
    Bytes cq{0, 0};
    require(session.receive(make_req(seed, 1468, seq++, cq)), "CMD 1468");
    const auto* acq = cap.last(1468, 1, mark);
    require(acq != nullptr && server_plain(seed, *acq)[0] == 1, "ACK 1468 ok");

    mark = cap.frames.size();
    Bytes cu{0}; put32(cu, static_cast<std::uint32_t>(role)); cu.push_back(0); cu.push_back(0);
    require(session.receive(make_req(seed, 1469, seq++, cu)), "CMD 1469");
    require(cap.last(1469, 1, mark) != nullptr && !store.load_adventure_collection(acc).empty(), "collection updated");

    mark = cap.frames.size();
    Bytes cc{0, 0};
    require(session.receive(make_req(seed, 1470, seq++, cc)), "CMD 1470");
    require(store.load_adventure_collection(acc).empty(), "collection cleared");

    // CMD 1491 Growth Capsule claim (1 capsule -> 1M exp)
    mark = cap.frames.size();
    Bytes capreq{1};
    require(session.receive(make_req(seed, 1491, seq++, capreq)), "CMD 1491");
    require(cap.last(1491, 1, mark) != nullptr && server_plain(seed, *cap.last(1491, 1, mark))[0] == 1, "ACK 1491 ok");
    require(cap.has(37, 0, mark), "NOTI 37 exp granted");
    require(store.load_adventure_profile(acc).growth_capsule_exp == 1500000ull, "capsule exp deducted");
    require(store.load_adventure_profile(acc).growth_capsule_claimed == 1u, "capsule claimed incremented");

    // Full Achievement System verification (live sync, unreached refusal, mode=2 claim, mode=1 bulk claim, reward item, reputation CMD 1984).
    if (acat->achievement_count() == 707u) {
        // 1. Unreached achievement (1101003 level_up 115) refused.
        mark = cap.frames.size();
        Bytes ach_unreach; put32(ach_unreach, 2u); put32(ach_unreach, 1101003u);
        require(session.receive(make_req(seed, 1983, seq++, ach_unreach)), "CMD 1983 unreached");
        const auto* a_unr = cap.last(1983, 1, mark);
        require(a_unr != nullptr && server_plain(seed, *a_unr)[0] == 0, "unreached achievement refused");

        // 2. Locked reputation (rep 2 requires cat 100 >= 100 pts) refused.
        mark = cap.frames.size();
        Bytes rep_lock; put32(rep_lock, 2u);
        require(session.receive(make_req(seed, 1984, seq++, rep_lock)), "CMD 1984 locked");
        const auto* r_lock = cap.last(1984, 1, mark);
        require(r_lock != nullptr && server_plain(seed, *r_lock)[0] == 0, "locked reputation refused");

        // 3. Advance character to level 115, fame 56000, adventure level 40, and complete quest 21324.
        {
            auto prof = store.load_character_profile(acc, role);
            prof.level = 115;
            prof.fame = 56000;
            store.save_character_profile(acc, role, prof);
            auto adv = store.load_adventure_profile(acc);
            adv.club_level = 40;
            store.save_adventure_profile(acc, adv);
            store.accept_quest(acc, role, 21324, 0);
            store.complete_quest(acc, role, 21324);
        }

        // Trigger sync via CMD 1395 mode 2 and verify live objective progress (tier=1, value >= target).
        mark = cap.frames.size();
        Bytes ov_sync; put16(ov_sync, static_cast<std::uint16_t>(role)); put32(ov_sync, 2u);
        require(session.receive(make_req(seed, 1395, seq++, ov_sync)), "CMD 1395 mode 2 sync");
        const auto ach_rows_sync = store.load_adventure_achievements(acc);
        auto find_ach_row = [&](std::uint32_t id) -> const dfo::Store::AdventureAchievementRecord* {
            for (const auto& r : ach_rows_sync) if (r.kind != 0 && r.id == id) return &r;
            return nullptr;
        };
        const auto* r1101003 = find_ach_row(1101003u);
        const auto* r54 = find_ach_row(54u);
        const auto* r55 = find_ach_row(55u);
        const auto* r56 = find_ach_row(56u);
        const auto* r504015 = find_ach_row(504015u);
        require(r1101003 != nullptr && r1101003->tier == 1u && r1101003->value >= 115u, "1101003 synced to level 115");
        require(r54 != nullptr && r54->tier == 1u && r54->value >= 40u, "54 synced to club_level 40");
        require(r55 != nullptr && r55->tier == 1u && r55->value >= 40u, "55 synced to club_level 40");
        require(r56 != nullptr && r56->tier == 1u && r56->value >= 40u, "56 synced to club_level 40");
        require(r504015 != nullptr && r504015->tier == 1u && r504015->value >= 1u, "504015 synced to quest 21324");

        // 4. Single claim CMD 1983 (mode=2, id=54): grants item 10400028, sets tier=2 & completion ts (f4 > 0), emits NOTI 2170 & 2168.
        mark = cap.frames.size();
        Bytes cl54; put32(cl54, 2u); put32(cl54, 54u);
        require(session.receive(make_req(seed, 1983, seq++, cl54)), "CMD 1983 claim 54");
        const auto* a54 = cap.last(1983, 1, mark);
        require(a54 != nullptr && server_plain(seed, *a54)[0] == 1, "ACK 1983 claim 54 ok");
        require(cap.has(2170, 0, mark) && cap.has(2168, 0, mark), "claim 54 emits NOTI 2170 + 2168");
        {
            const auto inv = store.native_inventory(acc, role);
            const bool has_rew = std::any_of(inv.begin(), inv.end(), [](const auto& it) { return it.template_id == 10400028u; });
            require(has_rew, "claim 54 granted reward item 10400028");
            // Check persisted completion timestamp (stored f3 -> wire f4)
            const auto after54 = store.load_adventure_achievements(acc);
            bool found54 = false;
            for (const auto& r : after54) {
                if (r.kind != 0 && r.id == 54u) {
                    require(r.tier == 2u && r.f3 > 0u, "54 tier=2 and completion timestamp set");
                    found54 = true;
                }
            }
            require(found54, "54 persisted after claim");
        }
        // Double claim of 54 refused.
        mark = cap.frames.size();
        require(session.receive(make_req(seed, 1983, seq++, cl54)), "CMD 1983 double claim 54");
        const auto* a54_dup = cap.last(1983, 1, mark);
        require(a54_dup != nullptr && server_plain(seed, *a54_dup)[0] == 0, "double claim 54 refused");

        // 5. Bulk category claim CMD 1983 (mode=1, target_id=100): claims 55, 56, 1101002, 1101003, 1101019, 1101053, 1101070 -> cat 100 >= 210 pts.
        mark = cap.frames.size();
        Bytes cl_cat100; put32(cl_cat100, 1u); put32(cl_cat100, 100u);
        require(session.receive(make_req(seed, 1983, seq++, cl_cat100)), "CMD 1983 bulk cat 100");
        const auto* ac100 = cap.last(1983, 1, mark);
        require(ac100 != nullptr && server_plain(seed, *ac100)[0] == 1, "ACK 1983 bulk cat 100 ok");
        {
            const auto after_bulk = store.load_adventure_achievements(acc);
            std::uint32_t cat100_pts = 0, total_pts = 0;
            for (const auto& r : after_bulk) {
                if (r.kind == 0 && r.id == 100u) cat100_pts = r.value;
                if (r.kind == 0 && r.id == 1u) total_pts = r.value;
            }
            require(cat100_pts >= 210u && total_pts == cat100_pts, "bulk claim summed cat 100 points");
        }
        // Second bulk claim of cat 100 refused (nothing left claimable).
        mark = cap.frames.size();
        require(session.receive(make_req(seed, 1983, seq++, cl_cat100)), "CMD 1983 bulk cat 100 repeat");
        const auto* ac100_dup = cap.last(1983, 1, mark);
        require(ac100_dup != nullptr && server_plain(seed, *ac100_dup)[0] == 0, "repeat bulk claim refused");

        // 6. Reputation CMD 1984 (rep 2 now unlocked by cat 100 >= 100 pts) -> writes main_challenge_extra (+0x9c).
        mark = cap.frames.size();
        Bytes rep2; put32(rep2, 2u);
        require(session.receive(make_req(seed, 1984, seq++, rep2)), "CMD 1984 rep 2");
        const auto* a_rep2 = cap.last(1984, 1, mark);
        require(a_rep2 != nullptr && server_plain(seed, *a_rep2)[0] == 1 && na::detail::rd32(server_plain(seed, *a_rep2), 1) == 2u,
                "ACK 1984 rep 2 ok");
        require(store.load_adventure_profile(acc).main_challenge_extra == 2, "rep 2 persisted in main_challenge_extra");
        require(cap.has(2168, 0, mark), "CMD 1984 emits NOTI 2168");
        {
            const auto* n2168 = cap.last(2168, 0, mark);
            const auto p2168 = server_plain(seed, *n2168);
            require(p2168.size() >= 18u, "NOTI 2168 minimum size");
            const std::size_t cat_cnt = na::detail::rd32(p2168, 0);
            const std::size_t obj_off = 4u + cat_cnt * 12u;
            require(p2168.size() >= obj_off + 4u, "NOTI 2168 obj_cnt bounds");
            const std::size_t obj_cnt = na::detail::rd32(p2168, obj_off);
            const std::size_t tr = obj_off + 4u + obj_cnt * 20u;
            require(p2168.size() >= tr + 10u, "NOTI 2168 trailer bounds");
            const auto wire_rep = na::detail::rd16(p2168, tr + 4u);
            float wire_pct = 0.0f;
            std::memcpy(&wire_pct, p2168.data() + tr + 6u, sizeof(float));
            require(wire_rep == 2u, "NOTI 2168 trailer carries reputation_id=2");
            require(wire_pct > 0.0f && wire_pct <= 100.0f, "NOTI 2168 rank_pct populated");
        }
        // Claim 504015 -> unlocks rep 33 -> equip rep 33 -> clear rep 0.
        Bytes cl504015; put32(cl504015, 2u); put32(cl504015, 504015u);
        require(session.receive(make_req(seed, 1983, seq++, cl504015)), "CMD 1983 claim 504015");
        Bytes rep33; put32(rep33, 33u);
        mark = cap.frames.size();
        require(session.receive(make_req(seed, 1984, seq++, rep33)), "CMD 1984 rep 33");
        require(cap.last(1984, 1, mark) != nullptr && server_plain(seed, *cap.last(1984, 1, mark))[0] == 1 &&
                store.load_adventure_profile(acc).main_challenge_extra == 33, "rep 33 unlocked and equipped");
        Bytes rep0; put32(rep0, 0u);
        require(session.receive(make_req(seed, 1984, seq++, rep0)), "CMD 1984 clear rep");
        require(store.load_adventure_profile(acc).main_challenge_extra == 0, "rep cleared to 0");
    }

    // CMD 1719 / 1811 Squad save & query
    mark = cap.frames.size();
    Bytes sq(16, 0xaa);
    require(session.receive(make_req(seed, 1719, seq++, sq)), "CMD 1719");
    require(cap.has(1880, 0, mark) && cap.has(1881, 0, mark), "Squad NOTI 1880/1881");
    require(!store.load_adventure_profile(acc).squad_blob_hex.empty(), "squad persisted");
    require(session.receive(make_req(seed, 1811, seq++, Bytes{0, 0})), "CMD 1811");

    // CMD 1960 server time query
    mark = cap.frames.size();
    require(session.receive(make_req(seed, 1960, seq++, Bytes{})), "CMD 1960");
    {
        const auto* a1960 = cap.last(1960, 1, mark);
        require(a1960 != nullptr, "ACK 1960 response");
        const auto p = server_plain(seed, *a1960);
        require(p.size() >= 5u && p[0] == 1 && na::detail::rd32(p, 1) >= 86400u && na::detail::rd32(p, 1) <= 0x7fff0000u, "CMD 1960 ACK valid ts");
    }

    // CMD 782 / 783 / 2139 / 1726 / 1875 / 1721 / 1876 / 375
    require(session.receive(make_req(seed, 782, seq++, Bytes{0})), "CMD 782");
    Bytes wk{0, 50, 51, 54, 63, 62, 59, 58, 57, 61, 60};
    require(session.receive(make_req(seed, 783, seq++, wk)), "CMD 783");
    require(store.load_adventure_profile(acc).weekly_config_hex.size() == 20, "weekly config persisted");
    require(session.receive(make_req(seed, 2139, seq++, Bytes(26, 0))), "CMD 2139");
    require(session.receive(make_req(seed, 1726, seq++, Bytes{0})), "CMD 1726");
    require(session.receive(make_req(seed, 1875, seq++, Bytes{0})), "CMD 1875");
    require(session.receive(make_req(seed, 1721, seq++, Bytes{0})), "CMD 1721");
    require(session.receive(make_req(seed, 1876, seq++, Bytes{0})), "CMD 1876");
    Bytes q375; put16(q375, static_cast<std::uint16_t>(role));
    require(session.receive(make_req(seed, 375, seq++, q375)), "CMD 375");
    require(!session.closed(), "session stayed open throughout all Explorer Club commands");

    std::cout << "native_adventure_selftest PASS (levels=" << acat->level_count()
              << ", shop=" << acat->shop_count()
              << ", ach=" << acat->achievement_count()
              << ", rep=" << acat->reputation_count() << ")\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
}
