using System.Diagnostics;
using System.Net.Http;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using DFO115USLauncher.Models;

namespace DFO115USLauncher.Services;

public sealed class RuntimeService
{
    private readonly ConfigService _config;
    private readonly ModManagerService _mods;
    private readonly HttpClient _http;
    private readonly object _lifecycleLock = new();
    private readonly SemaphoreSlim _gmSyncLock = new(1, 1);
    private static long _gmSyncSeq = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
    private Process? _httpCoreProcess;
    private Process? _nativeServiceProcess;
    private Process? _dfoProcess;
    private bool _dfoObservedRunning;
    private string _activeNativeDbPath = "";

    public event Action<string, string>? LogEmitted;
    public event Action<bool>? GameExited;
    public event Action<string>? ActiveDbSynced;

    public RuntimeService(ConfigService config, ModManagerService mods)
    {
        _config = config;
        _mods = mods;
        _http = new HttpClient(new HttpClientHandler { UseProxy = false })
        {
            Timeout = TimeSpan.FromSeconds(3)
        };
    }

    private void EmitLog(string source, string message)
    {
        LogEmitted?.Invoke(source, $"[{DateTime.Now:HH:mm:ss}] [{source}] {message}");
    }

    /// <summary>
    /// Exact 21-field '?'-delimited launch argument builder matching src/native_launch_schema.hpp.
    /// </summary>
    public static string BuildLaunchArguments(LaunchArgsConfig args, string graphicsApi)
    {
        if (args.ChannelServerPort is <= 0 or > 65535)
            throw new ArgumentException("频道端口必须在 1..65535 之间");

        string[] fields =
        [
            args.AppUniqueId,
            args.ChannelServerIp,
            args.ChannelServerPort.ToString(),
            args.UserId,
            args.UserPassword,
            args.ScreenMode,
            args.SiteType,
            args.UserAge,
            args.UserSex,
            args.IsUseMouseSecurity,
            args.BuildInfo,
            "0", "0", "0", "0", "0", "0",
            args.ServiceId,
            args.ChannelingCode,
            args.VarArg1,
            args.VarArg2
        ];

        char[] illegal = ['?', '"', '\r', '\n', '\t', ' '];
        for (int i = 0; i < fields.Length; i++)
        {
            if (string.IsNullOrEmpty(fields[i]) || fields[i].IndexOfAny(illegal) >= 0)
                throw new ArgumentException($"启动参数第 {i} 字段非法（不能为空或含 ?/空白/引号）: {fields[i]}");
        }

        var joined = string.Join('?', fields);
        if (string.Equals(graphicsApi, "dx9", StringComparison.OrdinalIgnoreCase))
            joined += " --graphics-api=dx9";
        return joined;
    }

    public string GetCommandPreview()
    {
        var cfg = _config.Current;
        try
        {
            return cfg.LaunchMode switch
            {
                "sandbox_replay" => $"powershell -ExecutionPolicy Bypass -File \"{Path.Combine(cfg.ServerRootDir, "Start-115US-Replay.ps1")}\" -LaunchClient",
                "sandbox_resident" => $"powershell -ExecutionPolicy Bypass -File \"{Path.Combine(cfg.ServerRootDir, "New-115US-NativeSandboxConfig.ps1")}\" -Resident",
                "http_core" => $"\"{Path.Combine(cfg.ServerRootDir, "build", "Release", "dfo115us.exe")}\" --runtime \"{Path.Combine(cfg.ServerRootDir, "runtime")}\" --port {cfg.HttpPort}",
                _ => $"\"{Path.Combine(cfg.ClientDir, "DFO.exe")}\" {BuildLaunchArguments(cfg.LaunchArgs, cfg.GraphicsApi)}"
            };
        }
        catch (Exception ex)
        {
            return $"[参数错误] {ex.Message}";
        }
    }

    public static bool IsLoopbackPortOpen(int port)
    {
        try
        {
            var props = IPGlobalProperties.GetIPGlobalProperties();
            return props.GetActiveTcpListeners().Any(ep => ep.Port == port);
        }
        catch
        {
            return false;
        }
    }

