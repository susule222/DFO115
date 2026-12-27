using System.Collections;
using System.Diagnostics;
using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

const int PvfKeyWindow = 4096;
const int PvfSegment = 10 * 1024 * 1024;
const long PvfKeyOffset = 0xb5798c0;

if (args.Length < 3)
{
    Console.Error.WriteLine("Usage: PvfShopExport <pvfut-libs-dir> <client-dir> <output-dir>");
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

var sw = Stopwatch.StartNew();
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
    var begin = "-----BEGIN PRIVATE KEY-----"u8;
    var endMarker = "-----END PRIVATE KEY-----"u8;
    var endIdx = target.AsSpan().IndexOf(endMarker);
    if (!target.AsSpan().StartsWith(begin) || endIdx <= begin.Length || endIdx + endMarker.Length > 928)
        throw new InvalidDataException("PEM key layout mismatch in DFO.exe");

    var pem = Encoding.ASCII.GetString(target, 0, endIdx + endMarker.Length);
    var companion = Convert.FromHexString(Encoding.ASCII.GetString(target, 928, 64));
    var side = File.ReadAllBytes(sidecar);
    try
    {
        keys = (byte[][]?)outer.GetMethod("DeriveKeys")!.Invoke(null, [side, pem, companion])
            ?? throw new InvalidDataException("DeriveKeys returned null");
    }
    finally
    {
        CryptographicOperations.ZeroMemory(target);
        CryptographicOperations.ZeroMemory(side);
        CryptographicOperations.ZeroMemory(companion);
    }

    var needed = (new FileInfo(pvf).Length + PvfSegment - 1) / PvfSegment;
    var check = outer.GetMethod("HeadUnwrapsToNkpi", BindingFlags.NonPublic | BindingFlags.Static)!;
    if (keys.Length < needed || check.Invoke(null, [pvf, keys]) is not true)
        throw new InvalidDataException("PVF key head verification failed");

    var sflags = BindingFlags.NonPublic | BindingFlags.Static;
    outer.GetField("_keys", sflags)!.SetValue(null, keys);
    outer.GetField("_keyDir", sflags)!.SetValue(null, Path.GetDirectoryName(pvf));

    var opened = archive.GetMethod("Open")!.Invoke(null, [pvf])
        ?? throw new InvalidDataException("NewNkpiArchive.Open returned null");

    static object GetProp(object obj, string prop) => obj.GetType().GetProperty(prop)!.GetValue(obj)!;
    var pool = GetProp(opened, "StringPool");
    var entries = (IList)GetProp(opened, "Entries");
    var combine = archive.GetMethod("CombinePath")!;
    var read = archive.GetMethod("GetFileRawData")!;
    var decode = codec.GetMethod("DecompileNewScript")!;

    var byPath = new Dictionary<string, object>(entries.Count, StringComparer.OrdinalIgnoreCase);
    var shpFiles = new List<string>();
    string? eqLstPath = null, stkLstPath = null;

    foreach (object? e in entries)
    {
        if (e == null) continue;
        var name = ((string)combine.Invoke(null, [GetProp(e, "Path"), GetProp(e, "Name")])!).Replace('\\', '/');
        if (!byPath.ContainsKey(name)) byPath[name] = e;
        var lower = name.ToLowerInvariant();
        if (lower.EndsWith(".shp")) shpFiles.Add(name);
        if (lower == "list/equipment.lst" || (eqLstPath == null && lower.EndsWith("equipment.lst"))) eqLstPath = name;
        if (lower == "list/stackable.lst" || (stkLstPath == null && lower.EndsWith("stackable.lst"))) stkLstPath = name;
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

    Directory.CreateDirectory(outDir);
    var eqMap = eqLstPath != null ? ParseLst(ReadScript(eqLstPath) ?? "", "equipment", byPath) : new();
    var stkMap = stkLstPath != null ? ParseLst(ReadScript(stkLstPath) ?? "", "stackable", byPath) : new();
    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] Entries={entries.Count} eq={eqMap.Count} stk={stkMap.Count} shp={shpFiles.Count}");

    bool IsAvatarItem(uint itemId) => eqMap.TryGetValue(itemId, out var p) && IsAvatarPath(p);

    var cashRows = new Dictionary<(int Kind, uint GoodsNo), CashRow>();
    var sectionCounts = new SortedDictionary<string, int>(StringComparer.OrdinalIgnoreCase);

    // 1. Parse etc/(r)cerashop.etc
    var ceraTxt = ReadScript("etc/(r)cerashop.etc") ?? ReadScript("etc/cerashop.etc")
        ?? throw new InvalidDataException("Missing etc/(r)cerashop.etc");
    var ceraLimits = ParseLimits(ExtractSection(ceraTxt, "[purchasing limit]"));
    var ceraBonusMileage = ParsePairs(ExtractSection(ceraTxt, "[specific product mileage]"));

    foreach (var sec in new[] { "dont trade avatar", "avatar", "avatar dye" })
    {
        int n = ParseAvatarSection(ExtractSection(ceraTxt, $"[{sec}]"), 0, sec, cashRows, ceraLimits, ceraBonusMileage);
        sectionCounts[$"cera:{sec}"] = n;
    }
    foreach (var sec in new[] { "item event", "item second", "item", "item mod or ext", "item period or contract", "creature", "item etc", "premium" })
    {
        int n = ParseItemSection(ExtractSection(ceraTxt, $"[{sec}]"), 0, sec, cashRows, ceraLimits, ceraBonusMileage, IsAvatarItem);
        sectionCounts[$"cera:{sec}"] = n;
    }
    sectionCounts["cera:package"] = ParsePackageSection(ExtractSection(ceraTxt, "[package]"), 0, "package", cashRows, ceraLimits, ceraBonusMileage, IsAvatarItem);

    // 2. Parse etc/mileageshop.etc
    var milTxt = ReadScript("etc/mileageshop.etc");
    if (milTxt != null)
    {
        var milLimits = ParseLimits(ExtractSection(milTxt, "[purchasing limit]"));
        foreach (var sec in new[] { "item second", "item event", "item", "premium", "creature" })
        {
            int n = ParseItemSection(ExtractSection(milTxt, $"[{sec}]"), 1, "mileage:" + sec, cashRows, milLimits, new(), IsAvatarItem);
            sectionCounts[$"mileage:{sec}"] = n;
        }
        sectionCounts["mileage:package"] = ParsePackageSection(ExtractSection(milTxt, "[package]"), 1, "mileage:package", cashRows, milLimits, new(), IsAvatarItem);
    }

    foreach (var (k, v) in sectionCounts)
        Console.WriteLine($"  Section {k,-28}: {v}");

    var cashOut = Path.Combine(outDir, "cashshop_115us.tsv");
    using (var w = new StreamWriter(cashOut, false, new UTF8Encoding(false)))
    {
        w.WriteLine("# kind\tgoods_no\titem_id\tcount\tcera_price\tgold_price\tmileage_price\tbonus_mileage\tis_avatar\tlimit_type\tlimit_count\tsection");
        foreach (var r in cashRows.Values.OrderBy(x => x.Kind).ThenBy(x => x.GoodsNo))
        {
            w.WriteLine($"{r.Kind}\t{r.GoodsNo}\t{r.ItemId}\t{r.Count}\t{r.CeraPrice}\t{r.GoldPrice}\t{r.MileagePrice}\t{r.BonusMileage}\t{(r.IsAvatar ? 1 : 0)}\t{r.LimitType}\t{r.LimitCount}\t{r.Section}");
        }
    }
    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] Wrote {cashOut} ({cashRows.Count} entries)");

    // Spot-check key items from screenshot
    var spot = new[] { 3400268u, 3000109u, 3000250u, 3001195u, 3600135u, 3600107u, 3400245u, 3400250u, 3500036u };
    foreach (var gid in spot)
    {
        var hit = cashRows.Values.FirstOrDefault(x => x.GoodsNo == gid);
        if (hit != null)
            Console.WriteLine($"  SPOT goods={hit.GoodsNo} kind={hit.Kind} item={hit.ItemId} qty={hit.Count} cera={hit.CeraPrice} gold={hit.GoldPrice} mil={hit.MileagePrice} lim=({hit.LimitType},{hit.LimitCount}) sec={hit.Section}");
        else
            Console.WriteLine($"  SPOT goods={gid} NOT FOUND");
    }

    // 3. Export NPC shop prices (from all stackables + non-avatar equipment + .shp)
    var prices = new SortedDictionary<uint, (uint Buy, uint Sell, char Cat)>();
    var boosters = new SortedDictionary<uint, BoosterDef>();
    var shopItemIds = new HashSet<uint>(cashRows.Values.Select(r => r.ItemId));

    int stkDone = 0;
    foreach (var (id, path) in stkMap)
    {
        var txt = ReadScript(path);
        if (txt == null) continue;
        stkDone++;
        var p = ExtractFirstUint(txt, "[price]");
        var vp = ExtractFirstUint(txt, "[value]");
        uint buyPrice = p > 0 ? p : vp;
        uint sellPrice = p > 0 ? Math.Max(1u, p / 5u) : (vp > 0 ? Math.Max(1u, vp / 5u) : 0u);
        if (buyPrice > 0 || sellPrice > 0 || shopItemIds.Contains(id))
            prices[id] = (buyPrice, sellPrice, 'S');

        var stype = (ExtractTagValue(txt, "[stackable type]") ?? "").ToLowerInvariant();
        if (stype.Contains("booster") || stype.Contains("package") || stype.Contains("random box") || stype.Contains("set"))
        {
            var bdef = ParseBooster(id, stype, txt);
            if (bdef != null && bdef.Rewards.Count > 0)
                boosters[id] = bdef;
        }
    }
    int eqDone = 0;
    foreach (var (id, path) in eqMap)
    {
        if (IsAvatarPath(path)) continue;
        var txt = ReadScript(path);
        if (txt == null) continue;
        eqDone++;
        var p = ExtractFirstUint(txt, "[price]");
        var vp = ExtractFirstUint(txt, "[value]");
        uint buyPrice = p > 0 ? p : vp;
        uint sellPrice = p > 0 ? Math.Max(1u, p / 5u) : (vp > 0 ? Math.Max(1u, vp / 5u) : 0u);
        if (buyPrice > 0 || sellPrice > 0)
            prices[id] = (buyPrice, sellPrice, 'E');
    }

    var npcOut = Path.Combine(outDir, "npcshops_115us.tsv");
    using (var w = new StreamWriter(npcOut, false, new UTF8Encoding(false)))
    {
        w.WriteLine("# item_id\tbuy_price\tsell_price\tcat");
        foreach (var (id, v) in prices)
            w.WriteLine($"{id}\t{v.Buy}\t{v.Sell}\t{v.Cat}");
    }
    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] Wrote {npcOut} ({prices.Count} items, stk={stkDone}, eq={eqDone})");

    var bstOut = Path.Combine(outDir, "boosters_115us.tsv");
    using (var w = new StreamWriter(bstOut, false, new UTF8Encoding(false)))
    {
        w.WriteLine("# box_item_id\tmode\tselect_num\trewards");
        foreach (var (id, b) in boosters)
        {
            var spec = string.Join(",", b.Rewards.Select(r => $"{r.ItemId}:{r.Count}"));
            w.WriteLine($"{id}\t{b.Mode}\t{b.SelectNum}\t{spec}");
        }
    }
    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] Wrote {bstOut} ({boosters.Count} boxes)");

    // 4. Export direct-activation contracts from etc/premiumlist_new.etc
    var contracts = new SortedDictionary<uint, (byte ContractType, ulong DurationSeconds, string StackableType)>();
    var premTxt = ReadScript("etc/premiumlist_new.etc");
    if (!string.IsNullOrEmpty(premTxt))
    {
        var stkTypeCache = new Dictionary<uint, string>();
        string GetStkType(uint itemId)
        {
            if (stkTypeCache.TryGetValue(itemId, out var cached)) return cached;
            string st = "unknown";
            if (stkMap.TryGetValue(itemId, out var sp))
            {
                var stxt = ReadScript(sp);
                if (stxt != null) st = ExtractTagValue(stxt, "[stackable type]") ?? "unknown";
            }
            stkTypeCache[itemId] = st;
            return st;
        }

        // Split on top-level [type] markers
        var parts = Regex.Split(premTxt, @"(?=\[type\]\s*\d+)", RegexOptions.IgnoreCase);
        foreach (var part in parts)
        {
            var tm = Regex.Match(part, @"^\[type\]\s*(\d+)", RegexOptions.IgnoreCase);
            if (!tm.Success) continue;
            if (!int.TryParse(tm.Groups[1].Value, out var ctInt) || ctInt < 1 || ctInt > 135) continue;
            var ct = (byte)ctInt;

            // Parse explicit [item] ... [/item] entries first
            var explicitIds = new HashSet<uint>();
            foreach (Match im in Regex.Matches(part, @"\[item\]\s*(\d+)(.*?)\[/item\]", RegexOptions.Singleline | RegexOptions.IgnoreCase))
            {
                if (!uint.TryParse(im.Groups[1].Value, out var iid) || iid == 0) continue;
                var body = im.Groups[2].Value;
                var dm = Regex.Match(body, @"\[term\]\s*(\d+)", RegexOptions.IgnoreCase);
                if (!dm.Success || !ulong.TryParse(dm.Groups[1].Value, out var term) || term == 0) continue;
                bool isMin = Regex.IsMatch(body, @"\[is\s+term\s+unit\s+minute\]\s*1\b", RegexOptions.IgnoreCase);
                ulong secs = isMin ? term * 60ul : term * 86400ul;
                contracts[iid] = (ct, secs, GetStkType(iid));
                explicitIds.Add(iid);
            }

            // Parse block-level [target item] fallback using block-level [term] (outside [item]...[/item])
            var stripped = Regex.Replace(part, @"\[item\].*?\[/item\]", "", RegexOptions.Singleline | RegexOptions.IgnoreCase);
            var tgtm = Regex.Match(stripped, @"\[target\s+item\]\s*(\d+)", RegexOptions.IgnoreCase);
            var btm = Regex.Match(stripped, @"\[term\]\s*(\d+)", RegexOptions.IgnoreCase);
            if (tgtm.Success && btm.Success &&
                uint.TryParse(tgtm.Groups[1].Value, out var tgtId) && tgtId > 0 &&
                !explicitIds.Contains(tgtId) &&
                ulong.TryParse(btm.Groups[1].Value, out var defTerm) && defTerm > 0)
            {
                contracts[tgtId] = (ct, defTerm * 86400ul, GetStkType(tgtId));
            }
        }
    }
    var contractOut = Path.Combine(outDir, "contracts_115us.tsv");
    using (var w = new StreamWriter(contractOut, false, new UTF8Encoding(false)))
    {
        w.WriteLine("# item_id\tcontract_type\tduration_seconds\tstackable_type");
        foreach (var (id, c) in contracts)
            w.WriteLine($"{id}\t{c.ContractType}\t{c.DurationSeconds}\t{c.StackableType}");
    }
    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] Wrote {contractOut} ({contracts.Count} contracts)");
    foreach (var checkId in new[] { 16u, 31u, 33u, 34u, 35u, 44u, 45u, 46u, 47u, 137u, 193u, 2660357u, 2660409u, 10000389u, 50002526u, 50002532u, 50002536u, 50002917u, 50042664u, 50042665u, 590004688u, 590714297u, 590714300u })
    {
        if (contracts.TryGetValue(checkId, out var c))
            Console.WriteLine($"  CONTRACT item={checkId} ct={c.ContractType} sec={c.DurationSeconds} stk={c.StackableType}");
        else
            Console.WriteLine($"  CONTRACT item={checkId} MISSING");
    }
    return 0;
}
catch (Exception ex)
{
    Console.Error.WriteLine($"FAILED: {ex}");
    return 1;
}
finally
{
    if (keys != null)
        foreach (var k in keys)
            CryptographicOperations.ZeroMemory(k);
}

