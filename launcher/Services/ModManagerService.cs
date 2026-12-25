using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using DFO115USLauncher.Models;

namespace DFO115USLauncher.Services;

public sealed class ModManagerService
{
    private readonly ConfigService _config;
    private readonly string _manifestPath;

    public ModManagerService(ConfigService config)
    {
        _config = config;
        _manifestPath = Path.Combine(_config.ModRepoDir, "manifest.json");
    }

    private static string ComputeSha256(string path)
    {
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        return Convert.ToHexString(SHA256.HashData(fs)).ToLowerInvariant();
    }

    private ModManifest LoadManifest()
    {
        if (!File.Exists(_manifestPath)) return new ModManifest();
        try
        {
            var json = File.ReadAllText(_manifestPath, Encoding.UTF8);
            return JsonSerializer.Deserialize<ModManifest>(json, JsonDefaults.Options) ?? new ModManifest();
        }
        catch
        {
            return new ModManifest();
        }
    }

    private void SaveManifest(ModManifest manifest)
    {
        Directory.CreateDirectory(_config.ModRepoDir);
        File.WriteAllText(_manifestPath, JsonSerializer.Serialize(manifest, JsonDefaults.Options), Encoding.UTF8);
    }

    public ClientModScan ScanClientAndMods(string clientDir)
    {
        var scan = new ClientModScan
        {
            ClientDir = clientDir,
            ClientValid = !string.IsNullOrWhiteSpace(clientDir) && Directory.Exists(clientDir) && File.Exists(Path.Combine(clientDir, "DFO.exe"))
        };

        var manifest = LoadManifest();
        var conflicts = ComputeConflicts(manifest);
        scan.Conflicts = conflicts;

        foreach (var mod in manifest.Mods)
        {
            mod.Conflicts = conflicts
                .Where(c => c.ModNames.Contains(mod.Name))
                .Select(c => c.TargetRelPath)
                .ToList();
        }
        scan.ManagedMods = manifest.Mods.OrderBy(m => m.Priority).ThenBy(m => m.Name).ToList();

        if (!string.IsNullOrWhiteSpace(clientDir) && Directory.Exists(clientDir))
        {
            var imgDir = Path.Combine(clientDir, "ImagePacks2");
            if (Directory.Exists(imgDir))
                scan.ImagePacks2Count = Directory.EnumerateFiles(imgDir, "*.npk", SearchOption.TopDirectoryOnly).Count();

            var sndDir = Path.Combine(clientDir, "SoundPacks");
            if (Directory.Exists(sndDir))
                scan.SoundPacksCount = Directory.EnumerateFiles(sndDir, "*.npk", SearchOption.TopDirectoryOnly).Count();

            var pluginsDir = Path.Combine(clientDir, "plugins");
            if (Directory.Exists(pluginsDir))
            {
                foreach (var f in Directory.GetFiles(pluginsDir))
                {
                    var name = Path.GetFileName(f);
                    var isDll = name.EndsWith(".dll", StringComparison.OrdinalIgnoreCase);
                    var isDisabled = name.EndsWith(".dll.disabled", StringComparison.OrdinalIgnoreCase);
                    if (!isDll && !isDisabled) continue;
                    var fi = new FileInfo(f);
                    scan.Plugins.Add(new ClientPluginFile
                    {
                        Name = name,
                        FullPath = fi.FullName,
                        Enabled = isDll,
                        SizeBytes = fi.Length,
                        Sha256 = ComputeSha256(fi.FullName)
                    });
                }
                scan.PluginsCount = scan.Plugins.Count;
            }

            scan.NgsStub = ReadNgsStub(clientDir);

            string[] coreNames = ["DFO.exe", "Script.pvf", "sk.dat", "dstr.dat", "NGClient64.aes"];
            foreach (var name in coreNames)
            {
                var p = Path.Combine(clientDir, name);
                var exists = File.Exists(p);
                long size = exists ? new FileInfo(p).Length : 0;
                // Avoid hashing 768MB Script.pvf on every UI refresh; hash smaller files directly
                string sha = exists && size <= 32 * 1024 * 1024 ? ComputeSha256(p) : (exists ? "(大文件，点击预检核验)" : "");
                string note = name switch
                {
                    "DFO.exe" => exists ? "主程序（支持 21 字段启动链）" : "未找到 DFO.exe",
                    "Script.pvf" => exists ? "核心数据封包" : "缺失",
                    "NGClient64.aes" => exists ? "NGS 模块（本地需配 ngs_stub.ini）" : "未部署",
                    _ => exists ? "就绪" : "缺失"
                };
                scan.CoreFiles.Add(new ClientCoreFileStatus
                {
                    Name = name,
                    Exists = exists,
                    SizeBytes = size,
                    Sha256 = sha,
                    Note = note
                });
            }
        }
        else
        {
            scan.NgsStub = new NgsStubConfig { Exists = false, FilePath = Path.Combine(clientDir ?? "", "ngs_stub.ini") };
        }

        return scan;
    }

