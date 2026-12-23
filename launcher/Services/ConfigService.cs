using System.Text.Json;
using DFO115USLauncher.Models;

namespace DFO115USLauncher.Services;

public sealed class ConfigService
{
    public string DataDir { get; }
    public string ConfigPath { get; }
    public string DbBackupDir { get; }
    public string ModRepoDir { get; }
    public string ModBackupDir { get; }

    public LauncherConfig Current { get; private set; }

    public ConfigService(string? customDataDir = null)
    {
        var baseDir = customDataDir ?? Path.Combine(AppContext.BaseDirectory, "data");
        DataDir = baseDir;
        ConfigPath = Path.Combine(DataDir, "launcher_config.json");
        DbBackupDir = Path.Combine(DataDir, "db_backups");
        ModRepoDir = Path.Combine(DataDir, "mods");
        ModBackupDir = Path.Combine(DataDir, "mod_backups");

        Directory.CreateDirectory(DataDir);
        Directory.CreateDirectory(DbBackupDir);
        Directory.CreateDirectory(ModRepoDir);
        Directory.CreateDirectory(ModBackupDir);

        Current = LoadOrDefault();
    }

    private LauncherConfig LoadOrDefault()
    {
        LauncherConfig cfg;
        if (File.Exists(ConfigPath))
        {
            try
            {
                var json = File.ReadAllText(ConfigPath);
                cfg = JsonSerializer.Deserialize<LauncherConfig>(json, JsonDefaults.Options) ?? new LauncherConfig();
            }
            catch
            {
                cfg = new LauncherConfig();
            }
        }
        else
        {
            cfg = new LauncherConfig();
        }

        AutoResolvePaths(cfg);
        Save(cfg);
        return cfg;
    }

    public string GetHostWorkingDbPath()
        => string.IsNullOrWhiteSpace(Current.ServerRootDir)
            ? ""
            : Path.GetFullPath(Path.Combine(Current.ServerRootDir, "runtime", "native", "local-host.sqlite"));

    public string GetProtectedSeedDbPath()
        => string.IsNullOrWhiteSpace(Current.ServerRootDir)
            ? ""
            : Path.GetFullPath(Path.Combine(Current.ServerRootDir, "runtime", "native", "native-lab.sqlite"));

    public bool IsProtectedSeedSnapshot(string? path)
    {
        if (string.IsNullOrWhiteSpace(path)) return false;
        var seed = GetProtectedSeedDbPath();
        if (string.IsNullOrWhiteSpace(seed)) return false;
        try
        {
            return string.Equals(Path.GetFullPath(path), seed, StringComparison.OrdinalIgnoreCase);
        }
        catch { return false; }
    }

    private void AutoResolvePaths(LauncherConfig cfg)
    {
        if (string.IsNullOrWhiteSpace(cfg.ServerRootDir) || !Directory.Exists(cfg.ServerRootDir))
        {
            var probe = new DirectoryInfo(AppContext.BaseDirectory);
            for (int i = 0; i < 6 && probe != null; i++)
            {
                if (File.Exists(Path.Combine(probe.FullName, "CMakeLists.txt")) &&
                    File.Exists(Path.Combine(probe.FullName, "Start-115US.ps1")))
                {
                    cfg.ServerRootDir = probe.FullName;
                    break;
                }
                probe = probe.Parent;
            }
        }

        if (string.IsNullOrWhiteSpace(cfg.ClientDir) || !Directory.Exists(cfg.ClientDir))
        {
            string[] candidates =
            [
                @"D:\DNF\client\115US\DFO115US",
                @"D:\DNF\client\115US\DFO261006.zip",
                Path.Combine(cfg.ServerRootDir, "client")
            ];
            foreach (var c in candidates)
            {
                if (File.Exists(Path.Combine(c, "DFO.exe")))
                {
                    cfg.ClientDir = c;
                    break;
                }
            }
        }

        if (!string.IsNullOrWhiteSpace(cfg.ServerRootDir) && Directory.Exists(cfg.ServerRootDir))
        {
            var nativeDir = Path.Combine(cfg.ServerRootDir, "runtime", "native");
            var hostDb = Path.Combine(nativeDir, "local-host.sqlite");
            var seedDb = Path.Combine(nativeDir, "native-lab.sqlite");
            var httpDb = Path.Combine(cfg.ServerRootDir, "runtime", "dfo115us.sqlite");

            if (!File.Exists(hostDb) && File.Exists(seedDb))
            {
                try
                {
                    Directory.CreateDirectory(nativeDir);
                    File.Copy(seedDb, hostDb, overwrite: false);
                }
                catch { }
            }

            bool pointsToSeed = false;
            if (!string.IsNullOrWhiteSpace(cfg.ActiveDbPath) && File.Exists(seedDb))
            {
                try
                {
                    pointsToSeed = string.Equals(
                        Path.GetFullPath(cfg.ActiveDbPath),
                        Path.GetFullPath(seedDb),
                        StringComparison.OrdinalIgnoreCase);
                }
                catch { }
            }

            if (string.IsNullOrWhiteSpace(cfg.ActiveDbPath) || !File.Exists(cfg.ActiveDbPath) || pointsToSeed)
            {
                if (File.Exists(hostDb)) cfg.ActiveDbPath = hostDb;
                else if (File.Exists(httpDb)) cfg.ActiveDbPath = httpDb;
                else if (File.Exists(seedDb)) cfg.ActiveDbPath = seedDb;
            }
        }

        if (!string.IsNullOrWhiteSpace(cfg.ActiveDbPath))
        {
            try { cfg.ActiveDbPath = Path.GetFullPath(cfg.ActiveDbPath); } catch { }
        }

        cfg.LaunchArgs ??= new LaunchArgsConfig();
        if (cfg.LaunchArgs.UserId == "LAB115_ACCOUNT" && cfg.LaunchArgs.UserPassword == "LAB_INVALID_AUTH")
        {
            cfg.LaunchArgs.UserPassword = "Lab115-Only-Test-9";
        }
    }