static bool IsAvatarPath(string path) =>
    path.Contains("/avatar/", StringComparison.OrdinalIgnoreCase) || path.StartsWith("avatar/", StringComparison.OrdinalIgnoreCase);

static string ExtractSection(string txt, string openTag)
{
    var i = txt.IndexOf(openTag, StringComparison.OrdinalIgnoreCase);
    if (i < 0) return "";
    var start = i + openTag.Length;
    var closeTag = "[/" + openTag[1..];
    var e = txt.IndexOf(closeTag, start, StringComparison.OrdinalIgnoreCase);
    return e > start ? txt[start..e] : "";
}

static List<string> Tokenize(string body)
{
    var list = new List<string>();
    int i = 0, n = body.Length;
    while (i < n)
    {
        while (i < n && char.IsWhiteSpace(body[i])) i++;
        if (i >= n) break;
        if (body[i] == '`')
        {
            int j = body.IndexOf('`', i + 1);
            if (j < 0) break;
            list.Add("`" + body[(i + 1)..j] + "`");
            i = j + 1;
        }
        else if (body[i] == '{')
        {
            int j = body.IndexOf('}', i + 1);
            if (j < 0) break;
            list.Add("`" + body[i..(j + 1)] + "`");
            i = j + 1;
        }
        else
        {
            int j = i;
            while (j < n && !char.IsWhiteSpace(body[j]) && body[j] != '`' && body[j] != '{') j++;
            list.Add(body[i..j]);
            i = j;
        }
    }
    return list;
}

