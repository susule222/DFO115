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
    Console.Error.WriteLine("Usage: PvfDungeonExport <pvfut-libs-dir> <client-dir> <output-tsv> [--inspect]");
    return 1;
}

var libDir = Path.GetFullPath(args[0]);
var clientDir = Path.GetFullPath(args[1]);
var outTsv = Path.GetFullPath(args[2]);
var inspectOnly = args.Length >= 4 && args[3] == "--inspect";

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
        if (name.EndsWith("dungeon.lst", StringComparison.OrdinalIgnoreCase) ||
            name.EndsWith("map.lst", StringComparison.OrdinalIgnoreCase))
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

    var dgnLstPath = lstCandidates.FirstOrDefault(p => p.Equals("dungeon/dungeon.lst", StringComparison.OrdinalIgnoreCase))
                  ?? lstCandidates.FirstOrDefault(p => p.Equals("list/dungeon.lst", StringComparison.OrdinalIgnoreCase))
                  ?? lstCandidates.FirstOrDefault(p => p.EndsWith("dungeon.lst", StringComparison.OrdinalIgnoreCase));
    var mapLstPath = lstCandidates.FirstOrDefault(p => p.Equals("map/map.lst", StringComparison.OrdinalIgnoreCase))
                  ?? lstCandidates.FirstOrDefault(p => p.Equals("list/map.lst", StringComparison.OrdinalIgnoreCase))
                  ?? lstCandidates.FirstOrDefault(p => p.EndsWith("map.lst", StringComparison.OrdinalIgnoreCase));

    Console.WriteLine($"Entries={entries.Count} dgnLst={dgnLstPath} mapLst={mapLstPath}");
    Console.WriteLine("LST candidates: " + string.Join(", ", lstCandidates));
    if (dgnLstPath == null || mapLstPath == null)
        throw new InvalidDataException("Could not locate dungeon.lst or map.lst");

    var dgnLstText = ReadScript(dgnLstPath) ?? throw new InvalidDataException("Failed to read " + dgnLstPath);
    var mapLstText = ReadScript(mapLstPath) ?? throw new InvalidDataException("Failed to read " + mapLstPath);

    var dgnPaths = ParseLst(dgnLstText, "dungeon");
    var mapPaths = ParseLst(mapLstText, "map");
    Console.WriteLine($"Parsed dungeon.lst={dgnPaths.Count}, map.lst={mapPaths.Count}");

    if (inspectOnly)
    {
        Console.WriteLine("=== dungeon.lst head ===");
        Console.WriteLine(string.Join("\n", dgnLstText.Split('\n').Take(20)));
        Console.WriteLine("=== map.lst head ===");
        Console.WriteLine(string.Join("\n", mapLstText.Split('\n').Take(20)));
        foreach (var did in new[] { 1u, 2u, 3u, 5u, 7115u })
        {
            if (dgnPaths.TryGetValue(did, out var dp))
            {
                var txt = ReadScript(dp) ?? "(null)";
                Console.WriteLine($"=== DGN {did} ({dp}) len={txt.Length} ===");
                Console.WriteLine(txt.Length > 2500 ? txt[..2500] : txt);
            }
            else Console.WriteLine($"=== DGN {did} NOT IN dungeon.lst ===");
        }
        foreach (var mid in new[] { 53127u, 53128u, 76131u, 76132u, 76135u, 76136u })
        {
            if (mapPaths.TryGetValue(mid, out var mp))
            {
                var txt = ReadScript(mp) ?? "(null)";
                Console.WriteLine($"=== MAP {mid} ({mp}) len={txt.Length} ===");
                foreach (var sec in new[] { "[monster]", "[monster team]", "[ai character]", "[special passive object]", "[npc]", "[passive object]" })
                {
                    var toks = GetClosedSectionTokens(Tokenize(txt), sec);
                    if (toks.Count > 0)
                        Console.WriteLine($"  {sec} ({toks.Count}): " + string.Join(" ", toks.Take(160)));
                }
            }
            else Console.WriteLine($"=== MAP {mid} NOT IN map.lst ===");
        }
        var mobLstPath = byPath.Keys.FirstOrDefault(k => k.Equals("monster/monster.lst", StringComparison.OrdinalIgnoreCase))
                      ?? byPath.Keys.FirstOrDefault(k => k.EndsWith("monster.lst", StringComparison.OrdinalIgnoreCase));
        if (mobLstPath != null)
        {
            var mobPaths = ParseLst(ReadScript(mobLstPath) ?? "", "monster");
            foreach (var tid in new[] { 109015589u, 109014850u, 75099u })
            {
                if (mobPaths.TryGetValue(tid, out var mobp))
                {
                    var fixedP = mobp.StartsWith("monster/monster/", StringComparison.OrdinalIgnoreCase) ? mobp[8..] : mobp;
                    var mtxt = ReadScript(mobp) ?? ReadScript(fixedP) ?? "(null)";
                    Console.WriteLine($"=== MOB {tid} ({mobp}) len={mtxt.Length} ===");
                    Console.WriteLine(mtxt.Length > 2000 ? mtxt[..2000] : mtxt);
                }
                else Console.WriteLine($"=== MOB {tid} NOT IN {mobLstPath} (count={mobPaths.Count}) ===");
            }
        }
        return 0;
    }

    var dgnLines = new List<string>();
    var roomLines = new List<string>();
    var referencedMaps = new HashSet<uint>();
    int dgnOk = 0, dgnSkip = 0, mazeCount = 0;

    foreach (var (did, dp) in dgnPaths.OrderBy(kv => kv.Key))
    {
        var txt = ReadScript(dp);
        if (string.IsNullOrEmpty(txt)) { dgnSkip++; continue; }
        var parsed = ParseDungeon(did, txt);
        if (parsed == null || parsed.Mazes.Count == 0) { dgnSkip++; continue; }
        dgnOk++;
        foreach (var m in parsed.Mazes)
        {
            mazeCount++;
            dgnLines.Add($"D\t{did}\t{parsed.MinLevel}\t{parsed.BasisLevel}\t{m.Index}\t{m.W}\t{m.H}\t{m.StartX}\t{m.StartY}\t{m.BossX}\t{m.BossY}\t{m.QuestId}");
            foreach (var r in m.Rooms)
            {
                roomLines.Add($"R\t{did}\t{m.Index}\t{r.X}\t{r.Y}\t{r.MapId}\t{(r.IsBoss ? 1 : 0)}");
                referencedMaps.Add(r.MapId);
            }
        }
    }

    var monsterLines = new List<string>();
    var mapMonstersById = new Dictionary<uint, List<MapMonster>>();
    int mapOk = 0, mapMissing = 0;
    foreach (var mid in referencedMaps.OrderBy(x => x))
    {
        if (!mapPaths.TryGetValue(mid, out var mp)) { mapMissing++; continue; }
        var txt = ReadScript(mp);
        if (string.IsNullOrEmpty(txt)) { mapMissing++; continue; }
        var mons = ParseMapMonsters(txt);
        mapOk++;
        mapMonstersById[mid] = mons;
        for (int i = 0; i < mons.Count; i++)
        {
            var mm = mons[i];
            monsterLines.Add($"M\t{mid}\t{mm.SourceIndex}\t{mm.TemplateId}\t{mm.Rank}\t{mm.Team}\t{mm.CanPass}\t{mm.SpoFlag}\t{mm.SpoIndex}");
        }
    }

    Console.WriteLine($"PRE-ASSERT: dgnOk={dgnOk} dgnSkip={dgnSkip} mazes={mazeCount} rooms={roomLines.Count} refMaps={referencedMaps.Count} mapOk={mapOk} mapMissing={mapMissing} monsters={monsterLines.Count}");
    Console.WriteLine($"  dgn7115 in lst={dgnPaths.ContainsKey(7115)}, path={(dgnPaths.TryGetValue(7115, out var p7115) ? p7115 : "none")}, map53127 in ref={referencedMaps.Contains(53127)}, map53127 in lst={mapPaths.ContainsKey(53127)}");
    // Ground-truth assertions against 115US verified prologue & MirkWood maps
    AssertMapTemplates(mapMonstersById, 53127, [62969u, 62969u, 62969u]);
    AssertMapTemplates(mapMonstersById, 53128, [62965u, 62965u, 62970u]);
    AssertMapTemplates(mapMonstersById, 53129, [62969u, 62969u, 62969u, 62972u, 62972u]);
    AssertMapTemplates(mapMonstersById, 53130, [62971u, 62965u, 62966u, 62967u, 62968u]);
    if (!mapMonstersById.TryGetValue(58548u, out var m58548) || m58548.Count == 0 || m58548[0].TemplateId != 1u)
        throw new InvalidDataException("Ground-truth map 58548 (MirkWood room 0) missing or first monster != 1");
    if (!mapMonstersById.TryGetValue(58553u, out var m58553) || m58553.Count == 0)
        throw new InvalidDataException("Ground-truth map 58553 (MirkWood boss room) missing or empty");
    Console.WriteLine($"[GROUND-TRUTH OK] map 58548 count={m58548.Count} first={m58548[0].TemplateId}, map 58553 count={m58553.Count}");

    Directory.CreateDirectory(Path.GetDirectoryName(outTsv)!);
    using (var w = new StreamWriter(outTsv, false, new UTF8Encoding(false)))
    {
        foreach (var l in dgnLines) w.WriteLine(l);
        foreach (var l in roomLines) w.WriteLine(l);
        foreach (var l in monsterLines) w.WriteLine(l);
    }

    Console.WriteLine($"EXPORTED: dungeons={dgnOk} (skipped={dgnSkip}) mazes={mazeCount} rooms={roomLines.Count} maps={mapOk} (missing={mapMissing}) monsters={monsterLines.Count} -> {outTsv}");
    return 0;
}
finally
{
    if (keys != null)
        foreach (var k in keys)
            if (k != null) CryptographicOperations.ZeroMemory(k);
}