    public LauncherConfig Save(LauncherConfig config)
    {
        config.LaunchArgs ??= new LaunchArgsConfig();
        if (!string.IsNullOrWhiteSpace(config.ActiveDbPath))
        {
            try { config.ActiveDbPath = Path.GetFullPath(config.ActiveDbPath); } catch { }
        }
        Current = config;
        var json = JsonSerializer.Serialize(config, JsonDefaults.Options);
        File.WriteAllText(ConfigPath, json);
        return Current;
    }

    public List<DbCandidate> DiscoverDatabases()
    {
        var list = new List<DbCandidate>();
        var root = Current.ServerRootDir;
        if (!Directory.Exists(root)) return list;

        void TryAdd(string path, string label, string category, bool protectedSnapshot)
        {
            if (!File.Exists(path)) return;
            if (list.Any(x => string.Equals(x.Path, path, StringComparison.OrdinalIgnoreCase))) return;
            var fi = new FileInfo(path);
            list.Add(new DbCandidate
            {
                Label = label,
                Path = fi.FullName,
                Category = category,
                SizeBytes = fi.Length,
                LastModified = fi.LastWriteTime.ToString("yyyy-MM-dd HH:mm:ss"),
                IsProtectedSnapshot = protectedSnapshot
            });
        }

        TryAdd(Path.Combine(root, "runtime", "native", "local-host.sqlite"),
            "宿主机直连工作库 (runtime/native/local-host.sqlite)", "native", false);
        TryAdd(Path.Combine(root, "runtime", "native", "native-lab.sqlite"),
            "原生稳定快照 (runtime/native/native-lab.sqlite)", "native", true);
        TryAdd(Path.Combine(root, "runtime", "dfo115us.sqlite"),
            "HTTP 开发核心库 (runtime/dfo115us.sqlite)", "http", false);

        var isolationDir = Path.Combine(root, "build", "115us-isolation");
        if (Directory.Exists(isolationDir))
        {
            try
            {
                foreach (var dir in Directory.GetDirectories(isolationDir, "firstflight-*")
                    .OrderByDescending(Directory.GetLastWriteTimeUtc)
                    .Take(6))
                {
                    var evDir = Path.Combine(dir, "guest-evidence");
                    if (!Directory.Exists(evDir)) continue;
                    foreach (var dbFile in Directory.GetFiles(evDir, "*.sqlite"))
                    {
                        var folderTag = Path.GetFileName(dir);
                        if (folderTag.Length > 20) folderTag = folderTag[..20];
                        TryAdd(dbFile, $"沙箱运行库 ({folderTag}/{Path.GetFileName(dbFile)})", "sandbox", false);
                    }
                }
            }
            catch { }
        }

        var nativeBackups = Path.Combine(root, "runtime", "native", "backups");
        if (Directory.Exists(nativeBackups))
        {
            foreach (var f in Directory.GetFiles(nativeBackups, "*.sqlite")
                .OrderByDescending(File.GetLastWriteTimeUtc)
                .Take(8))
            {
                TryAdd(f, $"官方归档备份 ({Path.GetFileName(f)})", "archive", true);
            }
        }

        if (!string.IsNullOrWhiteSpace(Current.ActiveDbPath) && File.Exists(Current.ActiveDbPath))
        {
            TryAdd(Current.ActiveDbPath, $"当前选中 ({Path.GetFileName(Current.ActiveDbPath)})", "custom", false);
        }

        return list;
    }
}
