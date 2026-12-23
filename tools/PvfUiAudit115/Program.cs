// Read-only audit tool for current DFO115US Script.pvf (no hardcoded PVF SHA-256).
// Searches for server/channel strings ("North America", "Cain", "Sirocco", "etc/*server*", "etc/*channel*")
// and audits string/*.uv.str + xui/ remaining English UI text.
using System.Collections;
using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

const int Window = 4096;
const int Segment = 10 * 1024 * 1024;
const int SectorHead = 10 * 1024;
const long Offset = 0xb5798c0;

try {
    if (args.Length < 2) throw new ArgumentException("Usage: PvfUiAudit115 PVFUT_LIB_DIR CLIENT_DIR [--dump-entry PATH] [--search TEXT]");
    var lib = Path.GetFullPath(args[0]);
    var client = Path.GetFullPath(args[1]);
    var exe = Path.Combine(client, "DFO.exe");
    var pvf = Path.Combine(client, "Script.pvf");
    var sidecar = Path.Combine(client, "sk.dat");
    var service = Path.Combine(lib, "PvfCode.Services.dll");

    string? dumpEntry = null;
    string? searchText = null;
    for (int i = 2; i < args.Length - 1; i++) {
        if (args[i] == "--dump-entry") dumpEntry = args[i + 1].Replace('\\', '/');
        if (args[i] == "--search") searchText = args[i + 1];
    }

    AssemblyLoadContext.Default.Resolving += (_, name) => {
        var path = Path.Combine(lib, name.Name + ".dll");
        return File.Exists(path) ? AssemblyLoadContext.Default.LoadFromAssemblyPath(path) : null;
    };
    Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
    var assembly = AssemblyLoadContext.Default.LoadFromAssemblyPath(service);
    var outer = assembly.GetType("Cn100Outer.Cn100", true)!;
    var archive = assembly.GetType("PvfCode.Services.PvfNkpi.NewNkpiArchive", true)!;
    var codec = assembly.GetType("PvfCode.Services.PvfNkpi.NewNkpiScriptCodec", true)!;

    var target = new byte[Window];
    using (var f = File.OpenRead(exe)) {
        f.Position = Offset;
        f.ReadExactly(target);
    }
    var begin = "-----BEGIN PRIVATE KEY-----"u8;
    var end = "-----END PRIVATE KEY-----"u8;
    var finish = target.AsSpan().IndexOf(end);
    var side = File.ReadAllBytes(sidecar);
    var companion = Convert.FromHexString(Encoding.ASCII.GetString(target, 928, 64));
    var pem = Encoding.ASCII.GetString(target, 0, finish + end.Length);
    var keys = (byte[][]?)outer.GetMethod("DeriveKeys")!.Invoke(null, new object[] { side, pem, companion })
        ?? throw new InvalidDataException("DeriveKeys failed");

    var needed = (new FileInfo(pvf).Length + Segment - 1) / Segment;
    var check = outer.GetMethod("HeadUnwrapsToNkpi", BindingFlags.NonPublic | BindingFlags.Static)!;
    if (keys.Length < needed || check.Invoke(null, new object[] { pvf, keys }) is not true)
        throw new InvalidDataException("HeadUnwrapsToNkpi failed");

    BindingFlags fields = BindingFlags.NonPublic | BindingFlags.Static;
    outer.GetField("_keys", fields)!.SetValue(null, keys);
    outer.GetField("_keyDir", fields)!.SetValue(null, Path.GetDirectoryName(pvf));

    var opened = archive.GetMethod("Open")!.Invoke(null, new object[] { pvf })
        ?? throw new InvalidDataException("Open failed");
    static object Get(object obj, string p) => obj.GetType().GetProperty(p)!.GetValue(obj)!;
    var pool = Get(opened, "StringPool");
    var entries = (IList)Get(opened, "Entries");
    var combine = archive.GetMethod("CombinePath")!;
    var read = archive.GetMethod("GetFileRawData")!;
    var decode = codec.GetMethod("DecompileNewScript")!;

    if (dumpEntry != null) {
        foreach (object? e in entries) {
            if (e == null) continue;
            var name = (string)combine.Invoke(null, new[] { Get(e, "Path"), Get(e, "Name") })!;
            if (!name.Equals(dumpEntry, StringComparison.OrdinalIgnoreCase)) continue;
            var kind = (int)Get(e, "DataType");
            var bytes = (byte[])read.Invoke(opened, new[] { e })!;
            var text = kind == 3 ? Encoding.Unicode.GetString(bytes)
                     : kind == 1 ? (string)decode.Invoke(null, new[] { bytes, pool })!
                     : Convert.ToBase64String(bytes.AsSpan(0, Math.Min(bytes.Length, 256)));
            Console.WriteLine(JsonSerializer.Serialize(new { path = name, type = kind, bytes = bytes.Length, text },
                new JsonSerializerOptions { WriteIndented = true, Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping }));
            return 0;
        }
        Console.Error.WriteLine("Entry not found: " + dumpEntry);
        return 2;
    }

    var pathHits = new List<string>();
    var contentHits = new List<object>();
    var strFiles = new List<object>();
    int xuiTotal = 0, xuiWithEn = 0;
    var cjkRe = new Regex(@"[\u4e00-\u9fff]");
    var enStrRe = new Regex(@"(?:string|titlestring|buttonname|tooltipstring|tooltiptext|text|defaulttext|message|titletext|title)\s*=\s*""STR:([^""]+)""", RegexOptions.IgnoreCase);
    var alphaRe = new Regex(@"[A-Za-z]{2,}");

    foreach (object? e in entries) {
        if (e == null) continue;
        var name = (string)combine.Invoke(null, new[] { Get(e, "Path"), Get(e, "Name") })!;
        var low = name.ToLowerInvariant();
        if (low.Contains("server") || low.Contains("channel")) {
            if (low.EndsWith(".etc") || low.EndsWith(".str") || low.EndsWith(".xui") || low.EndsWith(".ui") || low.EndsWith(".txt") || low.EndsWith(".lst"))
                if (pathHits.Count < 120) pathHits.Add(name);
        }

        var kind = (int)Get(e, "DataType");
        var sz = (int)Get(e, "DataSize");
        if (sz <= 0 || sz > 20 * 1024 * 1024) continue;

        if (searchText != null) {
            if (kind == 1 || kind == 3 || low.EndsWith(".xui") || low.EndsWith(".ui") || low.EndsWith(".str") || low.EndsWith(".etc") || low.EndsWith(".lst")) {
                // Only decode reasonable text files
                if (sz <= 8 * 1024 * 1024) {
                    string? txt = null;
                    try {
                        var bytes = (byte[])read.Invoke(opened, new[] { e })!;
                        txt = kind == 3 ? Encoding.Unicode.GetString(bytes)
                            : kind == 1 ? (string)decode.Invoke(null, new[] { bytes, pool })!
                            : Encoding.UTF8.GetString(bytes);
                    } catch { continue; }
                    if (txt != null && txt.Contains(searchText, StringComparison.OrdinalIgnoreCase)) {
                        int pos = txt.IndexOf(searchText, StringComparison.OrdinalIgnoreCase);
                        int st = Math.Max(0, pos - 40);
                        int ln = Math.Min(txt.Length - st, 140);
                        contentHits.Add(new { path = name, type = kind, snippet = txt.Substring(st, ln) });
                        if (contentHits.Count >= 40) break;
                    }
                }
            }
            continue;
        }

        if (low.StartsWith("string/") && low.EndsWith(".str")) {
            try {
                var bytes = (byte[])read.Invoke(opened, new[] { e })!;
                var txt = Encoding.Unicode.GetString(bytes);
                var lines = txt.Split('\n');
                int cjk = 0, enOnly = 0;
                foreach (var l in lines) {
                    var gt = l.IndexOf('>');
                    if (gt < 0) continue;
                    var v = l.Substring(gt + 1);
                    if (cjkRe.IsMatch(v)) cjk++;
                    else if (alphaRe.IsMatch(v)) enOnly++;
                }
                strFiles.Add(new { path = name, bytes = sz, lines = lines.Length, cjk, en_only = enOnly });
            } catch { }
        } else if (low.EndsWith(".xui") || low.EndsWith(".ui")) {
            xuiTotal++;
            try {
                var bytes = (byte[])read.Invoke(opened, new[] { e })!;
                var txt = kind == 3 ? Encoding.Unicode.GetString(bytes) : Encoding.UTF8.GetString(bytes);
                foreach (Match m in enStrRe.Matches(txt)) {
                    var v = m.Groups[1].Value;
                    if (!cjkRe.IsMatch(v) && alphaRe.IsMatch(v) && !v.Contains("::")) {
                        xuiWithEn++;
                        break;
                    }
                }
            } catch { }
        }
    }

    Console.WriteLine(JsonSerializer.Serialize(new {
        entries = entries.Count,
        search = searchText,
        path_hits = pathHits,
        content_hits = contentHits,
        xui_total = xuiTotal,
        xui_with_untranslated_str = xuiWithEn,
        string_files = strFiles,
    }, new JsonSerializerOptions { WriteIndented = true, Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping }));
    return 0;
} catch (Exception ex) {
    Console.Error.WriteLine((ex as TargetInvocationException)?.InnerException?.ToString() ?? ex.ToString());
    return 1;
}
