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
    Console.Error.WriteLine("Usage: PvfItemExport <pvfut-libs-dir> <client-dir> <output-tsv> [quests-tsv]");
    return 1;
}

var libDir = Path.GetFullPath(args[0]);
var clientDir = Path.GetFullPath(args[1]);
var outTsv = Path.GetFullPath(args[2]);
var questsTsv = args.Length >= 4
    ? Path.GetFullPath(args[3])
    : Path.Combine(Path.GetDirectoryName(outTsv)!, "quests_115us.tsv");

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
    var eqLstCandidates = new List<string>();
    var stkLstCandidates = new List<string>();
    foreach (object? e in entries)
    {
        if (e == null) continue;
        var name = ((string)combine.Invoke(null, [GetProp(e, "Path"), GetProp(e, "Name")])!).Replace('\\', '/');
        if (!byPath.ContainsKey(name)) byPath[name] = e;
        if (name.EndsWith("equipment.lst", StringComparison.OrdinalIgnoreCase))
            eqLstCandidates.Add(name);
        else if (name.EndsWith("stackable.lst", StringComparison.OrdinalIgnoreCase))
            stkLstCandidates.Add(name);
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

    var eqLstPath = eqLstCandidates.FirstOrDefault(p => p.Equals("list/equipment.lst", StringComparison.OrdinalIgnoreCase))
                 ?? eqLstCandidates.FirstOrDefault(p => p.Equals("equipment/equipment.lst", StringComparison.OrdinalIgnoreCase))
                 ?? eqLstCandidates.FirstOrDefault();
    var stkLstPath = stkLstCandidates.FirstOrDefault(p => p.Equals("list/stackable.lst", StringComparison.OrdinalIgnoreCase))
                  ?? stkLstCandidates.FirstOrDefault(p => p.Equals("stackable/stackable.lst", StringComparison.OrdinalIgnoreCase))
                  ?? stkLstCandidates.FirstOrDefault();

    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] Entries={entries.Count} eqLst={eqLstPath} stkLst={stkLstPath}");
    if (eqLstPath == null || stkLstPath == null)
        throw new InvalidDataException("Missing equipment.lst or stackable.lst");

    var eqMap = ParseLst(ReadScript(eqLstPath) ?? throw new InvalidDataException("Cannot read " + eqLstPath), "equipment", byPath);
    var stkMap = ParseLst(ReadScript(stkLstPath) ?? throw new InvalidDataException("Cannot read " + stkLstPath), "stackable", byPath);
    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] Parsed equipment.lst={eqMap.Count} stackable.lst={stkMap.Count}");

    var nonSpace0EqTypes = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
    {
        "[creature]", "[artifact red]", "[artifact blue]", "[artifact green]",
        "[flag]", "[talisman]", "[creature skin]", "[sd creature]"
    };
    var explicitConsumableTypes = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
    {
        "[achievement item]", "[apc legacy]", "[auto enchant]", "[booster]",
        "[booster random]", "[booster selection]", "[cera booster]", "[cera package]",
        "[contract]", "[coupon]", "[disguise]", "[dungeon and life booster]",
        "[dungeon and life recipe]", "[dye]", "[enchant waste]", "[etc]",
        "[expert town potion]", "[getitem use action]", "[global effect]",
        "[grouped random box]", "[guild contents]", "[item upgrad buff usual upgrade]",
        "[legacy]", "[monster tarot card]", "[multi upgradable legacy]",
        "[multi upgradable legacy bonus cera]", "[npc teleport potion]", "[only effect]",
        "[random disguise]", "[recipe]", "[remodel lottery]", "[scale effect]",
        "[set]", "[smart drop]", "[stackable]", "[stackable legacy]",
        "[teleport potion]", "[town and dungeon]", "[town status potion]",
        "[unlimited etc]", "[unlimited town and dungeon]", "[unlimited waste]",
        "[upgradable legacy]", "[upgrade limit cube]", "[usable cera package]",
        "[waste]", "[waste instant item]", "[throw]"
    };
    var explicitEqTypes = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
    {
        "[weapon]", "[coat]", "[pants]", "[shoulder]", "[waist]", "[shoes]",
        "[wrist]", "[amulet]", "[ring]", "[support]", "[magic stone]", "[earring]",
        "[title name]", "[aurora]", "[support weapon]"
    };

    var results = new SortedDictionary<uint, (char Cat, ushort Dur, uint Stack, uint Fame, string Source, string RawType)>();
    var eqTypeCounts = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
    var eqDefaultTypes = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
    var stkTypeCounts = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
    var stkDefaultTypes = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
    var fameSourceCounts = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);

    // Load etc/famevalueinfo.etc [info] lookup tables
    var fameTables = new Dictionary<string, Dictionary<int, uint>>(StringComparer.OrdinalIgnoreCase);
    var fameEtcTxt = ReadScript("etc/famevalueinfo.etc");
    if (!string.IsNullOrEmpty(fameEtcTxt))
    {
        foreach (Match blk in Regex.Matches(fameEtcTxt, @"\[info\](.*?)\[/info\]", RegexOptions.Singleline | RegexOptions.IgnoreCase))
        {
            var body = blk.Groups[1].Value;
            var tm = Regex.Match(body, @"\[type\]\s*`([^`]+)`", RegexOptions.IgnoreCase);
            var tbl = Regex.Match(body, @"\[table\](.*?)\[/table\]", RegexOptions.Singleline | RegexOptions.IgnoreCase);
            if (!tm.Success || !tbl.Success) continue;
            var dict = new Dictionary<int, uint>();
            var nums = Regex.Matches(tbl.Groups[1].Value, @"-?\d+");
            for (int ni = 0; ni + 1 < nums.Count; ni += 2)
            {
                if (int.TryParse(nums[ni].Value, out var k) && int.TryParse(nums[ni + 1].Value, out var v) && v > 0)
                    dict[k] = (uint)v;
            }
            if (dict.Count > 0)
                fameTables[tm.Groups[1].Value.Trim()] = dict;
        }
    }
    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] Loaded famevalueinfo.etc tables: {string.Join(", ", fameTables.Select(kv => $"{kv.Key}({kv.Value.Count})"))}");

    int eqMissing = 0, stkMissing = 0;
    int eqDone = 0;
    foreach (var (id, path) in eqMap)
    {
        eqDone++;
        if (id == 0) continue;

        var txt = ReadScript(path);
        if (txt == null)
        {
            eqMissing++;
            continue;
        }
        var eqType = ExtractTagValue(txt, "[equipment type]") ?? "(none)";
        eqTypeCounts[eqType] = eqTypeCounts.GetValueOrDefault(eqType) + 1;
        ushort dur = ExtractU16(txt, "[durability]", 0);

        char cat;
        if (eqType.Contains("avatar", StringComparison.OrdinalIgnoreCase) || nonSpace0EqTypes.Contains(eqType))
        {
            cat = 'X';
        }
        else
        {
            cat = 'E';
            if (!explicitEqTypes.Contains(eqType))
                eqDefaultTypes[eqType] = eqDefaultTypes.GetValueOrDefault(eqType) + 1;
        }

        var (fame, fameSrc) = ComputeEquipmentFame(txt, eqType, fameTables);
        if (fame > 0)
            fameSourceCounts[fameSrc] = fameSourceCounts.GetValueOrDefault(fameSrc) + 1;

        results[id] = (cat, cat == 'E' ? dur : (ushort)0, 1u, fame, path, eqType);
        if (eqDone % 50000 == 0)
            Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] equipment progress: {eqDone}/{eqMap.Count}");
    }
    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] Equipment done: total={eqMap.Count} missing={eqMissing}");

    int stkDone = 0;
    foreach (var (id, path) in stkMap)
    {
        stkDone++;
        if (id == 0)
        {
            results[id] = ('X', 0, 1u, 0u, path, "[currency:gold]");
            stkTypeCounts["[currency:gold]"] = stkTypeCounts.GetValueOrDefault("[currency:gold]") + 1;
            continue;
        }
        var txt = ReadScript(path);
        if (txt == null)
        {
            stkMissing++;
            continue;
        }
        var stkType = ExtractTagValue(txt, "[stackable type]") ?? "(none)";
        stkTypeCounts[stkType] = stkTypeCounts.GetValueOrDefault(stkType) + 1;

        char cat;
        uint defaultLimit = 1000u;
        if (stkType.Equals("[material]", StringComparison.OrdinalIgnoreCase) ||
            stkType.Equals("[material instant item]", StringComparison.OrdinalIgnoreCase))
        {
            cat = 'M';
            defaultLimit = 999999u;
        }
        else if (stkType.Equals("[material expert job]", StringComparison.OrdinalIgnoreCase))
        {
            cat = 'P';
            defaultLimit = 999999u;
        }
        else if (stkType.Equals("[quest]", StringComparison.OrdinalIgnoreCase) ||
                 stkType.Equals("[quest receive]", StringComparison.OrdinalIgnoreCase))
        {
            cat = 'Q';
        }
        else if (stkType.Equals("[avatar emblem]", StringComparison.OrdinalIgnoreCase))
        {
            cat = 'B';
        }
        else if (stkType.Equals("[creature]", StringComparison.OrdinalIgnoreCase) ||
                 stkType.Equals("[creature expitem]", StringComparison.OrdinalIgnoreCase) ||
                 stkType.Equals("[feed]", StringComparison.OrdinalIgnoreCase) ||
                 stkType.Equals("[flag gem]", StringComparison.OrdinalIgnoreCase) ||
                 stkType.Equals("[rune]", StringComparison.OrdinalIgnoreCase) ||
                 stkType.Equals("[currency]", StringComparison.OrdinalIgnoreCase))
        {
            cat = 'X';
        }
        else
        {
            cat = 'C';
            if (!explicitConsumableTypes.Contains(stkType))
                stkDefaultTypes[stkType] = stkDefaultTypes.GetValueOrDefault(stkType) + 1;
        }

        uint limit = ExtractU32(txt, "[stack limit]", defaultLimit);
        if (limit == 0) limit = defaultLimit;
        if (results.ContainsKey(id))
            Console.WriteLine($"[ID-COLLISION] id={id} eq={results[id].RawType} stk={stkType}");
        results[id] = (cat, 0, limit, 0u, path, stkType);
        if (stkDone % 50000 == 0)
            Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] stackable progress: {stkDone}/{stkMap.Count}");
    }
    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] Stackable done: total={stkMap.Count} missing={stkMissing}");

    // Print category summary
    var catSummary = results.Values.GroupBy(v => v.Cat).OrderBy(g => g.Key)
        .Select(g => $"{g.Key}={g.Count()}");
    Console.WriteLine("Category summary: " + string.Join(" ", catSummary));

    Console.WriteLine("=== [equipment type] counts ===");
    foreach (var kv in eqTypeCounts.OrderByDescending(x => x.Value))
        Console.WriteLine($"  {kv.Key}: {kv.Value}");

    if (eqDefaultTypes.Count > 0)
    {
        Console.WriteLine("=== [equipment type] NOT in explicit list (mapped to E) ===");
        foreach (var kv in eqDefaultTypes.OrderByDescending(x => x.Value))
            Console.WriteLine($"  {kv.Key}: {kv.Value}");
    }

    Console.WriteLine("=== [stackable type] counts ===");
    foreach (var kv in stkTypeCounts.OrderByDescending(x => x.Value))
        Console.WriteLine($"  {kv.Key}: {kv.Value}");

    if (stkDefaultTypes.Count > 0)
    {
        Console.WriteLine("=== [stackable type] NOT in explicit list (mapped to C) ===");
        foreach (var kv in stkDefaultTypes.OrderByDescending(x => x.Value))
            Console.WriteLine($"  {kv.Key}: {kv.Value}");
    }

    Console.WriteLine("=== Fame source summary ===");
    int totalNonzeroFame = 0;
    foreach (var kv in fameSourceCounts.OrderByDescending(x => x.Value))
    {
        totalNonzeroFame += kv.Value;
        Console.WriteLine($"  {kv.Key}: {kv.Value}");
    }
    Console.WriteLine($"  TOTAL nonzero fame: {totalNonzeroFame}");

    Console.WriteLine("=== Key verification items ===");
    foreach (var id in new uint[] { 1000, 10400, 20002, 22002, 24002, 26001, 26518, 63000, 63226, 63500, 101590229, 101600001, 501550010, 515540507 })
    {
        if (results.TryGetValue(id, out var info))
            Console.WriteLine($"  {id}: cat={info.Cat} dur={info.Dur} stack={info.Stack} fame={info.Fame} type={info.RawType} path={info.Source}");
        else
            Console.WriteLine($"  {id}: MISSING!");
    }

    // Check quests_115us.tsv reward distribution
    if (File.Exists(questsTsv))
    {
        var qTemplates = new HashSet<uint>();
        foreach (var line in File.ReadLines(questsTsv))
        {
            var cols = line.Split('\t');
            if (cols.Length < 14 || string.IsNullOrEmpty(cols[13])) continue;
            foreach (var part in cols[13].Split(','))
            {
                var colon = part.IndexOf(':');
                if (colon > 0 && uint.TryParse(part[..colon], out var tid) && tid > 0)
                    qTemplates.Add(tid);
            }
        }
        var qDist = new Dictionary<string, int>();
        var qMissing = new List<uint>();
        foreach (var tid in qTemplates.OrderBy(x => x))
        {
            if (results.TryGetValue(tid, out var info))
            {
                var k = info.Cat.ToString();
                qDist[k] = qDist.GetValueOrDefault(k) + 1;
            }
            else
            {
                qDist["MISSING"] = qDist.GetValueOrDefault("MISSING") + 1;
                if (qMissing.Count < 20) qMissing.Add(tid);
            }
        }
        Console.WriteLine($"=== Quest reward templates ({qTemplates.Count} unique) ===");
        foreach (var kv in qDist.OrderBy(x => x.Key))
            Console.WriteLine($"  {kv.Key}: {kv.Value}");
        if (qMissing.Count > 0)
            Console.WriteLine("  Missing sample: " + string.Join(", ", qMissing));
    }

    Directory.CreateDirectory(Path.GetDirectoryName(outTsv)!);
    using (var w = new StreamWriter(outTsv, false, new UTF8Encoding(false)))
    {
        foreach (var (id, info) in results)
            w.WriteLine($"{id}\t{info.Cat}\t{info.Dur}\t{info.Stack}\t{info.Fame}");
    }
    Console.WriteLine($"[{sw.ElapsedMilliseconds}ms] EXPORTED: items={results.Count} -> {outTsv}");
    return 0;
}
finally
{
    if (keys != null)
        foreach (var k in keys)
            if (k != null) CryptographicOperations.ZeroMemory(k);
}

