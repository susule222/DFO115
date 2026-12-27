using System.Collections;
using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

const int PvfKeyWindow = 4096;
const long PvfKeyOffset = 0xb5798c0;

if (args.Length < 3)
{
    Console.Error.WriteLine("Usage: PvfAdventureExport <pvfut-libs-dir> <client-dir> <output-dir>");
    return 1;
}

var libDir = Path.GetFullPath(args[0]);
var clientDir = Path.GetFullPath(args[1]);
var outDir = Path.GetFullPath(args[2]);

var serviceDll = Path.Combine(libDir, "PvfCode.Services.dll");
var exe = Path.Combine(clientDir, "DFO.exe");
var pvf = Path.Combine(clientDir, "Script.pvf");
var sidecar = Path.Combine(clientDir, "sk.dat");

if (!File.Exists(serviceDll) || !File.Exists(exe) || !File.Exists(pvf) || !File.Exists(sidecar))
{
    Console.Error.WriteLine("Missing required PVF/client files.");
    return 2;
}

AssemblyLoadContext.Default.Resolving += (_, name) =>
{
    var path = Path.Combine(libDir, name.Name + ".dll");
    return File.Exists(path) ? AssemblyLoadContext.Default.LoadFromAssemblyPath(path) : null;
};

byte[][]? keys = null;
try
{
    Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
    var asm = AssemblyLoadContext.Default.LoadFromAssemblyPath(serviceDll);
    var outer = asm.GetType("Cn100Outer.Cn100", true)!;
    var archive = asm.GetType("PvfCode.Services.PvfNkpi.NewNkpiArchive", true)!;
    var codec = asm.GetType("PvfCode.Services.PvfNkpi.NewNkpiScriptCodec", true)!;

    var target = new byte[PvfKeyWindow];
    using (var f = File.OpenRead(exe))
    {
        f.Position = PvfKeyOffset;
        f.ReadExactly(target);
    }
    var endMarker = "-----END PRIVATE KEY-----"u8;
    var endIdx = target.AsSpan().IndexOf(endMarker);
    var pem = Encoding.ASCII.GetString(target, 0, endIdx + endMarker.Length);
    var companion = Convert.FromHexString(Encoding.ASCII.GetString(target, 928, 64));
    var side = File.ReadAllBytes(sidecar);
    try { keys = (byte[][]?)outer.GetMethod("DeriveKeys")!.Invoke(null, [side, pem, companion])!; }
    finally
    {
        CryptographicOperations.ZeroMemory(target);
        CryptographicOperations.ZeroMemory(side);
        CryptographicOperations.ZeroMemory(companion);
    }
    var sflags = BindingFlags.NonPublic | BindingFlags.Static;
    outer.GetField("_keys", sflags)!.SetValue(null, keys);
    outer.GetField("_keyDir", sflags)!.SetValue(null, Path.GetDirectoryName(pvf));

    var opened = archive.GetMethod("Open")!.Invoke(null, [pvf])!;
    static object GetProp(object obj, string prop) => obj.GetType().GetProperty(prop)!.GetValue(obj)!;
    var pool = GetProp(opened, "StringPool");
    var entries = (IList)GetProp(opened, "Entries");
    var combine = archive.GetMethod("CombinePath")!;
    var read = archive.GetMethod("GetFileRawData")!;
    var decode = codec.GetMethod("DecompileNewScript")!;

    var byPath = new Dictionary<string, object>(entries.Count, StringComparer.OrdinalIgnoreCase);
    foreach (object? e in entries)
    {
        if (e == null) continue;
        var name = ((string)combine.Invoke(null, [GetProp(e, "Path"), GetProp(e, "Name")])!).Replace('\\', '/');
        if (!byPath.ContainsKey(name)) byPath[name] = e;
    }

    string? ReadScript(string path)
    {
        var norm = path.Replace('\\', '/').Trim().TrimStart('/');
        if (!byPath.TryGetValue(norm, out var entry)) return null;
        var kind = (int)GetProp(entry, "DataType");
        var bytes = (byte[])read.Invoke(opened, [entry])!;
        if (kind == 1) return (string)decode.Invoke(null, [bytes, pool])!;
        if (kind == 3) return Encoding.Unicode.GetString(bytes);
        return Encoding.UTF8.GetString(bytes);
    }

    static string? ExtractSection(string src, string tag)
    {
        var open = "[" + tag + "]";
        var close = "[/" + tag + "]";
        var s = src.IndexOf(open, StringComparison.OrdinalIgnoreCase);
        if (s < 0) return null;
        s += open.Length;
        var e = src.IndexOf(close, s, StringComparison.OrdinalIgnoreCase);
        return e < 0 ? src.Substring(s) : src.Substring(s, e - s);
    }

    Directory.CreateDirectory(outDir);
    var text = ReadScript("etc/adventurersystem/adventurersystem2018.etc")
        ?? throw new FileNotFoundException("etc/adventurersystem/adventurersystem2018.etc not found");

    // 1. Parse [adventure exp table] and [attribute list] -> adventure_levels_115us.tsv
    var levels = new SortedDictionary<int, (ulong Exp, uint Stat)>();
    var expSec = ExtractSection(text, "adventure exp table");
    if (expSec != null)
    {
        foreach (Match m in Regex.Matches(expSec, @"(\d+)\s+`(\d+)`"))
        {
            int lv = int.Parse(m.Groups[1].Value);
            if (ulong.TryParse(m.Groups[2].Value, out var exp))
                levels[lv] = (exp, 0u);
        }
    }
    var attrSec = ExtractSection(text, "attribute list");
    if (attrSec != null)
    {
        foreach (Match am in Regex.Matches(attrSec, @"\[attribute\]([\s\S]*?)\[/attribute\]", RegexOptions.IgnoreCase))
        {
            var ab = am.Groups[1].Value;
            var lvM = Regex.Match(ab, @"^\s*(\d+)", RegexOptions.Multiline);
            var strM = Regex.Match(ab, @"\[stat\]\s*\d+\s*`str`\s*(\d+)", RegexOptions.IgnoreCase);
            if (lvM.Success && strM.Success)
            {
                int lv = int.Parse(lvM.Groups[1].Value);
                uint stat = uint.Parse(strM.Groups[1].Value);
                if (levels.TryGetValue(lv, out var cur))
                    levels[lv] = (cur.Exp, stat);
                else
                    levels[lv] = (0ul, stat);
            }
        }
    }
    // Carry forward stat bonus for higher levels if omitted
    uint lastStat = 0;
    var lvLines = new List<string> { "# level\trequired_exp\tstat_bonus" };
    foreach (var kv in levels)
    {
        var st = kv.Value.Stat > 0 ? kv.Value.Stat : lastStat;
        lastStat = st;
        lvLines.Add($"{kv.Key}\t{kv.Value.Exp}\t{st}");
    }
    File.WriteAllLines(Path.Combine(outDir, "adventure_levels_115us.tsv"), lvLines, Encoding.UTF8);

    // 2. Parse [bonus buy item by Adventure Level] to get min_club_level per item
    var minLvByItem = new Dictionary<uint, uint>();
    var bonusSec = ExtractSection(text, "bonus buy item by Adventure Level");
    if (bonusSec != null)
    {
        uint curLv = 1;
        foreach (Match bm in Regex.Matches(bonusSec, @"(\d+)"))
        {
            if (uint.TryParse(bm.Groups[1].Value, out var v))
            {
                if (v >= 1 && v <= 60) curLv = v;
                else if (v >= 1000) minLvByItem[v] = curLv;
            }
        }
    }

    // 3. Parse [adventurer shop list] -> 5-tuple (item_id, item_count, cost, buy_limit, reset_type)
    var shopRows = new List<string> { "# shop_idx\titem_id\titem_count\tcost\tbuy_limit\tmin_club_level" };
    int shopCount = 0;
    var shopListSec = ExtractSection(text, "adventurer shop list");
    if (shopListSec != null)
    {
        foreach (Match sm in Regex.Matches(shopListSec, @"\[shop\]([\s\S]*?)\[/shop\]", RegexOptions.IgnoreCase))
        {
            var block = sm.Groups[1].Value;
            var idxM = Regex.Match(block, @"\[index\]\s*(\d+)", RegexOptions.IgnoreCase);
            int shopIdx = idxM.Success ? int.Parse(idxM.Groups[1].Value) : 0;
            var piSec = ExtractSection(block, "adventurer shop purchase info");
            if (piSec == null) continue;
            var nums = Regex.Matches(piSec, @"\d+").Select(m => uint.Parse(m.Value)).ToList();
            for (int i = 0; i + 4 < nums.Count; i += 5)
            {
                uint itemId = nums[i];
                uint itemCount = Math.Max(1u, nums[i + 1]);
                uint cost = nums[i + 2];
                uint buyLimit = nums[i + 3];
                uint minLv = minLvByItem.TryGetValue(itemId, out var ml) ? ml : 1u;
                shopRows.Add($"{shopIdx}\t{itemId}\t{itemCount}\t{cost}\t{buyLimit}\t{minLv}");
                shopCount++;
            }
        }
    }
    File.WriteAllLines(Path.Combine(outDir, "adventure_shop_115us.tsv"), shopRows, Encoding.UTF8);

    // 4. Parse full 115US achievements from etc/achievements/*.cos + migrated .chl files
    //    -> adventure_achievements_115us.tsv & adventure_reputations_115us.tsv
    var achCos = ReadScript("etc/achievements/achievements.cos")
        ?? throw new FileNotFoundException("etc/achievements/achievements.cos not found");
    var lgCos = ReadScript("etc/achievements/levelgroups.cos")
        ?? throw new FileNotFoundException("etc/achievements/levelgroups.cos not found");
    var ctCos = ReadScript("etc/achievements/cleartype.cos")
        ?? throw new FileNotFoundException("etc/achievements/cleartype.cos not found");
    var toCos = ReadScript("etc/achievements/targetobjects.cos")
        ?? throw new FileNotFoundException("etc/achievements/targetobjects.cos not found");
    var repCos = ReadScript("etc/achievements/reputation.cos")
        ?? throw new FileNotFoundException("etc/achievements/reputation.cos not found");

    // 4a. [impossible achievement] exclusion set
    var impossible = new HashSet<uint>();
    var impSec = ExtractSection(achCos, "impossible achievement");
    if (impSec != null)
    {
        foreach (Match m in Regex.Matches(impSec, @"\b(\d+)\b"))
        {
            if (uint.TryParse(m.Groups[1].Value, out var impId))
                impossible.Add(impId);
        }
    }

    // 4b. levelgroups.cos -> lgId -> (target, points, rewards[])
    var levelGroups = new Dictionary<uint, (uint Target, uint Points, List<(uint ItemId, uint Count)> Rewards)>();
    foreach (Match m in Regex.Matches(lgCos, @"\[level\]\s*\[no\]\s*(\d+)\s*\[value\]([\s\S]*?)\[/value\]\s*\[/level\]", RegexOptions.IgnoreCase))
    {
        uint lgNo = uint.Parse(m.Groups[1].Value);
        var lines = m.Groups[2].Value.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries);
        foreach (var rawLine in lines)
        {
            var trimmed = rawLine.Trim();
            if (string.IsNullOrEmpty(trimmed)) continue;
            var nums = Regex.Matches(trimmed, @"-?\d+").Select(x => long.Parse(x.Value)).ToList();
            if (nums.Count < 3 || nums[0] != 1) continue;
            uint lgTarget = nums[1] > 0 ? (uint)Math.Min(nums[1], uint.MaxValue) : 1u;
            uint points = nums[2] > 0 ? (uint)Math.Min(nums[2], uint.MaxValue) : 0u;
            var rewards = new List<(uint ItemId, uint Count)>();
            for (int ri = 4; ri + 1 < nums.Count; ri += 2)
            {
                if (nums[ri] > 0 && nums[ri + 1] > 0)
                    rewards.Add(((uint)nums[ri], (uint)nums[ri + 1]));
            }
            levelGroups[lgNo] = (lgTarget, points, rewards);
            break;
        }
    }

    // 4c. targetobjects.cos -> objId -> List<int>
    var targetObjects = new Dictionary<int, List<int>>();
    foreach (Match m in Regex.Matches(toCos, @"\[object\]\s*\[no\]\s*(\d+)\s*\[values\]([\s\S]*?)\[/values\]\s*\[/object\]", RegexOptions.IgnoreCase))
    {
        int no = int.Parse(m.Groups[1].Value);
        var vals = Regex.Matches(m.Groups[2].Value, @"-?\d+").Select(x => int.Parse(x.Value)).ToList();
        targetObjects[no] = vals;
    }

    List<int> ResolveTargetObj(int id)
    {
        if (id <= 0) return new List<int>();
        if (targetObjects.TryGetValue(id, out var vals)) return vals;
        return new List<int> { id };
    }

    int ResolveSingleJob(int param)
    {
        if (param <= 0) return -1;
        if (targetObjects.TryGetValue(param, out var vals) && vals.Count > 0)
            return vals[0];
        return param;
    }

    // 4d. cleartype.cos -> ctId -> (typeStr, int[] params)
    var clearTypes = new Dictionary<uint, (string Type, int[] Params)>();
    foreach (var rawLine in ctCos.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries))
    {
        var m = Regex.Match(rawLine, @"^\s*(\d+)\s+`([^`]+)`(.*)$");
        if (!m.Success) continue;
        uint id = uint.Parse(m.Groups[1].Value);
        string typeStr = m.Groups[2].Value.Trim().ToLowerInvariant();
        var ps = Regex.Matches(m.Groups[3].Value, @"-?\d+").Select(x => int.Parse(x.Value)).ToArray();
        clearTypes[id] = (typeStr, ps);
    }

    // 4e. challenge.lst -> map chlId -> relative path for migrated .chl files
    var chlPaths = new Dictionary<uint, string>();
    var chlLst = ReadScript("etc/adventurersystem/challengemission/challenge.lst");
    if (chlLst != null)
    {
        foreach (Match lm in Regex.Matches(chlLst, @"(\d+)\s+`([^`]+)`"))
        {
            uint chlId = uint.Parse(lm.Groups[1].Value);
            var rel = lm.Groups[2].Value.Replace('\\', '/').TrimStart('/');
            if (!chlPaths.ContainsKey(chlId)) chlPaths[chlId] = rel;
        }
    }

    // Helper: parse integer tokens from an extracted .chl section
    List<int> ParseInts(string? sec)
    {
        if (string.IsNullOrEmpty(sec)) return new List<int>();
        return Regex.Matches(sec, @"-?\d+").Select(x => int.Parse(x.Value)).ToList();
    }

    var chlCondStats = new SortedDictionary<string, int>(StringComparer.Ordinal);
    var catCounts = new SortedDictionary<uint, int>();
    var achRows = new List<string>
    {
        "# kind\tid\tcategory_id\ttier\ttarget_value\treward_points\treward_item_id\treward_item_count\treward_items\tcond_type\tcond_param0\tcond_targets"
    };
    int achCount = 0;

    var achListSec = ExtractSection(achCos, "achievement list")
        ?? throw new InvalidDataException("[achievement list] section missing in achievements.cos");

    foreach (var rawLine in achListSec.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries))
    {
        var parts = rawLine.Trim().Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length < 12 || !uint.TryParse(parts[0], out var aid)) continue;
        if (impossible.Contains(aid)) continue;

        uint catId = uint.Parse(parts[1]);
        uint lgNo = uint.Parse(parts[3]);
        if (!levelGroups.TryGetValue(lgNo, out var lg))
            throw new InvalidDataException($"Missing levelgroup {lgNo} for achievement {aid}");

        uint maxTier = 2u; // every active 115US achievement has tier 1 (claimable) and tier 2 (terminal)
        uint firstItemId = lg.Rewards.Count > 0 ? lg.Rewards[0].ItemId : 0u;
        uint firstItemCount = lg.Rewards.Count > 0 ? lg.Rewards[0].Count : 0u;
        string rewardItemsStr = lg.Rewards.Count > 0
            ? string.Join(",", lg.Rewards.Select(r => $"{r.ItemId}:{r.Count}"))
            : "-";

        string condType = "unknown";
        int condParam0 = -1;
        var condTargets = new List<int>();

        bool TryGetClearType(uint id, out (string Type, int[] Params) entry)
        {
            if (clearTypes.TryGetValue(id, out entry)) return true;
            if (clearTypes.TryGetValue(id % 1000000u, out entry)) return true;
            entry = default;
            return false;
        }

        int GetP(int[] ps, int idx) => idx < ps.Length ? ps[idx] : 0;

        if (TryGetClearType(aid, out var ct))
        {
            var p = ct.Params;
            switch (ct.Type)
            {
                case "level up":
                    condType = "level_up";
                    condParam0 = ResolveSingleJob(GetP(p, 1));
                    break;
                case "achieve honor":
                    condType = "achieve_honor";
                    condParam0 = ResolveSingleJob(GetP(p, 1));
                    break;
                case "play dungeon":
                    condType = "play_dungeon";
                    {
                        int t = GetP(p, 1);
                        if (t == 0) t = GetP(p, 2);
                        if (t == 0) t = GetP(p, 3);
                        condTargets = ResolveTargetObj(t);
                    }
                    break;
                case "play higher dungeon":
                    condType = "play_higher_dungeon";
                    condTargets = ResolveTargetObj(GetP(p, 1));
                    break;
                case "play legion dungeon":
                    condType = "play_legion_dungeon";
                    condTargets = ResolveTargetObj(GetP(p, 1));
                    break;
                case "kill mob":
                    condType = "kill_mob";
                    condTargets = ResolveTargetObj(GetP(p, 3) != 0 ? GetP(p, 3) : GetP(p, 1));
                    break;
                case "acquire item":
                    condType = "acquire_item";
                    condTargets = ResolveTargetObj(GetP(p, 1) != 0 ? GetP(p, 1) : GetP(p, 2));
                    break;
                case "quest clear":
                    condType = "quest_clear";
                    condTargets = ResolveTargetObj(GetP(p, 1));
                    break;
                case "enhance item":
                    condType = "enhance_item";
                    condParam0 = GetP(p, 1);
                    break;
                case "level up expert job":
                    condType = "level_up_expert_job";
                    condTargets = ResolveTargetObj(GetP(p, 1));
                    break;
                case "guild chat":
                    condType = "guild_chat";
                    break;
                case "used coin in dungeon":
                    condType = "used_coin";
                    break;
                case "complete other achievements":
                    condType = "complete_other_achievements";
                    condTargets = ResolveTargetObj(GetP(p, 1));
                    break;
                case "purchase items from an npc shop":
                    condType = "purchase_npc_shop";
                    condTargets = ResolveTargetObj(GetP(p, 2) != 0 ? GetP(p, 2) : GetP(p, 1));
                    break;
                case "use item":
                    condType = "use_item";
                    condTargets = ResolveTargetObj(GetP(p, 1));
                    break;
                case "compound item using expert job":
                    condType = "compound_item";
                    break;
                case "extract item using expert job":
                    condType = "extract_item";
                    break;
                case "disjoint item using expert job":
                    condType = "disjoint_item";
                    break;
                case "enhance magic using expert job":
                    condType = "enhance_magic";
                    break;
                case "clear dungeons without use item":
                    condType = "clear_no_item";
                    condTargets = ResolveTargetObj(GetP(p, 3));
                    break;
                case "play dungeon with same guild member":
                    condType = "play_dungeon_guild";
                    break;
                default:
                    condType = Regex.Replace(ct.Type, @"\s+", "_");
                    break;
            }
        }
        else if (aid >= 1101053u && aid <= 1101068u)
        {
            condType = "achieve_honor";
            condParam0 = (int)(aid - 1101053u);
        }
        else if (aid == 1101069u)
        {
            condType = "achieve_honor";
            condParam0 = 16;
        }
        else if (aid == 1101039u)
        {
            condType = "achieve_honor";
            condParam0 = 17;
        }
        else if (aid >= 1101070u && aid <= 1101087u)
        {
            condType = "achieve_honor";
            condParam0 = (int)(aid - 1101070u);
        }
        else if (aid == 2220022u)
        {
            condType = "play_dungeon";
            condParam0 = -1;
        }
        else if (chlPaths.TryGetValue(aid, out var rel))
        {
            var chlText = ReadScript("etc/adventurersystem/challengemission/" + rel) ?? ReadScript(rel) ?? "";
            var ctSec = ExtractSection(chlText, "condition type") ?? "";
            var typeM = Regex.Match(ctSec, @"`\[([^\]]+)\]`");
            var rawChlType = typeM.Success ? typeM.Groups[1].Value.Trim().ToLowerInvariant() : "unknown";
            chlCondStats[rawChlType] = chlCondStats.TryGetValue(rawChlType, out var c0) ? c0 + 1 : 1;

            var mainVals = ParseInts(ExtractSection(ctSec, "main condition"));
            var subVals = ParseInts(ExtractSection(ctSec, "sub condition"));
            var multiVals = ParseInts(ExtractSection(ctSec, "multi condition"));

            switch (rawChlType)
            {
                case "create character":
                    condType = "create_character";
                    break;
                case "quest clear":
                    condType = "quest_clear";
                    if (subVals.Count > 0 && subVals[0] > 0) condTargets = subVals;
                    else if (multiVals.Count > 0) condTargets = multiVals;
                    break;
                case "job master":
                    condType = "job_master";
                    condParam0 = mainVals.Count > 0 ? mainVals[0] : -1;
                    condTargets = multiVals;
                    break;
                case "expert job master":
                    condType = "expert_job_master";
                    break;
                case "profer dungeon clear":
                    condType = "profer_dungeon_clear";
                    break;
                case "resurrection":
                    condType = "resurrection";
                    break;
                case "get title":
                    condType = "get_title";
                    condTargets = multiVals;
                    break;
                case "adventurer level":
                case "adventure level":
                    condType = "adventure_level";
                    break;
                case "character level":
                case "level up":
                    condType = "level_up";
                    condParam0 = mainVals.Count > 0 ? mainVals[0] : -1;
                    break;
                default:
                    condType = Regex.Replace(rawChlType, @"\s+", "_");
                    if (mainVals.Count > 0) condParam0 = mainVals[0];
                    if (multiVals.Count > 0) condTargets = multiVals;
                    break;
            }
        }

        string condTargetsStr = condTargets.Count > 0
            ? string.Join(",", condTargets.Where(v => v >= 0).Distinct())
            : "-";
        if (string.IsNullOrEmpty(condTargetsStr)) condTargetsStr = "-";

        achRows.Add($"obj\t{aid}\t{catId}\t{maxTier}\t{lg.Target}\t{lg.Points}\t{firstItemId}\t{firstItemCount}\t{rewardItemsStr}\t{condType}\t{condParam0}\t{condTargetsStr}");
        catCounts[catId] = catCounts.TryGetValue(catId, out var cc) ? cc + 1 : 1;
        achCount++;
    }
    File.WriteAllLines(Path.Combine(outDir, "adventure_achievements_115us.tsv"), achRows, Encoding.UTF8);

    // 5. Export reputation.cos -> adventure_reputations_115us.tsv
    var repRows = new List<string> { "# rep_id\treq_reps\treq_achs\treq_cat_id\treq_cat_points" };
    int repCount = 0;
    var repDataSec = ExtractSection(repCos, "reputation data")
        ?? throw new InvalidDataException("[reputation data] section missing in reputation.cos");
    foreach (var rawLine in repDataSec.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries))
    {
        var parts = rawLine.Trim().Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length < 5 || !uint.TryParse(parts[0], out var repId)) continue;
        int t1 = int.Parse(parts[1]);
        int t2 = int.Parse(parts[2]);
        int t3 = int.Parse(parts[3]);

        string reqRepsStr = "-";
        if (t1 != 0 && targetObjects.TryGetValue(t1, out var v1) && v1.Count > 0)
            reqRepsStr = string.Join(",", v1.Where(x => x > 0));
        if (string.IsNullOrEmpty(reqRepsStr)) reqRepsStr = "-";

        string reqAchsStr = "-";
        if (t2 != 0 && targetObjects.TryGetValue(t2, out var v2) && v2.Count >= 2)
        {
            var pairs = new List<string>();
            for (int pi = 0; pi + 1 < v2.Count; pi += 2)
            {
                if (v2[pi] > 0 && v2[pi + 1] > 0)
                    pairs.Add($"{v2[pi]}:{v2[pi + 1]}");
            }
            if (pairs.Count > 0) reqAchsStr = string.Join(",", pairs);
        }

        int reqCatId = 0;
        int reqCatPts = 0;
        if (t3 != 0 && targetObjects.TryGetValue(t3, out var v3) && v3.Count >= 2)
        {
            reqCatId = v3[0];
            reqCatPts = v3[1];
        }

        repRows.Add($"{repId}\t{reqRepsStr}\t{reqAchsStr}\t{reqCatId}\t{reqCatPts}");
        repCount++;
    }
    File.WriteAllLines(Path.Combine(outDir, "adventure_reputations_115us.tsv"), repRows, Encoding.UTF8);

    Console.WriteLine($"Exported levels={levels.Count}, shop_items={shopCount}, achievements={achCount}, reputations={repCount}");
    Console.WriteLine("Category counts: " + string.Join(", ", catCounts.Select(kv => $"{kv.Key}={kv.Value}")));
    Console.WriteLine("Migrated .chl condition types: " + string.Join(", ", chlCondStats.Select(kv => $"{kv.Key}={kv.Value}")));
    return 0;
}
finally
{
    if (keys != null)
        foreach (var k in keys) CryptographicOperations.ZeroMemory(k);
}
