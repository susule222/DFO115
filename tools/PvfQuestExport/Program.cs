using System.Collections;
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
    Console.Error.WriteLine("Usage: PvfQuestExport <pvfut-libs-dir> <client-dir> <output-tsv> [--inspect|--exptable]");
    return 1;
}

var libDir = Path.GetFullPath(args[0]);
var clientDir = Path.GetFullPath(args[1]);
var outTsv = Path.GetFullPath(args[2]);
var inspectOnly = args.Length >= 4 && args[3] == "--inspect";
var expTableOnly = args.Length >= 4 && args[3] == "--exptable";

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

    var byPath = new Dictionary<string, object>(StringComparer.OrdinalIgnoreCase);
    var lstCandidates = new List<string>();
    foreach (object? e in entries)
    {
        if (e == null) continue;
        var name = ((string)combine.Invoke(null, [GetProp(e, "Path"), GetProp(e, "Name")])!).Replace('\\', '/');
        if (!byPath.ContainsKey(name)) byPath[name] = e;
        if (name.EndsWith("quest.lst", StringComparison.OrdinalIgnoreCase))
            lstCandidates.Add(name);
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

    if (expTableOnly)
    {
        var expPaths = new List<string>();
        foreach (var k in byPath.Keys)
        {
            if (k.EndsWith("exptable.tbl", StringComparison.OrdinalIgnoreCase))
                expPaths.Add(k);
        }
        Console.WriteLine("exptable candidates: " + string.Join(", ", expPaths));
        var chosen = expPaths.FirstOrDefault(p => p.Equals("character/exptable.tbl", StringComparison.OrdinalIgnoreCase))
                  ?? expPaths.FirstOrDefault();
        if (chosen == null) throw new InvalidDataException("exptable.tbl not found");
        var entry = byPath[chosen];
        var kind = (int)GetProp(entry, "DataType");
        var bytes = (byte[])read.Invoke(opened, [entry])!;
        Console.WriteLine($"Reading {chosen} DataType={kind} len={bytes.Length}");
        var txt = kind == 1 ? (string)decode.Invoke(null, [bytes, pool])!
                : kind == 3 ? Encoding.Unicode.GetString(bytes)
                : Encoding.UTF8.GetString(bytes);
        Console.WriteLine(txt);
        return 0;
    }

    var qstLstPath = lstCandidates.FirstOrDefault(p => p.Equals("n_quest/quest.lst", StringComparison.OrdinalIgnoreCase))
                  ?? lstCandidates.FirstOrDefault(p => p.Equals("quest/quest.lst", StringComparison.OrdinalIgnoreCase))
                  ?? lstCandidates.FirstOrDefault(p => p.Equals("list/quest.lst", StringComparison.OrdinalIgnoreCase))
                  ?? lstCandidates.FirstOrDefault();

    Console.WriteLine($"Entries={entries.Count} qstLst={qstLstPath}");
    Console.WriteLine("Quest LST candidates: " + string.Join(", ", lstCandidates));
    if (qstLstPath == null)
        throw new InvalidDataException("Could not locate quest.lst");

    var qstPrefix = qstLstPath.Contains('/') ? qstLstPath[..qstLstPath.LastIndexOf('/')] : "n_quest";
    var qstLstText = ReadScript(qstLstPath) ?? throw new InvalidDataException("Failed to read " + qstLstPath);
    var qstPaths = ParseLst(qstLstText, byPath);
    Console.WriteLine($"Parsed {qstLstPath}: {qstPaths.Count} entries (prefix={qstPrefix})");

    if (inspectOnly)
    {
        Console.WriteLine("=== quest.lst head ===");
        Console.WriteLine(string.Join("\n", qstLstText.Split('\n').Take(20)));
        foreach (var qid in new[] { 3145u, 3146u, 3147u, 3148u, 3149u, 3150u, 3157u, 4873u })
        {
            if (qstPaths.TryGetValue(qid, out var qp))
            {
                var txt = ReadScript(qp) ?? "(null)";
                Console.WriteLine($"=== QST {qid} ({qp}) len={txt.Length} ===");
                Console.WriteLine(txt.Length > 2000 ? txt[..2000] : txt);
            }
            else Console.WriteLine($"=== QST {qid} NOT IN quest.lst ===");
        }
        var typeCounts = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        var rewardTags = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        int sampled = 0;
        foreach (var (qid, qp) in qstPaths.OrderBy(kv => kv.Key))
        {
            if (qid == 0 || qid >= 40000) continue;
            var txt = ReadScript(qp);
            if (string.IsNullOrEmpty(txt)) continue;
            var toks = Tokenize(txt);
            var t = FirstTagValue(toks, "[type]") ?? "(none)";
            typeCounts[t] = typeCounts.GetValueOrDefault(t) + 1;
            foreach (var tok in toks)
            {
                if (tok.StartsWith("[reward", StringComparison.OrdinalIgnoreCase))
                    rewardTags[tok] = rewardTags.GetValueOrDefault(tok) + 1;
            }
            sampled++;
        }
        Console.WriteLine($"=== Top 25 [type] tags across {sampled} quests ===");
        foreach (var kv in typeCounts.OrderByDescending(x => x.Value).Take(25))
            Console.WriteLine($"  {kv.Key}: {kv.Value}");
        Console.WriteLine("=== Top 20 [reward*] tags ===");
        foreach (var kv in rewardTags.OrderByDescending(x => x.Value).Take(20))
            Console.WriteLine($"  {kv.Key}: {kv.Value}");
        return 0;
    }

    var lines = new List<string>(qstPaths.Count);
    int ok = 0, skipped = 0;
    QuestRow? q3145 = null, q3146 = null, q3147 = null;

    foreach (var (qid, qp) in qstPaths.OrderBy(kv => kv.Key))
    {
        if (qid == 0 || qid >= 40000) { skipped++; continue; }
        var txt = ReadScript(qp);
        if (string.IsNullOrEmpty(txt)) { skipped++; continue; }
        var row = ParseQuest(qid, txt);
        if (row == null) { skipped++; continue; }
        ok++;
        if (qid == 3145) q3145 = row;
        if (qid == 3146) q3146 = row;
        if (qid == 3147) q3147 = row;
        var jobs = row.Jobs.Count == 0 ? "[all]" : string.Join(",", row.Jobs);
        var prereqs = row.PrereqGroups.Count == 0 ? "" : string.Join(";", row.PrereqGroups.Select(g => string.Join(",", g)));
        var objs = string.Join(",", row.Objectives);
        var ritems = string.Join(",", row.RewardItems.Select(r => $"{r.Template}:{r.Count}"));
        lines.Add($"Q\t{row.Id}\t{row.Grade}\t{row.Type}\t{row.SubType}\t{row.MinLevel}\t{row.MaxLevel}\t{row.Repeatable}\t{row.ExpReward}\t{row.GoldReward}\t{jobs}\t{prereqs}\t{objs}\t{ritems}");
    }

    if (ok < 100)
        throw new InvalidDataException($"Too few quests exported: {ok}");
    if (q3145 == null || q3145.MinLevel != 1)
        throw new InvalidDataException($"Ground-truth quest 3145 missing or min_level != 1 (got {q3145?.MinLevel})");
    Console.WriteLine($"[GROUND-TRUTH OK] Q3145 type={q3145.Type} minLv={q3145.MinLevel} obj=[{string.Join(",", q3145.Objectives)}] exp={q3145.ExpReward} gold={q3145.GoldReward}");
    if (q3146 != null)
        Console.WriteLine($"[GROUND-TRUTH OK] Q3146 type={q3146.Type} minLv={q3146.MinLevel} obj=[{string.Join(",", q3146.Objectives)}] exp={q3146.ExpReward} gold={q3146.GoldReward}");
    if (q3147 != null)
        Console.WriteLine($"[GROUND-TRUTH OK] Q3147 type={q3147.Type} minLv={q3147.MinLevel} obj=[{string.Join(",", q3147.Objectives)}] exp={q3147.ExpReward} gold={q3147.GoldReward}");

    Directory.CreateDirectory(Path.GetDirectoryName(outTsv)!);
    using (var w = new StreamWriter(outTsv, false, new UTF8Encoding(false)))
    {
        foreach (var l in lines) w.WriteLine(l);
    }
    Console.WriteLine($"EXPORTED: quests={ok} (skipped={skipped}) -> {outTsv}");
    return 0;
}
finally
{
    if (keys != null)
        foreach (var k in keys)
            if (k != null) CryptographicOperations.ZeroMemory(k);
}