    public async Task<ServiceStatusSnapshot> GetStatusAsync()
    {
        var cfg = _config.Current;
        var snap = new ServiceStatusSnapshot
        {
            HttpPort = cfg.HttpPort,
            Port31155Open = IsLoopbackPortOpen(31155),
            Port31156Open = IsLoopbackPortOpen(31156),
            Port31165Open = IsLoopbackPortOpen(31165),
            Port31166Open = IsLoopbackPortOpen(31166),
            LaunchCommandPreview = GetCommandPreview()
        };

        var dfoProcs = Process.GetProcessesByName("DFO");
        bool externalClientExited = false;
        if (dfoProcs.Length > 0)
        {
            snap.DfoProcessRunning = true;
            snap.DfoPid = dfoProcs[0].Id;
            lock (_lifecycleLock) { _dfoObservedRunning = true; }
        }
        else
        {
            lock (_lifecycleLock)
            {
                if (_dfoObservedRunning && _dfoProcess == null)
                {
                    _dfoObservedRunning = false;
                    externalClientExited = true;
                }
            }
        }
        if (externalClientExited)
        {
            _ = Task.Run(() => HandleClientExited());
        }

        var coreProcs = Process.GetProcessesByName("dfo115us");
        if (coreProcs.Length > 0)
        {
            snap.HttpCoreRunning = true;
            snap.HttpCorePid = coreProcs[0].Id;
        }

        var nativeProcs = Process.GetProcessesByName("dfo115_native_service");
        if (nativeProcs.Length > 0)
        {
            snap.NativeServiceRunning = true;
            snap.NativeServicePid = nativeProcs[0].Id;
        }
        else if (snap.Port31155Open && snap.Port31156Open)
        {
            snap.NativeServiceRunning = true;
        }

        if (snap.NativeServiceRunning)
        {
            if (!string.IsNullOrWhiteSpace(_activeNativeDbPath))
            {
                snap.LiveNativeDbPath = _activeNativeDbPath;
            }
            else
            {
                var hostDb = _config.GetHostWorkingDbPath();
                if (!string.IsNullOrWhiteSpace(hostDb) && File.Exists(hostDb))
                    snap.LiveNativeDbPath = hostDb;
            }
        }

        try
        {
            using var resp = await _http.GetAsync($"http://127.0.0.1:{cfg.HttpPort}/health");
            if (resp.IsSuccessStatusCode)
            {
                snap.HttpCoreRunning = true;
                snap.HttpHealthJson = await resp.Content.ReadAsStringAsync();
            }
        }
        catch { }

        snap.Sandboxes = await QuerySandboxesAsync();
        snap.Preflight = RunPreflightChecks(snap);
        return snap;
    }

    public async Task<List<SandboxInstanceInfo>> QuerySandboxesAsync()
    {
        var list = new List<SandboxInstanceInfo>();
        try
        {
            var psi = new ProcessStartInfo("wsb.exe", "list --raw")
            {
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                UseShellExecute = false,
                CreateNoWindow = true,
                StandardOutputEncoding = Encoding.UTF8
            };
            using var p = Process.Start(psi);
            if (p == null) return list;
            var stdout = await p.StandardOutput.ReadToEndAsync();
            await p.WaitForExitAsync();
            if (p.ExitCode != 0 || string.IsNullOrWhiteSpace(stdout)) return list;

            using var doc = JsonDocument.Parse(stdout);
            if (doc.RootElement.TryGetProperty("WindowsSandboxEnvironments", out var envs) && envs.ValueKind == JsonValueKind.Array)
            {
                foreach (var item in envs.EnumerateArray())
                {
                    list.Add(new SandboxInstanceInfo
                    {
                        Id = item.TryGetProperty("Id", out var id) ? id.GetString() ?? "" : "",
                        Status = item.TryGetProperty("Status", out var st) ? st.ToString() : "Running",
                        Created = item.TryGetProperty("CreatedAt", out var cr) ? cr.ToString() : ""
                    });
                }
            }
        }
        catch { }
        return list;
    }

    public List<PreflightItem> RunPreflightChecks(ServiceStatusSnapshot? status = null)
    {
        var cfg = _config.Current;
        var items = new List<PreflightItem>();

        var dfoExe = Path.Combine(cfg.ClientDir, "DFO.exe");
        var pvf = Path.Combine(cfg.ClientDir, "Script.pvf");
        var sk = Path.Combine(cfg.ClientDir, "sk.dat");
        items.Add(new PreflightItem
        {
            Key = "client",
            Title = "115US 客户端核心文件",
            Status = File.Exists(dfoExe) && File.Exists(pvf) && File.Exists(sk) ? "ok" : "fail",
            Detail = File.Exists(dfoExe)
                ? $"DFO.exe / Script.pvf / sk.dat 存在 ({cfg.ClientDir})"
                : $"未在 {cfg.ClientDir} 找到完整客户端"
        });

        var ngs = _mods.ReadNgsStub(cfg.ClientDir);
        string ngsStatus = ngs.Exists && ngs.Flag5 != "0" ? "fail" : (ngs.NgClientStubDeployed && ngs.Exists ? "ok" : "warn");
        string ngsDetail = ngs.Exists && ngs.Flag5 != "0"
            ? "危险：ngs_stub.ini 中 5!=0，会导致 20+GB 内存泄漏！请立即修正为 0"
            : (ngs.NgClientStubDeployed && ngs.Exists
                ? $"115US NGS 桩已部署，ngs_stub.ini 5=0 安全锁定，plugins={(ngs.PluginsEnabled ? 1 : 0)}"
                : "当前为原版 Nexon NGClient64.aes（直连宿主机可能触发黑盾 0xC0000005），建议在 MOD 模块一键部署 115US NGS 桩");
        items.Add(new PreflightItem
        {
            Key = "ngs_stub",
            Title = "NGS 桩部署与 5=0 护栏",
            Status = ngsStatus,
            Detail = ngsDetail
        });

        var httpExe = Path.Combine(cfg.ServerRootDir, "build", "Release", "dfo115us.exe");
        var nativeExe = Path.Combine(cfg.ServerRootDir, "build", "Release", "dfo115_native_service.exe");
        items.Add(new PreflightItem
        {
            Key = "server_bins",
            Title = "C++20 服务端编译产物",
            Status = File.Exists(httpExe) && File.Exists(nativeExe) ? "ok" : "warn",
            Detail = File.Exists(httpExe) && File.Exists(nativeExe)
                ? "dfo115us.exe 与 dfo115_native_service.exe 均已编译"
                : "缺少部分 Release 二进制，可在服务控制台点击「编译 C++ 服务端」"
        });

        var dbExists = !string.IsNullOrWhiteSpace(cfg.ActiveDbPath) && File.Exists(cfg.ActiveDbPath);
        items.Add(new PreflightItem
        {
            Key = "sqlite",
            Title = "活动 SQLite 存档数据库",
            Status = dbExists ? "ok" : "warn",
            Detail = dbExists ? cfg.ActiveDbPath : "未选定有效 SQLite 数据库"
        });

        var httpRunning = status?.HttpCoreRunning ?? IsLoopbackPortOpen(cfg.HttpPort);
        items.Add(new PreflightItem
        {
            Key = "http_core",
            Title = $"HTTP 开发核心 (127.0.0.1:{cfg.HttpPort})",
            Status = httpRunning ? "ok" : "warn",
            Detail = httpRunning ? "在线运行中" : "未启动（可在大厅或服务控制台一键启动）"
        });

        return items;
    }

