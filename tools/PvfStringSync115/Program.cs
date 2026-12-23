// Lossless Script.pvf string/*.str and ui/*.xui exporter, writer, and verifier for DFO 115US & 115CN.
using System.Collections;
using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

const int Window = 4096;
const int Segment = 10 * 1024 * 1024;
const long UsPemOffset = 0xB5798C0;
const long CnPemOffset = 0xC186890;

static object Get(object obj, string prop) =>
    obj.GetType().GetProperty(prop)?.GetValue(obj)
    ?? throw new InvalidDataException($"Missing property {prop} on {obj.GetType().FullName}");

static (Assembly asm, Type outer, Type archiveType, object archive, object pool, IList entries) OpenPvf(
    string libDir, string clientDir, string exeName, long pemOffset, string? pvfOverride = null)
{
    var service = Path.Combine(libDir, "PvfCode.Services.dll");
    var exe = Path.Combine(clientDir, exeName);
    var sidecar = Path.Combine(clientDir, "sk.dat");
    var pvf = pvfOverride ?? Path.Combine(clientDir, "Script.pvf");

    var asm = AssemblyLoadContext.Default.LoadFromAssemblyPath(service);
    var outer = asm.GetType("Cn100Outer.Cn100", true)!;
    var archiveType = asm.GetType("PvfCode.Services.PvfNkpi.NewNkpiArchive", true)!;

    var target = new byte[Window];
    using (var f = File.OpenRead(exe)) {
        f.Position = pemOffset;
        f.ReadExactly(target);
    }
    var endMarker = "-----END PRIVATE KEY-----"u8;
    var finish = target.AsSpan().IndexOf(endMarker);
    if (finish <= 0 || finish + endMarker.Length > 928)
        throw new InvalidDataException($"PEM layout mismatch at 0x{pemOffset:X} in {exeName}");

    var side = File.ReadAllBytes(sidecar);
    var companion = Convert.FromHexString(Encoding.ASCII.GetString(target, 928, 64));
    var pem = Encoding.ASCII.GetString(target, 0, finish + endMarker.Length);
    var keys = (byte[][]?)outer.GetMethod("DeriveKeys")!.Invoke(null, new object[] { side, pem, companion })
        ?? throw new InvalidDataException("DeriveKeys returned null");

    var needed = (new FileInfo(pvf).Length + Segment - 1) / Segment;
    var check = outer.GetMethod("HeadUnwrapsToNkpi", BindingFlags.NonPublic | BindingFlags.Static)!;
    if (keys.Length < needed || check.Invoke(null, new object[] { pvf, keys }) is not true)
        throw new InvalidDataException($"HeadUnwrapsToNkpi failed for {pvf} (keys={keys.Length}, needed={needed})");

    BindingFlags fields = BindingFlags.NonPublic | BindingFlags.Static;
    outer.GetField("_keys", fields)!.SetValue(null, keys);
    outer.GetField("_keyDir", fields)!.SetValue(null, Path.GetDirectoryName(pvf));

    var archive = archiveType.GetMethod("Open")!.Invoke(null, new object[] { pvf })
        ?? throw new InvalidDataException($"Archive.Open failed for {pvf}");
    var pool = Get(archive, "StringPool");
    var entries = (IList)Get(archive, "Entries");
    return (asm, outer, archiveType, archive, pool, entries);
}

