#include "../src/native_session.hpp"
#include <iostream>
#include <filesystem>

namespace ns = dfo115::native_session;
namespace nl = dfo115::native_login;
namespace gr = dfo115::game_request;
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
    std::size_t count(std::uint16_t id, byte kind = 255) const {
        std::size_t c = 0;
        for (const auto& f : frames) if (pkt_id(f) == id && (kind == 255 || f[0] == kind)) ++c;
        return c;
    }
};

Bytes build_cmd64_quick11(std::uint32_t goods_no, bool pad16) {
    Bytes p{0, 0, 1, 0, 0};
    put32(p, goods_no);
    p.push_back(0);
    p.push_back(0);
    if (pad16) p.resize(16, 0);
    return p;
}
Bytes build_cmd64_std(std::uint8_t is_mileage, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& items) {
    Bytes p{is_mileage, 0, static_cast<byte>(items.size())};
    for (const auto& [g, q] : items) {
        p.push_back(0); // pay_type
        p.push_back(0); // sub_flag
        put32(p, g);
        put32(p, q);
        p.push_back(0); // opt_n
        p.push_back(0); // emb_n
    }
    return p;
}

void test_wire_codecs() {
    // 1. CMD 64 quick 11B raw & 16B padded
    {
        const auto q11 = shop::decode_cera_buy_request(build_cmd64_quick11(3400268u, false));
        require(q11 && q11->is_mileage == 0 && q11->items.size() == 1 && q11->items[0].goods_no == 3400268u && q11->items[0].quantity == 1, "quick11 decode");
        const auto q16 = shop::decode_cera_buy_request(build_cmd64_quick11(3400268u, true));
        require(q16 && q16->items.size() == 1 && q16->items[0].goods_no == 3400268u && q16->items[0].quantity == 1, "quick16 decode");
    }
    // 2. CMD 64 standard single 15B padded to 16B
    {
        auto raw = build_cmd64_std(0, {{3000109u, 1u}});
        require(raw.size() == 15, "std single len");
        raw.resize(16, 0);
        const auto r = shop::decode_cera_buy_request(raw);
        require(r && r->items.size() == 1 && r->items[0].goods_no == 3000109u && r->items[0].quantity == 1u, "std15 padded decode");
    }
    // 3. CMD 64 cart (multi-item) + mileage
    {
        const auto raw = build_cmd64_std(1, {{3600135u, 1u}, {3600107u, 2u}});
        const auto r = shop::decode_cera_buy_request(raw);
        require(r && r->is_mileage == 1 && r->items.size() == 2 && r->items[1].goods_no == 3600107u && r->items[1].quantity == 2u, "cart mileage decode");
    }
    // 4. ACK 64 layout: intermediate vs final batch entry
    {
        const auto mid = shop::encode_cera_buy_ack(0, 3000109u, 1, 2, 15, 1);
        const auto fin = shop::encode_cera_buy_ack(0, 3400268u, 2, 2, 330, 1);
        require(mid.size() == 1 + 1 + 5 * 4 + 2 + 4 * 4 + 1, "ack64 mid size");
        require(fin.size() == mid.size() + 8, "ack64 final bonus size");
        require(fin[0] == 1 && get32(fin, 2 + 4) == 3400268u && get32(fin, 2 + 20 + 2) == 0xffffffffu, "ack64 final fields");
    }
    // 5. NOTI 53, NOTI 413, NOTI 693, ACK 2122
    {
        const auto n53 = shop::encode_noti53_cera_balance(5000, true);
        require(n53.size() == 9 && n53[0] == 1 && get32(n53, 1) == 5000u && get32(n53, 5) == 1u, "noti53");
        const auto n413 = shop::encode_noti413_mileage_balance(1234, 0);
        require(n413.size() == 9 && n413[0] == 0 && get32(n413, 1) == 1234u && get32(n413, 5) == 1234u, "noti413");
        const auto n693 = shop::encode_noti693_buy_limits(0, {{3003022u, 1u}});
        require(n693.size() == 10 && n693[1] == 1 && get32(n693, 2) == 3003022u && get32(n693, 6) == 1u, "noti693");
        const auto a2122 = shop::encode_ack2122_shop_url("");
        require(a2122.size() == 5 && a2122[0] == 1 && get32(a2122, 1) == 0u, "ack2122");
    }
    // 6. ACK 21 has 5*u32 + 181B row + u8(0) + u16(0), ACK 707 has (3,2,3,2) lists
    {
        dfo115::native_inventory::OrdinaryItem it{65, 1000, 5, 0};
        const auto a21 = shop::encode_npc_buy_ack(9999, it);
        require(a21.size() == 1 + 20 + 181 + 1 + 2, "ack21 115us size");
        require(a21[0] == 1 && get32(a21, 1) == 9999u, "ack21 gold");
        const auto a707 = shop::encode_ack707_npc_limits({{1000, 1}}, {{1001, 2}}, {{1002, 3}}, {{1003, 4}});
        require(a707.size() == 1 + 4 * 4 + (3 + 2 + 3 + 2) * 4, "ack707 115us size");
    }
}