    public async Task<string> LaunchGameAsync()
    {
        var cfg = _config.Current;

        if (cfg.LaunchMode == "http_core")
        {
            return StartHttpCore();
        }

        if (cfg.LaunchMode == "sandbox_replay")
        {
            var script = Path.Combine(cfg.ServerRootDir, "Start-115US-Replay.ps1");
            if (!File.Exists(script)) throw new FileNotFoundException("未找到 Start-115US-Replay.ps1", script);
            EmitLog("SANDBOX", "正在启动 Windows Sandbox 隔离回放 (Start-115US-Replay.ps1 -LaunchClient)...");
            return await RunPowerShellScriptAsync(script, "-LaunchClient", cfg.ServerRootDir);
        }

        if (cfg.LaunchMode == "sandbox_resident")
        {
            var script = Path.Combine(cfg.ServerRootDir, "New-115US-NativeSandboxConfig.ps1");
            if (!File.Exists(script)) throw new FileNotFoundException("未找到 New-115US-NativeSandboxConfig.ps1", script);
            EmitLog("SANDBOX", "正在生成常驻原生隔离沙箱配置 (New-115US-NativeSandboxConfig.ps1 -Resident)...");
            return await RunPowerShellScriptAsync(script, "-Resident", cfg.ServerRootDir);
        }

        // Direct launch of 115US DFO.exe with exact 21-field arguments
        var dfoExe = Path.Combine(cfg.ClientDir, "DFO.exe");
        if (!File.Exists(dfoExe))
            throw new FileNotFoundException($"未找到客户端主程序: {dfoExe}");

        // Guard against existing DFO.exe holding the global NeopleDFOClient single-instance mutex
        var runningDfo = Process.GetProcessesByName("DFO");
        if (runningDfo.Length > 0)
        {
            var pids = string.Join(", ", runningDfo.Select(p => p.Id));
            throw new InvalidOperationException($"检测到已有 DFO.exe 进程正在运行 (PID: {pids})，因 NeopleDFOClient 单开互斥锁限制，请先关闭已打开的游戏客户端后再启动 115US。");
        }

        // Enforce 5=0 safety check before launching if ngs_stub.ini exists
        var ngs = _mods.ReadNgsStub(cfg.ClientDir);
        if (ngs.Exists && ngs.Flag5 != "0")
            throw new InvalidOperationException("启动中止：ngs_stub.ini 中 5!=0，请先在 MOD 模块中将 5 设为 0 再启动游戏");

        // Auto-deploy 115US clean NGS stub if original BlackCipher is still in DFO115US (with Copy-first backup)
        if (!ngs.NgClientStubDeployed && File.Exists(Path.Combine(cfg.ServerRootDir, "build", "Release", "NGClient64.aes")))
        {
            EmitLog("NGS", "检测到客户端仍为原版 Nexon NGClient64.aes，正在自动备份原文件并部署 115US NGS 桩（5=0）...");
            _mods.DeployNgsStub115(cfg.ClientDir);
            EmitLog("NGS", "115US NGS 桩与 ngs_stub.ini 已就绪（原版已备份为 NGClient64.aes.orig.bak）");
        }

        // Auto-start native loopback service if connecting to local loopback and port is not yet listening
        if ((cfg.LaunchArgs.ChannelServerIp == "127.0.0.1" || cfg.LaunchArgs.ChannelServerIp == "127.0.0.2") &&
            !IsLoopbackPortOpen(cfg.LaunchArgs.ChannelServerPort))
        {
            EmitLog("NATIVE", $"检测到本地频道端口 {cfg.LaunchArgs.ChannelServerPort} 未监听，正在自动拉起 115US 原生回环服务...");
            StartNativeLoopback();
            var deadline = DateTime.UtcNow.AddSeconds(5);
            while (DateTime.UtcNow < deadline && !IsLoopbackPortOpen(cfg.LaunchArgs.ChannelServerPort))
            {
                await Task.Delay(150);
            }
            if (!IsLoopbackPortOpen(cfg.LaunchArgs.ChannelServerPort))
                throw new InvalidOperationException($"115US 原生服务未能监听端口 {cfg.LaunchArgs.ChannelServerPort}，请检查服务控制台日志");
        }

        if (ngs.HighDpi)
        {
            EnsureHighDpiCompat(dfoExe);
        }

        var argStr = BuildLaunchArguments(cfg.LaunchArgs, cfg.GraphicsApi);
        var psi = new ProcessStartInfo
        {
            FileName = dfoExe,
            Arguments = argStr,
            WorkingDirectory = cfg.ClientDir,
            UseShellExecute = false
        };

        var proc = Process.Start(psi) ?? throw new InvalidOperationException("无法启动 DFO.exe 进程");
        lock (_lifecycleLock)
        {
            _dfoProcess = proc;
            _dfoObservedRunning = true;
        }
        proc.EnableRaisingEvents = true;
        proc.Exited += (_, _) =>
        {
            int? exitCode = null;
            try { exitCode = proc.ExitCode; } catch { }
            _ = Task.Run(() => HandleClientExited(proc.Id, exitCode));
        };

        EmitLog("CLIENT", $"已启动 DFO.exe (PID {proc.Id})，渲染模式={cfg.GraphicsApi.ToUpperInvariant()}，频道={cfg.LaunchArgs.ChannelServerIp}:{cfg.LaunchArgs.ChannelServerPort}");
        return $"已启动 DFO.exe (PID {proc.Id})，原生服务 {cfg.LaunchArgs.ChannelServerPort}/31156 在线";
    }

