#include "../src/native_session.hpp"
#include <iostream>
#include <filesystem>

namespace ns = dfo115::native_session;
namespace nl = dfo115::native_login;
namespace gr = dfo115::game_request;
namespace ne = dfo115::native_equipment;
namespace shop = dfo115::native_shop;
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
                  byte dst_sp, std::uint16_t dst_slot, std::uint32_t dst_tpl,
                  std::uint32_t extra = 0, std::uint32_t sel = 0xffffffffu) {
    Bytes p;
    p.push_back(src_sp);
    put16(p, src_slot);
    put32(p, src_tpl);
    put32(p, count);
    p.push_back(dst_sp);
    put16(p, dst_slot);
    put32(p, dst_tpl);
    put32(p, extra);
    put32(p, sel);
    p.push_back(0); p.push_back(0); p.push_back(0);
    require(p.size() == 29, "cmd19 logical size 29");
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
        require(s.receive(make_req(seed, id, seq++, body)), "session stays open during login");
    };
    s.start();
    { Bytes p; put_str(p, user); p.push_back(0); send_cmd(1554, p); }
    { Bytes p; put_str(p, user); put_str(p, pass); p.resize(p.size() + 28); send_cmd(1, p); }
    { Bytes p; put32(p, 0); send_cmd(4, p); }
    require(s.entry_sent(), "entered town");
    s.complete_entry();
}

void test_wire_encoders() {
    // NOTI 13 space=1: 5 + 2 * (181 + 12) = 391 bytes
    const std::array<dfo115::native_inventory::OrdinaryItem, 2> avs{{
        {1, 501550010u, 1u, 0u},
        {2, 501560010u, 1u, 0u}
    }};
    const auto n13 = shop::encode_noti13_avatar_bag(avs);
    require(n13.size() == 5 + 2 * 193, "noti13 avatar bag size = 5 + 2*193");
    require(n13[0] == 1 && get16(n13, 3) == 2, "noti13 avatar header");
    require(get16(n13, 5) == 1 && get32(n13, 7) == 501550010u, "noti13 av row 0");
    require(get16(n13, 5 + 193) == 2 && get32(n13, 5 + 193 + 2) == 501560010u, "noti13 av row 1");

    // NOTI 14 space=1 has 12B avatar trailer; space=0 stays 181B
    const auto n14_av = shop::encode_noti14_items(1u, std::span(avs).first(1));
    require(n14_av.size() == 3 + 193, "noti14 space=1 size = 3+193");
    const auto n14_bg = shop::encode_noti14_items(0u, std::span(avs).first(1));
    require(n14_bg.size() == 3 + 181, "noti14 space=0 size = 3+181");

    // NOTI 14 space=3 allows slot=0 (Hat Avatar) with 12B trailer, and ordinary equip with 181B
    const std::array<ne::WornRecordItem, 2> worn{{
        {0, 501550010u, 1u, 0u, true},
        {19, 20002u, 0u, 30u, false}
    }};
    const auto n14_w = ne::encode_noti14_worn_items(worn);
    require(n14_w.size() == 3 + 193 + 181, "noti14 space=3 mixed size");
    require(n14_w[0] == 3 && get16(n14_w, 1) == 2, "noti14 space=3 header");
    require(get16(n14_w, 3) == 0 && get32(n14_w, 5) == 501550010u, "noti14 slot 0 hat avatar");
    require(get16(n14_w, 3 + 193) == 19 && get32(n14_w, 3 + 193 + 2) == 20002u, "noti14 slot 19 eq");

    // NOTI 328 (0x148) with 1 avatar (slot 0)
    // Header: u16(actor) + u8(0) + u8(1) = 4
    // Item (avatar): 1+4+4+1+2+2+10+4+4+4+1+1+2 + 8(Tr1+Tr2) + 86 = 134
    // Post-loop trailer: 13; Iter 1 & 2: 2
    const auto n328 = ne::encode_noti328_worn_appearance(1u, std::span(worn).first(1));
    require(n328.size() == 4 + 134 + 13 + 2, "noti328 1-avatar exact size");
    require(get16(n328, 0) == 1u && n328[2] == 0 && n328[3] == 1, "noti328 header");
    require(n328[4] == 0 && get32(n328, 5) == 501550010u, "noti328 hat avatar slot 0");
    require(n328[n328.size() - 2] == 0xff && n328[n328.size() - 1] == 0xff, "noti328 skip pages");
}