void test_real_catalog_files() {
    const auto base = std::filesystem::path("runtime/native");
    if (!std::filesystem::is_regular_file(base / "cashshop_115us.tsv")) {
        std::cout << "[WARN] skipping real catalog check (runtime/native/cashshop_115us.tsv not in cwd)\n";
        return;
    }
    shop::Catalog cat;
    require(cat.load_cashshop(base / "cashshop_115us.tsv"), "load real cashshop");
    require(cat.load_npcshops(base / "npcshops_115us.tsv"), "load real npcshops");
    require(cat.load_boosters(base / "boosters_115us.tsv"), "load real boosters");
    require(cat.cash_count() > 10000, "cashshop count");
    const auto* title_box = cat.find_cash_product(0, 3400268u);
    require(title_box && title_box->cera_price == 330u, "Adventurer's Will Title Box 330 CERA");
    const auto* lim_set = cat.find_cash_product(0, 3003022u);
    require(lim_set && lim_set->cera_price == 1800u && lim_set->limit_count == 1u, "Sewing Machine Set limit 1");
    const auto* mil = cat.find_cash_product(1, 3600135u);
    require(mil && mil->mileage_price == 350u, "Mileage item 3600135 = 350 M");
    const auto* box = cat.find_cash_product(0, 3000254u);
    require(box && box->cera_price == 7900u && box->bonus_mileage == 790u, "Mystical Arcane Box x100");
    const auto* slot_kit = cat.find_cash_product(0, 3000152u);
    require(slot_kit && slot_kit->item_id == 2660239u && slot_kit->cera_price == 290u, "Character Slot Expansion Kit 3000152");
    const auto* neo_prem = cat.find_cash_product(0, 3500032u);
    require(neo_prem && neo_prem->item_id == 590714300u && neo_prem->cera_price == 1560u, "Neo Premium Contract Plus 30d");
}