    public bool HandleClientExited(int? pid = null, int? exitCode = null)
    {
        lock (_lifecycleLock)
        {
            _dfoProcess = null;
            _dfoObservedRunning = false;
        }

        if (pid.HasValue)
        {
            var codeText = exitCode.HasValue
                ? $"，退出码 {exitCode.Value} (0x{unchecked((uint)exitCode.Value):X8})"
                : "";
            EmitLog("CLIENT", $"DFO.exe (PID {pid.Value}) 已退出{codeText}");
        }
        else
        {
            EmitLog("CLIENT", "检测到 DFO.exe 进程已退出");
        }

        bool stoppedServer = false;
        if (_config.Current.AutoStopServerOnGameExit)
        {
            StopAllLocalServers("游戏客户端已退出");
            stoppedServer = true;
        }

        GameExited?.Invoke(stoppedServer);
        return stoppedServer;
    }

    public (int NativeStopped, int HttpStopped) StopAllLocalServers(string reason = "客户端退出")
    {
        EmitLog("SYSTEM", $"{reason}，正在自动停止本地服务端...");
        int nativeStopped = StopNativeLoopbackInternal();
        int httpStopped = StopHttpCoreInternal();
        EmitLog("SYSTEM", $"自动停止完成：原生服务 {nativeStopped} 个，HTTP 核心 {httpStopped} 个");
        return (nativeStopped, httpStopped);
    }

