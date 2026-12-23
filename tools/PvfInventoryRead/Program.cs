// Independent read-only bounded list excerpt probe; derived from existing PvfInterop.
using System.Collections;
using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

const string ExeSha256 = "4CC903FE720A702580B7E10A87BF097278046727E181016E3B0784E56AD57CA0";
const string PvfSha256 = "570DEA4F76BF1746837FD2DD02575D09C45E8A614A644AB8678002DEA06DF026";
const string SidecarSha256 = "44556C9C60279FFD943C23C59DD0F484BF96A54F290BA1A8654F7D46B9119227";
const string ReaderSha256 = "5CEA16FBC9C5B7C6A3FF04CA9ED355EA047D911BB19A8FF31694C576F67E9ACB";
const int Window = 4096;
const int Segment = 10 * 1024 * 1024;
const int SectorHead = 10 * 1024;
const long Offset = 0xb5798c0;
const int SidecarMax = 1024 * 1024;

try {
    if (args.Length is not (2 or 4) ||
        args.Length == 4 && (args[2] is not ("--entry" or "--find" or "--prefix") || args[3].Length is < 1 or > 160))
        throw new ArgumentException("Usage: PvfInterop PVFUT_LIB_DIRECTORY CLIENT_DIRECTORY [--entry EXACT | --find TEXT]");
    var lib = Path.GetFullPath(args[0]);
    var client = Path.GetFullPath(args[1]);
    var exe = Path.Combine(client,"DFO.exe");
    var pvf = Path.Combine(client,"Script.pvf");
    var sidecar = Path.Combine(client,"sk.dat");
    var dstr = new FileInfo(Path.Combine(client,"dstr.dat"));
    var service = Path.Combine(lib,"PvfCode.Services.dll");
    void Match(string p, string expect) {
        using var f = File.OpenRead(p);
        if (!string.Equals(Convert.ToHexString(SHA256.HashData(f)),expect,StringComparison.Ordinal))
            throw new InvalidDataException("Unsupported content identity: " + Path.GetFileName(p));
    }
    Match(exe,ExeSha256);
    Match(pvf,PvfSha256);
    Match(sidecar,SidecarSha256);
    Match(service,ReaderSha256);
    AssemblyLoadContext.Default.Resolving += (_, name) => {
        var path = Path.Combine(lib,name.Name+".dll");
        return File.Exists(path) ? AssemblyLoadContext.Default.LoadFromAssemblyPath(path) : null;
    };
    Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
    var assembly = AssemblyLoadContext.Default.LoadFromAssemblyPath(service);
    var outer = assembly.GetType("Cn100Outer.Cn100",true)!;
    var archive = assembly.GetType("PvfCode.Services.PvfNkpi.NewNkpiArchive",true)!;
    var codec = assembly.GetType("PvfCode.Services.PvfNkpi.NewNkpiScriptCodec",true)!;
    var originalDetector = archive.GetMethod("IsNewNkpi") ?? throw new MissingMethodException();
    var baselineRecognized = (bool)originalDetector.Invoke(null,new object[]{pvf})!;
    var target = new byte[Window];
    using (var f = File.OpenRead(exe)) {
        f.Position = Offset;
        f.ReadExactly(target);
    }
    var begin = "-----BEGIN PRIVATE KEY-----"u8;
    var end = "-----END PRIVATE KEY-----"u8;
    var finish = target.AsSpan().IndexOf(end);
    if (!target.AsSpan().StartsWith(begin) || finish <= begin.Length || finish + end.Length > 928)
        throw new InvalidDataException("File resource layout mismatch");
    var side = File.ReadAllBytes(sidecar);
    var companion = Convert.FromHexString(Encoding.ASCII.GetString(target,928,64));
    var pem = Encoding.ASCII.GetString(target,0,finish+end.Length);
    byte[][] keys;
    try {
        var derive = outer.GetMethod("DeriveKeys") ?? throw new MissingMethodException();
        keys = (byte[][]?)derive.Invoke(null,new object[]{side,pem,companion})
            ?? throw new InvalidDataException("Archive material rejected by reader");
    } finally {
        CryptographicOperations.ZeroMemory(target);
        CryptographicOperations.ZeroMemory(side);
        CryptographicOperations.ZeroMemory(companion);
    }
    try {
        var needed = (new FileInfo(pvf).Length+Segment-1)/Segment;
        var check = outer.GetMethod("HeadUnwrapsToNkpi",BindingFlags.NonPublic|BindingFlags.Static)
                    ?? throw new MissingMethodException();
        if (keys.Length < needed || check.Invoke(null,new object[]{pvf,keys}) is not true)
            throw new InvalidDataException("Archive keys failed count/header checks");
        BindingFlags fields = BindingFlags.NonPublic|BindingFlags.Static;
        (outer.GetField("_keys",fields) ?? throw new MissingFieldException()).SetValue(null,keys);
        (outer.GetField("_keyDir",fields) ?? throw new MissingFieldException()).SetValue(null,Path.GetDirectoryName(pvf));
        if (originalDetector.Invoke(null,new object[]{pvf}) is not true)
            throw new InvalidDataException("Reader rejected archive after header verification");
        var opened = (archive.GetMethod("Open") ?? throw new MissingMethodException())
              .Invoke(null,new object[]{pvf}) ?? throw new InvalidDataException("Archive did not open");
        static object Get(object obj, string p) => obj.GetType().GetProperty(p)?.GetValue(obj)
             ?? throw new InvalidDataException("Missing archive metadata: "+p);
        var header = Get(opened,"Header");
        var pool = Get(opened,"StringPool");
        var entries = (IList)Get(opened,"Entries");
        if (entries.Count <= 0 || entries.Count != (int)Get(header,"FileCount"))
            throw new InvalidDataException("Archive index count mismatch");
        var combine = archive.GetMethod("CombinePath") ?? throw new MissingMethodException();
        var read = archive.GetMethod("GetFileRawData") ?? throw new MissingMethodException();
        var decode = codec.GetMethod("DecompileNewScript") ?? throw new MissingMethodException();
        var single = args.Length == 4 && args[2] == "--entry" ? args[3].Replace('\\','/') : null;
        var find = args.Length == 4 && (args[2] == "--find" || args[2] == "--prefix") ? args[3].Replace('\\','/') : null;
        var prefixOnly = args.Length == 4 && args[2] == "--prefix";
        uint matchCount = 0;
        var matches = new List<string>();
        object? selected = null;
        var families = new HashSet<string>(StringComparer.OrdinalIgnoreCase) {
            "character/.chr","dungeon/.dgn","equipment/.equ","map/.map",
            "quest/.qst","stackable/.stk","town/.twn","string/.str"
        };
        var roots = new SortedDictionary<string,int>(StringComparer.OrdinalIgnoreCase);
        var candidates = new List<string>();
        var wanted = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var samples = new List<object>();
        var rootNames = new List<string>();
        foreach (object? e in entries) {
            if (e == null) continue;
            var name = (string)combine.Invoke(null,new[]{Get(e,"Path"),Get(e,"Name")})!;
            if(!name.Contains('/') && rootNames.Count<128)rootNames.Add(name);
            var match = single != null && name.Equals(single,StringComparison.OrdinalIgnoreCase);
            if (find != null && (prefixOnly ? name.StartsWith(find,StringComparison.OrdinalIgnoreCase) : name.Contains(find,StringComparison.OrdinalIgnoreCase))) {
                ++matchCount;
                if (matches.Count < (prefixOnly ? 512 : 256)) matches.Add(name);
            }
            if (!match && (single != null || find != null)) continue;
            var slash = name.IndexOf('/');
            var rootName = slash > 0 ? name[..slash] : "(root)";
            roots[rootName] = roots.GetValueOrDefault(rootName)+1;
            var ext = Path.GetExtension(name);
            var leaf = name[(name.LastIndexOf('/')+1)..];
            var candidate = ext.Equals(".lst",StringComparison.OrdinalIgnoreCase) && slash <= 0 ||
                ((rootName is "town" or "map") && (ext is ".twn" or ".map") &&
                    (name.Contains("seria",StringComparison.OrdinalIgnoreCase) || leaf.Contains("beginner",StringComparison.OrdinalIgnoreCase))) ||
                rootName is "worldmap" && (ext == ".txt" || ext == ".lst");
            if (candidate && candidates.Count < 500) candidates.Add(name);
            var length = (int)Get(e,"DataSize");
            if (length <= (match ? 0 : 16) || length > (match && name is "list/equipment.lst" or "list/stackable.lst" ? 64*1024*1024 : 1024*1024)) {
                if (match) throw new InvalidDataException("Selected entry does not have a bounded readable payload");
                continue;
            }
            var byType = families.Remove(rootName+"/"+ext);
            var sampleSeria = candidate && (rootName is "town" or "map") && wanted.Count < 8 && wanted.Add(name);
            if (!byType && !sampleSeria && !match) continue;
            var kind = (int)Get(e,"DataType");
            var bytes = (byte[])read.Invoke(opened,new[]{e})!;
            if (bytes.Length != (int)Get(e,"DataSize")) throw new InvalidDataException("Payload size mismatch");
            var text = kind == 3 ? Encoding.Unicode.GetString(bytes) : kind == 1 ?
                (string)decode.Invoke(null,new[] {bytes,pool})! : null;
            if (match && name is "list/equipment.lst" or "list/stackable.lst" && text != null) {
                var lines = text.Split('\n');
                var selectedLines = new SortedSet<int>();
                for (int li=0;li<Math.Min(12,lines.Length);li++)selectedLines.Add(li);
                for (int li=0;li<lines.Length;li++)if(System.Text.RegularExpressions.Regex.IsMatch(lines[li], @"^\s*(0|1|2|10400|6003|1[0-9]{3})\s+|stackable/(?:recover|potion|food|waste)/|/hp[0-9]|/heal|/bread|/milk"))
                    for(int near=Math.Max(0,li-1);near<=Math.Min(lines.Length-1,li+2);near++)selectedLines.Add(near);
                text=string.Join("\n",selectedLines.Select(li=>lines[li]));
            }
            if (match) {
                if (selected != null) throw new InvalidDataException("Selected entry is ambiguous");
                selected = new { path=name, type=kind, bytes=bytes.Length,
                                 sha256=Convert.ToHexString(SHA256.HashData(bytes)), text,
                                 scalar_metadata=e.GetType().GetProperties().Where(p => p.GetIndexParameters().Length==0 &&
                                     (p.PropertyType.IsPrimitive || p.PropertyType==typeof(string))).ToDictionary(p=>p.Name,p=>p.GetValue(e)),
                                 archive_api=archive.GetMethods(BindingFlags.Public|BindingFlags.Instance).Select(m=>m.Name).Distinct().ToArray() };
                continue;
            }
            if (string.IsNullOrWhiteSpace(text)) throw new InvalidDataException("Blank script");
            samples.Add(new { path=name, bytes=bytes.Length, sha256=Convert.ToHexString(SHA256.HashData(bytes)),
                             type=kind, text_prefix=text[..Math.Min(text.Length,210)] });
        }
        if (single != null && selected == null) throw new InvalidDataException("Selected entry not found");
        if (single == null && find == null && samples.Count < 6)
            throw new InvalidDataException("Insufficient representative script records");
        Console.WriteLine(JsonSerializer.Serialize(new {
            build="2.38.8.22", archive=Path.GetFullPath(pvf), baseline_recognized=baselineRecognized,
            recognized=true, wrapped=(bool)outer.GetProperty("SessionOpenedWrapped")!.GetValue(null)!,
            entries=entries.Count, groups=Get(header,"GroupCount"), segment_bytes=Segment, header_bytes=SectorHead,
            segments=needed, sk_segments=keys.Length,
            dstr_present=dstr.Exists, dstr_used=false, dstr_bytes=dstr.Exists ? dstr.Length : (long?)null,
            dstr_fits_legacy_sidecar=dstr.Exists && dstr.Length is >=128 and <=SidecarMax && dstr.Length%128==0,
            roots, root_names=rootNames, entry_candidates=candidates, sample_families_missing=families, samples, selected,
            find, prefix_only=prefixOnly, match_count=matchCount, matches,
        }, new JsonSerializerOptions{WriteIndented=true,Encoder=System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping}));
    } finally {
        foreach (byte[] k in keys) CryptographicOperations.ZeroMemory(k);
    }
    return 0;
} catch (Exception error) {
    Console.Error.WriteLine((error as TargetInvocationException)?.InnerException?.Message ?? error.Message);
    return 1;
}