static bool IsStrTok(string t) => t.Length >= 2 && t[0] == '`' && t[^1] == '`';
static bool TryUint(string t, out uint v) => uint.TryParse(t, out v);

static Dictionary<uint, (uint LimitType, uint LimitCount)> ParseLimits(string body)
{
    var map = new Dictionary<uint, (uint, uint)>();
    var toks = Tokenize(body);
    for (int i = 0; i + 7 < toks.Count; i += 8)
    {
        if (TryUint(toks[i], out var gid) && gid > 0 &&
            TryUint(toks[i + 1], out var cnt) &&
            TryUint(toks[i + 3], out var ltype))
        {
            map[gid] = (ltype, cnt);
        }
    }
    return map;
}

static Dictionary<uint, uint> ParsePairs(string body)
{
    var map = new Dictionary<uint, uint>();
    var toks = Tokenize(body);
    for (int i = 0; i + 1 < toks.Count; i += 2)
    {
        if (TryUint(toks[i], out var gid) && gid > 0 && TryUint(toks[i + 1], out var val))
            map[gid] = val;
    }
    return map;
}

static int ParseAvatarSection(string body, int kind, string sec,
    Dictionary<(int, uint), CashRow> outMap,
    Dictionary<uint, (uint LimitType, uint LimitCount)> limits,
    Dictionary<uint, uint> bonusMileage)
{
    int added = 0;
    var toks = Tokenize(body);
    int i = 0;
    while (i + 13 < toks.Count)
    {
        if (toks[i] == "-1") { i++; continue; }
        // Find the string token at end of 14-token avatar record
        if (IsStrTok(toks[i + 13]) && TryUint(toks[i], out var goodsNo) && goodsNo >= 1000 &&
            TryUint(toks[i + 1], out var itemId) && itemId > 0)
        {
            TryUint(toks[i + 3], out var gold);
            TryUint(toks[i + 5], out var cera);
            var (lt, lc) = limits.GetValueOrDefault(goodsNo);
            var bm = bonusMileage.GetValueOrDefault(goodsNo);
            outMap[(kind, goodsNo)] = new CashRow(kind, goodsNo, itemId, 1, cera, gold, 0, bm, true, lt, lc, sec);
            added++;
            i += 14;
            continue;
        }
        i++;
    }
    return added;
}