    public string StartNativeLoopback()
    {
        var cfg = _config.Current;
        var dirPort = cfg.LaunchArgs.ChannelServerPort > 0 ? cfg.LaunchArgs.ChannelServerPort : 31155;
        var gamePort = dirPort == 31165 ? 31166 : 31156;

        if (IsLoopbackPortOpen(dirPort) && IsLoopbackPortOpen(gamePort))
        {
            EmitLog("NATIVE", $"原生回环服务已在 {dirPort}/{gamePort} 监听");
            return $"原生回环服务已在 {dirPort}/{gamePort} 运行";
        }

        var exe = Path.Combine(cfg.ServerRootDir, "build", "Release", "dfo115_native_service.exe");
        if (!File.Exists(exe))
            throw new FileNotFoundException($"未找到 dfo115_native_service.exe，请先点击「编译 C++ Release」: {exe}");

        var scriptPath = Path.Combine(cfg.ServerRootDir, "evidence", "channel-local-multi.txt");
        if (!File.Exists(scriptPath))
            scriptPath = Path.Combine(cfg.ServerRootDir, "evidence", "channel-lab-script-type22-tail.txt");
        if (!File.Exists(scriptPath))
            throw new FileNotFoundException($"未找到频道脚本文本: {scriptPath}");

        // Always operate on a dedicated host working copy; never mutate runtime/native/native-lab.sqlite snapshot
        var nativeDir = Path.Combine(cfg.ServerRootDir, "runtime", "native");
        Directory.CreateDirectory(nativeDir);
        var hostDb = Path.Combine(nativeDir, "local-host.sqlite");
        var seedDb = Path.Combine(nativeDir, "native-lab.sqlite");
        if (!File.Exists(hostDb))
        {
            if (!File.Exists(seedDb)) throw new FileNotFoundException("未找到种子存档 runtime/native/native-lab.sqlite", seedDb);
            File.Copy(seedDb, hostDb, overwrite: false);
            EmitLog("NATIVE", $"已基于稳定快照创建宿主机工作库: {hostDb}");
        }

        var dbToUse = Path.GetFullPath(hostDb);
        if (!string.IsNullOrWhiteSpace(cfg.ActiveDbPath) && File.Exists(cfg.ActiveDbPath) &&
            !_config.IsProtectedSeedSnapshot(cfg.ActiveDbPath) &&
            !cfg.ActiveDbPath.Contains("\\backups\\", StringComparison.OrdinalIgnoreCase))
        {
            dbToUse = Path.GetFullPath(cfg.ActiveDbPath);
        }

        _activeNativeDbPath = dbToUse;
        if (!string.Equals(cfg.ActiveDbPath, dbToUse, StringComparison.OrdinalIgnoreCase))
        {
            cfg.ActiveDbPath = dbToUse;
            _config.Save(cfg);
            ActiveDbSynced?.Invoke(dbToUse);
        }

        var journal = Path.Combine(nativeDir, "native-local.jsonl");
        var stopFlag = Path.Combine(nativeDir, "stop-local-native.flag");
        if (File.Exists(stopFlag)) File.Delete(stopFlag);

        var psi = new ProcessStartInfo
        {
            FileName = exe,
            Arguments = $"--local-loopback \"{dbToUse}\" \"{scriptPath}\" \"{journal}\" {dirPort} {gamePort}",
            WorkingDirectory = cfg.ServerRootDir,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            UseShellExecute = false,
            CreateNoWindow = true,
            StandardOutputEncoding = Encoding.UTF8,
            StandardErrorEncoding = Encoding.UTF8
        };

        var proc = Process.Start(psi) ?? throw new InvalidOperationException("启动 dfo115_native_service.exe 失败");
        _nativeServiceProcess = proc;
        proc.OutputDataReceived += (_, e) => { if (!string.IsNullOrEmpty(e.Data)) EmitLog("NATIVE", e.Data); };
        proc.ErrorDataReceived += (_, e) => { if (!string.IsNullOrEmpty(e.Data)) EmitLog("NATIVE-ERR", e.Data); };
        proc.BeginOutputReadLine();
        proc.BeginErrorReadLine();

        EmitLog("NATIVE", $"dfo115_native_service.exe 已启动 (PID {proc.Id}) -> 127.0.0.1:{dirPort} / 127.0.0.2:{gamePort} (库: {Path.GetFileName(dbToUse)})");
        return $"原生回环服务已启动 (PID {proc.Id}, 端口 {dirPort}/{gamePort})";
    }

    public string StopNativeLoopback()
    {
        int stopped = StopNativeLoopbackInternal();
        return stopped > 0 ? $"已停止 {stopped} 个原生服务实例" : "原生服务当前未运行";
    }

    private int StopNativeLoopbackInternal()
    {
        var nativeDir = Path.Combine(_config.Current.ServerRootDir, "runtime", "native");
        var stopFlag = Path.Combine(nativeDir, "stop-local-native.flag");
        try { Directory.CreateDirectory(nativeDir); File.WriteAllText(stopFlag, "stop"); } catch { }

        int stopped = 0;
        Process? tracked;
        lock (_lifecycleLock)
        {
            tracked = _nativeServiceProcess;
            _nativeServiceProcess = null;
        }
        if (tracked is { HasExited: false })
        {
            try
            {
                if (!tracked.WaitForExit(1500))
                    tracked.Kill(entireProcessTree: true);
                stopped++;
            }
            catch { }
        }

        var expectedExe = Path.GetFullPath(Path.Combine(_config.Current.ServerRootDir, "build", "Release", "dfo115_native_service.exe"));
        foreach (var p in Process.GetProcessesByName("dfo115_native_service"))
        {
            try
            {
                if (string.Equals(p.MainModule?.FileName, expectedExe, StringComparison.OrdinalIgnoreCase))
                {
                    if (!p.WaitForExit(1000)) p.Kill(entireProcessTree: true);
                    stopped++;
                }
            }
            catch { }
        }

        try { if (File.Exists(stopFlag)) File.Delete(stopFlag); } catch { }
        EmitLog("NATIVE", stopped > 0 ? $"已停止 {stopped} 个原生回环服务实例" : "未发现运行中的原生回环服务");
        return stopped;
    }