try {
    if (args.Length < 4)
        throw new ArgumentException("Usage: PvfStringSync115 <libDir> <mode: --export-us|--export-cn|--apply|--verify-keys> <clientDir> <arg4>");

    var libDir = Path.GetFullPath(args[0]);
    var mode = args[1];
    var clientDir = Path.GetFullPath(args[2]);
    var arg4 = Path.GetFullPath(args[3]);

    AssemblyLoadContext.Default.Resolving += (_, name) => {
        var path = Path.Combine(libDir, name.Name + ".dll");
        return File.Exists(path) ? AssemblyLoadContext.Default.LoadFromAssemblyPath(path) : null;
    };
    Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);

    if (mode is "--export-us" or "--export-cn") {
        bool isCn = mode == "--export-cn";
        var (_, _, archiveType, archive, _, entries) = OpenPvf(
            libDir, clientDir, isCn ? "DNF.exe" : "DFO.exe", isCn ? CnPemOffset : UsPemOffset);
        var combine = archiveType.GetMethod("CombinePath")!;
        var read = archiveType.GetMethod("GetFileRawData")!;
        Directory.CreateDirectory(arg4);

        int exportedStr = 0, exportedXui = 0;
        long totalBytes = 0;
        var manifest = new List<object>();

        foreach (object? e in entries) {
            if (e == null) continue;
            var name = ((string)combine.Invoke(null, new[] { Get(e, "Path"), Get(e, "Name") })!).Replace('\\', '/');
            var low = name.ToLowerInvariant();
            var kind = (int)Get(e, "DataType");
            bool wantStr = low.StartsWith("string/") && low.EndsWith(".str") && kind == 3;
            bool wantXui = (low.EndsWith(".xui") || low.EndsWith(".ui")) && kind == 3;
            if (!wantStr && !wantXui) continue;

            var bytes = (byte[])read.Invoke(archive, new[] { e })!;
            var outPath = Path.Combine(arg4, name.Replace('/', Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(outPath)!);
            File.WriteAllBytes(outPath, bytes);
            totalBytes += bytes.Length;
            if (wantStr) exportedStr++;
            else exportedXui++;
            manifest.Add(new { path = name, kind, bytes = bytes.Length, sha256 = Convert.ToHexString(SHA256.HashData(bytes)) });
        }
        File.WriteAllText(Path.Combine(arg4, "_manifest.json"), JsonSerializer.Serialize(new {
            mode, total_entries = entries.Count, exported_str = exportedStr, exported_xui = exportedXui,
            total_bytes = totalBytes, files = manifest
        }, new JsonSerializerOptions { WriteIndented = false }));
        Console.WriteLine($"EXPORTED ({mode}): entries={entries.Count} str={exportedStr} xui={exportedXui} bytes={totalBytes}");
        return 0;
    }

    if (mode == "--apply") {
        var patchedDir = arg4;
        var pvfPath = Path.Combine(clientDir, "Script.pvf");
        var tmpPath = pvfPath + ".tmp_loc";
        if (File.Exists(tmpPath)) File.Delete(tmpPath);

        // Collect all patched files relative to patchedDir
        var replMap = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (var file in Directory.EnumerateFiles(patchedDir, "*", SearchOption.AllDirectories)) {
            var fn = Path.GetFileName(file);
            if (fn.StartsWith("_")) continue;
            var rel = Path.GetRelativePath(patchedDir, file).Replace('\\', '/');
            replMap[rel] = File.ReadAllBytes(file);
        }
        if (replMap.Count == 0) throw new InvalidOperationException("No patched files found in " + patchedDir);

        var (asm, outer, archiveType, archive, pool, entries) = OpenPvf(libDir, clientDir, "DFO.exe", UsPemOffset);
        var combine = archiveType.GetMethod("CombinePath")!;
        var bt = asm.GetType("PvfCode.Services.PvfNkpi.NewNkpiBuildFile", true)!;
        var build = Array.CreateInstance(bt, entries.Count);

        var matched = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var expectedHashes = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

        for (int i = 0; i < entries.Count; i++) {
            var e = entries[i]!;
            var b = Activator.CreateInstance(bt)!;
            var name = ((string)combine.Invoke(null, new[] { Get(e, "Path"), Get(e, "Name") })!).Replace('\\', '/');
            bt.GetProperty("FullPath")!.SetValue(b, name);
            bt.GetProperty("OriginalIndex")!.SetValue(b, i);
            bt.GetProperty("DataType")!.SetValue(b, Get(e, "DataType"));
            if (replMap.TryGetValue(name, out var raw)) {
                if ((int)Get(e, "DataType") != 3)
                    throw new InvalidDataException($"Refusing to replace non-DataType3 entry: {name}");
                bt.GetProperty("IsUpdated")!.SetValue(b, true);
                bt.GetProperty("RawData")!.SetValue(b, raw);
                matched.Add(name);
                expectedHashes[name] = Convert.ToHexString(SHA256.HashData(raw));
            }
            build.SetValue(b, i);
        }
        var unmatched = replMap.Keys.Where(k => !matched.Contains(k)).ToList();
        if (unmatched.Count > 0)
            throw new InvalidDataException($"Unmatched patched paths ({unmatched.Count}): {string.Join(", ", unmatched.Take(10))}");

        Console.WriteLine($"Saving {matched.Count} updated entries into {tmpPath} (total={entries.Count})...");
        var headerGuid = Get(Get(archive, "Header"), "Guid");
        archiveType.GetMethod("SaveWithTemplate")!.Invoke(archive, new object?[] { tmpPath, build, pool, headerGuid, null });
        outer.GetMethod("RewrapIfNeeded")!.Invoke(null, new object[] { tmpPath });

        // Independent verify on tmpPath before replacing live Script.pvf
        Console.WriteLine("Verifying repacked Script.pvf...");
        var (_, _, verArchiveType, verArchive, _, verEntries) = OpenPvf(libDir, clientDir, "DFO.exe", UsPemOffset, tmpPath);
        if (verEntries.Count != entries.Count)
            throw new InvalidDataException($"Entry count mismatch after save: {verEntries.Count} != {entries.Count}");
        var verRead = verArchiveType.GetMethod("GetFileRawData")!;
        var verCombine = verArchiveType.GetMethod("CombinePath")!;
        int verified = 0;
        foreach (object? e in verEntries) {
            if (e == null) continue;
            var name = ((string)verCombine.Invoke(null, new[] { Get(e, "Path"), Get(e, "Name") })!).Replace('\\', '/');
            if (!expectedHashes.TryGetValue(name, out var expSha)) continue;
            var got = (byte[])verRead.Invoke(verArchive, new[] { e })!;
            var gotSha = Convert.ToHexString(SHA256.HashData(got));
            if (gotSha != expSha)
                throw new InvalidDataException($"SHA-256 mismatch on {name}: {gotSha} != {expSha}");
            verified++;
        }
        if (verified != expectedHashes.Count)
            throw new InvalidDataException($"Verified {verified} != expected {expectedHashes.Count}");

        Console.WriteLine($"VERIFIED OK: entries={verEntries.Count}, updated_sha_verified={verified}, size={new FileInfo(tmpPath).Length}");
        // Dispose any open handle by dropping references & forcing GC before atomic replace
        verArchive = null!;
        archive = null!;
        GC.Collect();
        GC.WaitForPendingFinalizers();
        File.Move(tmpPath, pvfPath, overwrite: true);
        Console.WriteLine($"DEPLOYED ATOMICALLY: {pvfPath}");
        return 0;
    }

    if (mode == "--verify-keys") {
        var spec = JsonSerializer.Deserialize<Dictionary<string, string[]>>(File.ReadAllText(arg4))!;
        var (_, _, archiveType, archive, _, entries) = OpenPvf(libDir, clientDir, "DFO.exe", UsPemOffset);
        var combine = archiveType.GetMethod("CombinePath")!;
        var read = archiveType.GetMethod("GetFileRawData")!;
        var results = new Dictionary<string, Dictionary<string, string>>();
        foreach (object? e in entries) {
            if (e == null) continue;
            var name = ((string)combine.Invoke(null, new[] { Get(e, "Path"), Get(e, "Name") })!).Replace('\\', '/');
            if (!spec.TryGetValue(name, out var wantedKeys)) continue;
            var wantSet = new HashSet<string>(wantedKeys, StringComparer.Ordinal);
            var bytes = (byte[])read.Invoke(archive, new[] { e })!;
            var text = Encoding.Unicode.GetString(bytes).TrimEnd('\0');
            var found = new Dictionary<string, string>();
            foreach (var rawLine in text.Split('\n')) {
                var line = rawLine.TrimEnd('\r');
                var gt = line.IndexOf('>');
                if (gt <= 0) continue;
                var k = line[..gt];
                if (wantSet.Contains(k)) found[k] = line[(gt + 1)..];
            }
            results[name] = found;
        }
        Console.WriteLine(JsonSerializer.Serialize(new { entries = entries.Count, results },
            new JsonSerializerOptions { WriteIndented = true, Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping }));
        return 0;
    }

    throw new ArgumentException("Unknown mode: " + mode);
} catch (Exception ex) {
    Console.Error.WriteLine((ex as TargetInvocationException)?.InnerException?.ToString() ?? ex.ToString());
    return 1;
}