void test_session_end_to_end() {
    const auto db_path = std::filesystem::temp_directory_path() / "dfo115_shop_selftest.sqlite";
    std::error_code ec;
    std::filesystem::remove(db_path, ec);

    dfo::Store store(db_path);
    store.enable_native_state();
    const auto acc = store.register_account("shopuser", "Local-Pass-123!");
    const auto role_id = store.create_role(acc, "ShopHero");
    auto prof = store.load_character_profile(acc, role_id);
    prof.cera = 10000;
    prof.gold = 5000000;
    prof.mileage = 1000;
    store.save_character_profile(acc, role_id, prof);

    auto scat = std::make_shared<shop::Catalog>();
    scat->add_cash_product_for_test({0, 3400268u, 590713836u, 1, 330, 0, 0, 0, false, 0, 0, "item"});
    scat->add_cash_product_for_test({0, 3003022u, 590723698u, 1, 1800, 0, 0, 0, false, 0, 1, "item event"});
    scat->add_cash_product_for_test({0, 3107733u, 515540507u, 1, 120, 0, 0, 0, true, 0, 0, "dont trade avatar"});
    scat->add_cash_product_for_test({0, 3400250u, 590713426u, 1, 0, 2000000, 0, 0, false, 0, 1, "package"});
    scat->add_cash_product_for_test({1, 3600135u, 590723580u, 1, 0, 0, 350, 0, false, 0, 0, "mileage:item"});
    scat->add_cash_product_for_test({0, 9999001u, 1000u, 1, 50000, 0, 0, 0, false, 0, 0, "item"});
    scat->add_cash_product_for_test({0, 3000152u, 2660239u, 1, 290, 0, 0, 0, false, 0, 0, "item mod or ext"});
    scat->add_cash_product_for_test({0, 3500032u, 590714300u, 1, 1560, 0, 0, 0, false, 0, 0, "item period or contract"});
    scat->add_npc_price_for_test(1000u, {200u, 50u, 'S'});
    scat->add_booster_for_test({590713836u, "pkg", 0, {{1000u, 3u}}});

    ns::Scenario scen{38, 0, 561, 234, {{10, 196, 2670, 142}}};
    scen.full_systems_enabled = true;
    scen.skill_tree_enabled = true;
    scen.shop_catalog = scat;

    Captured cap;
    const auto seed = dfo115::game_preface::new_seed();
    ns::NativeSession s(store, seed, [&](auto f) { cap.frames.emplace_back(f.begin(), f.end()); },
                        [&](auto l) { cap.logs.emplace_back(l); }, scen);

    std::uint16_t seq = 0;
    auto send_cmd = [&](std::uint16_t id, std::span<const byte> body) {
        require(s.receive(make_req(seed, id, seq++, body)), "session stays open");
    };
    s.start();
    { Bytes p; put_str(p, "shopuser"); p.push_back(0); send_cmd(1554, p); }
    { Bytes p; put_str(p, "shopuser"); put_str(p, "Local-Pass-123!"); p.resize(p.size() + 28); send_cmd(1, p); }
    cap.clear();
    send_cmd(8, Bytes{255, 255, 2, 0, 0, 0, 0, 0});
    {
        require(cap.find_last(2, 0) != nullptr, "roster NOTI 2");
        const auto rp = pkt_plain(seed, *cap.find_last(2, 0));
        require(rp.size() >= 15u && get16(rp, 3) == 23u, "fresh 115US account roster base capacity is 23");
    }
    cap.clear();
    { Bytes p; put32(p, 0); send_cmd(4, p); }
    require(s.entry_sent(), "entered town");
    s.complete_entry();
    {
        require(cap.find_last(66, 0) != nullptr, "entry noti66 char slot sync");
        const auto n66 = pkt_plain(seed, *cap.find_last(66, 0));
        require(n66.size() >= 3u && n66[0] == 0x08 && n66[1] == 0x00 && n66[2] == 23u, "entry noti66 reports 23 slots");
    }

    // Verify entry pushed NOTI 53 (CERA), NOTI 413 (Mileage), NOTI 13 space=1 (Avatar bag)
    require(cap.find_last(53, 0) != nullptr, "entry noti53");
    require(cap.find_last(413, 0) != nullptr, "entry noti413");
    require(get32(pkt_plain(seed, *cap.find_last(53, 0)), 1) == 10000u, "entry cera 10000");
    require(get32(pkt_plain(seed, *cap.find_last(53, 0)), 5) == 1u, "entry cera shop privilege allowed");
    require(get32(pkt_plain(seed, *cap.find_last(413, 0)), 1) == 1000u, "entry mileage 1000");

    // 1. CMD 63 + CMD 2036 + CMD 200 + CMD 252 + CMD 2122
    cap.clear();
    send_cmd(63, {});
    require(cap.find_last(53, 0) && cap.find_last(413, 0) && cap.find_last(693, 0), "cmd63 replies");
    {
        Bytes p(17, 0);
        p[13] = 1;
        send_cmd(2036, p);
        require(cap.find_last(68, 0) != nullptr, "cmd2036 open noti68");
    }
    send_cmd(200, {});
    require(cap.find_last(200, 1) && pkt_plain(seed, *cap.find_last(200, 1))[0] == 1, "ack200");
    send_cmd(252, Bytes{0, 0, 0, 0});
    require(cap.find_last(252, 1) && pkt_plain(seed, *cap.find_last(252, 1))[0] == 1, "ack252");
    send_cmd(2122, {});
    require(cap.find_last(2122, 1) && pkt_plain(seed, *cap.find_last(2122, 1))[0] == 1, "ack2122");

    // 2. Quick-buy CERA item (3400268 = 330 CERA, earns 3% = 9 Mileage)
    cap.clear();
    send_cmd(64, build_cmd64_quick11(3400268u, true));
    require(cap.find_last(64, 1) && pkt_plain(seed, *cap.find_last(64, 1))[0] == 1, "buy cera item ok");
    prof = store.load_character_profile(acc, role_id);
    require(prof.cera == 9670u && prof.mileage == 1009u, "cera deducted & mileage earned");

    // 2b. Buy Neo Premium Contract Plus 30d (3500032 = 1560 CERA) and verify privilege stays 1
    cap.clear();
    send_cmd(64, build_cmd64_std(0, {{3500032u, 1u}}));
    require(cap.find_last(64, 1) && pkt_plain(seed, *cap.find_last(64, 1))[0] == 1, "buy neo premium contract ok");
    require(cap.find_last(53, 0) && get32(pkt_plain(seed, *cap.find_last(53, 0)), 5) == 1u, "post-buy privilege stays 1");
    require(store.load_character_profile(acc, role_id).cera == 8110u, "contract 1560 cera deducted");
    {
        bool found_contract = false;
        for (const auto& it : store.native_inventory(acc, role_id)) {
            if (it.template_id == 590714300u) found_contract = true;
        }
        require(found_contract, "contract item delivered to inventory");
    }

    // 3. Open bought booster box (CMD 160) -> grants 3x item 1000
    {
        const auto inv = store.native_inventory(acc, role_id);
        require(!inv.empty(), "box in inventory");
        const auto box_slot = static_cast<std::uint16_t>(inv.front().slot);
        cap.clear();
        Bytes p;
        put16(p, box_slot);
        put32(p, 590713836u);
        p.push_back(1);
        p.push_back(0);
        p.push_back(0);
        p.push_back(0);
        send_cmd(160, p);
        require(cap.find_last(160, 1) && pkt_plain(seed, *cap.find_last(160, 1))[0] == 1, "booster open ok");
    }

    // 4. Buy Mileage item (3600135 = 350 Mileage); 1009 + 46 (from 1560 CERA contract) - 350 = 705
    cap.clear();
    send_cmd(64, build_cmd64_std(1, {{3600135u, 1u}}));
    require(cap.find_last(64, 1) && pkt_plain(seed, *cap.find_last(64, 1))[0] == 1, "buy mileage item ok");
    require(store.load_character_profile(acc, role_id).mileage == 705u, "mileage deducted");

    // 5. Buy Avatar (3107733 = 120 CERA) -> goes to space=1 avatar inventory
    cap.clear();
    send_cmd(64, build_cmd64_std(0, {{3107733u, 1u}}));
    require(cap.find_last(64, 1) && pkt_plain(seed, *cap.find_last(64, 1))[0] == 1, "buy avatar ok");
    require(cap.find_last(13, 0) && pkt_plain(seed, *cap.find_last(13, 0))[0] == 1, "noti13 avatar space=1");
    require(store.load_avatar_inventory(acc, role_id).size() == 1, "avatar persisted");

    // 6. Buy Gold limited item (3400250 = 2M Gold, limit 1) then reject 2nd purchase
    cap.clear();
    send_cmd(64, build_cmd64_std(0, {{3400250u, 1u}}));
    require(cap.find_last(64, 1) && pkt_plain(seed, *cap.find_last(64, 1))[0] == 1, "buy gold limited ok");
    require(store.load_character_profile(acc, role_id).gold == 3000000u, "gold deducted");
    cap.clear();
    send_cmd(64, build_cmd64_std(0, {{3400250u, 1u}}));
    require(cap.find_last(64, 1) && pkt_plain(seed, *cap.find_last(64, 1))[0] == 0 && get16(pkt_plain(seed, *cap.find_last(64, 1)), 1) == 14u, "limit rejected with 14");

    // 7. Cart atomic refusal when insufficient CERA
    const auto cera_before = store.load_character_profile(acc, role_id).cera;
    cap.clear();
    send_cmd(64, build_cmd64_std(0, {{3003022u, 1u}, {9999001u, 1u}}));
    require(cap.find_last(64, 1) && pkt_plain(seed, *cap.find_last(64, 1))[0] == 0, "cart refused");
    require(store.load_character_profile(acc, role_id).cera == cera_before, "atomic no partial charge");
    require(store.get_shop_limit(acc, role_id, 0, 3003022u) == 0u, "atomic no limit increment");

    // 8. NPC shop buy -> sell -> buyback -> limits
    {
        cap.clear();
        send_cmd(707, Bytes{1, 0, 0, 0});
        require(cap.find_last(707, 1) && pkt_plain(seed, *cap.find_last(707, 1))[0] == 1, "ack707");

        const auto g0 = store.load_character_profile(acc, role_id).gold;
        Bytes buy;
        put32(buy, 1000u); put32(buy, 5u); put32(buy, 1u); put32(buy, 1u); buy.push_back(0); put32(buy, 0u);
        cap.clear();
        send_cmd(21, buy);
        require(cap.find_last(21, 1) && pkt_plain(seed, *cap.find_last(21, 1))[0] == 1, "npc buy ok");
        require(store.load_character_profile(acc, role_id).gold == g0 - 1000u, "npc buy gold deducted");

        const auto inv = store.native_inventory(acc, role_id);
        std::uint16_t slot1000 = 0;
        for (const auto& it : inv) if (it.template_id == 1000u) slot1000 = static_cast<std::uint16_t>(it.slot);
        require(slot1000 > 0, "npc bought item in bag");

        Bytes sell;
        put32(sell, 1u); put32(sell, 1u); sell.push_back(1);
        sell.push_back(0); put16(sell, slot1000); put32(sell, 2u); put32(sell, 0u);
        cap.clear();
        send_cmd(22, sell);
        require(cap.find_last(22, 1) && pkt_plain(seed, *cap.find_last(22, 1))[0] == 1, "npc sell ok");
        require(cap.find_last(292, 0) != nullptr, "noti292 buyback list");
        require(store.load_character_profile(acc, role_id).gold == g0 - 1000u + 100u, "npc sell gold gained");

        Bytes bb{0};
        put32(bb, 1u);
        cap.clear();
        send_cmd(310, bb);
        require(cap.find_last(310, 1) && pkt_plain(seed, *cap.find_last(310, 1))[0] == 1, "npc buyback ok");
        require(store.load_character_profile(acc, role_id).gold == g0 - 1000u, "npc buyback gold deducted");
    }

    // 9. Character Slot Expansion via Cash Shop (goods 3000152 / item 2660239),
    //    Booster Ticket (item 50024322 / CMD 160), roster reload > 16 chars, and cap=100 refusal.
    {
        const auto cera0 = store.load_character_profile(acc, role_id).cera;
        cap.clear();
        send_cmd(64, build_cmd64_quick11(3000152u, true));
        require(cap.find_last(64, 1) && pkt_plain(seed, *cap.find_last(64, 1))[0] == 1, "buy char slot kit ok");
        require(store.load_character_profile(acc, role_id).cera == cera0 - 290u, "char slot kit cera deducted");
        require(store.load_account_char_slot_limit(acc) == 24u, "slot limit expanded to 24");
        {
            const auto inv = store.native_inventory(acc, role_id);
            const bool has_kit = std::any_of(inv.begin(), inv.end(), [](const auto& it) { return it.template_id == 2660239u; });
            require(!has_kit, "direct char slot kit does not enter bag");
        }
        require(cap.find_last(66, 0) != nullptr, "noti66 emitted after cmd64");
        {
            const auto n66 = pkt_plain(seed, *cap.find_last(66, 0));
            require(n66.size() >= 3u && n66[0] == 0x08 && n66[1] == 0x00 && n66[2] == 24u, "noti66 reports 24 slots");
        }

        // Open event booster ticket 50024322 via CMD 160 -> expands 24 -> 25
        const auto tkt = store.add_inventory_item(acc, role_id, 50024322u, 1u, 0u);
        cap.clear();
        {
            Bytes p;
            put16(p, static_cast<std::uint16_t>(tkt.slot));
            put32(p, 50024322u);
            p.push_back(1); p.push_back(0); p.push_back(0); p.push_back(0);
            send_cmd(160, p);
        }
        require(cap.find_last(160, 1) && pkt_plain(seed, *cap.find_last(160, 1))[0] == 1, "booster slot ticket ok");
        require(store.load_account_char_slot_limit(acc) == 25u, "slot limit expanded to 25");
        require(cap.find_last(66, 0) != nullptr && pkt_plain(seed, *cap.find_last(66, 0))[2] == 25u, "noti66 reports 25 slots");

        // Cap at 100: CMD 64 refused with code 14 & no CERA deducted; CMD 160 refused & ticket kept.
        store.save_account_char_slot_limit(acc, 100u);
        const auto cera_cap = store.load_character_profile(acc, role_id).cera;
        cap.clear();
        send_cmd(64, build_cmd64_quick11(3000152u, true));
        require(cap.find_last(64, 1) && pkt_plain(seed, *cap.find_last(64, 1))[0] == 0 &&
                get16(pkt_plain(seed, *cap.find_last(64, 1)), 1) == 14u, "cap=100 cmd64 refused with 14");
        require(store.load_character_profile(acc, role_id).cera == cera_cap, "cap=100 does not deduct cera");

        const auto tkt2 = store.add_inventory_item(acc, role_id, 50024322u, 1u, 0u);
        cap.clear();
        {
            Bytes p;
            put16(p, static_cast<std::uint16_t>(tkt2.slot));
            put32(p, 50024322u);
            p.push_back(1); p.push_back(0); p.push_back(0); p.push_back(0);
            send_cmd(160, p);
        }
        require(cap.find_last(160, 1) && pkt_plain(seed, *cap.find_last(160, 1))[0] == 0, "cap=100 booster ticket refused");
        {
            const auto inv = store.native_inventory(acc, role_id);
            const bool kept = std::any_of(inv.begin(), inv.end(), [&](const auto& it) { return it.slot == tkt2.slot && it.template_id == 50024322u; });
            require(kept, "cap=100 does not consume ticket");
        }

        // Verify fresh session roster & character creation above legacy 16-slot limit (24 total).
        store.save_account_char_slot_limit(acc, 24u);
        for (int i = 2; i <= 23; ++i) {
            store.create_role(acc, "Extra" + std::to_string(i));
        }
        Captured cap2;
        const auto seed2 = dfo115::game_preface::new_seed();
        ns::NativeSession s2(store, seed2, [&](auto f) { cap2.frames.emplace_back(f.begin(), f.end()); },
                             [&](auto l) { cap2.logs.emplace_back(l); }, scen);
        std::uint16_t seq2 = 0;
        s2.start();
        { Bytes p; put_str(p, "shopuser"); p.push_back(0); require(s2.receive(make_req(seed2, 1554, seq2++, p)), "s2 precheck"); }
        { Bytes p; put_str(p, "shopuser"); put_str(p, "Local-Pass-123!"); p.resize(p.size() + 28); require(s2.receive(make_req(seed2, 1, seq2++, p)), "s2 login"); }
        cap2.clear();
        require(s2.receive(make_req(seed2, 8, seq2++, Bytes{255, 255, 2, 0, 0, 0, 0, 0})), "s2 roster");
        {
            const auto rp = pkt_plain(seed2, *cap2.find_last(2, 0));
            require(get16(rp, 3) == 24u && get16(rp, 13) == 23u, "s2 roster shows 23/24 chars");
        }
        // Create 24th character (slot 23) via CMD 5
        {
            Bytes cr{0};
            put_str(cr, "Slot24Hero");
            const byte opts[]{0, 0, 0, 0, 0, 0, 255, 0, 1, 0, 0, 0};
            cr.insert(cr.end(), std::begin(opts), std::end(opts));
            cap2.clear();
            require(s2.receive(make_req(seed2, 5, seq2++, cr)), "create 24th character");
            require(cap2.find_last(5, 1) && pkt_plain(seed2, *cap2.find_last(5, 1))[0] == 1 &&
                    get16(pkt_plain(seed2, *cap2.find_last(5, 1)), 1) == 23u, "24th character created at slot 23");
            require(store.roles(acc).size() == 24u, "24 characters persisted");
        }
        s2.close();
    }

    s.close();
    std::filesystem::remove(db_path, ec);
}
} // namespace

int main() {
    try {
        test_wire_codecs();
        test_real_catalog_files();
        test_session_end_to_end();
        std::cout << "native_shop_selftest: ALL PASS\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << '\n';
        return 1;
    }
}