    public async Task<LiveGmSyncResult> SyncLiveGmAsync(string editedDbPath, long roleId, string scope, CancellationToken ct = default)
    {
        bool nativeOnline = Process.GetProcessesByName("dfo115_native_service").Length > 0 ||
                            (IsLoopbackPortOpen(31155) && IsLoopbackPortOpen(31156));
        if (!nativeOnline)
        {
            return new LiveGmSyncResult
            {
                Attempted = false,
                Online = false,
                Pushed = false,
                Scope = scope,
                Message = "原生服务端离线（已保存至存档，启动游戏后生效）"
            };
        }

        string liveDb = !string.IsNullOrWhiteSpace(_activeNativeDbPath)
            ? _activeNativeDbPath
            : _config.GetHostWorkingDbPath();

        if (string.IsNullOrWhiteSpace(editedDbPath) || string.IsNullOrWhiteSpace(liveDb) ||
            !string.Equals(Path.GetFullPath(editedDbPath), Path.GetFullPath(liveDb), StringComparison.OrdinalIgnoreCase))
        {
            return new LiveGmSyncResult
            {
                Attempted = false,
                Online = false,
                Pushed = false,
                Scope = scope,
                Message = "当前编辑库与在线服务端工作库不一致，未实时推送"
            };
        }

        string controlDir = Path.GetDirectoryName(Path.GetFullPath(liveDb))
            ?? Path.Combine(_config.Current.ServerRootDir, "runtime", "native");

        await _gmSyncLock.WaitAsync(ct);
        try
        {
            var res = await SyncLiveGmViaDirectoryAsync(controlDir, roleId, scope, 1200, ct);
            if (res.Pushed)
            {
                EmitLog("GM-SYNC", $"已实时推送 role=#{res.ActiveRoleId} scope={scope} packets=[{string.Join(",", res.Packets)}]");
            }
            return res;
        }
        finally
        {
            _gmSyncLock.Release();
        }
    }