static int ParseItemSection(string body, int kind, string sec,
    Dictionary<(int, uint), CashRow> outMap,
    Dictionary<uint, (uint LimitType, uint LimitCount)> limits,
    Dictionary<uint, uint> bonusMileage,
    Func<uint, bool> isAvatar)
{
    int added = 0;
    var toks = Tokenize(body);
    int i = 0;
    while (i < toks.Count)
    {
        if (toks[i] == "-1") { i++; continue; }
        // Find name token: usually at i+8 (or i+9 for rare 15-token rows like 3500036)
        int namePos = -1;
        if (i + 12 < toks.Count && IsStrTok(toks[i + 8]) && IsStrTok(toks[i + 12]))
            namePos = i + 8;
        else if (i + 13 < toks.Count && IsStrTok(toks[i + 9]) && IsStrTok(toks[i + 13]))
            namePos = i + 9;
        if (namePos < 0) { i++; continue; }

        if (TryUint(toks[i], out var goodsNo) && goodsNo >= 1000 &&
            TryUint(toks[i + 1], out var itemId) && itemId > 0 &&
            TryUint(toks[i + 2], out var count))
        {
            if (count == 0) count = 1;
            uint gold = 0, mileage = 0, cera = 0;
            if (kind == 1)
            {
                TryUint(toks[i + 3], out gold);
                TryUint(toks[i + 4], out mileage);
                TryUint(toks[i + 5], out cera);
            }
            else
            {
                TryUint(toks[i + 3], out gold);
                TryUint(toks[i + 4], out mileage);
                TryUint(toks[i + 5], out cera);
                if (namePos == i + 9 && cera == 0 && gold > 0 && gold < 20000 && toks[i + 4] == "0")
                {
                    // Rare 15-token row (e.g. 3500036 VIP contract)
                    cera = 0;
                }
            }
            var (lt, lc) = limits.GetValueOrDefault(goodsNo);
            var bm = bonusMileage.GetValueOrDefault(goodsNo);
            bool av = isAvatar(itemId);
            outMap[(kind, goodsNo)] = new CashRow(kind, goodsNo, itemId, count, cera, gold, mileage, bm, av, lt, lc, sec);
            added++;
            i = namePos + 5; // skip name, state, f10, orig_price, tag
            continue;
        }
        i++;
    }
    return added;
}

