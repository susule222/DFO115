#include "../src/native_session.hpp"
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <unordered_map>

namespace ns = dfo115::native_session;
namespace nl = dfo115::native_login;
namespace gr = dfo115::game_request;
namespace nd = dfo115::native_disjoint;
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
Bytes build_cmd26(byte space, std::uint16_t target_id, const std::vector<nd::DisjointSlotEntry>& items) {
    Bytes p;
    p.push_back(space);
    put16(p, target_id);
    p.push_back(static_cast<byte>(items.size()));
    for (const auto& e : items) {
        put16(p, e.slot);
        put32(p, e.param);
    }
    return p;
}
Bytes build_cmd235(std::uint16_t target_actor, byte space, const std::vector<nd::DisjointSlotEntry>& items) {
    Bytes p;
    put16(p, target_actor);
    p.push_back(space);
    p.push_back(static_cast<byte>(items.size()));
    for (const auto& e : items) {
        put16(p, e.slot);
        put32(p, e.param);
    }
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

void test_wire_codecs() {
    // 1. CMD 26 single item + zero pad (Noekeon 16-byte aligned)
    {
        Bytes raw = build_cmd26(0u, 0xffffu, {{9u, 10001u}});
        raw.resize(16, 0);
        const auto req = nd::decode_cmd26_npc_disjoint(raw);
        require(req.has_value(), "cmd26 single decode");
        require(req->space == 0u && req->target_id == 0xffffu && req->items.size() == 1u, "cmd26 single fields");
        require(req->items[0].slot == 9u && req->items[0].param == 10001u, "cmd26 single item");
    }
    // 2. CMD 26 3-item batch matching user screenshot + pad
    {
        Bytes raw = build_cmd26(0u, 0xffffu, {{9u, 20001u}, {10u, 20002u}, {11u, 20003u}});
        raw.resize(32, 0);
        const auto req = nd::decode_cmd26_npc_disjoint(raw);
        require(req.has_value() && req->items.size() == 3u, "cmd26 batch decode");
        require(req->items[0].slot == 9u && req->items[1].slot == 10u && req->items[2].slot == 11u, "cmd26 batch slots");
    }
    // 3. CMD 26 avatar space=1
    {
        Bytes raw = build_cmd26(1u, 0xffffu, {{2u, 501550010u}});
        const auto req = nd::decode_cmd26_npc_disjoint(raw);
        require(req.has_value() && req->space == 1u && req->items[0].slot == 2u, "cmd26 avatar decode");
    }
    // 4. CMD 26 invalid inputs rejected
    {
        Bytes nonzero_pad = build_cmd26(0u, 0xffffu, {{9u, 10001u}});
        nonzero_pad.push_back(0x01);
        require(!nd::decode_cmd26_npc_disjoint(nonzero_pad).has_value(), "cmd26 reject nonzero tail");
        Bytes bad_count = build_cmd26(0u, 0xffffu, {});
        require(!nd::decode_cmd26_npc_disjoint(bad_count).has_value(), "cmd26 reject count=0");
        Bytes bad_space = build_cmd26(2u, 0xffffu, {{9u, 10001u}});
        require(!nd::decode_cmd26_npc_disjoint(bad_space).has_value(), "cmd26 reject space=2");
        Bytes truncated = build_cmd26(0u, 0xffffu, {{9u, 10001u}});
        truncated.pop_back();
        require(!nd::decode_cmd26_npc_disjoint(truncated).has_value(), "cmd26 reject truncated");
    }
    // 5. CMD 235 decode + 8-byte Combat pad
    {
        Bytes raw = build_cmd235(42u, 0u, {{9u, 10001u}});
        raw.resize(16, 0);
        const auto req = nd::decode_cmd235_player_disjoint(raw);
        require(req.has_value(), "cmd235 decode");
        require(req->target_actor == 42u && req->space == 0u && req->items.size() == 1u, "cmd235 fields");
        require(req->items[0].slot == 9u && req->items[0].param == 10001u, "cmd235 item");
    }
    // 6. ACK 26 byte-exact layout
    {
        const std::vector<std::uint16_t> removed{9u, 10u, 11u};
        const std::vector<nd::DisjointRewardEntry> rewards{
            {121u, nd::kClearCubeFragment, 24u},
            {122u, nd::kWhiteCubeFragment, 6u}
        };
        const auto ack26 = nd::encode_ack26_disjoint_ok(removed, 0u, 0xffffu, rewards);
        require(ack26.size() == 1 + 1 + 6 + 1 + 2 + 1 + 20, "ack26 exact size 32");
        require(ack26[0] == 1u && ack26[1] == 3u, "ack26 header");
        require(get16(ack26, 2) == 9u && get16(ack26, 4) == 10u && get16(ack26, 6) == 11u, "ack26 removed slots");
        require(ack26[8] == 0u && get16(ack26, 9) == 0xffffu && ack26[11] == 2u, "ack26 space/target/rew_cnt");
        require(get16(ack26, 12) == 121u && get32(ack26, 14) == 3037u && get32(ack26, 18) == 24u, "ack26 rew0");
        require(get16(ack26, 22) == 122u && get32(ack26, 24) == 3034u && get32(ack26, 28) == 6u, "ack26 rew1");

        // ACK 235 = ACK 26 + u32 new_gold + u32 new_endurance
        const auto ack235 = nd::encode_ack235_disjoint_ok(removed, 0u, 42u, rewards, 123456u, 97u);
        require(ack235.size() == ack26.size() + 8u, "ack235 exact size = ack26 + 8");
        require(get16(ack235, 9) == 42u, "ack235 target_actor");
        require(get32(ack235, ack235.size() - 8) == 123456u, "ack235 new_gold");
        require(get32(ack235, ack235.size() - 4) == 97u, "ack235 new_endurance");
    }
    // 7. Refusal and ACK 408 layouts
    {
        const auto ref = nd::encode_refusal(7u);
        require(ref.size() == 3u && ref[0] == 0u && get16(ref, 1) == 7u, "refusal layout");
        const std::vector<nd::DisjointRewardEntry> rewards{{121u, 3037u, 5u}};
        const auto ack408 = nd::encode_ack408_extract_ok(0u, 9u, rewards);
        require(ack408.size() == 15u && ack408[0] == 1u && ack408[1] == 0u &&
                get16(ack408, 2) == 9u && ack408[4] == 1u &&
                get16(ack408, 5) == 121u && get32(ack408, 7) == 3037u && get32(ack408, 11) == 5u,
                "ack408 exact layout");
    }
}

void test_end_to_end() {
    const auto db_path = std::filesystem::temp_directory_path() / "dfo115_disjoint_selftest.sqlite";
    std::error_code ec;
    std::filesystem::remove(db_path, ec);

    std::int64_t acc = 0;
    std::int64_t role_id = 0;
    std::uint32_t expected_clear_after_batch = 0;

    {
        dfo::Store store(db_path);
        store.enable_native_state();
        acc = store.register_account("disjointuser", "Local-Pass-123!");
        role_id = store.create_role(acc, "DisjointHero");

        // Pre-seed 3 equipment items matching the user screenshot (slots 9, 10, 11),
        // 1 consumable in slot 65, and 50 existing Clear Cube Fragments in material slot 121.
        store.put_native_inventory(acc, role_id, 9, 20001u, 0u, 30u);
        store.put_native_inventory(acc, role_id, 10, 20002u, 0u, 30u);
        store.put_native_inventory(acc, role_id, 11, 20003u, 0u, 30u);
        store.put_native_inventory(acc, role_id, 12, 20004u, 0u, 40u); // kept for CMD 235
        store.put_native_inventory(acc, role_id, 65, 1000u, 5u, 0u);   // consumable (must refuse)
        store.put_native_inventory(acc, role_id, 121, nd::kClearCubeFragment, 50u, 0u);
        const auto av = store.add_avatar_item(acc, role_id, 501550010u);

        ns::Scenario scen{38, 0, 561, 234, {{10, 196, 2670, 142}}};
        scen.full_systems_enabled = true;
        scen.skill_tree_enabled = true;

        Captured cap;
        const auto seed = dfo115::game_preface::new_seed();
        ns::NativeSession s(store, seed, [&](auto f) { cap.frames.emplace_back(f.begin(), f.end()); },
                            [&](auto l) { cap.logs.emplace_back(l); }, scen);
        std::uint16_t seq = 0;
        login_and_enter(s, seed, seq, "disjointuser", "Local-Pass-123!");

        // 1. Batch disassemble 3 equipment items via CMD 26 (Noekeon slot 12)
        // Compute expected yields for slots 9,10,11 (dur=30, fame=0, lv=1):
        //   3037: (5 + 0 + 3) * 3 = 24
        //   20001%4=1 (3034): 2; 20002%4=2 (3035): 2; 20003%4=3 (3036): 2
        {
            cap.clear();
            const Bytes body = build_cmd26(0u, 0xffffu, {{9u, 20001u}, {10u, 20002u}, {11u, 20003u}});
            require(s.receive(make_req(seed, 26, seq++, body)), "cmd26 batch stays open");
            const auto* ack_raw = cap.find_last(26, 1);
            require(ack_raw != nullptr, "ack26 received");
            const auto pl = pkt_plain(seed, *ack_raw);
            require(pl[0] == 1u && pl[1] == 3u, "ack26 ok=1 removed=3");
            require(get16(pl, 2) == 9u && get16(pl, 4) == 10u && get16(pl, 6) == 11u, "ack26 removed 9,10,11");
            require(pl[8] == 0u && get16(pl, 9) == 0xffffu && pl[11] == 4u, "ack26 4 reward rows");

            // Check reward_delta for 3037 is 24 (NOT 74!)
            std::unordered_map<std::uint32_t, std::pair<std::uint16_t, std::uint32_t>> rew_map;
            for (std::size_t i = 0; i < 4; ++i) {
                const std::size_t off = 12 + i * 10;
                rew_map[get32(pl, off + 2)] = {get16(pl, off), get32(pl, off + 6)};
            }
            require(rew_map[nd::kClearCubeFragment].first == 121u && rew_map[nd::kClearCubeFragment].second == 24u,
                    "ack26 clear cube delta is 24 (not stacked total 74)");
            require(rew_map[nd::kWhiteCubeFragment].second == 2u, "ack26 white cube delta 2");
            require(rew_map[nd::kRedCubeFragment].second == 2u, "ack26 red cube delta 2");
            require(rew_map[nd::kBlueCubeFragment].second == 2u, "ack26 blue cube delta 2");
            require(cap.find_last(13, 0) != nullptr, "noti13 inventory refresh emitted");

            // Verify Store state
            std::unordered_map<int, dfo::NativeInventoryItem> inv;
            for (const auto& it : store.native_inventory(acc, role_id)) inv[it.slot] = it;
            require(!inv.count(9) && !inv.count(10) && !inv.count(11), "slots 9,10,11 deleted from DB");
            require(inv.count(12) && inv.count(65), "untouched slots preserved");
            require(inv[121].template_id == nd::kClearCubeFragment && inv[121].data == 74u,
                    "clear cube stack persisted as 50 + 24 = 74");
            expected_clear_after_batch = 74u;
        }

        // 2. Refuse non-equipment consumable slot 65
        {
            cap.clear();
            const Bytes body = build_cmd26(0u, 0xffffu, {{65u, 1000u}});
            require(s.receive(make_req(seed, 26, seq++, body)), "cmd26 refusal stays open");
            const auto* ack_raw = cap.find_last(26, 1);
            require(ack_raw != nullptr, "ack26 refusal received");
            const auto pl = pkt_plain(seed, *ack_raw);
            require(pl[0] == 0u && get16(pl, 1) == 1u, "ack26 refuses consumable slot");
            bool has_65 = false;
            for (const auto& it : store.native_inventory(acc, role_id)) {
                if (it.slot == 65) has_65 = true;
            }
            require(has_65, "consumable slot 65 untouched");
        }

        // 3. Duplicate slot protection & player disassembler CMD 235 (Combat slot 11)
        {
            auto ej = store.load_expert_job(acc, role_id);
            ej.job = 3u;
            ej.shop_level = 5u;
            ej.shop_endurance = 100u;
            ej.exp = 0u;
            store.save_expert_job(acc, role_id, ej);
            const auto prof = store.load_character_profile(acc, role_id);

            cap.clear();
            // Submit slot 12 twice to verify deduplication (only 1 item removed, endurance 100 -> 99)
            const Bytes body = build_cmd235(static_cast<std::uint16_t>(role_id), 0u, {{12u, 20004u}, {12u, 20004u}});
            require(s.receive(make_req(seed, 235, seq++, body)), "cmd235 stays open");
            const auto* ack_raw = cap.find_last(235, 1);
            require(ack_raw != nullptr, "ack235 received");
            const auto pl = pkt_plain(seed, *ack_raw);
            require(pl[0] == 1u && pl[1] == 1u && get16(pl, 2) == 12u, "ack235 deduplicated slot 12");
            require(pl[4] == 0u && get16(pl, 5) == static_cast<std::uint16_t>(role_id), "ack235 space/actor");
            const std::uint8_t rew_cnt = pl[7];
            require(rew_cnt == 3u, "ack235 lv5 disassembler yields clear + color + gold cube");
            const std::size_t tail = 8 + static_cast<std::size_t>(rew_cnt) * 10u;
            require(get32(pl, tail) == prof.gold, "ack235 trailing new_gold");
            require(get32(pl, tail + 4) == 99u, "ack235 trailing new_endurance == 99");
            require(cap.find_last(205, 0) != nullptr, "noti205 expert job info emitted");
            require(cap.find_last(13, 0) != nullptr, "noti13 emitted after cmd235");

            const auto ej_after = store.load_expert_job(acc, role_id);
            require(ej_after.shop_endurance == 99u && ej_after.exp == 10u, "endurance and exp persisted");

            // clear delta for slot 12 (dur=40, lv=5 -> bonus 120%): (5+0+4)*120/100 = 10
            expected_clear_after_batch += 10u;
        }

        // 4. Avatar disassembly via CMD 26 (space=1)
        {
            cap.clear();
            const Bytes body = build_cmd26(1u, 0xffffu, {{av.slot, av.template_id}});
            require(s.receive(make_req(seed, 26, seq++, body)), "cmd26 avatar stays open");
            const auto* ack_raw = cap.find_last(26, 1);
            require(ack_raw != nullptr, "ack26 avatar received");
            const auto pl = pkt_plain(seed, *ack_raw);
            require(pl[0] == 1u && pl[1] == 1u && get16(pl, 2) == av.slot && pl[4] == 1u, "ack26 avatar ok");
            require(store.load_avatar_inventory(acc, role_id).empty(), "avatar deleted from DB");

            bool saw_normal_n13 = false, saw_avatar_n13 = false;
            for (const auto& f : cap.find_all(13, 0)) {
                const auto n = pkt_plain(seed, f);
                if (!n.empty() && n[0] == 0u) saw_normal_n13 = true;
                if (!n.empty() && n[0] == 1u) saw_avatar_n13 = true;
            }
            require(saw_normal_n13 && saw_avatar_n13, "both normal and avatar NOTI 13 emitted");

            bool has_emblem = false;
            for (const auto& it : store.native_inventory(acc, role_id)) {
                if (it.slot >= 289 && it.slot <= 360 &&
                    it.template_id == nd::kRedEmblemBase + (av.template_id % 5u) && it.data == 1u) {
                    has_emblem = true;
                }
            }
            require(has_emblem, "avatar disassembly granted emblem in slots 289..360");
            expected_clear_after_batch += 15u;
        }

        // 5. CMD 408 sends well-formed 3-byte refusal (not malformed 2-byte {1,0})
        {
            cap.clear();
            const Bytes body(8, 0);
            require(s.receive(make_req(seed, 408, seq++, body)), "cmd408 stays open");
            const auto* ack_raw = cap.find_last(408, 1);
            require(ack_raw != nullptr, "ack408 received");
            const auto pl = pkt_plain(seed, *ack_raw);
            require(pl.size() >= 3u && pl[0] == 0u && get16(pl, 1) == 1u, "ack408 well-formed refusal");
        }
    }

    // 6. Reopen Store to confirm persistence across restarts
    {
        dfo::Store reopened(db_path);
        reopened.enable_native_state();
        std::unordered_map<int, dfo::NativeInventoryItem> inv;
        for (const auto& it : reopened.native_inventory(acc, role_id)) inv[it.slot] = it;
        require(!inv.count(9) && !inv.count(10) && !inv.count(11) && !inv.count(12), "reopen: equipment stays deleted");
        require(inv[121].template_id == nd::kClearCubeFragment && inv[121].data == expected_clear_after_batch,
                "reopen: clear cube count persisted accurately");
        require(reopened.load_avatar_inventory(acc, role_id).empty(), "reopen: avatar stays deleted");
        const auto ej = reopened.load_expert_job(acc, role_id);
        require(ej.shop_endurance == 99u && ej.exp == 10u, "reopen: disassembler endurance/exp persisted");
    }

    std::filesystem::remove(db_path, ec);
}
} // namespace

int main() {
    test_wire_codecs();
    test_end_to_end();
    std::cout << "native_disjoint_selftest: PASS\n";
    return 0;
}
