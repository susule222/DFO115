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

    // 4. Parse challenge mission files listed in challenge.lst -> adventure_achievements_115us.tsv
    var achRows = new List<string> { "# kind\tid\tcategory_id\ttier\ttarget_value\treward_points\treward_item_id\treward_item_count" };
    int achCount = 0;
    var chlLst = ReadScript("etc/adventurersystem/challengemission/challenge.lst");
    if (chlLst != null)
    {
        foreach (Match lm in Regex.Matches(chlLst, @"(\d+)\s+`([^`]+)`"))
        {
            uint chlId = uint.Parse(lm.Groups[1].Value);
            var rel = lm.Groups[2].Value.Replace('\\', '/').TrimStart('/');
            var chlText = ReadScript("etc/adventurersystem/challengemission/" + rel) ?? ReadScript(rel);
            if (chlText == null) continue;
            var catM = Regex.Match(chlText, @"\[category\]\s*(\d+)", RegexOptions.IgnoreCase);
            uint catId = catM.Success ? uint.Parse(catM.Groups[1].Value) : 1u;
            // Read reward/condition if present
            uint tier = 1u;
            uint targetVal = 1u;
            uint rewardPts = 10u;
            uint rewardItemId = 0u;
            uint rewardItemCount = 0u;
            var goalM = Regex.Match(chlText, @"\[goal count\]\s*(\d+)|\[count\]\s*(\d+)", RegexOptions.IgnoreCase);
            if (goalM.Success)
            {
                var g = !string.IsNullOrEmpty(goalM.Groups[1].Value) ? goalM.Groups[1].Value : goalM.Groups[2].Value;
                targetVal = Math.Max(1u, uint.Parse(g));
            }
            var ptM = Regex.Match(chlText, @"\[reward point\]\s*(\d+)|\[point\]\s*(\d+)", RegexOptions.IgnoreCase);
            if (ptM.Success)
            {
                var g = !string.IsNullOrEmpty(ptM.Groups[1].Value) ? ptM.Groups[1].Value : ptM.Groups[2].Value;
                rewardPts = uint.Parse(g);
            }
            var riM = Regex.Match(chlText, @"\[reward item\]\s*(\d+)\s+(\d+)", RegexOptions.IgnoreCase);
            if (riM.Success)
            {
                rewardItemId = uint.Parse(riM.Groups[1].Value);
                rewardItemCount = uint.Parse(riM.Groups[2].Value);
            }
            achRows.Add($"obj\t{chlId}\t{catId}\t{tier}\t{targetVal}\t{rewardPts}\t{rewardItemId}\t{rewardItemCount}");
            achCount++;
        }
    }
    File.WriteAllLines(Path.Combine(outDir, "adventure_achievements_115us.tsv"), achRows, Encoding.UTF8);

    Console.WriteLine($"Exported levels={levels.Count}, shop_items={shopCount}, achievements={achCount}");
    return 0;
}
finally
{
    if (keys != null)
        foreach (var k in keys) CryptographicOperations.ZeroMemory(k);
}