static int ParsePackageSection(string body, int kind, string sec,
    Dictionary<(int, uint), CashRow> outMap,
    Dictionary<uint, (uint LimitType, uint LimitCount)> limits,
    Dictionary<uint, uint> bonusMileage,
    Func<uint, bool> isAvatar)
{
    int added = 0;
    var toks = Tokenize(body);
    int i = 0;
    while (i + 12 < toks.Count)
    {
        if (toks[i] == "-1") { i++; continue; }
        if (IsStrTok(toks[i + 7]) && IsStrTok(toks[i + 12]) &&
            TryUint(toks[i], out var goodsNo) && goodsNo >= 1000 &&
            TryUint(toks[i + 1], out var itemId) && itemId > 0)
        {
            TryUint(toks[i + 2], out var gold);
            TryUint(toks[i + 3], out var mileage);
            TryUint(toks[i + 4], out var cera);
            var (lt, lc) = limits.GetValueOrDefault(goodsNo);
            var bm = bonusMileage.GetValueOrDefault(goodsNo);
            bool av = isAvatar(itemId);
            outMap[(kind, goodsNo)] = new CashRow(kind, goodsNo, itemId, 1, cera, gold, mileage, bm, av, lt, lc, sec);
            added++;
            i += 13;
            continue;
        }
        i++;
    }
    return added;
}