static (uint Fame, string Source) ComputeEquipmentFame(
    string txt,
    string eqType,
    Dictionary<string, Dictionary<int, uint>> fameTables)
{
    var mFv = Regex.Match(txt, @"\[fame\s+value\]\s*(-?\d+)", RegexOptions.IgnoreCase);
    if (mFv.Success && int.TryParse(mFv.Groups[1].Value, out var fv) && fv > 0)
        return ((uint)fv, "[fame value]");

    var mAdd = Regex.Match(txt, @"\[add\s+fame\s+value\]\s*(-?\d+)", RegexOptions.IgnoreCase);
    var mFt = Regex.Match(txt, @"\[fame\s+table\]\s*`([^`]+)`\s*(-?\d+)", RegexOptions.IgnoreCase);
    if (mFt.Success)
    {
        var tblName = mFt.Groups[1].Value.Trim();
        if (fameTables.TryGetValue(tblName, out var tbl))
        {
            int key = 0;
            bool hasKey = false;
            if (mAdd.Success && int.TryParse(mAdd.Groups[1].Value, out var addKey))
            {
                key = addKey;
                hasKey = true;
            }
            else if (int.TryParse(mFt.Groups[2].Value, out var idxKey))
            {
                key = idxKey;
                hasKey = true;
            }
            if (hasKey && tbl.TryGetValue(key, out var tv) && tv > 0)
                return (tv, mAdd.Success ? $"[add+table:{tblName}]" : $"[table:{tblName}]");
        }
    }

    // Standard avatars without explicit [fame value] or [fame table]
    if (eqType.Contains("avatar", StringComparison.OrdinalIgnoreCase) &&
        !eqType.Equals("[weapon avatar]", StringComparison.OrdinalIgnoreCase) &&
        !eqType.Equals("[aurora avatar]", StringComparison.OrdinalIgnoreCase))
    {
        var mRarity = Regex.Match(txt, @"\[rarity\]\s*(\d+)", RegexOptions.IgnoreCase);
        if (mRarity.Success && int.TryParse(mRarity.Groups[1].Value, out var rarity))
        {
            uint rf = rarity switch
            {
                0 => 0u,
                1 => 46u,
                2 => 88u,
                _ => 100u
            };
            if (rf > 0) return (rf, $"[avatar:rarity={rarity}]");
        }
        var mGrade = Regex.Match(txt, @"\[grade\]\s*(\d+)", RegexOptions.IgnoreCase);
        if (mGrade.Success && int.TryParse(mGrade.Groups[1].Value, out var grade))
        {
            uint gf = grade switch
            {
                <= 1 => 0u,
                2 => 46u,
                3 => 88u,
                _ => 100u
            };
            if (gf > 0) return (gf, $"[avatar:grade={grade}]");
        }
    }

    return (0u, "");
}