    private static List<ModConflict> ComputeConflicts(ModManifest manifest)
    {
        var map = new Dictionary<string, List<string>>(StringComparer.OrdinalIgnoreCase);
        foreach (var mod in manifest.Mods.Where(m => m.Enabled))
        {
            foreach (var f in mod.Files)
            {
                var key = f.TargetRelPath.Replace('/', '\\').TrimStart('\\');
                if (!map.TryGetValue(key, out var list))
                {
                    list = new List<string>();
                    map[key] = list;
                }
                if (!list.Contains(mod.Name)) list.Add(mod.Name);
            }
        }

        return map.Where(kv => kv.Value.Count > 1)
            .Select(kv => new ModConflict { TargetRelPath = kv.Key, ModNames = kv.Value })
            .OrderBy(c => c.TargetRelPath)
            .ToList();
    }

    public ModEntry ImportMod(string sourcePath, string? name, string category, string? description)
    {
        if (string.IsNullOrWhiteSpace(sourcePath) || (!File.Exists(sourcePath) && !Directory.Exists(sourcePath)))
            throw new FileNotFoundException("待导入的 MOD 文件或目录不存在", sourcePath);

        category = category?.Trim().ToLowerInvariant() switch
        {
            "npk" or "sound" or "plugin" or "patch" => category.Trim().ToLowerInvariant(),
            _ => InferCategory(sourcePath)
        };

        var modId = $"mod_{DateTime.Now:yyyyMMddHHmmss}_{Guid.NewGuid().ToString("N")[..6]}";
        var modDir = Path.Combine(_config.ModRepoDir, modId);
        var filesDir = Path.Combine(modDir, "files");
        Directory.CreateDirectory(filesDir);

        var modName = string.IsNullOrWhiteSpace(name)
            ? Path.GetFileNameWithoutExtension(sourcePath)
            : name.Trim();

        var mappings = new List<ModFileMapping>();
        long totalBytes = 0;

        if (Directory.Exists(sourcePath))
        {
            foreach (var file in Directory.GetFiles(sourcePath, "*", SearchOption.AllDirectories))
            {
                var rel = Path.GetRelativePath(sourcePath, file);
                var destInRepo = Path.Combine(filesDir, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(destInRepo)!);
                File.Copy(file, destInRepo, overwrite: true);
                var targetRel = MapTargetRelativePath(rel, category);
                totalBytes += new FileInfo(destInRepo).Length;
                mappings.Add(new ModFileMapping
                {
                    SourceRelPath = rel.Replace('\\', '/'),
                    TargetRelPath = targetRel.Replace('\\', '/'),
                    ModFileSha256 = ComputeSha256(destInRepo)
                });
            }
        }
        else if (sourcePath.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
        {
            using var archive = ZipFile.OpenRead(sourcePath);
            var fullFilesRoot = Path.GetFullPath(filesDir) + Path.DirectorySeparatorChar;
            foreach (var entry in archive.Entries)
            {
                if (string.IsNullOrEmpty(entry.Name)) continue; // directory entry
                var cleanEntry = entry.FullName.Replace('/', Path.DirectorySeparatorChar).TrimStart(Path.DirectorySeparatorChar);
                var destInRepo = Path.GetFullPath(Path.Combine(filesDir, cleanEntry));
                if (!destInRepo.StartsWith(fullFilesRoot, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidOperationException($"压缩包包含非法路径穿越条目: {entry.FullName}");

                Directory.CreateDirectory(Path.GetDirectoryName(destInRepo)!);
                entry.ExtractToFile(destInRepo, overwrite: true);
                var rel = Path.GetRelativePath(filesDir, destInRepo);
                var targetRel = MapTargetRelativePath(rel, category);
                totalBytes += new FileInfo(destInRepo).Length;
                mappings.Add(new ModFileMapping
                {
                    SourceRelPath = rel.Replace('\\', '/'),
                    TargetRelPath = targetRel.Replace('\\', '/'),
                    ModFileSha256 = ComputeSha256(destInRepo)
                });
            }
        }
        else
        {
            var fileName = Path.GetFileName(sourcePath);
            var destInRepo = Path.Combine(filesDir, fileName);
            File.Copy(sourcePath, destInRepo, overwrite: true);
            var targetRel = MapTargetRelativePath(fileName, category);
            totalBytes = new FileInfo(destInRepo).Length;
            mappings.Add(new ModFileMapping
            {
                SourceRelPath = fileName,
                TargetRelPath = targetRel.Replace('\\', '/'),
                ModFileSha256 = ComputeSha256(destInRepo)
            });
        }

        if (mappings.Count == 0)
        {
            Directory.Delete(modDir, recursive: true);
            throw new InvalidOperationException("未在导入源中发现有效文件");
        }

        var manifest = LoadManifest();
        var nextPriority = manifest.Mods.Count == 0 ? 10 : manifest.Mods.Max(m => m.Priority) + 10;
        var entryItem = new ModEntry
        {
            Id = modId,
            Name = modName,
            Category = category,
            Version = "1.0",
            Description = description?.Trim() ?? "",
            Enabled = false,
            Priority = nextPriority,
            ImportedAt = DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss"),
            TotalBytes = totalBytes,
            StorageDir = modDir,
            Files = mappings
        };
        manifest.Mods.Add(entryItem);
        SaveManifest(manifest);
        return entryItem;
    }

    private static string InferCategory(string path)
    {
        var ext = Path.GetExtension(path).ToLowerInvariant();
        if (ext == ".dll") return "plugin";
        if (ext is ".ogg" or ".mp3" or ".wav") return "sound";
        if (ext is ".pvf" or ".dat" or ".ttf" or ".otf") return "patch";
        return "npk";
    }

    private static string MapTargetRelativePath(string relPath, string category)
    {
        var normalized = relPath.Replace('\\', '/').TrimStart('/');
        string[] knownRoots = ["ImagePacks2/", "SoundPacks/", "Music/", "plugins/", "Fonts/", "Shader/", "Video/"];
        if (knownRoots.Any(r => normalized.StartsWith(r, StringComparison.OrdinalIgnoreCase)))
            return normalized;

        var fileName = Path.GetFileName(normalized);
        var ext = Path.GetExtension(fileName).ToLowerInvariant();
        return category switch
        {
            "npk" => $"ImagePacks2/{fileName}",
            "sound" => ext == ".npk" ? $"SoundPacks/{fileName}" : $"Music/{fileName}",
            "plugin" => $"plugins/{fileName}",
            "patch" => normalized,
            _ => $"ImagePacks2/{fileName}"
        };
    }

    public ModEntry ToggleMod(string clientDir, string modId, bool enable)
    {
        if (string.IsNullOrWhiteSpace(clientDir) || !Directory.Exists(clientDir))
            throw new DirectoryNotFoundException($"客户端目录不存在: {clientDir}");

        var manifest = LoadManifest();
        var mod = manifest.Mods.FirstOrDefault(m => m.Id == modId)
            ?? throw new KeyNotFoundException($"未找到 MOD: {modId}");

        if (mod.Enabled == enable) return mod;

        var clientRootFull = Path.GetFullPath(clientDir) + Path.DirectorySeparatorChar;
        var backupModDir = Path.Combine(_config.ModBackupDir, mod.Id);

        if (enable)
        {
            Directory.CreateDirectory(backupModDir);
            foreach (var f in mod.Files)
            {
                var src = Path.Combine(mod.StorageDir, "files", f.SourceRelPath.Replace('/', Path.DirectorySeparatorChar));
                if (!File.Exists(src))
                    throw new FileNotFoundException($"MOD 源文件缺失: {f.SourceRelPath}", src);

                var dst = Path.GetFullPath(Path.Combine(clientDir, f.TargetRelPath.Replace('/', Path.DirectorySeparatorChar)));
                if (!dst.StartsWith(clientRootFull, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidOperationException($"目标路径越界: {f.TargetRelPath}");

                Directory.CreateDirectory(Path.GetDirectoryName(dst)!);

                if (File.Exists(dst))
                {
                    var backupPath = Path.Combine(backupModDir, f.TargetRelPath.Replace('/', Path.DirectorySeparatorChar));
                    Directory.CreateDirectory(Path.GetDirectoryName(backupPath)!);
                    File.Copy(dst, backupPath, overwrite: true);
                    f.ExistedBefore = true;
                    f.BackupRelPath = Path.GetRelativePath(_config.ModBackupDir, backupPath).Replace('\\', '/');
                    f.OriginalSha256 = ComputeSha256(backupPath);
                }
                else
                {
                    f.ExistedBefore = false;
                    f.BackupRelPath = null;
                    f.OriginalSha256 = null;
                }

                File.Copy(src, dst, overwrite: true);
            }
            mod.Enabled = true;
        }
        else
        {
            foreach (var f in mod.Files)
            {
                var dst = Path.GetFullPath(Path.Combine(clientDir, f.TargetRelPath.Replace('/', Path.DirectorySeparatorChar)));
                if (!dst.StartsWith(clientRootFull, StringComparison.OrdinalIgnoreCase)) continue;

                if (f.ExistedBefore && !string.IsNullOrWhiteSpace(f.BackupRelPath))
                {
                    var backupPath = Path.Combine(_config.ModBackupDir, f.BackupRelPath.Replace('/', Path.DirectorySeparatorChar));
                    if (File.Exists(backupPath))
                    {
                        Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
                        File.Copy(backupPath, dst, overwrite: true);
                    }
                }
                else if (File.Exists(dst))
                {
                    File.Delete(dst);
                }
            }
            mod.Enabled = false;
        }

        SaveManifest(manifest);
        if (string.Equals(mod.Category, "npk", StringComparison.OrdinalIgnoreCase) &&
            File.Exists(Path.Combine(clientDir, "ImagePacks2", "NpkIndex.etc")))
        {
            RebuildNpkIndex(clientDir);
        }
        return mod;
    }

    private static readonly byte[] NpkXorKey = BuildNpkXorKey();

    private static byte[] BuildNpkXorKey()
    {
        var prefix = Encoding.ASCII.GetBytes("puchikon@neople dungeon and fighter ");
        var key = new byte[256];
        Array.Copy(prefix, key, prefix.Length);
        var dnf = Encoding.ASCII.GetBytes("DNF");
        for (int i = prefix.Length; i < 255; i++)
            key[i] = dnf[(i - prefix.Length) % 3];
        key[255] = 0;
        return key;
    }

    public static byte[] DecryptNpkIndexBytes(byte[] data)
    {
        var outBuf = new byte[data.Length];
        for (int i = 0; i < data.Length; i++)
            outBuf[i] = (byte)((((data[i] ^ 0xAA) - i * 7) & 0xFF) ^ 0xAA);
        return outBuf;
    }

    public static byte[] EncryptNpkIndexBytes(byte[] data)
    {
        var outBuf = new byte[data.Length];
        for (int i = 0; i < data.Length; i++)
            outBuf[i] = (byte)((((data[i] ^ 0xAA) + i * 7) & 0xFF) ^ 0xAA);
        return outBuf;
    }

    private static List<(byte[] name, uint offset, uint size)>? ReadNpkEntries(string npkPath)
    {
        using var fs = File.OpenRead(npkPath);
        if (fs.Length < 20) return null;
        using var br = new BinaryReader(fs);
        var sig = br.ReadBytes(16);
        if (!sig.AsSpan().SequenceEqual("NeoplePack_Bill\0"u8)) return null;
        uint count = br.ReadUInt32();
        if (20L + count * 264L > fs.Length) return null;

        var list = new List<(byte[], uint, uint)>((int)Math.Min(count, 4096));
        for (uint i = 0; i < count; i++)
        {
            uint off = br.ReadUInt32();
            uint len = br.ReadUInt32();
            var rawName = br.ReadBytes(256);
            int nul = 256;
            for (int j = 0; j < 256; j++)
            {
                rawName[j] ^= NpkXorKey[j];
                if (rawName[j] == 0) { nul = j; break; }
            }
            var clean = new byte[nul];
            Array.Copy(rawName, clean, nul);
            list.Add((clean, off, len));
        }
        return list;
    }

    public object RebuildNpkIndex(string clientDir)
    {
        var imgDir = Path.Combine(clientDir, "ImagePacks2");
        if (!Directory.Exists(imgDir))
            throw new DirectoryNotFoundException($"未找到 ImagePacks2 目录: {imgDir}");

        var dstPath = Path.Combine(imgDir, "NpkIndex.etc");
        var bakPath = Path.Combine(imgDir, "NpkIndex.etc.bak");

        if (File.Exists(dstPath) && !File.Exists(bakPath))
            File.Copy(dstPath, bakPath, overwrite: false);

        var seedPath = File.Exists(bakPath) ? bakPath : dstPath;
        var orderedNpks = new List<string>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        if (File.Exists(seedPath))
        {
            var raw = File.ReadAllBytes(seedPath);
            if (raw.Length > 8)
            {
                uint compLen = BitConverter.ToUInt32(raw, 4);
                if (8 + compLen <= raw.Length)
                {
                    var enc = new byte[compLen];
                    Array.Copy(raw, 8, enc, 0, (int)compLen);
                    var dec = DecryptNpkIndexBytes(enc);
                    using var msIn = new MemoryStream(dec);
                    using var z = new ZLibStream(msIn, CompressionMode.Decompress);
                    using var plainMs = new MemoryStream();
                    z.CopyTo(plainMs);
                    var plain = plainMs.ToArray();
                    int pos = 0;
                    while (pos + 8 <= plain.Length)
                    {
                        uint cnt = BitConverter.ToUInt32(plain, pos);
                        uint nlen = BitConverter.ToUInt32(plain, pos + 4);
                        pos += 8;
                        if (pos + nlen > plain.Length) break;
                        var rel = Encoding.Latin1.GetString(plain, pos, (int)nlen);
                        pos += (int)nlen;
                        for (uint i = 0; i < cnt && pos + 4 <= plain.Length; i++)
                        {
                            uint ilen = BitConverter.ToUInt32(plain, pos);
                            pos += 4 + (int)ilen + 8;
                        }
                        var fileName = Path.GetFileName(rel.Replace('/', Path.DirectorySeparatorChar));
                        if (!string.IsNullOrEmpty(fileName) && seen.Add(fileName))
                            orderedNpks.Add(fileName);
                    }
                }
            }
        }

        int added = 0;
        foreach (var f in Directory.GetFiles(imgDir, "*.npk", SearchOption.TopDirectoryOnly).OrderBy(Path.GetFileName, StringComparer.OrdinalIgnoreCase))
        {
            var fn = Path.GetFileName(f);
            if (seen.Add(fn))
            {
                orderedNpks.Add(fn);
                added++;
            }
        }

        using var outPlain = new MemoryStream(32 * 1024 * 1024);
        using (var bw = new BinaryWriter(outPlain, Encoding.Latin1, leaveOpen: true))
        {
            int indexed = 0;
            foreach (var fn in orderedNpks)
            {
                var full = Path.Combine(imgDir, fn);
                if (!File.Exists(full)) continue;
                var entries = ReadNpkEntries(full);
                if (entries == null) continue;
                var relBytes = Encoding.Latin1.GetBytes($"imagepacks2/{fn}");
                bw.Write((uint)entries.Count);
                bw.Write((uint)relBytes.Length);
                bw.Write(relBytes);
                foreach (var (name, off, sz) in entries)
                {
                    bw.Write((uint)name.Length);
                    bw.Write(name);
                    bw.Write(off);
                    bw.Write(sz);
                }
                indexed++;
            }

            var plainBytes = outPlain.ToArray();
            using var compMs = new MemoryStream();
            using (var zs = new ZLibStream(compMs, CompressionLevel.Optimal, leaveOpen: true))
            {
                zs.Write(plainBytes, 0, plainBytes.Length);
            }
            var compBytes = compMs.ToArray();
            var encBytes = EncryptNpkIndexBytes(compBytes);

            var tmpPath = dstPath + ".tmp";
            using (var fs = File.Create(tmpPath))
            using (var fbw = new BinaryWriter(fs))
            {
                fbw.Write((uint)plainBytes.Length);
                fbw.Write((uint)encBytes.Length);
                fbw.Write(encBytes);
            }
            File.Move(tmpPath, dstPath, overwrite: true);

            return new
            {
                indexedNpks = indexed,
                addedNpks = added,
                uncompressedBytes = plainBytes.Length,
                compressedBytes = encBytes.Length
            };
        }
    }

    public void DeleteMod(string clientDir, string modId)
    {
        var manifest = LoadManifest();
        var mod = manifest.Mods.FirstOrDefault(m => m.Id == modId)
            ?? throw new KeyNotFoundException($"未找到 MOD: {modId}");

        if (mod.Enabled && Directory.Exists(clientDir))
        {
            ToggleMod(clientDir, modId, false);
            manifest = LoadManifest();
            mod = manifest.Mods.First(m => m.Id == modId);
        }

        manifest.Mods.Remove(mod);
        SaveManifest(manifest);

        if (!string.IsNullOrWhiteSpace(mod.StorageDir) && Directory.Exists(mod.StorageDir))
            Directory.Delete(mod.StorageDir, recursive: true);

        var backupDir = Path.Combine(_config.ModBackupDir, modId);
        if (Directory.Exists(backupDir))
            Directory.Delete(backupDir, recursive: true);
    }

    public void ToggleClientPlugin(string clientDir, string pluginName, bool enable)
    {
        var pluginsDir = Path.Combine(clientDir, "plugins");
        if (!Directory.Exists(pluginsDir)) throw new DirectoryNotFoundException("plugins 目录不存在");

        var currentPath = Path.Combine(pluginsDir, pluginName);
        if (!File.Exists(currentPath)) throw new FileNotFoundException("插件文件不存在", currentPath);

        string targetName;
        if (enable)
        {
            targetName = pluginName.EndsWith(".dll.disabled", StringComparison.OrdinalIgnoreCase)
                ? pluginName[..^".disabled".Length]
                : pluginName;
        }
        else
        {
            targetName = pluginName.EndsWith(".dll", StringComparison.OrdinalIgnoreCase)
                ? pluginName + ".disabled"
                : pluginName;
        }

        var targetPath = Path.Combine(pluginsDir, targetName);
        if (!string.Equals(currentPath, targetPath, StringComparison.OrdinalIgnoreCase))
        {
            File.Move(currentPath, targetPath, overwrite: true);
        }
    }

    public NgsStubConfig ReadNgsStub(string clientDir)
    {
        var iniPath = Path.Combine(clientDir, "ngs_stub.ini");
        var aesPath = Path.Combine(clientDir, "NGClient64.aes");
        var bakPath = Path.Combine(clientDir, "NGClient64.aes.orig.bak");
        var builtStub = Path.Combine(_config.Current.ServerRootDir, "build", "Release", "NGClient64.aes");
        var aesSha = File.Exists(aesPath) ? ComputeSha256(aesPath) : "";
        var stubSha = File.Exists(builtStub) ? ComputeSha256(builtStub) : "";
        var cfg = new NgsStubConfig
        {
            FilePath = iniPath,
            Exists = File.Exists(iniPath),
            NgClientAesExists = File.Exists(aesPath),
            NgClientStubDeployed = !string.IsNullOrEmpty(aesSha) && !string.IsNullOrEmpty(stubSha) && aesSha == stubSha,
            NgClientOrigBackupExists = File.Exists(bakPath),
            NgClientAesSize = File.Exists(aesPath) ? new FileInfo(aesPath).Length : 0,
            NgClientAesSha256 = aesSha
        };

        if (!cfg.Exists) return cfg;

        var raw = File.ReadAllText(iniPath, Encoding.UTF8);
        cfg.RawContent = raw;
        foreach (var rawLine in raw.Split('\n'))
        {
            var line = rawLine.Trim();
            if (string.IsNullOrEmpty(line) || line.StartsWith('#') || line.StartsWith(';') || line.StartsWith('['))
                continue;
            var eq = line.IndexOf('=');
            if (eq <= 0) continue;
            var k = line[..eq].Trim();
            var v = line[(eq + 1)..].Trim();
            switch (k.ToLowerInvariant())
            {
                case "5": cfg.Flag5 = v; break;
                case "net_isolate": cfg.NetIsolate = v == "1"; break;
                case "fast_channel_select": cfg.FastChannelSelect = v == "1"; break;
                case "ime_fix": cfg.ImeFix = v == "1"; break;
                case "high_dpi": cfg.HighDpi = v != "0"; break;
                case "plugins_enabled": cfg.PluginsEnabled = v == "1"; break;
                case "plugins_dir": cfg.PluginsDir = v; break;
            }
        }
        return cfg;
    }

    public NgsStubConfig SaveNgsStub(string clientDir, NgsStubConfig input)
    {
        if (string.IsNullOrWhiteSpace(clientDir) || !Directory.Exists(clientDir))
            throw new DirectoryNotFoundException("客户端目录不存在");

        // Safety guard from Agent.md: key 5 MUST stay 0 to prevent 20+ GB per-frame memory leak
        if (input.Flag5?.Trim() != "0")
            throw new InvalidOperationException("安全护栏拦截：ngs_stub.ini 中 5 必须强制为 0（若为 1 会导致客户端每帧分配图像、内存泄漏至 20+ GB）");

        var iniPath = Path.Combine(clientDir, "ngs_stub.ini");
        if (File.Exists(iniPath))
        {
            var bakPath = Path.Combine(_config.ModBackupDir, $"ngs_stub_{DateTime.Now:yyyyMMdd_HHmmss}.ini.bak");
            File.Copy(iniPath, bakPath, overwrite: true);
        }

        var updates = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["5"] = "0",
            ["net_isolate"] = input.NetIsolate ? "1" : "0",
            ["fast_channel_select"] = input.FastChannelSelect ? "1" : "0",
            ["ime_fix"] = input.ImeFix ? "1" : "0",
            ["high_dpi"] = input.HighDpi ? "1" : "0",
            ["plugins_enabled"] = input.PluginsEnabled ? "1" : "0",
            ["plugins_dir"] = string.IsNullOrWhiteSpace(input.PluginsDir) ? "plugins" : input.PluginsDir.Trim()
        };

        var lines = File.Exists(iniPath)
            ? File.ReadAllLines(iniPath, Encoding.UTF8).ToList()
            : new List<string> { "; DFO 115US ngs_stub.ini (managed by 115US Launcher)" };

        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (int i = 0; i < lines.Count; i++)
        {
            var trimmed = lines[i].Trim();
            if (string.IsNullOrEmpty(trimmed) || trimmed.StartsWith(';') || trimmed.StartsWith('#') || trimmed.StartsWith('['))
                continue;
            var eq = trimmed.IndexOf('=');
            if (eq <= 0) continue;
            var key = trimmed[..eq].Trim();
            if (updates.TryGetValue(key, out var val))
            {
                lines[i] = $"{key}={val}";
                seen.Add(key);
            }
        }

        foreach (var kv in updates)
        {
            if (!seen.Contains(kv.Key)) lines.Add($"{kv.Key}={kv.Value}");
        }

        File.WriteAllLines(iniPath, lines, new UTF8Encoding(false));
        return ReadNgsStub(clientDir);
    }

    public NgsStubConfig DeployNgsStub115(string clientDir)
    {
        if (string.IsNullOrWhiteSpace(clientDir) || !Directory.Exists(clientDir))
            throw new DirectoryNotFoundException("客户端目录不存在");

        var builtStub = Path.Combine(_config.Current.ServerRootDir, "build", "Release", "NGClient64.aes");
        if (!File.Exists(builtStub))
            throw new FileNotFoundException("未找到已编译的 115US NGS 桩，请先在服务控制台点击「编译 C++ Release」", builtStub);

        var targetAes = Path.Combine(clientDir, "NGClient64.aes");
        var origBak = Path.Combine(clientDir, "NGClient64.aes.orig.bak");
        var builtSha = ComputeSha256(builtStub);

        // Copy-first: preserve original Nexon NGClient64.aes before first replacement
        if (File.Exists(targetAes) && !File.Exists(origBak))
        {
            var currentSha = ComputeSha256(targetAes);
            if (!string.Equals(currentSha, builtSha, StringComparison.OrdinalIgnoreCase))
            {
                File.Copy(targetAes, origBak, overwrite: false);
            }
        }

        File.Copy(builtStub, targetAes, overwrite: true);

        // Ensure safe ngs_stub.ini with 5=0 exists
        var existing = ReadNgsStub(clientDir);
        if (!existing.Exists || existing.Flag5 != "0")
        {
            SaveNgsStub(clientDir, new NgsStubConfig
            {
                Flag5 = "0",
                NetIsolate = true,
                FastChannelSelect = true,
                ImeFix = true,
                HighDpi = true,
                PluginsEnabled = true,
                PluginsDir = "plugins"
            });
        }

        return ReadNgsStub(clientDir);
    }

    public NgsStubConfig RestoreOriginalNgs(string clientDir)
    {
        var targetAes = Path.Combine(clientDir, "NGClient64.aes");
        var origBak = Path.Combine(clientDir, "NGClient64.aes.orig.bak");
        if (!File.Exists(origBak))
            throw new FileNotFoundException("未找到原版备份 NGClient64.aes.orig.bak", origBak);

        File.Copy(origBak, targetAes, overwrite: true);
        return ReadNgsStub(clientDir);
    }
}