static Dictionary<uint, string> ParseLst(string text, string rootPrefix, Dictionary<string, object> byPath)
{
    var map = new Dictionary<uint, string>();
    foreach (var raw in text.Split('\n'))
    {
        var line = raw.Trim();
        if (line.Length == 0 || line.StartsWith("#") || line.StartsWith("//") || line.StartsWith("[")) continue;
        var parts = line.Split('\t', StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length < 2) continue;
        if (!uint.TryParse(parts[0].Trim(), out var id) || id == 0) continue;
        var rel = parts[1].Trim().Trim('`', '"', '\'').Replace('\\', '/').TrimStart('/');
        string full = rel;
        if (!byPath.ContainsKey(full))
        {
            var prefixed = rootPrefix + "/" + rel;
            if (byPath.ContainsKey(prefixed)) full = prefixed;
        }
        if (byPath.ContainsKey(full) && !map.ContainsKey(id))
            map[id] = full;
    }
    return map;
}

static string? ExtractTagValue(string text, string tag)
{
    var idx = text.IndexOf(tag, StringComparison.OrdinalIgnoreCase);
    if (idx < 0) return null;
    var start = idx + tag.Length;
    var nl = text.IndexOf('\n', start);
    var line = (nl >= 0 ? text[start..nl] : text[start..]).Trim();
    if (line.Length > 0) return line.Split('\t', StringSplitOptions.RemoveEmptyEntries)[0].Trim('`', '"', '\'');
    if (nl >= 0)
    {
        var nextStart = nl + 1;
        var nl2 = text.IndexOf('\n', nextStart);
        var next = (nl2 >= 0 ? text[nextStart..nl2] : text[nextStart..]).Trim();
        if (next.Length > 0 && !next.StartsWith("["))
            return next.Split('\t', StringSplitOptions.RemoveEmptyEntries)[0].Trim('`', '"', '\'');
    }
    return null;
}

