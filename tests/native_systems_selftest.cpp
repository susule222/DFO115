#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <unordered_set>
#include "native_quest.hpp"
#include "native_fame.hpp"
#include "native_buff.hpp"
#include "native_profession.hpp"
#include "native_guild.hpp"
#include "native_events.hpp"
#include "native_misc_systems.hpp"
#include "native_stats_layout.hpp"
#include "store.hpp"

static void require(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}

int main() {
    const auto tmp = std::filesystem::temp_directory_path() / "dfo115_systems_selftest.sqlite";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);

    {
        dfo::Store store(tmp);
        store.enable_native_state();
        const auto acc = store.register_account("sysuser", "SysPass123!");
        const auto rid = store.create_role(acc, "SysSlayer");

        // 1. Character profile + leveling
        auto prof = store.load_character_profile(acc, rid);
        prof.level = 10;
        prof.gold = 50000;
        store.save_character_profile(acc, rid, prof);
        require(store.load_character_profile(acc, rid).level == 10, "profile level");

        // 2. Quests: accept -> progress -> complete -> verify available list & wire codecs
        std::unordered_set<std::uint16_t> act, done;
        const auto avail0 = dfo115::native_quest::acceptable_ids(10, act, done);
        require(!avail0.empty(), "avail quests");
        store.accept_quest(acc, rid, 3145, 0);
        store.update_quest_progress(acc, rid, 3145, 1);
        auto qs = store.load_quests(acc, rid);
        require(qs.size() == 1 && qs[0].status == "active" && qs[0].progress == 1, "active quest");
        store.complete_quest(acc, rid, 3145);
        qs = store.load_quests(acc, rid);
        require(qs.size() == 1 && qs[0].status == "completed", "completed quest");
        require(dfo115::native_quest::encode_available_quests(10, {3146, 3148}).size() > 4, "noti 21");
        require(dfo115::native_quest::encode_completed_quests({3145}).size() == 8, "noti 342");
        require(dfo115::native_quest::encode_quest_triggers_empty().size() == 12, "noti 561");
        const auto a31 = dfo115::native_quest::encode_quest_accepted(3145, 1);
        require(a31.size() == 8 && a31[0] == 1, "ack 31");
        const auto a34 = dfo115::native_quest::encode_quest_finished(3145, 500);
        require(a34.size() == 11 && a34[0] == 1, "ack 34");

        // 3. Generalized inventory / equip / consume
        const auto added = store.add_inventory_item(acc, rid, 1000, 10, 0);
        require(added.data == 10, "add item");
        const auto rem = store.consume_inventory_item(acc, rid, static_cast<std::uint16_t>(added.slot), 3);
        require(rem && rem->data == 7, "consume item");
        const auto gear = store.add_inventory_item(acc, rid, 10400, 1, 60, 10);
        store.equip_any_item(acc, rid, static_cast<std::uint16_t>(gear.slot), 14);
        store.unequip_any_item(acc, rid, 14, static_cast<std::uint16_t>(gear.slot));

        // 4. Buffs & swap
        store.upsert_buff(acc, rid, {5001, 10, 20, 1, 0, "event"});
        const auto buffs = store.load_buffs(acc, rid, 1700000000);
        require(buffs.size() == 1 && buffs[0].buff_index == 5001, "load buff");
        const std::array<dfo115::native_buff::VariousBuffEntry, 1> wire_b{{{5001, 10, 20, 1}}};
        const auto n473 = dfo115::native_buff::encode_various_buff_add(wire_b);
        require(n473.size() == 17 && n473[0] == 1, "noti 473");
        const std::array<std::uint32_t, 1> rm_b{{5001}};
        const auto n474 = dfo115::native_buff::encode_various_buff_remove(rm_b);
        require(n474.size() == 5 && n474[0] == 1, "noti 474");
        store.save_buff_swap_entry(acc, rid, {46, 0, 10400, 0});
        require(store.load_buff_swap(acc, rid).size() == 1, "buff swap");

        // 5. Profession / Expert Job
        dfo::Store::ExpertJobState ej;
        ej.job = dfo115::native_profession::job_alchemist;
        ej.level = 2; ej.recipes = {1001, 1002}; ej.shop_level = 2; ej.shop_endurance = 80;
        store.save_expert_job(acc, rid, ej);
        const auto ej2 = store.load_expert_job(acc, rid);
        require(ej2.job == 2 && ej2.recipes.size() == 2 && ej2.shop_endurance == 80, "expert job");
        const auto n205 = dfo115::native_profession::encode_expert_job_info(ej2.giveup_count, ej2.job, ej2.recipes, ej2.rarities, ej2.shop_level, ej2.shop_endurance);
        require(n205.size() == 11 && n205[1] == 2 && n205[2] == 2, "noti 205");
        require(dfo115::native_profession::encode_repair_success(50000, 100).size() == 9, "ack 236");
        require(dfo115::native_profession::encode_upgrade_success(50000, 3, 100).size() == 13, "ack 240");

        // 6. Guild + Guild content + attendance + cargo + board
        const auto g = store.create_guild(acc, rid, "TestGuild", "Hello 115US");
        require(g.id > 0 && store.guild_name_exists("TestGuild"), "guild create");
        require(store.search_guilds("Test").size() == 1, "guild search");
        store.upsert_guild_content({g.id, 1, 10, 1, 2000000000});
        const auto gcontents = store.load_guild_contents(g.id);
        require(gcontents.size() == 1, "guild content");
        require(dfo115::native_guild::encode_guild_info(g, gcontents, 0, 1).size() > 60, "noti 70");
        const auto coins = store.mark_guild_attendance(acc, rid, g.id, 20000);
        require(coins == 10, "guild attendance");
        const auto coins_dup = store.mark_guild_attendance(acc, rid, g.id, 20000);
        require(coins_dup == 10, "guild attendance idempotent");
        const auto post = store.add_guild_board_post(g.id, rid, "SysSlayer", "Hi!");
        require(store.load_guild_board(g.id).size() == 1, "guild board add");
        store.delete_guild_board_post(g.id, post.post_id);
        require(store.load_guild_board(g.id).empty(), "guild board del");
        store.upsert_guild_cargo(g.id, {1, 1000, 5, 0, 1});
        require(dfo115::native_guild::encode_guild_cargo_noti(120, store.load_guild_cargo(g.id)).size() == 6 + 181, "noti 237");

        // 7. Fame calculation + NOTI 2 mode 1 offset (+0x13 of raw250, offset 24)
        const auto fb = dfo115::native_fame::calculate(10, {{14, 10400, 0, 60, 1}}, {}, 8, buffs.size(), true, gcontents.size());
        require(fb.total() > 0 && fb.equipment == 180 && fb.guild == 160 && fb.buffs == 50, "fame calc");
        const auto n2m1 = dfo115::native_stats::actor_addition({1, {1, 1}, 0, {}, 221u});
        require(n2m1.size() == 509 && n2m1[24] == 221 && n2m1[25] == 0 && n2m1[26] == 0 && n2m1[27] == 0, "noti 2 mode 1 fame");

        // 8. Events & Claims
        store.save_event_state(acc, rid, 115, "{\"active\":true}");
        require(store.load_events(acc, rid).size() == 1, "event state");
        require(!store.has_event_claim(acc, rid, 320, 0), "no claim yet");
        store.record_event_claim(acc, rid, 320, 0);
        require(store.has_event_claim(acc, rid, 320, 0), "claim recorded");
        require(dfo115::native_events::encode_event_action_success(115).size() == 45, "ack 680");

        // 9. Misc (Sort/Delete PB + TitleBook)
        const auto sort_ack = dfo115::native_misc::encode_sort_items_ack(0, 0);
        require(dfo115::native_misc::decode_sort_items_space(sort_ack) == 0, "sort pb");
        store.upsert_titlebook_entry(acc, rid, {101, 0, 1, 1000, 0, 1});
        require(store.load_titlebook(acc, rid).size() == 1, "titlebook");
        require(dfo115::native_misc::encode_titlebook_quests(store.load_titlebook(acc, rid)).size() == 4 + 10 + 16, "noti 345");
        require(dfo115::native_misc::encode_npc_shop_limits_empty_ack().size() == 17, "ack 707");
        require(dfo115::native_guild::encode_guild_member_list_ack({}).size() == 3, "ack 67 empty");
        const auto a67 = dfo115::native_guild::encode_guild_member_list_ack(g.id, "TestGuild", true, false);
        require(a67[0] == 1 && a67.size() == 1 + 4 + 4 + 9 + 2 + 2, "ack 67 header");
        const auto a140 = dfo115::native_guild::encode_guild_member_list_ack(g.id, "TestGuild", true, true);
        require(a140.size() == a67.size() + 4, "ack 140 tail");

        // 10. Personal Safe (space=2) & Account Vault (space=0x2d) NOTI 13 codecs
        const auto safe = dfo115::native_inventory::cargo_space(2, 24);
        require(safe == dfo115::native_inventory::Bytes({0x02, 0x18, 0x00, 0x00, 0x00}), "noti 13 space=2");
        const auto vault = dfo115::native_inventory::cargo_space(0x2d, 8);
        require(vault == dfo115::native_inventory::Bytes({0x2d, 0x08, 0x00, 0x00, 0x00}), "noti 13 space=0x2d");
        auto throws = [](auto fn) {
            try { fn(); } catch (const std::runtime_error&) { return true; }
            return false;
        };
        require(throws([] { (void)dfo115::native_inventory::cargo_space(0, 8); }), "cargo bad space");
        require(throws([] { (void)dfo115::native_inventory::cargo_space(2, 0); }), "cargo zero cap");
        require(throws([] { (void)dfo115::native_inventory::cargo_space(2, 12); }), "cargo non-mult8 cap");

        // 11. Seen Cinematics (NOTI 1352 / CMD 1417) & Story Digest (NOTI 1370 / CMD 1438)
        store.record_seen_cinematic(acc, 10);
        store.record_seen_cinematic(acc, 39999);
        store.record_seen_cinematic(acc, 10); // idempotent
        const auto seen_ids = store.load_seen_cinematics(acc);
        require(seen_ids.size() == 2 && seen_ids[0] == 10 && seen_ids[1] == 39999, "seen cinematics store");
        const auto mask = dfo115::native_misc::encode_seen_cinematics_mask(seen_ids);
        require(mask.size() == 5004 && mask[0] == 0x88 && mask[1] == 0x13 &&
                mask[4 + (10 >> 3)] == (1u << (10 & 7u)) &&
                mask[4 + (39999 >> 3)] == (1u << (39999 & 7u)), "noti 1352 mask");
        const auto mask_all = dfo115::native_misc::encode_seen_cinematics_all();
        require(mask_all.size() == 5004 && mask_all[0] == 0x88 && mask_all[1] == 0x13 &&
                mask_all[4] == 0xff && mask_all[5003] == 0xff, "noti 1352 all");
        const std::array<dfo115::native_misc::byte, 2> cid_ok{0x0a, 0x00};
        require(dfo115::native_misc::decode_record_seen_cinematic(cid_ok) == 10, "cmd 1417 ok");
        const std::array<dfo115::native_misc::byte, 2> cid_bad{0x40, 0x9c}; // 40000
        require(!dfo115::native_misc::decode_record_seen_cinematic(cid_bad).has_value(), "cmd 1417 oob");
        require(store.load_story_digest_level(acc, rid) == 0, "digest initial 0");
        store.save_story_digest_level(acc, rid, 10);
        store.save_story_digest_level(acc, rid, 5); // monotonic MAX
        require(store.load_story_digest_level(acc, rid) == 10, "digest monotonic max");
        const auto n1370 = dfo115::native_misc::encode_story_digest_level(10);
        require(n1370 == dfo115::native_misc::Bytes({10, 0, 0, 0}), "noti 1370");
        require(dfo115::native_misc::encode_story_digest_ack() == dfo115::native_misc::Bytes({1}), "ack 1438");
    }

    std::filesystem::remove(tmp, ec);
    std::cout << "native_systems_selftest OK\n";
    return 0;
}