static Dictionary<uint, string> ParseLst(string text, Dictionary<string, object> byPath)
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
        else if (byPath.ContainsKey("n_quest/" + p)) dict[id] = "n_quest/" + p;
        else if (byPath.ContainsKey("list/" + p)) dict[id] = "list/" + p;
        else dict[id] = p;
    }
    return dict;
}

static List<string> Tokenize(string text)
{
    var tokens = new List<string>();
    int i = 0, n = text.Length;
    while (i < n)
    {
        while (i < n && char.IsWhiteSpace(text[i])) i++;
        if (i >= n) break;
        if (text[i] == '`')
        {
            int j = text.IndexOf('`', i + 1);
            if (j < 0) j = n;
            tokens.Add(text.Substring(i + 1, j - i - 1));
            i = j + 1;
        }
        else if (text[i] == '"')
        {
            int j = text.IndexOf('"', i + 1);
            if (j < 0) j = n;
            tokens.Add(text.Substring(i + 1, j - i - 1));
            i = j + 1;
        }
        else if (text[i] == '[')
        {
            int j = text.IndexOf(']', i + 1);
            if (j < 0 || j - i > 64)
            {
                j = i;
                while (j < n && !char.IsWhiteSpace(text[j])) j++;
                tokens.Add(text.Substring(i, j - i));
                i = j;
            }
            else
            {
                tokens.Add(text.Substring(i, j - i + 1));
                i = j + 1;
            }
        }
        else
        {
            int j = i;
            while (j < n && !char.IsWhiteSpace(text[j])) j++;
            tokens.Add(text.Substring(i, j - i));
            i = j;
        }
    }
    return tokens;
}