static uint ExtractFirstUint(string text, string tag)
{
    var v = ExtractTagValue(text, tag);
    if (v == null) return 0;
    return uint.TryParse(v, out var n) ? n : 0;
}

static BoosterDef? ParseBooster(uint boxId, string stype, string txt)
{
    string mode = stype.Contains("selection") ? "sel"
                : stype.Contains("random") ? "rnd"
                : stype.Contains("package") ? "pkg"
                : "bst";
    uint selectNum = ExtractFirstUint(txt, "[select num]");
    if (selectNum == 0) selectNum = ExtractFirstUint(txt, "[booster select num]");

    var rewards = new List<(uint ItemId, uint Count)>();
    var candidateTags = new[] { "[package data]", "[booster data]", "[item list]", "[random item]", "[select item]", "[set item]", "[reward item]" };
    foreach (var tag in candidateTags)
    {
        var idx = txt.IndexOf(tag, StringComparison.OrdinalIgnoreCase);
        if (idx < 0) continue;
        var closeTag = "[/" + tag[1..];
        var end = txt.IndexOf(closeTag, idx + tag.Length, StringComparison.OrdinalIgnoreCase);
        var body = end > idx ? txt[(idx + tag.Length)..end] : txt[(idx + tag.Length)..Math.Min(txt.Length, idx + 4096)];
        var nums = Regex.Matches(body, @"\b(\d+)\b").Select(m => uint.TryParse(m.Groups[1].Value, out var v) ? v : 0u).ToList();
        for (int i = 0; i + 1 < nums.Count; i += 2)
        {
            if (nums[i] >= 1 && nums[i+1] >= 1 && nums[i+1] <= 100000)
                rewards.Add((nums[i], nums[i+1]));
        }
        if (rewards.Count > 0) break;
    }
    if (rewards.Count == 0) return null;
    if (rewards.Count > 64) rewards = rewards.Take(64).ToList();
    return new BoosterDef(boxId, mode, selectNum, rewards);
}

record CashRow(int Kind, uint GoodsNo, uint ItemId, uint Count, uint CeraPrice, uint GoldPrice, uint MileagePrice, uint BonusMileage, bool IsAvatar, uint LimitType, uint LimitCount, string Section);
record BoosterDef(uint BoxItemId, string Mode, uint SelectNum, List<(uint ItemId, uint Count)> Rewards);
