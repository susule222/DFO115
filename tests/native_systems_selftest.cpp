#include <algorithm>
#include <filesystem>
#include <fstream>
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
#include "native_item_catalog.hpp"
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
        dfo115::native_quest::Catalog qcat;
        if (!qcat.load_from_file("runtime/native/quests_115us.tsv")) {
            const auto tsv = std::filesystem::temp_directory_path() / "dfo115_systems_selftest_quests.tsv";
            {
                std::ofstream out(tsv);
                out << "Q\t3145\t[epic]\t[clear map]\t-1\t1\t10000\t0\t0\t0\t[all]\t\t76126\t\n"
                    << "Q\t4873\t[epic]\t[meet npc]\t-1\t5\t10000\t0\t0\t0\t[all]\t3145\t1\t\n";
            }
            require(qcat.load_from_file(tsv), "load fallback quest catalog");
            std::filesystem::remove(tsv, ec);
        }
        std::unordered_set<std::uint16_t> act, done;
        const auto avail0 = qcat.acceptable_ids(10, 0, act, done);
        require(!avail0.empty() && std::find(avail0.begin(), avail0.end(), 3145u) != avail0.end(), "avail quests has 3145");
        const auto avail_done = qcat.acceptable_ids(10, 0, act, {3145});
        require(std::find(avail_done.begin(), avail_done.end(), 3145u) == avail_done.end(), "completed 3145 excluded");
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

        // 7b. Zero-durability equipment fame, PVF catalog fame, worn avatars, and GM reconcile
        require(dfo115::native_fame::item_fame(20002u, 0u, 0u, nullptr) == 120u, "zero-dur accessory fallback nonzero");
        {
            dfo115::native_item::Catalog fcat;
            const auto ftsv = std::filesystem::temp_directory_path() / "dfo115_systems_selftest_items_fame.tsv";
            {
                std::ofstream out(ftsv);
                out << "20002\tE\t0\t1\t77\n"
                    << "10400\tE\t60\t1\t15\n"
                    << "501550010\tX\t0\t1\t420\n"
                    << "1000\tC\t0\t1000\n";
            }
            require(fcat.load_from_file(ftsv), "load 4/5-col item catalog");
            std::filesystem::remove(ftsv, ec);
            require(fcat.find(20002u)->fame == 77u && fcat.find(1000u)->fame == 0u, "5-col optional fame");
            const std::vector<dfo::Store::AvatarItemRecord> avs{{0, 501550010u, 0, 0, 1}};
            const auto fb_pvf = dfo115::native_fame::calculate(
                15, {}, {{19, 20002u, 0, 0, 1}, {14, 10400u, 0, 60, 1}}, 0, 0, false, 0, avs, &fcat);
            require(fb_pvf.equipment == 92u && fb_pvf.avatars == 420u &&
                    fb_pvf.total() == 475u + 92u + 420u, "pvf fame + avatar fame");

            // Reconcile preserves GM override across equip/unequip and keeps max_fame monotonic
            dfo::Store::CharacterProfile p{};
            p.level = 15;
            p.fame = 42000u;
            auto r1 = dfo115::native_fame::reconcile(p, 500u);
            require(r1.cur_fame == 42000u && r1.max_fame == 42000u &&
                    r1.fame_bonus == 41500 && r1.fame_base_calc == 500, "reconcile anchors GM fame");
            p.fame = r1.cur_fame; p.max_fame = r1.max_fame;
            p.fame_bonus = r1.fame_bonus; p.fame_base_calc = r1.fame_base_calc;
            auto r2 = dfo115::native_fame::reconcile(p, 680u); // equip +180
            require(r2.cur_fame == 42180u && r2.max_fame == 42180u && r2.fame_bonus == 41500, "reconcile tracks equip +180");
            p.fame = r2.cur_fame; p.max_fame = r2.max_fame;
            p.fame_bonus = r2.fame_bonus; p.fame_base_calc = r2.fame_base_calc;
            auto r3 = dfo115::native_fame::reconcile(p, 500u); // unequip -180
            require(r3.cur_fame == 42000u && r3.max_fame == 42180u && r3.fame_bonus == 41500, "reconcile keeps max_fame monotonic");
            p.fame = 0u; // GM clears back to auto
            auto r4 = dfo115::native_fame::reconcile(p, 500u);
            require(r4.cur_fame == 500u && r4.fame_bonus == 0 && r4.max_fame == 42180u, "reconcile resets on GM fame=0");

            // Store persistence of max_fame / fame_bonus / fame_base_calc
            auto sp = store.load_character_profile(acc, rid);
            sp.fame = 42000u; sp.max_fame = 42180u; sp.fame_bonus = 41500; sp.fame_base_calc = 500;
            store.save_character_profile(acc, rid, sp);
            const auto sp2 = store.load_character_profile(acc, rid);
            require(sp2.fame == 42000u && sp2.max_fame == 42180u &&
                    sp2.fame_bonus == 41500 && sp2.fame_base_calc == 500, "store persists fame tracking cols");
            const auto sums = store.load_account_char_summaries(acc);
            require(!sums.empty() && sums[0].fame == 42000u && sums[0].max_fame == 42180u, "summary exposes max_fame");
        }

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
        require(dfo115::native_misc::encode_story_digest_level(10) == dfo115::native_misc::Bytes({10, 0, 0, 0}), "noti 1370");
        require(dfo115::native_misc::encode_story_digest_ack() == dfo115::native_misc::Bytes({1}), "ack 1438");

        // 12. Item catalog classification, tab-strict grants, >255 slots, and misclassified repair
        dfo115::native_item::Catalog icat;
        bool loaded_real_items = icat.load_from_file("runtime/native/items_115us.tsv");
        if (!loaded_real_items) {
            icat.add_entry({1000u, 1000u, 0u, dfo115::native_item::Category::Consumable});
            icat.add_entry({10400u, 1u, 60u, dfo115::native_item::Category::Equipment});
            icat.add_entry({20002u, 1u, 0u, dfo115::native_item::Category::Equipment});
            icat.add_entry({22002u, 1u, 0u, dfo115::native_item::Category::Equipment});
            icat.add_entry({24002u, 1u, 0u, dfo115::native_item::Category::Equipment});
            icat.add_entry({990001u, 999999u, 0u, dfo115::native_item::Category::Material});
            icat.add_entry({990002u, 1000u, 0u, dfo115::native_item::Category::Quest});
            icat.add_entry({990003u, 999999u, 0u, dfo115::native_item::Category::Profession});
            icat.add_entry({990004u, 1000u, 0u, dfo115::native_item::Category::Emblem});
            icat.finalize();
        }
        auto make_policy = [&](std::uint32_t tpl) -> std::optional<dfo::Store::InventoryGrantPolicy> {
            const auto* def = icat.find(tpl);
            if (!def || !dfo115::native_item::is_space0_category(def->category)) return std::nullopt;
            const auto r = dfo115::native_item::slot_range_for(def->category, 0);
            dfo::Store::InventoryGrantPolicy p{};
            p.slot_min = r.min_slot;
            p.slot_max = r.unlocked_max;
            p.stack_slot_max = r.hard_max;
            p.stackable = dfo115::native_item::is_stackable_category(def->category);
            p.stack_limit = p.stackable ? def->stack_limit : 1u;
            p.durability = p.stackable ? 0u : def->durability;
            p.allow_quickslots = (def->category == dfo115::native_item::Category::Consumable);
            return p;
        };
        const auto* d1000 = icat.find(1000u);
        const auto* d10400 = icat.find(10400u);
        const auto* d20002 = icat.find(20002u);
        const auto* d22002 = icat.find(22002u);
        const auto* d24002 = icat.find(24002u);
        require(d1000 && d1000->category == dfo115::native_item::Category::Consumable, "1000 is consumable");
        require(d10400 && d10400->category == dfo115::native_item::Category::Equipment && d10400->durability == 60u, "10400 is eq dur 60");
        require(d20002 && d20002->category == dfo115::native_item::Category::Equipment, "20002 is equipment");
        require(d22002 && d22002->category == dfo115::native_item::Category::Equipment, "22002 is equipment");
        require(d24002 && d24002->category == dfo115::native_item::Category::Equipment, "24002 is equipment");
        if (loaded_real_items) {
            const auto* d26001 = icat.find(26001u);
            const auto* d26518 = icat.find(26518u);
            const auto* d63226 = icat.find(63226u);
            const auto* d63500 = icat.find(63500u);
            const auto* d_aura = icat.find(101590229u);
            const auto* d_wpnav = icat.find(101600001u);
            const auto* d_av = icat.find(501550010u);
            require(d10400->fame == 1u && d20002->fame == 3u, "real PVF [fame value] populated");
            require(d26001 && d26001->fame == 315u, "real PVF title table[1]=315");
            require(d26518 && d26518->fame == 601u, "real PVF title add+table[4]=601");
            require(d63226 && d63226->fame == 810u, "real PVF creature add+table[7]=810");
            require(d63500 && d63500->fame == 21u, "real PVF artifact table[1]=21");
            require(d_aura && d_aura->fame == 140u, "real PVF aurora avatar table[1]=140");
            require(d_wpnav && d_wpnav->fame == 72u, "real PVF weapon avatar table[1]=72");
            require(d_av && d_av->fame == 46u, "real PVF advanced avatar grade=2 -> 46");
        }

        const auto rid2 = store.create_role(acc, "CatSlayer");
        // Put misclassified accessories in consumable slots 66..68, consumable in 65 and quickslot 1.
        store.put_native_inventory(acc, rid2, 1, 1000, 5, 0);
        store.put_native_inventory(acc, rid2, 65, 1000, 41, 0);
        store.put_native_inventory(acc, rid2, 66, 20002, 1, 0);
        store.put_native_inventory(acc, rid2, 67, 24002, 1, 0);
        store.put_native_inventory(acc, rid2, 68, 22002, 1, 0);
        const auto rep_count = store.repair_inventory_classification(acc, rid2, make_policy);
        require(rep_count == 3, "repaired 3 misclassified accessories");
        require(store.repair_inventory_classification(acc, rid2, make_policy) == 0, "repair is idempotent");
        auto inv2 = store.native_inventory(acc, rid2);
        auto find_slot = [&](int s) -> const dfo::NativeInventoryItem* {
            for (const auto& it : inv2) if (it.slot == s) return &it;
            return nullptr;
        };
        require(find_slot(1) && find_slot(1)->template_id == 1000 && find_slot(1)->data == 5, "quickslot 1 preserved");
        require(find_slot(65) && find_slot(65)->template_id == 1000 && find_slot(65)->data == 41, "consumable 65 preserved");
        require(find_slot(9) && find_slot(9)->template_id == 20002 && find_slot(9)->data == 0, "20002 moved to eq slot 9");
        require(find_slot(10) && find_slot(10)->template_id == 24002 && find_slot(10)->data == 0, "24002 moved to eq slot 10");
        require(find_slot(11) && find_slot(11)->template_id == 22002 && find_slot(11)->data == 0, "22002 moved to eq slot 11");
        require(!find_slot(66) && !find_slot(67) && !find_slot(68), "old consumable slots vacated");

        // Equipment never stacks (2x 10400 occupies 2 distinct slots with data=0, dur=60)
        const auto eq_two = store.grant_inventory_item(acc, rid2, 10400u, 2u, *make_policy(10400u));
        require(eq_two.size() == 2 && eq_two[0].slot == 12 && eq_two[1].slot == 13 &&
                eq_two[0].data == 0 && eq_two[0].durability == 60 &&
                eq_two[1].data == 0 && eq_two[1].durability == 60, "equipment non-stackable");

        // Verify Material (121..160), Quest (177..216), Profession (233..272), Emblem (289..360) ranges
        dfo::Store::InventoryGrantPolicy mat_p{121, 160, 176, 999999, 0, true, false};
        dfo::Store::InventoryGrantPolicy qst_p{177, 216, 232, 1000, 0, true, false};
        dfo::Store::InventoryGrantPolicy pro_p{233, 272, 288, 999999, 0, true, false};
        dfo::Store::InventoryGrantPolicy emb_p{289, 360, 360, 1000, 0, true, false};
        require(store.grant_inventory_item(acc, rid2, 990001u, 3u, mat_p)[0].slot == 121, "material slot 121");
        require(store.grant_inventory_item(acc, rid2, 990002u, 2u, qst_p)[0].slot == 177, "quest slot 177");
        require(store.grant_inventory_item(acc, rid2, 990003u, 4u, pro_p)[0].slot == 233, "profession slot 233");
        const auto emb_row = store.grant_inventory_item(acc, rid2, 990004u, 5u, emb_p);
        require(emb_row[0].slot == 289, "emblem slot 289 (>255)");
        // Verify NOTI 13 serializes >255 slots cleanly
        const auto inv2_after = store.native_inventory(acc, rid2);
        std::vector<dfo115::native_inventory::OrdinaryItem> wire_rows;
        for (const auto& it : inv2_after)
            wire_rows.push_back({static_cast<std::uint16_t>(it.slot), it.template_id, it.data, it.durability});
        require(dfo115::native_inventory::normal_bag(wire_rows).size() == 5 + wire_rows.size() * 181, "noti 13 >255");

        // Tab-full must throw and never spill into another tab
        const auto rid3 = store.create_role(acc, "FullTabSlayer");
        for (int i = 0; i < 40; ++i) {
            (void)store.grant_inventory_item(acc, rid3, 20002u, 1u, *make_policy(20002u));
        }
        bool eq_full_rejected = false;
        try {
            (void)store.grant_inventory_item(acc, rid3, 20002u, 1u, *make_policy(20002u));
        } catch (const dfo::NativeInventoryMoveRejected&) {
            eq_full_rejected = true;
        }
        require(eq_full_rejected, "equipment tab full rejects without overflow");
        require(store.native_inventory(acc, rid3).size() == 40, "no spillover row written");

        // Consumable stack merges up to cap and rolls to next slot within 65..104
        const auto c1 = store.grant_inventory_item(acc, rid3, 1000u, 998u, *make_policy(1000u));
        require(c1.size() == 1 && c1[0].slot == 65 && c1[0].data == 998u, "consumable first stack");
        const auto c2 = store.grant_inventory_item(acc, rid3, 1000u, 5u, *make_policy(1000u));
        require(c2.size() == 2 && c2[0].slot == 65 && c2[0].data == 1000u &&
                c2[1].slot == 66 && c2[1].data == 3u, "consumable merge & rollover");
    }

    std::filesystem::remove(tmp, ec);
    std::cout << "native_systems_selftest OK\n";
    return 0;
}