static string? FirstTagValue(List<string> toks, string tag)
{
    for (int i = 0; i + 1 < toks.Count; i++)
    {
        if (toks[i].Equals(tag, StringComparison.OrdinalIgnoreCase))
            return toks[i + 1];
    }
    return null;
}

static List<string> SectionTokens(List<string> toks, string tag, string? closeTag = null)
{
    var res = new List<string>();
    for (int i = 0; i < toks.Count; i++)
    {
        if (!toks[i].Equals(tag, StringComparison.OrdinalIgnoreCase)) continue;
        for (int j = i + 1; j < toks.Count; j++)
        {
            var t = toks[j];
            if (closeTag != null && t.Equals(closeTag, StringComparison.OrdinalIgnoreCase)) break;
            if (closeTag == null && t.StartsWith('[') && t.EndsWith(']')) break;
            res.Add(t);
        }
        break;
    }
    return res;
}

static List<string> SectionAllTokens(List<string> toks, string tag, string closeTag)
{
    var res = new List<string>();
    for (int i = 0; i < toks.Count; i++)
    {
        if (!toks[i].Equals(tag, StringComparison.OrdinalIgnoreCase)) continue;
        for (int j = i + 1; j < toks.Count; j++)
        {
            if (toks[j].Equals(closeTag, StringComparison.OrdinalIgnoreCase)) break;
            res.Add(toks[j]);
        }
        break;
    }
    return res;
}

