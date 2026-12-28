#include "../src/native_session.hpp"
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace ns = dfo115::native_session;
namespace nl = dfo115::native_login;
namespace gr = dfo115::game_request;
namespace nc = dfo115::native_creature;
namespace na = dfo115::native_adventure;
namespace ni = dfo115::native_item;
using Bytes = nl::Bytes;
using byte = nl::byte;

namespace {
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
void put16(Bytes& p, std::uint16_t v) {
    p.push_back(static_cast<byte>(v));
    p.push_back(static_cast<byte>(v >> 8));
}
void put32(Bytes& p, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p.push_back(static_cast<byte>(v >> (8 * i)));
}
void put_str(Bytes& p, std::string_view s) {
    put32(p, static_cast<std::uint32_t>(s.size()));
    p.insert(p.end(), s.begin(), s.end());
}
std::uint16_t get16(std::span<const byte> p, std::size_t at) {
    return gr::detail::u16le(p.subspan(at, 2));
}
std::uint32_t get32(std::span<const byte> p, std::size_t at) {
    return gr::detail::u32le(p.subspan(at, 4));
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
std::uint16_t pkt_id(const Bytes& raw) {
    return gr::detail::u16le(std::span<const byte>(raw).subspan(1, 2));
}
Bytes pkt_plain(std::span<const byte> seed, const Bytes& raw) {
    return nl::crypt(seed, pkt_id(raw), std::span<const byte>(raw).subspan(16), false);
}
Bytes build_cmd19(byte src_sp, std::uint16_t src_slot, std::uint32_t src_tpl, std::uint32_t count,
                  byte dst_sp, std::uint16_t dst_slot, std::uint32_t dst_tpl) {
    Bytes p;
    p.push_back(src_sp);
    put16(p, src_slot);
    put32(p, src_tpl);
    put32(p, count);
    p.push_back(dst_sp);
    put16(p, dst_slot);
    put32(p, dst_tpl);
    put32(p, 0u);
    put32(p, 0xffffffffu);
    p.push_back(0); p.push_back(0); p.push_back(0);
    return p;
}
Bytes build_cmd44(byte space, std::uint16_t slot, std::uint32_t tpl) {
    Bytes p;
    put16(p, slot);
    p.push_back(space);
    put32(p, 0u);
    put32(p, tpl);
    put32(p, 0u);
    return p;
}

struct Captured {
    std::vector<Bytes> frames;
    std::vector<std::string> logs;
    void clear() { frames.clear(); logs.clear(); }
    const Bytes* find_last(std::uint16_t id, byte kind = 255) const {
        for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
            if (pkt_id(*it) == id && (kind == 255 || (*it)[0] == kind)) return &*it;
        }
        return nullptr;
    }
    std::vector<Bytes> find_all(std::uint16_t id, byte kind = 255) const {
        std::vector<Bytes> out;
        for (const auto& f : frames) {
            if (pkt_id(f) == id && (kind == 255 || f[0] == kind)) out.push_back(f);
        }
        return out;
    }
};

void login_and_enter(ns::NativeSession& s, std::span<const byte> seed, std::uint16_t& seq,
                     std::string_view user, std::string_view pass) {
    auto send_cmd = [&](std::uint16_t id, std::span<const byte> body) {
        require(s.receive(make_req(seed, id, seq++, body)), "login stays open");
    };
    s.start();
    { Bytes p; put_str(p, user); p.push_back(0); send_cmd(1554, p); }
    { Bytes p; put_str(p, user); put_str(p, pass); p.resize(p.size() + 28); send_cmd(1, p); }
    { Bytes p; put32(p, 0); send_cmd(4, p); }
    require(s.entry_sent(), "entered town");
    s.complete_entry();
}

void test_wire_and_catalog() {
    // 1. Creature wire codecs
    const std::array<dfo115::native_inventory::OrdinaryItem, 1> crs{{{1u, 63000u, 100u, 0u}}};
    const auto n13 = nc::encode_noti13_creature_bag(crs);
    require(n13.size() == 5 + 181 && n13[0] == 7u && get16(n13, 3) == 1u, "NOTI 13 space=7 layout");
    const auto n14 = nc::encode_noti14_creature_items(crs);
    require(n14.size() == 3 + 181 && n14[0] == 7u && get16(n14, 1) == 1u, "NOTI 14 space=7 layout");

    Bytes c272;
    c272.push_back(0); put16(c272, 65u); c272.push_back(3u); put16(c272, 26u); put32(c272, 0u);
    const auto d272 = nc::decode_cmd272_creature_interact(c272);
    require(d272.has_value() && d272->target_space == 3u && d272->target_slot == 26u, "CMD 272 decode");
    const auto a272 = nc::encode_ack272_ok(3u, 26u);
    require(a272.size() == 4 && a272[0] == 1u && a272[1] == 3u && get16(a272, 2) == 26u, "ACK 272 encode");

    // 2. UTF-8 Chinese club name (6 chars = 18 bytes, <= 16 code points) allowed
    Bytes cname;
    put_str(cname, "\xe6\x98\x9f\xe8\xbe\xb0\xe5\x86\x92\xe9\x99\xa9\xe5\x9b\xa2"); // 5 Chinese chars = 15B
    require(na::decode_str_u32(cname).has_value(), "5-char UTF-8 club name allowed");
    Bytes cname8;
    put_str(cname8, "\xe6\x98\x9f\xe8\xbe\xb0\xe5\xa4\xa7\xe6\xb5\xb7\xe5\x86\x92\xe9\x99\xa9\xe5\x9b\xa2\xe9\x95\xbf"); // 8 Chinese chars = 24B
    require(na::decode_str_u32(cname8).has_value(), "8-char UTF-8 (24B) club name allowed");

    // 3. Verify updated items_115us.tsv classifications if present
    const auto tsv = std::filesystem::path("runtime/native/items_115us.tsv");
    if (std::filesystem::is_regular_file(tsv)) {
        auto cat = std::make_shared<ni::Catalog>();
        require(cat->load_from_file(tsv), "load items_115us.tsv");
        const auto* av = cat->find(39000u);
        require(av != nullptr && av->category == ni::Category::Avatar, "39000 classified as Avatar (A)");
        const auto* cr = cat->find(63000u);
        require(cr != nullptr && cr->category == ni::Category::Creature, "63000 classified as Creature (R)");
        const auto* fd = cat->find(24u);
        require(fd != nullptr && fd->category == ni::Category::Consumable, "24 pet food classified as Consumable (C)");
    }
}

void test_end_to_end() {
    const auto db_path = std::filesystem::temp_directory_path() / "dfo115_creature_selftest.sqlite";
    std::error_code ec;
    std::filesystem::remove(db_path, ec);

    std::int64_t acc = 0, role_id = 0;
    {
        dfo::Store store(db_path);
        store.enable_native_state();
        acc = store.register_account("petuser", "Local-Pass-123!");
        role_id = store.create_role(acc, "PetHero");

        auto cat = std::make_shared<ni::Catalog>();
        cat->add_entry({10001u, 1u, 60u, ni::Category::Equipment, 300u});
        cat->add_entry({1000u, 1000u, 0u, ni::Category::Consumable, 0u});
        cat->add_entry({24u, 1000u, 0u, ni::Category::Consumable, 0u});
        cat->add_entry({63006u, 1u, 0u, ni::Category::Creature, 315u});
        cat->add_entry({63000u, 1u, 0u, ni::Category::Creature, 315u});
        cat->add_entry({501550010u, 1u, 0u, ni::Category::Avatar, 120u});
        cat->finalize();

        store.put_native_inventory(acc, role_id, 9, 10001u, 0u, 60u);
        store.put_native_inventory(acc, role_id, 65, 24u, 5u, 0u);     // pet food x5
        store.put_native_inventory(acc, role_id, 66, 63006u, 1u, 0u);  // pet egg (Foras)
        store.put_native_inventory(acc, role_id, 67, 1000u, 10u, 0u);  // stack A
        store.put_native_inventory(acc, role_id, 68, 1000u, 15u, 0u);  // stack B
        const auto av = store.add_avatar_item(acc, role_id, 501550010u, 777u, 1800000000ll);

        // Pre-seed Adventure Club level 10 so stat bonus > 0
        auto adv = store.load_adventure_profile(acc);
        adv.club_level = 10u;
        store.save_adventure_profile(acc, adv);

        ns::Scenario scen{38, 0, 561, 234, {{10, 196, 2670, 142}}};
        scen.full_systems_enabled = true;
        scen.skill_tree_enabled = true;
        scen.item_catalog = cat;

        Captured cap;
        const auto seed = dfo115::game_preface::new_seed();
        ns::NativeSession s(store, seed, [&](auto f) { cap.frames.emplace_back(f.begin(), f.end()); },
                            [&](auto l) { cap.logs.emplace_back(l); }, scen);
        std::uint16_t seq = 0;
        login_and_enter(s, seed, seq, "petuser", "Local-Pass-123!");

        // Entry emitted NOTI 13 space=7 (creature bag) and set last_login_day
        bool saw_sp7 = false;
        for (const auto& f : cap.find_all(13, 0)) {
            const auto pl = pkt_plain(seed, f);
            if (!pl.empty() && pl[0] == 7u) saw_sp7 = true;
        }
        require(saw_sp7, "entry emitted NOTI 13 space=7");
        require(store.load_adventure_profile(acc).last_login_day > 0u, "last_login_day persisted on entry");

        // 1. Hatch creature egg 63006 via CMD 44 -> 63000 in space=7
        cap.clear();
        require(s.receive(make_req(seed, 44, seq++, build_cmd44(0u, 66u, 63006u))), "CMD 44 hatch egg");
        const auto crs = store.load_creature_inventory(acc, role_id);
        require(crs.size() == 1 && crs[0].template_id == 63000u, "egg hatched into creature 63000");
        const std::uint16_t pet_slot = crs[0].slot;

        // 2. Equip creature via CMD 19 (7 -> 3 slot 26) and verify fame rises via NOTI 2257
        const auto fame_before = store.load_character_profile(acc, role_id).fame;
        cap.clear();
        require(s.receive(make_req(seed, 19, seq++, build_cmd19(7u, pet_slot, 63000u, 1u, 3u, 26u, 0u))), "CMD 19 equip creature");
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1u, "ACK 19 equip creature ok");
        const auto fame_after = store.load_character_profile(acc, role_id).fame;
        require(fame_after > fame_before, "creature fame increased");
        require(cap.find_last(2257, 0) != nullptr, "NOTI 2257 sent on creature equip");

        // 3. Feed worn creature via CMD 272 (consumes 1 pet food from slot 65)
        cap.clear();
        Bytes c272;
        c272.push_back(0); put16(c272, 65u); c272.push_back(3u); put16(c272, 26u); put32(c272, 0u);
        require(s.receive(make_req(seed, 272, seq++, c272)), "CMD 272 feed");
        require(pkt_plain(seed, *cap.find_last(272, 1))[0] == 1u, "ACK 272 ok");

        // 4. Equip weapon & avatar -> verify live NOTI 328 emitted
        cap.clear();
        require(s.receive(make_req(seed, 19, seq++, build_cmd19(0u, 9u, 10001u, 1u, 3u, 12u, 0u))), "equip weapon");
        require(cap.find_last(328, 0) != nullptr, "NOTI 328 emitted on weapon equip");
        cap.clear();
        require(s.receive(make_req(seed, 19, seq++, build_cmd19(1u, av.slot, av.template_id, 1u, 3u, 0u, 0u))), "equip avatar");
        require(cap.find_last(328, 0) != nullptr, "NOTI 328 emitted on avatar equip");

        // 5. Reject consumable equip & equipment into avatar slot 0
        cap.clear();
        require(s.receive(make_req(seed, 19, seq++, build_cmd19(0u, 67u, 1000u, 1u, 3u, 14u, 0u))), "reject consumable equip");
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 0u, "ACK 19 refuses consumable equip");
        cap.clear();
        require(s.receive(make_req(seed, 19, seq++, build_cmd19(0u, 12u, 10001u, 1u, 3u, 0u, 0u))), "reject equip in avatar slot");
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 0u, "ACK 19 refuses slot 0 for equipment");

        // 6. Stack merge & split (0 <-> 0)
        cap.clear();
        require(s.receive(make_req(seed, 19, seq++, build_cmd19(0u, 67u, 1000u, 0u, 0u, 68u, 1000u))), "stack merge 67->68");
        {
            std::unordered_map<int, dfo::NativeInventoryItem> inv;
            for (const auto& it : store.native_inventory(acc, role_id)) inv[it.slot] = it;
            require(!inv.count(67) && inv[68].data == 25u, "merged 10 + 15 = 25 into slot 68");
        }
        require(s.receive(make_req(seed, 19, seq++, build_cmd19(0u, 68u, 1000u, 5u, 0u, 69u, 0u))), "stack split 68->69 (5)");
        {
            std::unordered_map<int, dfo::NativeInventoryItem> inv;
            for (const auto& it : store.native_inventory(acc, role_id)) inv[it.slot] = it;
            require(inv[68].data == 20u && inv[69].data == 5u, "split 25 -> 20 + 5");
        }

        // 7. Personal safe (space=2) & Account vault (space=0x2d)
        require(s.receive(make_req(seed, 19, seq++, build_cmd19(0u, 69u, 1000u, 5u, 2u, 1u, 0u))), "deposit personal safe");
        require(store.load_cargo_items(acc, role_id, 2u).size() == 1u, "personal safe persisted");
        require(s.receive(make_req(seed, 19, seq++, build_cmd19(0u, 68u, 1000u, 20u, 0x2du, 1u, 0u))), "deposit account vault");
        require(store.load_cargo_items(acc, role_id, 0x2du).size() == 1u, "account vault persisted");

        // 8. CMD 247 & CMD 248 ACK (no longer silently swallowed)
        cap.clear();
        Bytes c247; c247.push_back(0u); put16(c247, 65u); put32(c247, 1u); put16(c247, 1u);
        require(s.receive(make_req(seed, 247, seq++, c247)), "CMD 247");
        require(cap.find_last(247, 1) != nullptr && pkt_plain(seed, *cap.find_last(247, 1))[0] == 1u, "ACK 247 ok");
        cap.clear();
        Bytes c248; put16(c248, 1u); put32(c248, 24u); put32(c248, 1u); c248.push_back(0u);
        require(s.receive(make_req(seed, 248, seq++, c248)), "CMD 248");
        require(cap.find_last(248, 1) != nullptr && pkt_plain(seed, *cap.find_last(248, 1))[0] == 1u, "ACK 248 ok");

        // 9. Adventure Club: CMD 1431 pure check (no silent DB write), UTF-8 Chinese name via CMD 1430
        Bytes cn_zh;
        put_str(cn_zh, "\xe6\x98\x9f\xe8\xbe\xb0\xe5\xa4\xa7\xe6\xb5\xb7\xe5\x86\x92\xe9\x99\xa9\xe5\x9b\xa2"); // 7 Chinese chars = 21B
        require(s.receive(make_req(seed, 1431, seq++, cn_zh)), "CMD 1431 check");
        require(store.load_adventure_profile(acc).club_name.empty(), "CMD 1431 must NOT mutate empty club_name");
        require(s.receive(make_req(seed, 1430, seq++, cn_zh)), "CMD 1430 set Chinese name");
        require(store.load_adventure_profile(acc).club_name == "\xe6\x98\x9f\xe8\xbe\xb0\xe5\xa4\xa7\xe6\xb5\xb7\xe5\x86\x92\xe9\x99\xa9\xe5\x9b\xa2",
                "Chinese club name persisted");

        // 10. Adventure monthly shop buy reset check
        require(store.increment_adventure_shop_buy(acc, 10327304u, 5u, 202612u) == 5u, "month 202612 bought=5");
        require(store.load_adventure_shop_buys(acc, 202612u).size() == 1u, "same month visible");
        require(store.load_adventure_shop_buys(acc, 202701u).empty(), "next month resets limit");
        require(store.increment_adventure_shop_buy(acc, 10327304u, 2u, 202701u) == 2u, "next month restarts at 2");
    }

    // 11. Reopen Store and confirm persistence
    {
        dfo::Store reopened(db_path);
        reopened.enable_native_state();
        require(reopened.load_worn_creatures(acc, role_id).size() == 1u, "reopen: worn creature persisted");
        require(reopened.load_cargo_items(acc, role_id, 2u).size() == 1u, "reopen: personal safe persisted");
        require(reopened.load_cargo_items(acc, role_id, 0x2du).size() == 1u, "reopen: account vault persisted");
        reopened.upsert_adventure_collection_slot(acc, 1u, 0u, static_cast<std::uint32_t>(role_id));
        reopened.upsert_adventure_collection_slot(acc, 2u, 0u, static_cast<std::uint32_t>(role_id));
        reopened.clear_adventure_collection_slot(acc, 0u, std::uint8_t{1u});
        const auto cols = reopened.load_adventure_collection(acc);
        require(cols.size() == 1u && cols[0].group_id == 2u, "clear_adventure_collection_slot respects group_id");
    }

    std::filesystem::remove(db_path, ec);
}
} // namespace

int main() {
    try {
        test_wire_and_catalog();
        test_end_to_end();
        std::cout << "native_creature_selftest: PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