void test_end_to_end_equip_and_avatars() {
    const auto db_path = std::filesystem::temp_directory_path() / "dfo115_equip_selftest.sqlite";
    std::error_code ec;
    std::filesystem::remove(db_path, ec);

    dfo::Store store(db_path);
    store.enable_native_state();
    const auto acc = store.register_account("equipuser", "Local-Pass-123!");
    const auto role_id = store.create_role(acc, "EquipHero");

    // Seed exact user log item 20002 at bag slot 9, plus weapon/title/ring/earring/coats/consumable
    store.put_native_inventory(acc, role_id, 9, 20002u, 0u, 30u);
    store.put_native_inventory(acc, role_id, 10, 10001u, 0u, 60u); // weapon 1
    store.put_native_inventory(acc, role_id, 11, 10002u, 0u, 60u); // weapon 2
    store.put_native_inventory(acc, role_id, 12, 590713836u, 0u, 0u); // title
    store.put_native_inventory(acc, role_id, 13, 10401u, 0u, 50u); // coat to swap with legacy 10400
    store.put_native_inventory(acc, role_id, 14, 21001u, 0u, 40u); // ring
    store.put_native_inventory(acc, role_id, 15, 22001u, 0u, 40u); // earring
    store.put_native_inventory(acc, role_id, 65, 1000u, 5u, 0u); // consumable

    // Legacy starter coat 10400 in bag slot 16, equipped into legacy native_equipment at slot 14
    store.put_native_inventory(acc, role_id, 16, 10400u, 0u, 60u);
    store.equip_native_coat(acc, role_id, 16);
    require(store.equipment(acc, role_id).size() == 1, "legacy coat equipped");
    require(store.load_equipment_any(acc, role_id).size() == 1 &&
            store.load_equipment_any(acc, role_id)[0].slot == 14 &&
            store.load_equipment_any(acc, role_id)[0].template_id == 10400u,
            "load_equipment_any includes legacy coat 10400");

    // Seed 3 avatars in space=1 (slots 1, 2, 3)
    const auto av1 = store.add_avatar_item(acc, role_id, 501550010u); // hat 1
    const auto av2 = store.add_avatar_item(acc, role_id, 501560010u); // coat
    const auto av3 = store.add_avatar_item(acc, role_id, 502550010u); // hat 2
    require(av1.slot == 1 && av2.slot == 2 && av3.slot == 3, "avatar initial slots");

    ns::Scenario scen{38, 0, 561, 234, {{10, 196, 2670, 142}}};
    scen.full_systems_enabled = true;
    scen.skill_tree_enabled = true;

    Captured cap;
    const auto seed = dfo115::game_preface::new_seed();
    {
        ns::NativeSession s(store, seed, [&](auto f) { cap.frames.emplace_back(f.begin(), f.end()); },
                            [&](auto l) { cap.logs.emplace_back(l); }, scen);
        std::uint16_t seq = 0;
        auto send_cmd19 = [&](const Bytes& body) {
            cap.clear();
            require(s.receive(make_req(seed, 19, seq++, body)), "session must stay open on CMD 19");
        };

        login_and_enter(s, seed, seq, "equipuser", "Local-Pass-123!");

        // Verify NOTI 13 space=1 size for 3 avatars
        bool saw_av_bag = false;
        for (const auto& f : cap.find_all(13, 0)) {
            const auto pl = pkt_plain(seed, f);
            if (!pl.empty() && pl[0] == 1) {
                saw_av_bag = true;
                require(get16(pl, 3) == 3, "entry avatar count 3");
                require(pl.size() >= 5 + 3 * 193 && pl.size() < 5 + 3 * 193 + 8, "entry avatar padded size");
            }
        }
        require(saw_av_bag, "saw entry NOTI 13 space=1");

        // 1. Exact user log replay: item 20002 from bag 0:9 -> worn 3:19
        send_cmd19(build_cmd19(0, 9, 20002u, 1u, 3, 19, 0u));
        {
            const auto* ack = cap.find_last(19, 1);
            require(ack != nullptr, "ack19 for 20002");
            const auto pl = pkt_plain(seed, *ack);
            require(pl[0] == 1 && pl[1] == 0 && get16(pl, 2) == 9 && get32(pl, 4) == 1u &&
                    pl[8] == 3 && get16(pl, 9) == 19 && pl[11] == 0, "ack19 20002 fields");
            require(cap.find_last(2257, 0) != nullptr, "fame noti2257 sent on equip");
        }

        // 2. Equip weapon (12), title (13), ring (22), earring (24)
        send_cmd19(build_cmd19(0, 10, 10001u, 1u, 3, 12, 0u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "equip weapon 1");
        send_cmd19(build_cmd19(0, 12, 590713836u, 1u, 3, 13, 0u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "equip title");
        send_cmd19(build_cmd19(0, 14, 21001u, 1u, 3, 22, 0u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "equip ring");
        send_cmd19(build_cmd19(0, 15, 22001u, 1u, 3, 24, 0u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "equip earring");

        // 3. Swap occupied weapon slot 12 with weapon 2 in bag slot 11
        send_cmd19(build_cmd19(0, 11, 10002u, 1u, 3, 12, 10001u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "swap weapon ok");
        {
            const auto eq = store.load_equipment_any(acc, role_id);
            bool found_w2 = false;
            for (const auto& e : eq) if (e.slot == 12 && e.template_id == 10002u) found_w2 = true;
            require(found_w2, "weapon 2 now worn in slot 12");
            const auto bag = store.native_inventory(acc, role_id);
            bool found_w1 = false;
            for (const auto& b : bag) if (b.slot == 11 && b.template_id == 10001u) found_w1 = true;
            require(found_w1, "weapon 1 moved back to bag slot 11");
        }

        // 4. Unequip earring (reversed wire order 3:24 -> 0:15)
        send_cmd19(build_cmd19(3, 24, 22001u, 1u, 0, 15, 0u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "unequip earring ok");

        // 5. Swap new coat 10401 (bag 13) with legacy coat 10400 (native_equipment slot 14)
        send_cmd19(build_cmd19(0, 13, 10401u, 1u, 3, 14, 10400u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "swap legacy coat ok");
        require(store.equipment(acc, role_id).empty(), "legacy table cleaned after migration");
        {
            std::size_t slot14_count = 0;
            std::uint32_t slot14_tpl = 0;
            for (const auto& e : store.load_equipment_any(acc, role_id)) {
                if (e.slot == 14) { ++slot14_count; slot14_tpl = e.template_id; }
            }
            require(slot14_count == 1 && slot14_tpl == 10401u, "no duplicate slot 14 rows");
        }

        // 6. Avatar equip Hat (slot 0!), Coat (slot 4), swap Hat with 3rd avatar, unequip Coat, swap avatar bag slots
        send_cmd19(build_cmd19(1, 1, 501550010u, 1u, 3, 0, 0u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "equip hat avatar slot 0");
        send_cmd19(build_cmd19(1, 2, 501560010u, 1u, 3, 4, 0u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "equip coat avatar slot 4");
        send_cmd19(build_cmd19(1, 3, 502550010u, 1u, 3, 0, 501550010u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "swap hat avatar slot 0");
        send_cmd19(build_cmd19(1, 2, 0u, 1u, 3, 4, 501560010u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "unequip coat avatar slot 4");
        // Swap avatar bag slot 3 (now hat 1) -> empty slot 10, then swap 10 <-> 2 (coat)
        send_cmd19(build_cmd19(1, 10, 0u, 0u, 1, 3, 501550010u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "avatar bag empty-first move");
        send_cmd19(build_cmd19(1, 10, 501550010u, 0u, 1, 2, 501560010u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "avatar bag swap");

        // 7. Normal bag moves: occupied->empty, empty->occupied, occupied<->occupied across tabs/quickslot
        send_cmd19(build_cmd19(0, 65, 1000u, 0u, 0, 66, 0u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "bag move occ->empty");
        send_cmd19(build_cmd19(0, 1, 0u, 0u, 0, 66, 1000u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "bag move empty->occ (quickslot 1)");
        send_cmd19(build_cmd19(0, 1, 1000u, 0u, 0, 15, 22001u));
        require(pkt_plain(seed, *cap.find_last(19, 1))[0] == 1, "bag swap quickslot<->equip");

        // 8. Invalid moves return 8B failure ACK (byte[0] == 0) and keep session open
        send_cmd19(build_cmd19(0, 40, 0u, 0u, 3, 23, 0u)); // slot 23 (magic stone) is genuinely empty
        {
            const auto pl = pkt_plain(seed, *cap.find_last(19, 1));
            require(pl.size() == 8 && pl[0] == 0 && pl[1] == 0 && pl[2] == 3, "empty both slots refused 8B");
        }
        send_cmd19(build_cmd19(99, 1, 1u, 1u, 3, 12, 0u));
        {
            const auto pl = pkt_plain(seed, *cap.find_last(19, 1));
            require(pl.size() == 8 && pl[0] == 0 && pl[1] == 99 && pl[2] == 3, "unsupported space refused 8B");
        }
        s.close();
    }

    // 9. Reconnect and verify worn equipment + worn Hat Avatar restored via NOTI 328 and NOTI 14 space=3
    {
        cap.clear();
        const auto seed2 = dfo115::game_preface::new_seed();
        ns::NativeSession s2(store, seed2, [&](auto f) { cap.frames.emplace_back(f.begin(), f.end()); },
                             [&](auto l) { cap.logs.emplace_back(l); }, scen);
        std::uint16_t seq2 = 0;
        login_and_enter(s2, seed2, seq2, "equipuser", "Local-Pass-123!");

        const auto* n328 = cap.find_last(328, 0);
        require(n328 != nullptr, "reconnect emitted NOTI 328");
        const auto p328 = pkt_plain(seed2, *n328);
        require(p328[2] == 0 && p328[3] == 1 && p328[4] == 0 && get32(p328, 5) == 502550010u,
                "reconnect NOTI 328 restores worn Hat Avatar slot 0");

        bool saw_worn_n14 = false;
        for (const auto& f : cap.find_all(14, 0)) {
            const auto pl = pkt_plain(seed2, f);
            if (!pl.empty() && pl[0] == 3) {
                saw_worn_n14 = true;
                // 5 worn equip (12, 13, 14, 19, 22) + 1 worn avatar (0) = 6
                require(get16(pl, 1) == 6, "reconnect NOTI 14 space=3 count 6");
                require(pl.size() >= 3 + 5 * 181 + 193, "reconnect NOTI 14 space=3 full size");
                // Last row is worn avatar slot 0 (502550010)
                const std::size_t av_off = 3 + 5 * 181;
                require(get16(pl, av_off) == 0 && get32(pl, av_off + 2) == 502550010u,
                        "reconnect NOTI 14 space=3 contains Hat Avatar slot 0");
            }
        }
        require(saw_worn_n14, "reconnect emitted NOTI 14 space=3");
        s2.close();
    }

    std::filesystem::remove(db_path, ec);
}
} // namespace

int main() {
    try {
        test_wire_encoders();
        test_end_to_end_equip_and_avatars();
        std::cout << "native_equip_selftest: ALL PASS\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << '\n';
        return 1;
    }
}