static Dictionary<uint, string> ParseLst(string text, string defaultPrefix, Dictionary<string, object> byPath)
{
    var dict = new Dictionary<uint, string>();
    var rx = new Regex(@"^\s*(\d+)\s+`([^`]+)`", RegexOptions.Compiled);
    foreach (var rawLine in text.Split('\n'))
    {
        var line = rawLine.TrimEnd('\r');
        var m = rx.Match(line);
        if (!m.Success) continue;
        if (!uint.TryParse(m.Groups[1].Value, out var id)) continue;
        var p = m.Groups[2].Value.Replace('\\', '/').Trim().TrimStart('/');
        if (byPath.ContainsKey(p)) dict[id] = p;
        else if (byPath.ContainsKey(defaultPrefix + "/" + p)) dict[id] = defaultPrefix + "/" + p;
        else if (byPath.ContainsKey("list/" + p)) dict[id] = "list/" + p;
        else dict[id] = p;
    }
    return dict;
}

static string? ExtractTagValue(string text, string tag)
{
    int idx = text.IndexOf(tag, StringComparison.OrdinalIgnoreCase);
    if (idx < 0) return null;
    int i = idx + tag.Length;
    while (i < text.Length && char.IsWhiteSpace(text[i])) i++;
    if (i >= text.Length) return null;
    if (text[i] == '`')
    {
        int j = text.IndexOf('`', i + 1);
        return j > i ? text[(i + 1)..j].Trim() : null;
    }
    if (text[i] == '[')
    {
        int j = text.IndexOf(']', i + 1);
        return j > i ? text[i..(j + 1)] : null;
    }
    int k = i;
    while (k < text.Length && !char.IsWhiteSpace(text[k])) k++;
    return text[i..k];
}

static ushort ExtractU16(string text, string tag, ushort fallback)
{
    var v = ExtractTagValue(text, tag);
    if (v != null && int.TryParse(v, out var n))
        return (ushort)Math.Clamp(n, 0, 65535);
    return fallback;
}

static uint ExtractU32(string text, string tag, uint fallback)
{
    var v = ExtractTagValue(text, tag);
    if (v != null && long.TryParse(v, out var n) && n > 0)
        return (uint)Math.Min(n, 4294967295L);
    return fallback;
}