static QuestRow? ParseQuest(uint id, string text)
{
    var toks = Tokenize(text);
    var type = FirstTagValue(toks, "[type]") ?? "";
    if (string.IsNullOrEmpty(type)) return null;
    var grade = FirstTagValue(toks, "[grade]") ?? "";
    int subType = -1;
    var subToks = SectionTokens(toks, "[sub type]");
    if (subToks.Count >= 1 && int.TryParse(subToks[0], out var sv)) subType = sv;

    int minLv = 1, maxLv = 10000;
    var lvToks = SectionTokens(toks, "[level]");
    if (lvToks.Count >= 1 && int.TryParse(lvToks[0], out var lv0)) minLv = Math.Clamp(lv0, 1, 10000);
    if (lvToks.Count >= 2 && int.TryParse(lvToks[1], out var lv1)) maxLv = Math.Clamp(lv1, minLv, 10000);

    int repeatable = 0;
    if (grade.Equals("[daily]", StringComparison.OrdinalIgnoreCase)) repeatable = 2;
    else if (grade.Equals("[repeat]", StringComparison.OrdinalIgnoreCase)) repeatable = 1;
    var repToks = SectionTokens(toks, "[repeat quest]");
    if (repToks.Count >= 1 && int.TryParse(repToks[0], out var rv) && rv > 0) repeatable = 1;

    var validJobs = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
    {
        "[all]", "[swordman]", "[fighter]", "[gunner]", "[mage]", "[priest]",
        "[at gunner]", "[thief]", "[at fighter]", "[at mage]", "[demonic swordman]",
        "[creator mage]", "[at swordman]", "[knight]", "[demonic lancer]",
        "[at priest]", "[gunblader]", "[archer]"
    };
    var jobs = new List<string>();
    var jobToks = SectionTokens(toks, "[job]");
    if (jobToks.Count == 0)
    {
        for (int i = 0; i + 1 < toks.Count; i++)
        {
            if (toks[i].Equals("[job]", StringComparison.OrdinalIgnoreCase))
            {
                for (int j = i + 1; j < toks.Count && validJobs.Contains(toks[j]); j++)
                {
                    var jl = toks[j].ToLowerInvariant();
                    if (!jobs.Contains(jl)) jobs.Add(jl);
                }
                break;
            }
        }
    }
    else
    {
        foreach (var j in jobToks)
        {
            if (validJobs.Contains(j))
            {
                var jl = j.ToLowerInvariant();
                if (!jobs.Contains(jl)) jobs.Add(jl);
            }
        }
    }

    var prereqGroups = new List<List<uint>>();
    var preToks = SectionTokens(toks, "[pre required quest]");
    if (preToks.Count > 0)
    {
        var cur = new List<uint>();
        foreach (var pt in preToks)
        {
            if (pt == "-1" || pt.Equals("or", StringComparison.OrdinalIgnoreCase))
            {
                if (cur.Count > 0) { prereqGroups.Add(cur); cur = new List<uint>(); }
            }
            else if (uint.TryParse(pt, out var pq) && pq > 0 && pq < 40000)
            {
                cur.Add(pq);
            }
        }
        if (cur.Count > 0) prereqGroups.Add(cur);
    }

    var objs = new List<int>();
    foreach (var ot in SectionTokens(toks, "[int data]"))
    {
        if (int.TryParse(ot, out var ov)) objs.Add(ov);
    }

    uint expReward = 0, goldReward = 0;
    var expToks = SectionTokens(toks, "[reward exp]");
    if (expToks.Count >= 1 && uint.TryParse(expToks[0], out var ev)) expReward = ev;
    var goldToks = SectionTokens(toks, "[reward gold]");
    if (goldToks.Count >= 1 && uint.TryParse(goldToks[0], out var gv)) goldReward = gv;

    var rewardItems = new List<(uint Template, uint Count)>();
    var rewToks = SectionAllTokens(toks, "[reward int data]", "[/reward int data]");
    int ri = 0;
    while (ri < rewToks.Count)
    {
        if (rewToks[ri].Equals("[job]", StringComparison.OrdinalIgnoreCase))
        {
            // Skip `[job] <job> <grow> <count> <tpl>`
            ri += 5;
            continue;
        }
        if (ri + 1 < rewToks.Count && rewToks[ri + 1].Equals("[job]", StringComparison.OrdinalIgnoreCase))
        {
            // Default `[tpl] [job] ...` entry; skip marker and job block.
            ri += 5;
            continue;
        }
        if (ri + 1 < rewToks.Count &&
            uint.TryParse(rewToks[ri], out var rt) &&
            uint.TryParse(rewToks[ri + 1], out var rc))
        {
            if (rt == 0 && rc > 0 && goldReward == 0) goldReward = rc;
            else if (rt > 0 && rc > 0 && rc <= 100000) rewardItems.Add((rt, rc));
            ri += 2;
        }
        else
        {
            ri++;
        }
    }

    // Also capture optional [dungeon info] first dungeon id so [clear map] can verify dungeon context
    uint dgnInfoId = 0;
    var diToks = SectionTokens(toks, "[dungeon info]");
    if (diToks.Count >= 1 && uint.TryParse(diToks[0], out var di)) dgnInfoId = di;

    // Fallback EXP for epic/normal quests if [reward exp] tag is absent in 115US PVF (client computes dynamically if 0)
    return new QuestRow(id, grade, type, subType, minLv, maxLv, repeatable, expReward, goldReward, jobs, prereqGroups, objs, rewardItems, dgnInfoId);
}

record QuestRow(
    uint Id,
    string Grade,
    string Type,
    int SubType,
    int MinLevel,
    int MaxLevel,
    int Repeatable,
    uint ExpReward,
    uint GoldReward,
    List<string> Jobs,
    List<List<uint>> PrereqGroups,
    List<int> Objectives,
    List<(uint Template, uint Count)> RewardItems,
    uint DungeonInfoId
);