static void AssertMapTemplates(Dictionary<uint, List<MapMonster>> mapMonsters, uint mapId, uint[] expected)
{
    if (!mapMonsters.TryGetValue(mapId, out var actual))
        throw new InvalidDataException($"Ground-truth map {mapId} missing from exported maps!");
    var got = actual.Where(m => m.Rank <= 3 && m.SpoFlag == 0).Select(m => m.TemplateId).ToArray();
    if (!got.SequenceEqual(expected))
        throw new InvalidDataException($"Ground-truth mismatch for map {mapId}: got [{string.Join(",", got)}], expected [{string.Join(",", expected)}]");
    var extra = actual.Count - got.Length;
    Console.WriteLine($"[GROUND-TRUTH OK] map {mapId} templates=[{string.Join(",", got)}] (ai/spo extra={extra})");
}

static Dictionary<uint, string> ParseLst(string text, string defaultPrefix)
{
    var dict = new Dictionary<uint, string>();
    var rx = new Regex(@"^\s*(\d+)\s+`([^`]+)`", RegexOptions.Compiled);
    foreach (var rawLine in text.Split('\n'))
    {
        var line = rawLine.TrimEnd('\r');
        var m = rx.Match(line);
        if (!m.Success) continue;
        if (!uint.TryParse(m.Groups[1].Value, out var id)) continue;
        var p = m.Groups[2].Value.Replace('\\', '/').TrimStart('/');
        if (!p.Contains('/') || !p.StartsWith(defaultPrefix + "/", StringComparison.OrdinalIgnoreCase))
        {
            if (!p.StartsWith("list/", StringComparison.OrdinalIgnoreCase) && !p.StartsWith(defaultPrefix + "/", StringComparison.OrdinalIgnoreCase))
                p = defaultPrefix + "/" + p;
        }
        dict[id] = p;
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

static List<string> GetSectionTokens(List<string> tokens, string header)
{
    var res = new List<string>();
    for (int i = 0; i < tokens.Count; i++)
    {
        if (tokens[i].Equals(header, StringComparison.OrdinalIgnoreCase))
        {
            int j = i + 1;
            var endTag = "[/" + header.TrimStart('[');
            while (j < tokens.Count)
            {
                if (tokens[j].Equals(endTag, StringComparison.OrdinalIgnoreCase)) break;
                if (tokens[j].StartsWith('[') && tokens[j].EndsWith(']') && !tokens[j].Equals(header, StringComparison.OrdinalIgnoreCase)) break;
                res.Add(tokens[j]);
                j++;
            }
            break;
        }
    }
    return res;
}

static bool TryParseInt(string s, out int v) => int.TryParse(s, out v);
static bool TryParseUInt(string s, out uint v) => uint.TryParse(s, out v);

static ParsedDungeon? ParseDungeon(uint id, string text)
{
    var tokens = Tokenize(text);
    var minTok = GetSectionTokens(tokens, "[minimum required level]");
    int minLv = (minTok.Count >= 1 && TryParseInt(minTok[0], out var mv) && mv >= 1) ? mv : 1;
    var basisTok = GetSectionTokens(tokens, "[basis level]");
    int basisLv = minLv;
    if (basisTok.Count >= 1 && TryParseInt(basisTok[0], out var bv) && bv >= 1)
        basisLv = bv;
    else
    {
        var recTok = GetSectionTokens(tokens, "[recommended level]");
        if (recTok.Count >= 1 && TryParseInt(recTok[0], out var rv) && rv >= 1)
            basisLv = rv;
    }
    minLv = Math.Clamp(minLv, 1, 115);
    basisLv = Math.Clamp(basisLv, 1, 115);

    var mazes = new List<ParsedMaze>();
    for (int i = 0; i < tokens.Count; i++)
    {
        if (!tokens[i].Equals("[maze info]", StringComparison.OrdinalIgnoreCase)) continue;
        int start = i + 1;
        int end = start;
        while (end < tokens.Count &&
               !tokens[end].Equals("[maze info]", StringComparison.OrdinalIgnoreCase) &&
               !tokens[end].Equals("[/maze info]", StringComparison.OrdinalIgnoreCase))
            end++;
        var mt = tokens.GetRange(start, end - start);
        i = end - 1;
        if (mazes.Count >= 256) break;

        var sizeT = GetSectionTokens(mt, "[size]");
        var startT = GetSectionTokens(mt, "[start map]");
        var bossT = GetSectionTokens(mt, "[boss map]");
        var questT = GetSectionTokens(mt, "[quest connection]");
        var specT = GetSectionTokens(mt, "[map specification]");

        if (sizeT.Count < 2 || !TryParseInt(sizeT[0], out var w) || !TryParseInt(sizeT[1], out var h) || w <= 0 || h <= 0 || w > 64 || h > 64)
            continue;
        if (startT.Count < 2 || !TryParseInt(startT[0], out var sx) || !TryParseInt(startT[1], out var sy) || sx < 0 || sy < 0 || sx >= w || sy >= h)
            continue;
        if (bossT.Count < 2 || !TryParseInt(bossT[0], out var bx) || !TryParseInt(bossT[1], out var by) || bx < 0 || by >= h || bx >= w || by < 0)
            continue;

        uint questId = 0;
        if (questT.Count >= 2 && TryParseUInt(questT[1], out var qv))
            questId = qv;

        var roomMap = new Dictionary<(int x, int y), ParsedRoom>();
        var order = new List<(int x, int y)>();
        for (int j = 0; j < specT.Count; )
        {
            var tag = specT[j];
            if (tag.Equals("map", StringComparison.OrdinalIgnoreCase) || tag.Equals("boss", StringComparison.OrdinalIgnoreCase))
            {
                if (j + 3 >= specT.Count) break;
                if (TryParseInt(specT[j + 1], out var rx) && TryParseInt(specT[j + 2], out var ry) && TryParseUInt(specT[j + 3], out var mid))
                {
                    if (rx >= 0 && rx < w && ry >= 0 && ry < h && mid > 0)
                    {
                        var key = (rx, ry);
                        bool isBoss = tag.Equals("boss", StringComparison.OrdinalIgnoreCase) || (rx == bx && ry == by);
                        if (!roomMap.ContainsKey(key))
                        {
                            roomMap[key] = new ParsedRoom(rx, ry, mid, isBoss);
                            order.Add(key);
                        }
                        else if (isBoss && !roomMap[key].IsBoss)
                        {
                            roomMap[key] = new ParsedRoom(rx, ry, mid, true);
                        }
                    }
                    j += 4;
                    continue;
                }
                j++;
            }
            else if (tag.Equals("layered", StringComparison.OrdinalIgnoreCase))
            {
                if (j + 3 >= specT.Count) break;
                if (TryParseInt(specT[j + 1], out var rx) && TryParseInt(specT[j + 2], out var ry))
                {
                    uint firstMid = 0;
                    int k = j + 3;
                    while (k < specT.Count &&
                           !specT[k].Equals("map", StringComparison.OrdinalIgnoreCase) &&
                           !specT[k].Equals("boss", StringComparison.OrdinalIgnoreCase) &&
                           !specT[k].Equals("layered", StringComparison.OrdinalIgnoreCase))
                    {
                        if (firstMid == 0 && TryParseUInt(specT[k], out var cand) && cand > 0)
                            firstMid = cand;
                        k++;
                    }
                    if (rx >= 0 && rx < w && ry >= 0 && ry < h && firstMid > 0)
                    {
                        var key = (rx, ry);
                        bool isBoss = (rx == bx && ry == by);
                        if (!roomMap.ContainsKey(key))
                        {
                            roomMap[key] = new ParsedRoom(rx, ry, firstMid, isBoss);
                            order.Add(key);
                        }
                    }
                    j = k;
                    continue;
                }
                j++;
            }
            else
            {
                j++;
            }
        }

        if (roomMap.Count == 0 || !roomMap.ContainsKey((sx, sy)))
            continue;

        var rooms = order.Select(k => roomMap[k]).ToList();
        mazes.Add(new ParsedMaze(mazes.Count, questId, w, h, sx, sy, bx, by, rooms));
    }

    return new ParsedDungeon(id, minLv, basisLv, mazes);
}

static List<string> GetClosedSectionTokens(List<string> tokens, string header)
{
    var res = new List<string>();
    var endTag = "[/" + header.TrimStart('[');
    for (int i = 0; i < tokens.Count; i++)
    {
        if (tokens[i].Equals(header, StringComparison.OrdinalIgnoreCase))
        {
            for (int j = i + 1; j < tokens.Count; j++)
            {
                if (tokens[j].Equals(endTag, StringComparison.OrdinalIgnoreCase)) break;
                res.Add(tokens[j]);
            }
            break;
        }
    }
    return res;
}

static List<MapMonster> ParseMapMonsters(string text)
{
    var list = new List<MapMonster>();
    var tokens = Tokenize(text);

    // 1. Parse [monster] rows preserving 0-based sourceIndex
    var monTok = GetClosedSectionTokens(tokens, "[monster]");
    var monList = new List<(uint SourceIndex, uint TemplateId, int Rank, bool IsDummy)>();
    int i = 0;
    uint srcIdx = 0;
    while (i + 8 <= monTok.Count)
    {
        if (!TryParseUInt(monTok[i], out var tpl) || tpl == 0)
        {
            i++;
            continue;
        }
        bool okInts = true;
        for (int k = 1; k < 8; k++)
        {
            if (!TryParseInt(monTok[i + k], out _))
            {
                okInts = false;
                break;
            }
        }
        if (!okInts)
        {
            i++;
            continue;
        }
        i += 8;
        int rank = 0;
        bool rankSeen = false;
        bool isDummy = false;
        while (i < monTok.Count && monTok[i].StartsWith('['))
        {
            var tag = monTok[i];
            if (tag.Equals("[normal]", StringComparison.OrdinalIgnoreCase)) { rank = 0; rankSeen = true; }
            else if (tag.Equals("[champion]", StringComparison.OrdinalIgnoreCase)) { rank = 1; rankSeen = true; }
            else if (tag.Equals("[superchampion]", StringComparison.OrdinalIgnoreCase) || tag.Equals("[named]", StringComparison.OrdinalIgnoreCase)) { rank = 2; rankSeen = true; }
            else if (tag.Equals("[boss]", StringComparison.OrdinalIgnoreCase)) { rank = 3; rankSeen = true; }
            else if (tag.Equals("[dummy]", StringComparison.OrdinalIgnoreCase) || tag.Equals("[displayhuntdummy]", StringComparison.OrdinalIgnoreCase)) { isDummy = true; }
            else if (tag.Equals("[NPC]", StringComparison.OrdinalIgnoreCase) && i + 1 < monTok.Count && TryParseInt(monTok[i + 1], out _)) { i++; }
            i++;
        }
        if (rank == 1 && i < monTok.Count && monTok[i] == "0")
            i++;
        if (rankSeen && tpl > 0 && monList.Count < 255)
        {
            monList.Add((srcIdx++, tpl, rank, isDummy));
        }
    }

    // 2. Parse parallel [monster team] section (0 = friendly/NonCombat story entity, >=100 = enemy)
    var teamTok = GetClosedSectionTokens(tokens, "[monster team]");
    if (teamTok.Count == 0) teamTok = GetSectionTokens(tokens, "[monster team]");
    var teams = new List<uint>();
    foreach (var t in teamTok)
    {
        if (TryParseUInt(t, out var tv))
            teams.Add(tv);
    }

    for (int idx = 0; idx < monList.Count && list.Count < 255; idx++)
    {
        var (si, tpl, rank, isDummy) = monList[idx];
        uint team = 100;
        if (teams.Count == monList.Count)
            team = teams[idx];
        else if (idx < teams.Count)
            team = teams[idx];
        int canPass = (team == 0 || isDummy) ? 1 : 0;
        list.Add(new MapMonster(si, tpl, rank, team, canPass, 0, 255));
    }

    // 3. Parse [ai character] entries (online client spawns APCs strictly from NOTI 29 with ranks 5..8)
    var aiTok = GetClosedSectionTokens(tokens, "[ai character]");
    for (int rowIdx = 0, j = 0; j + 7 < aiTok.Count && rowIdx < 64 && list.Count < 255; rowIdx++, j += 8)
    {
        if (!TryParseUInt(aiTok[j], out var aiId) || aiId == 0) continue;
        var teamTag = aiTok[j + 4];
        var rankTag = aiTok[j + 5];
        uint team;
        int canPass;
        if (teamTag.Equals("[character]", StringComparison.OrdinalIgnoreCase)) { team = 0; canPass = 1; }
        else if (teamTag.Equals("[monster]", StringComparison.OrdinalIgnoreCase)) { team = 100; canPass = 0; }
        else continue;
        int rank = rankTag.ToLowerInvariant() switch
        {
            "[normal]" => 5,
            "[champion]" => 6,
            "[named]" or "[super]" => 7,
            "[boss]" => 8,
            _ => 5
        };
        list.Add(new MapMonster((uint)rowIdx, aiId, rank, team, canPass, 0, 255));
    }

    // 4. Parse [special passive object] [monster] children (spo_flag=1, spo_index=0..127)
    var spoTok = GetClosedSectionTokens(tokens, "[special passive object]");
    int spoIdx = 0;
    for (int j = 0; j + 5 <= spoTok.Count; )
    {
        bool okHdr = true;
        int childCount = 0;
        for (int k = 0; k < 5; k++)
        {
            if (!TryParseInt(spoTok[j + k], out var hv)) { okHdr = false; break; }
            if (k == 4) childCount = hv;
        }
        if (!okHdr || childCount < 0) break;
        j += 5;
        bool malformed = false;
        for (int c = 0; c < childCount && j < spoTok.Count; c++)
        {
            var tag = spoTok[j++];
            if (!tag.StartsWith('[')) { malformed = true; break; }
            if (tag.Equals("[hellparty]", StringComparison.OrdinalIgnoreCase))
            {
                while (j < spoTok.Count && !spoTok[j++].Equals("[/hellparty]", StringComparison.OrdinalIgnoreCase)) { }
                continue;
            }
            if (j + 5 > spoTok.Count) { malformed = true; break; }
            uint tpl = 0;
            int probNum = 0;
            for (int k = 0; k < 5; k++)
            {
                if (!TryParseInt(spoTok[j + k], out var v)) { malformed = true; break; }
                if (k == 0 && v > 0) tpl = (uint)v;
                if (k == 2) probNum = v;
            }
            if (malformed) break;
            j += 5;
            if (tag.Equals("[monster]", StringComparison.OrdinalIgnoreCase) && tpl > 0 && probNum > 0 && spoIdx < 128 && list.Count < 255)
            {
                list.Add(new MapMonster(0, tpl, 0, 100, 0, 1, spoIdx));
            }
        }
        if (malformed) break;
        spoIdx++;
    }

    return list;
}

sealed record MapMonster(uint SourceIndex, uint TemplateId, int Rank, uint Team, int CanPass, int SpoFlag, int SpoIndex);
sealed record ParsedRoom(int X, int Y, uint MapId, bool IsBoss);
sealed record ParsedMaze(int Index, uint QuestId, int W, int H, int StartX, int StartY, int BossX, int BossY, List<ParsedRoom> Rooms);
sealed record ParsedDungeon(uint Id, int MinLevel, int BasisLevel, List<ParsedMaze> Mazes);