    public static async Task<LiveGmSyncResult> SyncLiveGmViaDirectoryAsync(
        string controlDir, long roleId, string scope, int timeoutMs = 1200, CancellationToken ct = default)
    {
        Directory.CreateDirectory(controlDir);
        string safeScope = string.IsNullOrWhiteSpace(scope) ? "all" : scope.Trim().ToLowerInvariant();
        if (safeScope.Any(c => !((c >= 'a' && c <= 'z') || c == '_')))
            safeScope = "all";

        long seq = Interlocked.Increment(ref _gmSyncSeq);
        string cmdPath = Path.Combine(controlDir, "gm-live-cmd.json");
        string cmdTmp = cmdPath + ".tmp";
        string ackPath = Path.Combine(controlDir, "gm-live-ack.json");

        string payload = JsonSerializer.Serialize(new { seq, role = roleId, scope = safeScope });
        await File.WriteAllTextAsync(cmdTmp, payload, new UTF8Encoding(false), ct);
        File.Move(cmdTmp, cmdPath, overwrite: true);

        var deadline = Environment.TickCount64 + Math.Max(100, timeoutMs);
        while (Environment.TickCount64 < deadline)
        {
            ct.ThrowIfCancellationRequested();
            if (File.Exists(ackPath))
            {
                try
                {
                    string raw;
                    using (var fs = new FileStream(ackPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                    using (var sr = new StreamReader(fs, Encoding.UTF8))
                    {
                        raw = await sr.ReadToEndAsync(ct);
                    }
                    using var doc = JsonDocument.Parse(raw);
                    var root = doc.RootElement;
                    if (root.TryGetProperty("seq", out var seqEl) && seqEl.TryGetInt64(out var ackSeq) && ackSeq == seq)
                    {
                        bool ok = root.TryGetProperty("ok", out var okEl) && okEl.GetBoolean();
                        bool online = root.TryGetProperty("online", out var onEl) && onEl.GetBoolean();
                        long activeRole = root.TryGetProperty("active_role", out var arEl) && arEl.TryGetInt64(out var arv) ? arv : 0;
                        string reason = root.TryGetProperty("reason", out var rsEl) ? rsEl.GetString() ?? "" : "";
                        string note = root.TryGetProperty("note", out var ntEl) ? ntEl.GetString() ?? "" : "";
                        var packets = new List<string>();
                        if (root.TryGetProperty("packets", out var pkEl) && pkEl.ValueKind == JsonValueKind.Array)
                        {
                            foreach (var p in pkEl.EnumerateArray())
                            {
                                var s = p.GetString();
                                if (!string.IsNullOrEmpty(s)) packets.Add(s);
                            }
                        }

                        if (ok && online)
                        {
                            return new LiveGmSyncResult
                            {
                                Attempted = true,
                                Online = true,
                                Pushed = true,
                                ActiveRoleId = activeRole,
                                Scope = safeScope,
                                Packets = packets,
                                Note = note,
                                Message = "已实时推送到在线角色"
                            };
                        }

                        string msg = reason switch
                        {
                            "no_active_session" => "已写入存档（暂无在线角色，登录游戏后生效）",
                            "different_role_online" => $"已写入存档（当前在线为角色 #{activeRole}，非所选角色）",
                            "session_not_in_world" => "已写入存档（角色尚未进入城镇，进图后生效）",
                            _ => $"已写入存档（在线同步未执行: {reason}）"
                        };
                        return new LiveGmSyncResult
                        {
                            Attempted = true,
                            Online = false,
                            Pushed = false,
                            ActiveRoleId = activeRole,
                            Scope = safeScope,
                            Packets = packets,
                            Note = note,
                            Message = msg
                        };
                    }
                }
                catch (IOException) { }
                catch (JsonException) { }
            }
            await Task.Delay(25, ct);
        }

        return new LiveGmSyncResult
        {
            Attempted = true,
            Online = false,
            Pushed = false,
            Scope = safeScope,
            Message = "已写入存档（未收到在线服回执，如刚升级服务端请重启原生服务）"
        };
    }

    public string StartHttpCore()
    {
        var cfg = _config.Current;
        if (IsLoopbackPortOpen(cfg.HttpPort))
        {
            EmitLog("HTTP", $"端口 {cfg.HttpPort} 已处于监听状态");
            return $"HTTP 开发核心已在端口 {cfg.HttpPort} 运行";
        }

        var exe = Path.Combine(cfg.ServerRootDir, "build", "Release", "dfo115us.exe");
        if (!File.Exists(exe))
            throw new FileNotFoundException($"未找到 dfo115us.exe，请先执行编译: {exe}");

        var runtimeDir = Path.Combine(cfg.ServerRootDir, "runtime");
        Directory.CreateDirectory(runtimeDir);

        var psi = new ProcessStartInfo
        {
            FileName = exe,
            Arguments = $"--runtime \"{runtimeDir}\" --port {cfg.HttpPort}",
            WorkingDirectory = cfg.ServerRootDir,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            UseShellExecute = false,
            CreateNoWindow = true,
            StandardOutputEncoding = Encoding.UTF8,
            StandardErrorEncoding = Encoding.UTF8
        };

        var proc = Process.Start(psi) ?? throw new InvalidOperationException("启动 dfo115us.exe 失败");
        _httpCoreProcess = proc;
        proc.OutputDataReceived += (_, e) => { if (!string.IsNullOrEmpty(e.Data)) EmitLog("HTTP", e.Data); };
        proc.ErrorDataReceived += (_, e) => { if (!string.IsNullOrEmpty(e.Data)) EmitLog("HTTP-ERR", e.Data); };
        proc.BeginOutputReadLine();
        proc.BeginErrorReadLine();

        EmitLog("HTTP", $"dfo115us.exe 已启动 (PID {proc.Id}) -> http://127.0.0.1:{cfg.HttpPort}");
        return $"dfo115us.exe 已启动 (PID {proc.Id})";
    }

    public string StopHttpCore()
    {
        int stopped = StopHttpCoreInternal();
        return stopped > 0 ? $"已停止 {stopped} 个实例" : "当前未运行";
    }

    private int StopHttpCoreInternal()
    {
        int stopped = 0;
        Process? tracked;
        lock (_lifecycleLock)
        {
            tracked = _httpCoreProcess;
            _httpCoreProcess = null;
        }
        if (tracked is { HasExited: false })
        {
            try
            {
                tracked.Kill(entireProcessTree: true);
                tracked.WaitForExit(3000);
                stopped++;
            }
            catch { }
        }

        var expectedExe = Path.GetFullPath(Path.Combine(_config.Current.ServerRootDir, "build", "Release", "dfo115us.exe"));
        foreach (var p in Process.GetProcessesByName("dfo115us"))
        {
            try
            {
                if (string.Equals(p.MainModule?.FileName, expectedExe, StringComparison.OrdinalIgnoreCase))
                {
                    p.Kill(entireProcessTree: true);
                    p.WaitForExit(3000);
                    stopped++;
                }
            }
            catch { }
        }

        EmitLog("HTTP", stopped > 0 ? $"已停止 {stopped} 个 dfo115us.exe 实例" : "未发现运行中的本项目 dfo115us.exe 实例");
        return stopped;
    }

    public async Task<string> BuildServerAsync()
    {
        var script = Path.Combine(_config.Current.ServerRootDir, "Build-115US.ps1");
        if (!File.Exists(script)) throw new FileNotFoundException("未找到 Build-115US.ps1", script);
        EmitLog("BUILD", "开始构建 115US C++20 服务端 (Release)...");
        return await RunPowerShellScriptAsync(script, "-Configuration Release", _config.Current.ServerRootDir);
    }

    public async Task<object> CallHttpDevApiAsync(string method, string path, string? formBody, string? bearerToken)
    {
        var cfg = _config.Current;
        var cleanPath = path.StartsWith('/') ? path : "/" + path;
        var url = $"http://127.0.0.1:{cfg.HttpPort}{cleanPath}";
        using var req = new HttpRequestMessage(new HttpMethod(method.ToUpperInvariant()), url);
        if (!string.IsNullOrWhiteSpace(bearerToken))
        {
            req.Headers.TryAddWithoutValidation("Authorization", $"Bearer {bearerToken.Trim()}");
        }
        if (string.Equals(method, "POST", StringComparison.OrdinalIgnoreCase))
        {
            req.Content = new StringContent(formBody ?? "", Encoding.UTF8, "application/x-www-form-urlencoded");
        }

        using var resp = await _http.SendAsync(req);
        var body = await resp.Content.ReadAsStringAsync();
        return new
        {
            status = (int)resp.StatusCode,
            reason = resp.ReasonPhrase ?? "",
            body
        };
    }

    public string CreateShortcut(string targetFolder)
    {
        var exePath = Environment.ProcessPath ?? Path.Combine(AppContext.BaseDirectory, "115US登录器.exe");
        var iconPath = Path.Combine(AppContext.BaseDirectory, "assets", "DFO.ico");
        if (!File.Exists(iconPath)) iconPath = exePath;
        var lnkPath = Path.Combine(targetFolder, "地下城与勇士 115US 登录器.lnk");

        var ps = $"""
            $ws = New-Object -ComObject WScript.Shell
            $s = $ws.CreateShortcut('{lnkPath.Replace("'", "''")}')
            $s.TargetPath = '{exePath.Replace("'", "''")}'
            $s.WorkingDirectory = '{Path.GetDirectoryName(exePath)!.Replace("'", "''")}'
            $s.IconLocation = '{iconPath.Replace("'", "''")},0'
            $s.Description = 'DFO 115US 本地登录器（含 GM 工具与 MOD 模块）'
            $s.Save()
            """;

        var encoded = Convert.ToBase64String(Encoding.Unicode.GetBytes(ps));
        var psi = new ProcessStartInfo("powershell.exe", $"-NoProfile -ExecutionPolicy Bypass -EncodedCommand {encoded}")
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardError = true
        };
        using var p = Process.Start(psi) ?? throw new InvalidOperationException("无法调用 PowerShell 创建快捷方式");
        var err = p.StandardError.ReadToEnd();
        p.WaitForExit(10000);
        if (p.ExitCode != 0) throw new InvalidOperationException($"创建快捷方式失败: {err}");
        EmitLog("SYSTEM", $"已创建快捷方式: {lnkPath}");
        return lnkPath;
    }

    private async Task<string> RunPowerShellScriptAsync(string scriptPath, string args, string workDir)
    {
        var sb = new StringBuilder();
        var psi = new ProcessStartInfo
        {
            FileName = "powershell.exe",
            Arguments = $"-NoProfile -ExecutionPolicy Bypass -File \"{scriptPath}\" {args}",
            WorkingDirectory = workDir,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            UseShellExecute = false,
            CreateNoWindow = true,
            StandardOutputEncoding = Encoding.UTF8,
            StandardErrorEncoding = Encoding.UTF8
        };

        using var proc = Process.Start(psi) ?? throw new InvalidOperationException("无法启动 PowerShell");
        proc.OutputDataReceived += (_, e) =>
        {
            if (string.IsNullOrEmpty(e.Data)) return;
            sb.AppendLine(e.Data);
            EmitLog("PS", e.Data);
        };
        proc.ErrorDataReceived += (_, e) =>
        {
            if (string.IsNullOrEmpty(e.Data)) return;
            sb.AppendLine(e.Data);
            EmitLog("PS-ERR", e.Data);
        };
        proc.BeginOutputReadLine();
        proc.BeginErrorReadLine();
        await proc.WaitForExitAsync();

        if (proc.ExitCode != 0)
            throw new InvalidOperationException($"脚本退出码 {proc.ExitCode}\n{sb}");

        return sb.ToString();
    }

    private void EnsureHighDpiCompat(string dfoExePath)
    {
        try
        {
            const string keyPath = @"Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers";
            using var key = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(keyPath);
            if (key == null) return;
            var current = (key.GetValue(dfoExePath) as string)?.Trim() ?? "";
            if (current.Contains("HIGHDPIAWARE", StringComparison.OrdinalIgnoreCase))
                return;
            var next = string.IsNullOrEmpty(current) ? "~ HIGHDPIAWARE" : $"{current} HIGHDPIAWARE";
            key.SetValue(dfoExePath, next, Microsoft.Win32.RegistryValueKind.String);
            EmitLog("DPI", $"已写入高 DPI 兼容标记: {dfoExePath} -> {next}");
        }
        catch (Exception ex)
        {
            EmitLog("DPI-WARN", $"写入 HIGHDPIAWARE 注册表失败（不影响启动）: {ex.Message}");
        }
    }
}
