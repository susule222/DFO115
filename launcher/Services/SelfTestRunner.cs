using System.IO.Compression;
using System.Text;
using DFO115USLauncher.Models;

namespace DFO115USLauncher.Services;

public static class SelfTestRunner
{
    public static int Run(string serverRoot)
    {
        var tempRoot = Path.Combine(Path.GetTempPath(), "dfo115us_launcher_selftest_" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(tempRoot);
        var passed = 0;

        void Assert(bool cond, string name)
        {
            if (!cond) throw new Exception($"ASSERTION FAILED: {name}");
            passed++;
            Console.WriteLine($"[PASS] {name}");
        }

        try
        {
            var dataDir = Path.Combine(tempRoot, "data");
            var cfg = new ConfigService(dataDir);
            var gm = new GmDatabaseService(cfg);
            var mods = new ModManagerService(cfg);

            // 1. 21-field launch arguments schema verification
            var launchArgs = new LaunchArgsConfig
            {
                AppUniqueId = "9",
                ChannelServerIp = "127.0.0.1",
                ChannelServerPort = 31155,
                UserId = "LAB115_ACCOUNT",
                UserPassword = "LAB_PASSWORD_1234",
                BuildInfo = "2"
            };
            var dx11 = RuntimeService.BuildLaunchArguments(launchArgs, "dx11");
            Assert(dx11.Split('?').Length == 21, "21-field launch args count");
            Assert(dx11.StartsWith("9?127.0.0.1?31155?LAB115_ACCOUNT?LAB_PASSWORD_1234?0?0?0?0?0?2?0?0?0?0?0?0?0?0?0?0"), "21-field exact format");

            var dx9 = RuntimeService.BuildLaunchArguments(launchArgs, "dx9");
            Assert(dx9.EndsWith(" --graphics-api=dx9"), "DX9 suffix appended");

            bool rejectedIllegal = false;
            try
            {
                RuntimeService.BuildLaunchArguments(new LaunchArgsConfig { UserId = "bad?name" }, "dx11");
            }
            catch (ArgumentException) { rejectedIllegal = true; }
            Assert(rejectedIllegal, "Illegal '?' in launch field rejected");

            // 2. Copy-first GM SQLite test against real native-lab.sqlite snapshot
            var realDb = Path.Combine(serverRoot, "runtime", "native", "native-lab.sqlite");
            Assert(File.Exists(realDb), "Real native-lab.sqlite exists");
            var workDb = Path.Combine(tempRoot, "work-native-lab.sqlite");
            File.Copy(realDb, workDb, overwrite: true);
            var origSha = GmDatabaseService.ComputeFileSha256(workDb);

            var snap = gm.InspectDatabase(workDb);
            Assert(snap.IsSupported115Us && snap.AppId == GmDatabaseService.ExpectedAppId && snap.SchemaVersion == 5,
                "Inspect native-lab.sqlite app_id=0x44463135 schema=5");
            Assert(snap.Accounts.Any(a => a.Name == "LAB115_ACCOUNT"), "Existing LAB115_ACCOUNT loaded");
            Assert(snap.Characters.Any(c => c.Name == "LabSlayer9"), "Existing LabSlayer9 loaded");

            // Create PBKDF2-HMAC-SHA256 600k account and verify constant-time auth
            var newAccId = gm.CreateAccount(workDb, "GM_TEST_01", "StrongPass123456!");
            Assert(newAccId > 1, "GM account created");
            Assert(gm.VerifyAccountPassword(workDb, "GM_TEST_01", "StrongPass123456!"), "PBKDF2 600k password verify pass");
            Assert(!gm.VerifyAccountPassword(workDb, "GM_TEST_01", "WrongPassword123!"), "PBKDF2 600k wrong password rejected");

            // Reset password
            gm.ResetPassword(workDb, newAccId, "NewStrongPass9876!");
            Assert(gm.VerifyAccountPassword(workDb, "GM_TEST_01", "NewStrongPass9876!"), "Reset password verify pass");

            // Create role + teleport + inventory + option198 mirror sync
            var newRoleId = gm.CreateCharacter(workDb, newAccId, "GmBlade01", false);
            gm.UpdatePosition(workDb, newRoleId, 38, 0, 561, 234);
            gm.UpsertInventoryItem(workDb, newRoleId, 65, 1000, 10, 0);
            gm.SetOption198(workDb, newAccId, 1);
            gm.SetTutorialFlag(workDb, newRoleId, 30, true);

            var afterSnap = gm.InspectDatabase(workDb);
            Assert(afterSnap.IntegrityCheck == "ok", "SQLite integrity_check ok after GM writes");
            Assert(afterSnap.Characters.Any(c => c.Id == newRoleId && c.Town == 38 && c.NativeX == 561 && c.NativeY == 234), "Teleport persisted");
            Assert(afterSnap.Inventory.Any(i => i.RoleId == newRoleId && i.Slot == 65 && i.TemplateId == 1000 && i.Data == 10), "Inventory GM item persisted");
            Assert(afterSnap.Accounts.First(a => a.Id == newAccId).Option198 == 1 &&
                   afterSnap.Options.Any(o => o.AccountId == newAccId && o.Index == 198 && o.Value == 1),
                "Option198 mirror sync verified");
            Assert(afterSnap.Backups.Count >= 1, "Auto-backups created");

            // Restore first backup and verify rollback restores original bytes logically
            var oldestBackup = afterSnap.Backups.Last();
            gm.RestoreBackup(oldestBackup.Path, workDb);
            var restoredSnap = gm.InspectDatabase(workDb);
            Assert(!restoredSnap.Accounts.Any(a => a.Name == "GM_TEST_01"), "Backup restore rolled back GM writes");
            Assert(GmDatabaseService.ComputeFileSha256(realDb) == origSha, "Original runtime snapshot untouched");

            // 2b. Extended Character Profile (level, job/adv/awakening, gold, cera, sp/tp), Custom Stats & Quests
            gm.UpdateCharacterProfile(workDb, 1, job: 11, adv: 5, awakening: 3, level: 115, exp: 999999,
                gold: 88888888, cera: 999999, fame: 52000, fatigueUsed: 0, fatigueMax: 156, sp: 15000, tp: 60);
            var profSnap = gm.InspectDatabase(workDb);
            var pRole = profSnap.Characters.First(c => c.Id == 1);
            Assert(pRole.Level == 115 && pRole.Profile != null &&
                   pRole.Profile.Job == 11 && pRole.Profile.Adv == 5 && pRole.Profile.Awakening == 3 &&
                   pRole.Profile.GrowType == 53 && pRole.Profile.Gold == 88888888 && pRole.Profile.Cera == 999999 &&
                   pRole.Profile.Sp == 15000 && pRole.Profile.Tp == 60 &&
                   profSnap.IntegrityCheck == "ok",
                "UpdateCharacterProfile persists Lv.115, job/adv/awakening, gold, cera, sp/tp cleanly");
            using (var mfConn = new Microsoft.Data.Sqlite.SqliteConnection($"Data Source={workDb};Mode=ReadOnly"))
            {
                mfConn.Open();
                using var mfCmd = mfConn.CreateCommand();
                mfCmd.CommandText = "SELECT max_fame FROM native_character_profile WHERE role=1";
                var mfVal = Convert.ToInt64(mfCmd.ExecuteScalar() ?? 0);
                Assert(mfVal == 52000, "UpdateCharacterProfile persists max_fame=52000");
            }

            gm.UpdateCharacterStats(workDb, 1, new GmCharacterStats
            {
                Enabled = true, HpMax = 200000, MpMax = 150000,
                Str = 9999, Intl = 8888, Vit = 7777, Spr = 6666,
                ElemFire = 300, ElemWater = 300, ElemLight = 500, ElemDark = 300,
                MoveSpeed = 15000, AttackSpeed = 14000, CastSpeed = 13000,
                HitRecovery = 10000, JumpPower = 5500, InventoryLimit = 2000000
            }, syncVitals: true);
            var stSnap = gm.InspectDatabase(workDb);
            var sRole = stSnap.Characters.First(c => c.Id == 1);
            Assert(sRole.Stats is { Enabled: true, Str: 9999, MoveSpeed: 15000, ElemLight: 500, HpMax: 200000 },
                "UpdateCharacterStats persists custom GM stats override");

            gm.SetQuestStatus(workDb, 1, 3145, "completed", 1, grantRewards: true);
            var q1Snap = gm.InspectDatabase(workDb);
            var q3145 = q1Snap.Quests.First(q => q.RoleId == 1 && q.QuestId == 3145);
            Assert(q3145.Status == "completed" && q1Snap.Characters.First(c => c.Id == 1).Profile!.Gold == 88888888 + 5000,
                "SetQuestStatus completes quest #3145 and grants gold reward");

            gm.SetQuestStatus(workDb, 1, 9999, "active", 2, grantRewards: false);
            var qDoneCnt = gm.CompleteAllQuests(workDb, 1, includeCatalog: true, grantRewards: false);
            var qAllSnap = gm.InspectDatabase(workDb);
            Assert(qDoneCnt >= 5 && qAllSnap.Quests.Where(q => q.RoleId == 1).All(q => q.Status == "completed"),
                "CompleteAllQuests completes all built-in and custom active quests");

            // 3. MOD Manager copy-first backup, conflict detection, and rollback test
            var fakeClient = Path.Combine(tempRoot, "fake_client");
            Directory.CreateDirectory(Path.Combine(fakeClient, "ImagePacks2"));
            Directory.CreateDirectory(Path.Combine(fakeClient, "plugins"));
            File.WriteAllText(Path.Combine(fakeClient, "DFO.exe"), "FAKE_EXE");
            var origNpk = Path.Combine(fakeClient, "ImagePacks2", "sprite_test.npk");
            File.WriteAllText(origNpk, "ORIGINAL_NPK_BYTES_V1");
            var origNpkSha = GmDatabaseService.ComputeFileSha256(origNpk);

            var modFile1 = Path.Combine(tempRoot, "sprite_test.npk");
            File.WriteAllText(modFile1, "MOD_A_NPK_BYTES");
            var m1 = mods.ImportMod(modFile1, "测试立绘MOD_A", "npk", "单元测试MOD A");

            var zipPath = Path.Combine(tempRoot, "mod_b.zip");
            using (var za = ZipFile.Open(zipPath, ZipArchiveMode.Create))
            {
                var e = za.CreateEntry("ImagePacks2/sprite_test.npk");
                using var sw = new StreamWriter(e.Open(), Encoding.UTF8);
                sw.Write("MOD_B_NPK_BYTES");
            }
            var m2 = mods.ImportMod(zipPath, "测试冲突MOD_B", "npk", "单元测试MOD B");

            mods.ToggleMod(fakeClient, m1.Id, true);
            Assert(File.ReadAllText(origNpk) == "MOD_A_NPK_BYTES", "MOD A deployed over existing NPK");
            mods.ToggleMod(fakeClient, m2.Id, true);
            var scanConflict = mods.ScanClientAndMods(fakeClient);
            Assert(scanConflict.Conflicts.Any(c => c.TargetRelPath.Contains("sprite_test.npk", StringComparison.OrdinalIgnoreCase)),
                "MOD conflict detected across enabled mods");

            mods.ToggleMod(fakeClient, m2.Id, false);
            mods.ToggleMod(fakeClient, m1.Id, false);
            Assert(GmDatabaseService.ComputeFileSha256(origNpk) == origNpkSha, "MOD disable restored exact original NPK SHA-256");

            // 4. ngs_stub.ini 5=0 safety guard
            bool blockedFlag5 = false;
            try
            {
                mods.SaveNgsStub(fakeClient, new NgsStubConfig { Flag5 = "1", NetIsolate = true });
            }
            catch (InvalidOperationException) { blockedFlag5 = true; }
            Assert(blockedFlag5, "ngs_stub.ini 5=1 rejected by safety guard");

            var savedNgs = mods.SaveNgsStub(fakeClient, new NgsStubConfig
            {
                Flag5 = "0",
                NetIsolate = true,
                FastChannelSelect = true,
                ImeFix = true,
                PluginsEnabled = true,
                PluginsDir = "plugins"
            });
            Assert(savedNgs.Exists && savedNgs.Flag5 == "0" && savedNgs.NetIsolate && savedNgs.ImeFix,
                "ngs_stub.ini saved with 5=0 and verified");

            // 4b. Auto-stop local server when game client exits
            var rtCfg = new ConfigService(Path.Combine(tempRoot, "rt_cfg"));
            rtCfg.Current.ServerRootDir = Path.Combine(tempRoot, "no_real_server");
            Assert(rtCfg.Current.AutoStopServerOnGameExit, "AutoStopServerOnGameExit defaults to true");
            var rtSvc = new RuntimeService(rtCfg, mods);
            bool? lastStopped = null;
            rtSvc.GameExited += stopped => lastStopped = stopped;
            Assert(rtSvc.HandleClientExited(12345, 0) && lastStopped == true,
                "HandleClientExited triggers server auto-stop when enabled");
            rtCfg.Current.AutoStopServerOnGameExit = false;
            lastStopped = null;
            Assert(!rtSvc.HandleClientExited(12345, 0) && lastStopped == false,
                "HandleClientExited skips server auto-stop when disabled");

            // 4c. Default DB points to local-host.sqlite (never frozen native-lab.sqlite snapshot) & write guard works
            var realDbCfg = new ConfigService(Path.Combine(tempRoot, "real_db_cfg"));
            realDbCfg.Current.ServerRootDir = serverRoot;
            realDbCfg.Current.ActiveDbPath = realDb; // simulate legacy config stuck on native-lab.sqlite
            realDbCfg.Save(realDbCfg.Current);
            var reloadedCfg = new ConfigService(Path.Combine(tempRoot, "real_db_cfg"));
            var hostDbPath = reloadedCfg.GetHostWorkingDbPath();
            Assert(string.Equals(reloadedCfg.Current.ActiveDbPath, hostDbPath, StringComparison.OrdinalIgnoreCase),
                "ConfigService auto-migrates ActiveDbPath from native-lab.sqlite to local-host.sqlite");
            Assert(reloadedCfg.IsProtectedSeedSnapshot(realDb) && !reloadedCfg.IsProtectedSeedSnapshot(hostDbPath),
                "IsProtectedSeedSnapshot distinguishes native-lab.sqlite from local-host.sqlite");
            var realGm = new GmDatabaseService(reloadedCfg);
            bool seedWriteBlocked = false;
            try
            {
                realGm.UpsertInventoryItem(realDb, 1, 65, 1000, 1, 0);
            }
            catch (InvalidOperationException) { seedWriteBlocked = true; }
            Assert(seedWriteBlocked, "GmDatabaseService blocks accidental writes to frozen native-lab.sqlite snapshot");
            if (File.Exists(hostDbPath))
            {
                var hostSnap = realGm.InspectDatabase(hostDbPath);
                Assert(hostSnap.SchemaVersion == 9 && hostSnap.Characters.Any(c => c.Profile != null && c.Profile.Level >= 1),
                    "InspectDatabase reads live local-host.sqlite Schema v9 profile cleanly");
            }

            // 5. NpkIndex.etc cipher roundtrip check
            var sampleZlib = new byte[] { 0x78, 0x9C, 0xB4, 0x9D, 0x07, 0x7C, 0x54, 0x55 };
            var enc = ModManagerService.EncryptNpkIndexBytes(sampleZlib);
            Assert(enc[0] == 0x78 && enc[1] == 0x97, "NpkIndex.etc encryption matches DFO 0x14711BEC0");
            var dec = ModManagerService.DecryptNpkIndexBytes(enc);
            Assert(dec.SequenceEqual(sampleZlib), "NpkIndex.etc encrypt/decrypt roundtrip exact");

            // 6. ItemCatalogService seed & query + GmDatabaseService auto-slot / batch grant
            var catalog = new ItemCatalogService(cfg);
            var catStatus = catalog.GetStatus();
            Assert(catStatus.Ready && catStatus.VerifiedCount >= 2, "ItemCatalogService seeded verified items");
            var qRes = catalog.Query(new CatalogQueryRequest { Keyword = "草莓", Category = "all" });
            Assert(qRes.Items.Any(i => i.Id == 1000), "ItemCatalogService Chinese keyword search finds #1000");
            var qId = catalog.Query(new CatalogQueryRequest { Keyword = "10400", Category = "all" });
            Assert(qId.Items.FirstOrDefault()?.Id == 10400, "ItemCatalogService numeric ID search prioritizes exact match");
            var names = catalog.ResolveNames([1000, 10400]);
            Assert(names.TryGetValue("1000", out var n1000) && n1000 == "草莓", "ItemCatalogService ResolveNames returns Chinese name");

            var slotAssigned = gm.GrantItemAutoSlot(workDb, 1, 1000, 5, 0, null, 65, 104);
            Assert(slotAssigned is >= 65 and <= 104, "GrantItemAutoSlot assigned valid consumable slot");
            var preBatchBackups = gm.ListBackups().Count;
            var batchSlots = gm.BatchGrantItems(workDb, 1, [
                new GrantItemRequest { TemplateId = 10400, Data = 0, Durability = 60, RangeMin = 9, RangeMax = 48 },
                new GrantItemRequest { TemplateId = 1000, Data = 8, Durability = 0, RangeMin = 65, RangeMax = 104 }
            ]);
            Assert(batchSlots.Count == 2 && batchSlots[0] >= 9 && batchSlots[1] >= 65 && batchSlots[1] != slotAssigned,
                "BatchGrantItems allocated distinct auto slots");
            Assert(gm.ListBackups().Count == preBatchBackups + 1, "BatchGrantItems creates exactly one backup");

            // 7. DnfSpriteService pure C# NPK/IMG decoding against real 115US client (if present)
            var realClient = @"D:\DNF\client\115US\DFO115US";
            if (Directory.Exists(Path.Combine(realClient, "ImagePacks2")))
            {
                var sprites = new DnfSpriteService();
                var jobs = sprites.GetJobs(realClient);
                Assert(jobs.Count == 16 && jobs.Count(j => j.Available) >= 12, "DnfSpriteService discovered 16 job defs and real NPKs");

                // Test swordman (v4 skin + v6 coat)
                var smCoats = sprites.ListParts(realClient, "swordman", "coat", "", 1, 8);
                Assert(smCoats.Total > 100 && smCoats.Parts.Count > 0, "DnfSpriteService lists swordman coats");
                var smCoatCode = smCoats.Parts[0].Code;
                var thumbPng = sprites.RenderPartThumbPng(realClient, "swordman", "coat", smCoatCode, 0);
                Assert(IsValidPng(thumbPng), "Swordman coat thumb rendered as valid PNG");
                var compPng = sprites.RenderCompositeFramePng(realClient, "swordman", 0, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 },
                    new AvatarLayerSpec { Slot = "coat", Code = smCoatCode, Palette = 0 }
                ]);
                Assert(IsValidPng(compPng), "Swordman composite avatar frame rendered as valid PNG");

                // Test (tn) prefix job (atswordman) & no-digit skin (gunner gn_body.img)
                var sgCoats = sprites.ListParts(realClient, "atswordman", "coat", "", 1, 4);
                Assert(sgCoats.Total > 50, "DnfSpriteService handles (tn) prefix in atswordman coats");
                var gnSkins = sprites.ListParts(realClient, "gunner", "skin", "", 1, 4);
                Assert(gnSkins.Total > 0, "DnfSpriteService handles gn_body.img (no digits)");
                var gnComp = sprites.RenderCompositeFramePng(realClient, "gunner", 0, [
                    new AvatarLayerSpec { Slot = "skin", Code = gnSkins.Parts[0].Code, Palette = 0 }
                ]);
                Assert(IsValidPng(gnComp), "Gunner composite avatar frame rendered as valid PNG");

                // Verify all 16 jobs have distinct real animation presets inside frame bounds
                bool allJobsAnimsOk = true;
                foreach (var j in jobs.Where(x => x.Available))
                {
                    var presets = sprites.GetDefaultAnimations(j.Id, j.FrameCount);
                    var need = new[] { "rest", "stay", "move", "dash", "attack" };
                    if (need.Any(k => !presets.Any(p => p.Action == k && p.Frames.Count > 0 && p.Frames.All(f => f >= 0 && f < j.FrameCount))))
                    {
                        allJobsAnimsOk = false;
                        Console.Error.WriteLine($"BAD ANIMS for {j.Id} (fc={j.FrameCount})");
                    }
                }
                Assert(allJobsAnimsOk, "All 16 jobs have valid real PVF rest/stay/move/dash/attack presets");

                var archerPresets = sprites.GetDefaultAnimations("archer", 252);
                var arRest = archerPresets.First(p => p.Action == "rest").Frames.ToHashSet();
                var arAtk = archerPresets.First(p => p.Action == "attack").Frames.ToHashSet();
                Assert(!arRest.Overlaps(arAtk) && arAtk.Contains(37), "Archer rest and attack frames are distinct and accurate");
                var arRestPng = sprites.RenderCompositeFramePng(realClient, "archer", 229, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 }
                ]);
                var arAtkPng = sprites.RenderCompositeFramePng(realClient, "archer", 37, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 }
                ]);
                Assert(IsValidPng(arRestPng) && IsValidPng(arAtkPng), "Archer rest (f229) and attack (f37) render valid PNGs");

                // Test NpkIndex.etc item icon rendering, weapon avatar, and aura dynamic overlay
                var iconPng = sprites.RenderItemIconPng(realClient, "sprite/item/iconarmor.img", 21);
                Assert(IsValidPng(iconPng), "RenderItemIconPng decodes real IconArmor.img frame 21");

                var smWeapons = sprites.ListParts(realClient, "swordman", "weapon", "", 1, 8);
                Assert(smWeapons.Total > 20, "DnfSpriteService lists swordman weapon avatars");
                var wThumb = sprites.RenderPartThumbPng(realClient, "swordman", "weapon", smWeapons.Parts[0].Code, 0);
                Assert(IsValidPng(wThumb), "Swordman weapon avatar thumb renders valid PNG");

                var auras = sprites.ListParts(realClient, "swordman", "aura", "", 1, 8);
                Assert(auras.Total > 20, "DnfSpriteService lists common aura effects");
                var aThumb = sprites.RenderPartThumbPng(realClient, "swordman", "aura", auras.Parts[0].Code, 0);
                Assert(IsValidPng(aThumb), "Aura thumb renders valid PNG");

                var fullCombo = sprites.RenderCompositeFramePng(realClient, "swordman", 94, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 },
                    new AvatarLayerSpec { Slot = "coat", Code = smCoatCode, Palette = 0 },
                    new AvatarLayerSpec { Slot = "weapon", Code = smWeapons.Parts[0].Code, Palette = 0 },
                    new AvatarLayerSpec { Slot = "aura", Code = auras.Parts[0].Code, Palette = 0 }
                ], animStep: 2);
                Assert(IsValidPng(fullCombo), "Composite frame with coat + weapon avatar + animated aura renders valid PNG");

                // Test catalog ResolveItems + rarity/level filter query
                var briefMap = catalog.ResolveItems([1000, 10400]);
                Assert(briefMap.TryGetValue("10400", out var b10400) && b10400.IconPath.Contains("iconarmor", StringComparison.OrdinalIgnoreCase),
                    "ResolveItems returns icon metadata for #10400");
                var rarQ = catalog.Query(new CatalogQueryRequest { Category = "all", Rarity = 0, MinLevel = 1, MaxLevel = 50 });
                Assert(rarQ.Items.Count >= 1 && rarQ.Items.All(i => i.Rarity == 0), "Catalog rarity + level filter works");

                // Regression checks for weapon avatars, (tn) merged coats, and fallback icons
                var atSkinOnly = sprites.RenderCompositeFramePng(realClient, "atswordman", 13, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 }
                ]);
                var atWithWeapon = sprites.RenderCompositeFramePng(realClient, "atswordman", 13, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 },
                    new AvatarLayerSpec { Slot = "weapon", Code = "hsword:at_lswd4000", Palette = 0 }
                ]);
                Assert(atWithWeapon.Length > 200 && !atWithWeapon.AsSpan().SequenceEqual(atSkinOnly),
                    "atswordman weapon hsword:at_lswd4000 actually composites onto canvas frame 13");

                foreach (var wCode in new[] { "hsword:at_lswd4000", "katana:at_katana2600", "club:at_club6700", "ssword:at_sswd3000" })
                {
                    var wt = sprites.RenderPartThumbPng(realClient, "atswordman", "weapon", wCode, 0);
                    Assert(IsValidPng(wt) && wt.Length > 200, $"atswordman weapon thumb renders non-empty PNG for {wCode}");
                }

                var atCoat0100 = sprites.RenderPartThumbPng(realClient, "atswordman", "coat", "0100", 0);
                var atCoat4000 = sprites.RenderPartThumbPng(realClient, "atswordman", "coat", "4000", 0);
                Assert(IsValidPng(atCoat0100) && atCoat0100.Length > 200 && IsValidPng(atCoat4000) && atCoat4000.Length > 200,
                    "atswordman (tn) coats 0100 and 4000 render non-empty PNGs");

                var acWeaponThumb = sprites.RenderPartThumbPng(realClient, "archer", "weapon", "sbow:ac_sbow3300", 0);
                var ikWeaponThumb = sprites.RenderPartThumbPng(realClient, "imperialknight", "weapon", "anchor:ik_anchor3700", 0);
                Assert(IsValidPng(acWeaponThumb) && acWeaponThumb.Length > 200 && IsValidPng(ikWeaponThumb) && ikWeaponThumb.Length > 200,
                    "archer sbow:ac_sbow3300 and imperialknight anchor:ik_anchor3700 thumbs render non-empty PNGs");

                var fbThumb = sprites.RenderPartThumbPng(realClient, "atswordman", "weapon", "nonexistent_code_99999", 0, "sprite/item/iconarmor.img", 21);
                Assert(IsValidPng(fbThumb) && fbThumb.Length > 200,
                    "RenderPartThumbPng falls back to item icon when sprite is missing");

                // Regression checks: PVF Z-order (pants_d / shoes_b / face_b drawn over skin), IMG v6 base00 palette fallback, multi-char suffix layers
                var atSkinF2 = sprites.RenderCompositeFramePng(realClient, "atswordman", 2, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 }
                ]);
                var atPants9103 = sprites.RenderCompositeFramePng(realClient, "atswordman", 2, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 },
                    new AvatarLayerSpec { Slot = "pants", Code = "9103", Palette = 0 }
                ]);
                Assert(!atPants9103.AsSpan().SequenceEqual(atSkinF2),
                    "Hot Summer 2019 pants 9103 (pants_d) renders visibly in front of skin on frame 2");

                var atShoes9700 = sprites.RenderCompositeFramePng(realClient, "atswordman", 2, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 },
                    new AvatarLayerSpec { Slot = "shoes", Code = "9700", Palette = 0 }
                ]);
                Assert(!atShoes9700.AsSpan().SequenceEqual(atSkinF2),
                    "Hot Summer 2019 shoes 9700 (shoes_b) renders visibly in front of skin on frame 2");

                var atSkinF0 = sprites.RenderCompositeFramePng(realClient, "atswordman", 0, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 }
                ]);
                var atFace6100 = sprites.RenderCompositeFramePng(realClient, "atswordman", 0, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 },
                    new AvatarLayerSpec { Slot = "face", Code = "6100", Palette = 0 }
                ]);
                Assert(!atFace6100.AsSpan().SequenceEqual(atSkinF0),
                    "atswordman face 6100 (face_b earrings) renders visibly in front of skin on frame 0");

                var pants4601Thumb = sprites.RenderPartThumbPng(realClient, "atswordman", "pants", "4601", 0);
                Assert(IsValidPng(pants4601Thumb) && pants4601Thumb.Length > 200,
                    "IMG v6 base00 palette variant pants 4601 renders direct sprite thumb without icon fallback");
                var atPants4601 = sprites.RenderCompositeFramePng(realClient, "atswordman", 2, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 },
                    new AvatarLayerSpec { Slot = "pants", Code = "4601", Palette = 0 }
                ]);
                var atPants4602 = sprites.RenderCompositeFramePng(realClient, "atswordman", 2, [
                    new AvatarLayerSpec { Slot = "skin", Code = "0000", Palette = 0 },
                    new AvatarLayerSpec { Slot = "pants", Code = "4602", Palette = 0 }
                ]);
                Assert(!atPants4601.AsSpan().SequenceEqual(atSkinF2) && !atPants4601.AsSpan().SequenceEqual(atPants4602),
                    "IMG v6 base00 pants 4601 and 4602 render distinct palettes over skin");

                var acCap14200Thumb = sprites.RenderPartThumbPng(realClient, "archer", "cap", "14200", 0);
                Assert(IsValidPng(acCap14200Thumb) && acCap14200Thumb.Length > 200,
                    "Multi-char suffix layer archer cap 14200 (cg/dh) renders non-empty thumb");

                // Verify real synced catalog multi-color avatar set variants (A/B/C/D + swatch hex)
                var liveDataDir = Path.Combine(AppContext.BaseDirectory, "data");
                if (File.Exists(Path.Combine(liveDataDir, "item_catalog_115us.sqlite")))
                {
                    var liveCfg = new ConfigService(liveDataDir);
                    var liveCat = new ItemCatalogService(liveCfg);
                    var variants = liveCat.GetAvatarSetVariants("swordman", 10190, sprites, realClient);
                    Assert(variants.Count >= 4, "Synced catalog set #10190 exposes >= 4 color variants");
                    Assert(variants.All(v => v.SwatchHex.StartsWith('#') && v.SwatchHex.Length == 7 && v.Pieces.Count >= 2),
                        "Every set color variant has valid #RRGGBB swatch hex and multi-slot pieces");
                    Assert(variants[0].Pieces[0].TemplateId != variants[1].Pieces[0].TemplateId,
                        "Different set color variants map to distinct real template IDs");

                    var wPage = liveCat.QueryAvatarCatalog(new AvatarCatalogQueryRequest
                    {
                        Job = "atswordman",
                        Slot = "weapon",
                        Page = 1,
                        PageSize = 24
                    });
                    Assert(wPage.Parts.Count > 0, "Synced catalog returns atswordman weapon page 1");
                    int okThumbs = 0;
                    foreach (var p in wPage.Parts)
                    {
                        var png = sprites.RenderPartThumbPng(realClient, "atswordman", "weapon", p.Code, 0, p.IconPath, p.IconFrame);
                        if (IsValidPng(png) && png.Length > 200) okThumbs++;
                    }
                    double ratio = (double)okThumbs / wPage.Parts.Count;
                    Assert(ratio >= 0.95, $"atswordman weapon page 1 thumb coverage >= 95% (actual {okThumbs}/{wPage.Parts.Count})");

                    var wAll = liveCat.Query(new CatalogQueryRequest { Category = "weapon", Job = "all", Page = 1, PageSize = 10 });
                    string[] mustSubtypes = ["太刀", "短剑", "巨剑", "钝器", "光剑", "左轮枪", "法杖", "十字架", "长弓"];
                    Assert(wAll.SubCategories.Count >= 40 && mustSubtypes.All(s => wAll.SubCategories.Contains(s)),
                        $"Weapon catalog exposes >= 40 subtypes including katana/ssword/hsword/etc (actual {wAll.SubCategories.Count})");

                    var wAt = liveCat.Query(new CatalogQueryRequest { Category = "weapon", Job = "atswordman", Page = 1, PageSize = 10 });
                    Assert(new[] { "太刀", "短剑", "巨剑", "钝器", "光剑" }.All(s => wAt.SubCategories.Contains(s)) &&
                           !wAt.SubCategories.Contains("左轮枪"),
                        "atswordman weapon sub-categories include sword types and exclude guns");

                    var wKatana = liveCat.Query(new CatalogQueryRequest { Category = "weapon", Job = "atswordman", SubCategory = "太刀", Page = 1, PageSize = 20 });
                    Assert(wKatana.Total > 500 && wKatana.Items.All(i => i.SubCategory == "太刀"),
                        $"atswordman 太刀 filter returns > 500 katana weapons (actual {wKatana.Total})");

                    // Verify orthogonal Slot vs ItemType split
                    var armorQ = liveCat.Query(new CatalogQueryRequest { Category = "armor", Page = 1, PageSize = 10 });
                    string[] armorSlots = ["头肩", "上衣", "下装", "腰带", "鞋"];
                    string[] armorTypes = ["布甲", "皮甲", "轻甲", "重甲", "板甲"];
                    Assert(armorSlots.All(s => armorQ.Slots.Contains(s)) &&
                           armorTypes.All(t => !armorQ.Slots.Contains(t)),
                        $"Armor Slots contain only body slots without armor materials ({string.Join(",", armorQ.Slots)})");
                    Assert(armorTypes.All(t => armorQ.ItemTypes.Contains(t)) &&
                           armorSlots.All(s => !armorQ.ItemTypes.Contains(s)),
                        $"Armor ItemTypes contain only material types without body slots ({string.Join(",", armorQ.ItemTypes)})");

                    var armorCombo = liveCat.Query(new CatalogQueryRequest { Category = "armor", Slot = "上衣", ItemType = "轻甲", Page = 1, PageSize = 20 });
                    Assert(armorCombo.Total > 500 && armorCombo.Items.All(i => i.ItemSlot == "上衣" && i.ItemType == "轻甲"),
                        $"Armor Slot=上衣 & ItemType=轻甲 returns > 500 matching items (actual {armorCombo.Total})");

                    Assert(wAt.Slots.Count == 1 && wAt.Slots[0] == "武器" &&
                           new[] { "太刀", "短剑", "巨剑", "钝器", "光剑" }.All(t => wAt.ItemTypes.Contains(t)) &&
                           !wAt.ItemTypes.Contains("左轮枪"),
                        "Weapon Slots=武器 and atswordman ItemTypes contain only sword types");

                    var wKatanaType = liveCat.Query(new CatalogQueryRequest { Category = "weapon", Job = "atswordman", ItemType = "太刀", Page = 1, PageSize = 20 });
                    Assert(wKatanaType.Total > 500 && wKatanaType.Items.All(i => i.ItemSlot == "武器" && i.ItemType == "太刀"),
                        $"Weapon ItemType=太刀 returns > 500 katanas (actual {wKatanaType.Total})");

                    var consQ = liveCat.Query(new CatalogQueryRequest { Category = "consumable", Page = 1, PageSize = 10 });
                    Assert(consQ.Slots.Count == 0 &&
                           new[] { "符文", "商城/礼盒", "设计图", "消耗品" }.All(t => consQ.ItemTypes.Contains(t)),
                        $"Consumable has empty Slots and clean ItemTypes ({string.Join(",", consQ.ItemTypes)})");

                    var allQ = liveCat.Query(new CatalogQueryRequest { Category = "all", Page = 1, PageSize = 10 });
                    Assert(!new[] { "太刀", "布甲", "符文", "消耗品" }.Any(x => allQ.Slots.Contains(x)) &&
                           !new[] { "上衣", "头肩", "手镯", "戒指" }.Any(x => allQ.ItemTypes.Contains(x)),
                        "All-category Slots and ItemTypes remain strictly orthogonal");

                    // Authoritative TSV + Avatar Space 1 routing & misplaced-item repair test
                    var rAura = liveCat.ResolvePlacementRoute(501590040); // Blue Hologram aura
                    var rTop = liveCat.ResolvePlacementRoute(501500856);  // Avatar top
                    var rEq = liveCat.ResolvePlacementRoute(10400);       // Verified armor jacket
                    var rCons = liveCat.ResolvePlacementRoute(1000);      // Strawberry consumable
                    var rMat = liveCat.ResolvePlacementRoute(
                        liveCat.Query(new CatalogQueryRequest { Category = "consumable", ItemType = "材料", Page = 1, PageSize = 1 }).Items[0].Id);
                    Assert(rAura.Space == "avatar" && rAura.SlotMin == 1 && rAura.SlotMax == 511 &&
                           rTop.Space == "avatar" && rTop.BagTab == "avatar",
                        "Aura 501590040 and avatar 501500856 route to Space 1 native_avatar_inventory");
                    Assert(rEq.Space == "bag" && rEq.BagTab == "equip" && rEq.SlotMin == 9 && rEq.SlotMax == 48 && !rEq.Stackable,
                        "Armor 10400 routes to Space 0 equipment tab (9..48)");
                    Assert(rCons.Space == "bag" && rCons.BagTab == "consumable" && rCons.SlotMin == 65 && rCons.SlotMax == 104 && rCons.Stackable,
                        "Strawberry 1000 routes to Space 0 consumable tab (65..104)");

                    var routeDb = Path.Combine(tempRoot, "route_test.sqlite");
                    File.Copy(workDb, routeDb, overwrite: true);
                    var r1 = gm.GrantItemRouted(routeDb, 1, 501590040, 0, 0, rAura);
                    var r2 = gm.GrantItemRouted(routeDb, 1, 501500856, 0, 0, rTop);
                    var routeSnap = gm.InspectDatabase(routeDb);
                    Assert(r1.Space == "avatar" && r2.Space == "avatar" &&
                           routeSnap.AvatarInventory.Count == 2 &&
                           !routeSnap.Inventory.Any(i => i.TemplateId == 501590040 || i.TemplateId == 501500856),
                        "GrantItemRouted writes avatars to native_avatar_inventory and NOT native_inventory");

                    // Simulate misplaced avatar in Space 0 slot 13 & test RepairMisplacedItems
                    var repairDb = Path.Combine(tempRoot, "repair_test.sqlite");
                    File.Copy(workDb, repairDb, overwrite: true);
                    gm.UpsertInventoryItem(repairDb, 1, 13, 501590040, 0, 0);
                    gm.UpsertInventoryItem(repairDb, 1, 14, 501500856, 0, 0);
                    var matRow = liveCat.Query(new CatalogQueryRequest { Category = "consumable", ItemType = "材料", Page = 1, PageSize = 5 })
                        .Items.FirstOrDefault(i => i.TargetSpace == "bag" && i.BagTab == "material");
                    if (matRow != null)
                        gm.UpsertInventoryItem(repairDb, 1, 68, matRow.Id, 5, 10);
                    var repRes = gm.RepairMisplacedItems(repairDb, 1, liveCat.ResolvePlacementRoute);
                    var repSnap = gm.InspectDatabase(repairDb);
                    Assert(repRes.MovedToAvatar == 2 &&
                           repSnap.AvatarInventory.Any(a => a.TemplateId == 501590040) &&
                           repSnap.AvatarInventory.Any(a => a.TemplateId == 501500856) &&
                           !repSnap.Inventory.Any(i => i.TemplateId == 501590040 || i.TemplateId == 501500856),
                        $"RepairMisplacedItems moved misplaced avatars to Space 1 (moved={repRes.MovedToAvatar}, reloc={repRes.RelocatedInBag})");
                    if (matRow != null)
                    {
                        Assert(repSnap.Inventory.Any(i => i.TemplateId == matRow.Id && i.Slot is >= 121 and <= 160 && i.Durability == 0),
                            "RepairMisplacedItems relocated material item from slot 68 into 121..160 with durability=0");
                    }
                    // Verify rMat check handles TSV-driven material tab properly
                    Assert(rMat.ServerCode == 'M' ? (rMat.SlotMin == 121 && rMat.SlotMax == 160) : rMat.Space != "",
                        $"Material item route resolves deterministically (tab={rMat.BagTab}, {rMat.SlotMin}..{rMat.SlotMax})");
                }
            }
            else
            {
                Console.WriteLine("[SKIP] Real DFO115US client ImagePacks2 not found; skipping sprite decode test.");
            }

            // Test Live GM sync file-queue protocol (ACK match + timeout fallback)
            {
                var syncDir = Path.Combine(tempRoot, "gm_sync_test");
                Directory.CreateDirectory(syncDir);
                var cmdFile = Path.Combine(syncDir, "gm-live-cmd.json");
                var ackFile = Path.Combine(syncDir, "gm-live-ack.json");

                var responder = Task.Run(async () =>
                {
                    for (int i = 0; i < 80; i++)
                    {
                        if (File.Exists(cmdFile))
                        {
                            var raw = await File.ReadAllTextAsync(cmdFile);
                            using var doc = System.Text.Json.JsonDocument.Parse(raw);
                            var seq = doc.RootElement.GetProperty("seq").GetInt64();
                            var role = doc.RootElement.GetProperty("role").GetInt64();
                            var scope = doc.RootElement.GetProperty("scope").GetString();
                            File.Delete(cmdFile);
                            var ack = System.Text.Json.JsonSerializer.Serialize(new
                            {
                                seq,
                                ok = true,
                                online = true,
                                active_role = role,
                                scope,
                                reason = "ok",
                                packets = new[] { "noti37_level_exp_sp", "noti14_gold" },
                                note = "test_note"
                            });
                            await File.WriteAllTextAsync(ackFile, ack);
                            return;
                        }
                        await Task.Delay(15);
                    }
                });

                var okRes = RuntimeService.SyncLiveGmViaDirectoryAsync(syncDir, 7, "profile", 1000).GetAwaiter().GetResult();
                responder.GetAwaiter().GetResult();
                Assert(okRes.Attempted && okRes.Online && okRes.Pushed && okRes.ActiveRoleId == 7 &&
                       okRes.Packets.Contains("noti14_gold") && okRes.Note == "test_note",
                    "SyncLiveGmViaDirectoryAsync completes handshake with matching seq and packet list");

                var timeoutRes = RuntimeService.SyncLiveGmViaDirectoryAsync(syncDir, 7, "items", 150).GetAwaiter().GetResult();
                Assert(timeoutRes.Attempted && !timeoutRes.Online && !timeoutRes.Pushed &&
                       timeoutRes.Message.Contains("未收到在线服回执"),
                    "SyncLiveGmViaDirectoryAsync degrades gracefully on timeout");
            }

            // Simulate dfo115_native_service.exe holding an open ReadWrite handle on the SQLite file
            using (var serverHandle = new FileStream(workDb, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite))
            {
                var sha = GmDatabaseService.ComputeFileSha256(workDb);
                Assert(sha.Length == 64, "ComputeFileSha256 succeeds while another process holds ReadWrite handle");

                var concurrentSnap = gm.InspectDatabase(workDb);
                Assert(concurrentSnap.Exists && concurrentSnap.IsSupported115Us,
                    "InspectDatabase succeeds while another process holds ReadWrite handle");

                gm.UpdateCharacterProfile(workDb, 1, job: 0, adv: 1, awakening: 2, level: 88, exp: 55555,
                    gold: 777777, cera: 88888, fame: 12345, fatigueUsed: 3, fatigueMax: 156, sp: 1000, tp: 20);
                gm.UpdateCharacterStats(workDb, 1, new GmCharacterStats
                {
                    Enabled = true, HpMax = 66666, MpMax = 55555, Str = 2222, Intl = 2222, Vit = 2000, Spr = 2000
                }, syncVitals: true);
                var afterConcurrent = gm.InspectDatabase(workDb);
                var c1 = afterConcurrent.Characters.First(c => c.Id == 1);
                Assert(c1.Profile != null && c1.Profile.Level == 88 && c1.Profile.Gold == 777777 &&
                       c1.Profile.Cera == 88888 && c1.Stats != null && c1.Stats.Enabled && c1.Stats.HpMax == 66666,
                    "UpdateCharacterProfile and UpdateCharacterStats succeed while another process holds ReadWrite handle");
            }

            Console.WriteLine($"ALL {passed} LAUNCHER SELF-TESTS PASSED.");
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"SELF-TEST FAILED: {ex}");
            return 1;
        }
        finally
        {
            try { Directory.Delete(tempRoot, recursive: true); } catch { }
        }
    }

    private static bool IsValidPng(byte[] bytes)
        => bytes is { Length: > 100 } &&
           bytes[0] == 0x89 && bytes[1] == 0x50 && bytes[2] == 0x4E && bytes[3] == 0x47 &&
           bytes[4] == 0x0D && bytes[5] == 0x0A && bytes[6] == 0x1A && bytes[7] == 0x0A;
}
