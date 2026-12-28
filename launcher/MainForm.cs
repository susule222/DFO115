using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;
using DFO115USLauncher.Models;
using DFO115USLauncher.Services;

namespace DFO115USLauncher;

public sealed class MainForm : Form
{
    private const int WM_NCLBUTTONDOWN = 0xA1;
    private const int WM_NCHITTEST = 0x84;
    private const int HT_CAPTION = 0x2;
    private const int HT_LEFT = 10;
    private const int HT_RIGHT = 11;
    private const int HT_TOP = 12;
    private const int HT_TOPLEFT = 13;
    private const int HT_TOPRIGHT = 14;
    private const int HT_BOTTOM = 15;
    private const int HT_BOTTOMLEFT = 16;
    private const int HT_BOTTOMRIGHT = 17;
    private const int DWMWA_WINDOW_CORNER_PREFERENCE = 33;
    private const int DWMWCP_ROUND = 2;

    [DllImport("user32.dll")]
    private static extern bool ReleaseCapture();

    [DllImport("user32.dll")]
    private static extern IntPtr SendMessage(IntPtr hWnd, int msg, int wParam, int lParam);

    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int attrValue, int attrSize);

    private readonly ConfigService _config;
    private readonly GmDatabaseService _gm;
    private readonly ModManagerService _mods;
    private readonly RuntimeService _runtime;
    private readonly ItemCatalogService _catalog;
    private readonly DnfSpriteService _sprites;
    private readonly WebView2 _webView;
    private readonly NotifyIcon _trayIcon;
    private readonly bool _smokeMode;
    private bool _forceExit;
    public int SmokeExitCode { get; private set; } = 1;

    public MainForm(bool smokeMode = false)
    {
        _smokeMode = smokeMode;
        _config = new ConfigService();
        _gm = new GmDatabaseService(_config);
        _mods = new ModManagerService(_config);
        _runtime = new RuntimeService(_config, _mods);
        _catalog = new ItemCatalogService(_config);
        _sprites = new DnfSpriteService();

        Text = "地下城与勇士 · 115US 本地登录器";
        FormBorderStyle = FormBorderStyle.None;
        StartPosition = FormStartPosition.Manual;
        BackColor = Color.FromArgb(16, 16, 20);
        DoubleBuffered = true;
        Padding = new Padding(1);
        ApplyInitialWindowBounds();

        var icoPath = Path.Combine(AppContext.BaseDirectory, "assets", "DFO.ico");
        if (File.Exists(icoPath))
        {
            Icon = new Icon(icoPath);
        }

        _trayIcon = new NotifyIcon
        {
            Text = "DFO 115US 登录器 (GM & MOD)",
            Icon = Icon ?? SystemIcons.Application,
            Visible = true
        };
        var trayMenu = new ContextMenuStrip();
        trayMenu.Items.Add("显示主窗口", null, (_, _) => RestoreWindow());
        trayMenu.Items.Add("立即启动游戏", null, async (_, _) =>
        {
            try { await _runtime.LaunchGameAsync(); }
            catch (Exception ex) { PushEvent("toast", new { type = "error", message = ex.Message }); }
        });
        trayMenu.Items.Add(new ToolStripSeparator());
        trayMenu.Items.Add("完全退出", null, (_, _) =>
        {
            _forceExit = true;
            Close();
        });
        _trayIcon.ContextMenuStrip = trayMenu;
        _trayIcon.DoubleClick += (_, _) => RestoreWindow();

        _webView = new WebView2
        {
            Dock = DockStyle.Fill,
            DefaultBackgroundColor = Color.FromArgb(16, 16, 20)
        };
        Controls.Add(_webView);

        _runtime.LogEmitted += (source, line) => PushEvent("log", new { source, line });
        _runtime.GameExited += (stoppedServer) =>
        {
            if (_config.Current.ShowMainWindowOnGameExit && !IsDisposed && IsHandleCreated)
            {
                try { BeginInvoke(RestoreWindow); } catch { }
            }
            PushEvent("gameExited", new { stoppedServer });
        };
        _runtime.ActiveDbSynced += (dbPath) => PushEvent("dbSynced", new { dbPath });

        Load += async (_, _) =>
        {
            TryApplyRoundedCorners();
            await InitWebViewAsync();
        };
        FormClosing += (_, e) =>
        {
            if (!_forceExit && _config.Current.CloseAction == "minimize")
            {
                e.Cancel = true;
                Hide();
                _trayIcon.ShowBalloonTip(1500, "115US 登录器", "已最小化到系统托盘，双击图标可恢复窗口。", ToolTipIcon.Info);
                return;
            }
            _trayIcon.Visible = false;
            _trayIcon.Dispose();
        };
    }

    private void ApplyInitialWindowBounds()
    {
        var scale = Math.Max(1.0f, DeviceDpi / 96.0f);
        var screen = Screen.FromPoint(Cursor.Position).WorkingArea;

        // Target ~1220x740 logical CSS pixels (115CN OneUp launcher proportion),
        // scaled for DPI and safely clamped inside the active monitor's working area.
        int desiredW = (int)Math.Round(1220 * scale);
        int desiredH = (int)Math.Round(740 * scale);
        int maxW = (int)Math.Round(screen.Width * 0.90);
        int maxH = (int)Math.Round(screen.Height * 0.90);

        int width = Math.Min(desiredW, maxW);
        int height = Math.Min(desiredH, maxH);
        int minW = Math.Min((int)Math.Round(960 * scale), maxW);
        int minH = Math.Min((int)Math.Round(600 * scale), maxH);

        MinimumSize = new Size(Math.Max(800, minW), Math.Max(520, minH));
        Size = new Size(Math.Max(MinimumSize.Width, width), Math.Max(MinimumSize.Height, height));
        Location = new Point(
            screen.Left + Math.Max(0, (screen.Width - Width) / 2),
            screen.Top + Math.Max(0, (screen.Height - Height) / 2));
    }

    protected override void WndProc(ref Message m)
    {
        if (m.Msg == WM_NCHITTEST && WindowState == FormWindowState.Normal)
        {
            var pt = PointToClient(new Point((int)(m.LParam.ToInt64() & 0xFFFF), (int)((m.LParam.ToInt64() >> 16) & 0xFFFF)));
            const int grip = 6;
            bool left = pt.X <= grip, right = pt.X >= ClientSize.Width - grip;
            bool top = pt.Y <= grip, bottom = pt.Y >= ClientSize.Height - grip;
            if (top && left) { m.Result = (IntPtr)HT_TOPLEFT; return; }
            if (top && right) { m.Result = (IntPtr)HT_TOPRIGHT; return; }
            if (bottom && left) { m.Result = (IntPtr)HT_BOTTOMLEFT; return; }
            if (bottom && right) { m.Result = (IntPtr)HT_BOTTOMRIGHT; return; }
            if (left) { m.Result = (IntPtr)HT_LEFT; return; }
            if (right) { m.Result = (IntPtr)HT_RIGHT; return; }
            if (top) { m.Result = (IntPtr)HT_TOP; return; }
            if (bottom) { m.Result = (IntPtr)HT_BOTTOM; return; }
        }
        base.WndProc(ref m);
    }

    private void TryApplyRoundedCorners()
    {
        try
        {
            int pref = DWMWCP_ROUND;
            DwmSetWindowAttribute(Handle, DWMWA_WINDOW_CORNER_PREFERENCE, ref pref, sizeof(int));
        }
        catch { }
    }

    private void RestoreWindow()
    {
        Show();
        if (WindowState == FormWindowState.Minimized)
            WindowState = FormWindowState.Normal;
        Activate();
    }

    private async Task InitWebViewAsync()
    {
        var userDataDir = Path.Combine(_config.DataDir, "webview2_cache");
        var env = await CoreWebView2Environment.CreateAsync(null, userDataDir);
        await _webView.EnsureCoreWebView2Async(env);

        var settings = _webView.CoreWebView2.Settings;
        settings.IsStatusBarEnabled = false;
        settings.AreDefaultContextMenusEnabled = false;
        settings.IsZoomControlEnabled = false;
        settings.AreDevToolsEnabled = true;

        var wwwDir = Path.Combine(AppContext.BaseDirectory, "www");
        _webView.CoreWebView2.SetVirtualHostNameToFolderMapping(
            "app.115us.local",
            wwwDir,
            CoreWebView2HostResourceAccessKind.Allow);

        // Register virtual image host for real-time DNF avatar sprite & thumb PNG streaming
        _webView.CoreWebView2.AddWebResourceRequestedFilter("https://assets.115us.local/*", CoreWebView2WebResourceContext.Image);
        _webView.CoreWebView2.WebResourceRequested += OnAssetResourceRequested;

        _webView.CoreWebView2.WebMessageReceived += OnWebMessageReceived;
        if (_smokeMode)
        {
            _webView.CoreWebView2.NavigationCompleted += async (_, ev) =>
            {
                try
                {
                    await Task.Delay(1200);
                    // Regression test: exercise PushEvent from a background ThreadPool thread
                    await Task.Run(() =>
                    {
                        PushEvent("log", new { source = "SMOKE", line = "[SMOKE] background thread PushEvent ok" });
                        PushEvent("gameExited", new { });
                    });
                    await Task.Delay(250);
                    var titleJson = await _webView.CoreWebView2.ExecuteScriptAsync("document.querySelector('.hero-heading')?.textContent || ''");
                    var dbJson = await _webView.CoreWebView2.ExecuteScriptAsync("document.getElementById('homeDbLabel')?.textContent || ''");
                    var logJson = await _webView.CoreWebView2.ExecuteScriptAsync("document.getElementById('liveLogConsole')?.textContent || ''");
                    var layoutJson = await _webView.CoreWebView2.ExecuteScriptAsync("""
                        (() => {
                          const btn = document.getElementById('btnLaunchGame').getBoundingClientRect();
                          const pill = document.getElementById('pillHttp').getBoundingClientRect();
                          return {
                            innerW: window.innerWidth,
                            innerH: window.innerHeight,
                            btnRight: Math.round(btn.right),
                            btnBottom: Math.round(btn.bottom),
                            pillHeight: Math.round(pill.height),
                            fits: btn.right <= window.innerWidth + 1 && btn.bottom <= window.innerHeight + 1 && pill.height <= 30
                          };
                        })()
                        """);
                    // Smoke-switch to GM view and Avatar preview tab to confirm clean mounting
                    await _webView.CoreWebView2.ExecuteScriptAsync("document.querySelector('.nav-btn[data-view=\"gm\"]')?.click();");
                    await Task.Delay(350);
                    var gmCheck = await _webView.CoreWebView2.ExecuteScriptAsync("Boolean(document.getElementById('gmCatalogGrid')) && Boolean(document.getElementById('gmBagGrid')) && Boolean(document.getElementById('gmProfLevel')) && Boolean(document.getElementById('gmProfGold')) && Boolean(document.getElementById('gmProfCera')) && Boolean(document.getElementById('gmQuestsTbody'))");
                    await _webView.CoreWebView2.ExecuteScriptAsync("document.querySelector('#gmSubTabs .sub-tab[data-sub=\"gm-avatar\"]')?.click();");
                    await Task.Delay(1200);
                    var avatarCheckJson = await _webView.CoreWebView2.ExecuteScriptAsync("""
                        (() => ({
                          canvas: Boolean(document.getElementById('avatarCanvas')),
                          jobs: document.querySelectorAll('#avatarJobSelect option').length,
                          animBtns: document.querySelectorAll('#avatarAnimPresets button').length,
                          thumbs: document.querySelectorAll('#avatarThumbGrid .thumb-card').length,
                          sets: document.querySelectorAll('#avatarSetSelect option').length,
                          errorToasts: document.querySelectorAll('#toastHost .toast.error').length,
                          errorText: Array.from(document.querySelectorAll('#toastHost .toast.error')).map(e => e.textContent).join(' | ')
                        }))()
                        """);
                    var avatarCheck = avatarCheckJson.Contains("\"canvas\":true") && avatarCheckJson.Contains("\"errorToasts\":0") && !avatarCheckJson.Contains("\"animBtns\":0") && !avatarCheckJson.Contains("\"thumbs\":0");
                    var ok = ev.IsSuccess && titleJson.Contains("115US") && layoutJson.Contains("\"fits\":true")
                        && logJson.Contains("background thread PushEvent ok") && gmCheck == "true" && avatarCheck;
                    Console.WriteLine($"[GUI-SMOKE] DPI={DeviceDpi} FormSize={Width}x{Height} Layout={layoutJson} BgThreadPush={logJson.Contains("background thread PushEvent ok")} GmMounted={gmCheck} AvatarCheck={avatarCheckJson} Heading={titleJson} DbLabel={dbJson}");
                    SmokeExitCode = ok ? 0 : 2;
                }
                catch (Exception ex)
                {
                    Console.Error.WriteLine($"[GUI-SMOKE] Error: {ex}");
                    SmokeExitCode = 3;
                }
                finally
                {
                    _forceExit = true;
                    Close();
                }
            };
        }
        _webView.CoreWebView2.Navigate("https://app.115us.local/index.html");
    }

    private void OnAssetResourceRequested(object? sender, CoreWebView2WebResourceRequestedEventArgs e)
    {
        try
        {
            var uri = new Uri(e.Request.Uri);
            var query = ParseQueryString(uri.Query);
            var clientDir = _config.Current.ClientDir;
            byte[] png;

            if (uri.AbsolutePath.Equals("/icon", StringComparison.OrdinalIgnoreCase))
            {
                var path = query.GetValueOrDefault("path", "");
                int.TryParse(query.GetValueOrDefault("frame", "0"), out var fIdx);
                png = _sprites.RenderItemIconPng(clientDir, path, fIdx);
            }
            else if (uri.AbsolutePath.Equals("/avatar/thumb", StringComparison.OrdinalIgnoreCase))
            {
                var job = query.GetValueOrDefault("job", "swordman");
                var slot = query.GetValueOrDefault("slot", "coat");
                var code = query.GetValueOrDefault("code", "0000");
                int.TryParse(query.GetValueOrDefault("pal", "0"), out var pal);
                var icon = query.GetValueOrDefault("icon", "");
                int.TryParse(query.GetValueOrDefault("ifrm", "0"), out var ifrm);
                png = _sprites.RenderPartThumbPng(clientDir, job, slot, code, pal, icon, ifrm);
            }
            else if (uri.AbsolutePath.Equals("/avatar/frame", StringComparison.OrdinalIgnoreCase))
            {
                var job = query.GetValueOrDefault("job", "swordman");
                int.TryParse(query.GetValueOrDefault("frame", "0"), out var frameIdx);
                int.TryParse(query.GetValueOrDefault("step", "0"), out var animStep);
                var layersRaw = query.GetValueOrDefault("layers", "");
                var layers = new List<AvatarLayerSpec>();
                if (!string.IsNullOrEmpty(layersRaw))
                {
                    foreach (var part in layersRaw.Split(',', StringSplitOptions.RemoveEmptyEntries))
                    {
                        var segs = part.Split(':');
                        if (segs.Length >= 2)
                        {
                            var slot = segs[0];
                            if (segs.Length >= 3 && int.TryParse(segs[^1], out var parsedPal))
                            {
                                layers.Add(new AvatarLayerSpec { Slot = slot, Code = string.Join(':', segs[1..^1]), Palette = parsedPal });
                            }
                            else
                            {
                                layers.Add(new AvatarLayerSpec { Slot = slot, Code = string.Join(':', segs[1..]), Palette = 0 });
                            }
                        }
                    }
                }
                png = _sprites.RenderCompositeFramePng(clientDir, job, frameIdx, layers, animStep);
            }
            else
            {
                var notFound = _webView.CoreWebView2.Environment.CreateWebResourceResponse(null, 404, "Not Found", "Content-Type: text/plain");
                e.Response = notFound;
                return;
            }

            var ms = new MemoryStream(png);
            e.Response = _webView.CoreWebView2.Environment.CreateWebResourceResponse(
                ms, 200, "OK", "Content-Type: image/png\r\nCache-Control: max-age=300");
        }
        catch
        {
            var errResp = _webView.CoreWebView2.Environment.CreateWebResourceResponse(null, 500, "Error", "Content-Type: text/plain");
            e.Response = errResp;
        }
    }

    private static Dictionary<string, string> ParseQueryString(string query)
    {
        var dict = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (string.IsNullOrEmpty(query)) return dict;
        var span = query.TrimStart('?');
        foreach (var pair in span.Split('&', StringSplitOptions.RemoveEmptyEntries))
        {
            int eq = pair.IndexOf('=');
            if (eq < 0) dict[Uri.UnescapeDataString(pair)] = "";
            else dict[Uri.UnescapeDataString(pair[..eq])] = Uri.UnescapeDataString(pair[(eq + 1)..]);
        }
        return dict;
    }

    private void PushEvent(string eventName, object payload)
    {
        if (IsDisposed || !IsHandleCreated) return;
        var json = JsonSerializer.Serialize(new { type = "event", @event = eventName, data = payload }, JsonDefaults.Options);
        try
        {
            void SendOnUiThread()
            {
                if (IsDisposed || _webView.IsDisposed) return;
                _webView.CoreWebView2?.PostWebMessageAsJson(json);
            }

            if (InvokeRequired) BeginInvoke(SendOnUiThread);
            else SendOnUiThread();
        }
        catch { }
    }

    private async void OnWebMessageReceived(object? sender, CoreWebView2WebMessageReceivedEventArgs e)
    {
        BridgeRequest? req = null;
        try
        {
            req = JsonSerializer.Deserialize<BridgeRequest>(e.WebMessageAsJson, JsonDefaults.Options);
            if (req == null || string.IsNullOrWhiteSpace(req.Action)) return;

            object? result = await DispatchAsync(req.Action, req.Payload);
            if (IsDisposed || _webView.IsDisposed || _webView.CoreWebView2 == null) return;
            var resp = new BridgeResponse { Id = req.Id, Ok = true, Data = result };
            _webView.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(resp, JsonDefaults.Options));
        }
        catch (Exception ex)
        {
            if (IsDisposed || _webView.IsDisposed || _webView.CoreWebView2 == null) return;
            var resp = new BridgeResponse
            {
                Id = req?.Id ?? "",
                Ok = false,
                Error = ex.Message
            };
            _webView.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(resp, JsonDefaults.Options));
        }
    }

    private static string Str(JsonElement el, string prop, string fallback = "")
        => el.ValueKind == JsonValueKind.Object && el.TryGetProperty(prop, out var v) && v.ValueKind == JsonValueKind.String
            ? v.GetString() ?? fallback
            : fallback;

    private static long Long(JsonElement el, string prop, long fallback = 0)
        => el.ValueKind == JsonValueKind.Object && el.TryGetProperty(prop, out var v) && v.TryGetInt64(out var n) ? n : fallback;

    private static int Int(JsonElement el, string prop, int fallback = 0)
        => el.ValueKind == JsonValueKind.Object && el.TryGetProperty(prop, out var v) && v.TryGetInt32(out var n) ? n : fallback;

    private static bool Bool(JsonElement el, string prop, bool fallback = false)
        => el.ValueKind == JsonValueKind.Object && el.TryGetProperty(prop, out var v) &&
           (v.ValueKind == JsonValueKind.True || v.ValueKind == JsonValueKind.False)
            ? v.GetBoolean()
            : fallback;

    private async Task<object?> DispatchAsync(string action, JsonElement payload)
    {
        switch (action)
        {
            // Window chrome actions
            case "window.drag":
                ReleaseCapture();
                SendMessage(Handle, WM_NCLBUTTONDOWN, HT_CAPTION, 0);
                return new { ok = true };
            case "window.minimize":
                WindowState = FormWindowState.Minimized;
                return new { ok = true };
            case "window.toggleMaximize":
                if (WindowState == FormWindowState.Maximized)
                {
                    WindowState = FormWindowState.Normal;
                }
                else
                {
                    MaximumSize = Screen.FromHandle(Handle).WorkingArea.Size;
                    WindowState = FormWindowState.Maximized;
                }
                return new { maximized = WindowState == FormWindowState.Maximized };
            case "window.close":
                Close();
                return new { ok = true };
            case "window.forceExit":
                _forceExit = true;
                Close();
                return new { ok = true };

            // Config & discovery
            case "config.get":
                return new
                {
                    config = _config.Current,
                    databases = _config.DiscoverDatabases(),
                    commandPreview = _runtime.GetCommandPreview(),
                    appVersion = "1.0.0-115US"
                };
            case "config.save":
            {
                var updated = JsonSerializer.Deserialize<LauncherConfig>(payload.GetRawText(), JsonDefaults.Options)
                    ?? throw new ArgumentException("无效配置");
                _config.Save(updated);
                return new
                {
                    config = _config.Current,
                    databases = _config.DiscoverDatabases(),
                    commandPreview = _runtime.GetCommandPreview()
                };
            }
            case "dialog.pickFolder":
            {
                using var dlg = new FolderBrowserDialog
                {
                    Description = Str(payload, "title", "选择目录"),
                    InitialDirectory = Str(payload, "initialDir", _config.Current.ServerRootDir)
                };
                return new { path = dlg.ShowDialog(this) == DialogResult.OK ? dlg.SelectedPath : "" };
            }
            case "dialog.pickFile":
            {
                using var dlg = new OpenFileDialog
                {
                    Title = Str(payload, "title", "选择文件"),
                    Filter = Str(payload, "filter", "所有文件 (*.*)|*.*")
                };
                return new { path = dlg.ShowDialog(this) == DialogResult.OK ? dlg.FileName : "" };
            }
            case "system.openFolder":
            {
                var path = Str(payload, "path");
                if (File.Exists(path)) path = Path.GetDirectoryName(path) ?? path;
                if (Directory.Exists(path)) Process.Start("explorer.exe", $"\"{path}\"");
                return new { ok = true };
            }
            case "system.createShortcut":
            {
                var where = Str(payload, "where", "desktop");
                var folder = where == "workspace"
                    ? _config.Current.ServerRootDir
                    : Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
                var lnk = _runtime.CreateShortcut(folder);
                return new { path = lnk };
            }

            // Runtime & Services
            case "runtime.status":
                return await _runtime.GetStatusAsync();
            case "runtime.launchGame":
                return new { message = await _runtime.LaunchGameAsync() };
            case "runtime.startHttp":
                return new { message = _runtime.StartHttpCore() };
            case "runtime.stopHttp":
                return new { message = _runtime.StopHttpCore() };
            case "runtime.startNative":
                return new { message = _runtime.StartNativeLoopback() };
            case "runtime.stopNative":
                return new { message = _runtime.StopNativeLoopback() };
            case "runtime.buildServer":
                return new { output = await _runtime.BuildServerAsync() };
            case "runtime.httpApi":
                return await _runtime.CallHttpDevApiAsync(
                    Str(payload, "method", "GET"),
                    Str(payload, "path", "/health"),
                    Str(payload, "formBody"),
                    Str(payload, "bearerToken"));

            // GM Tool (SQLite)
            case "gm.inspect":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                return await Task.Run(() => _gm.InspectDatabase(dbPath));
            }
            case "gm.backup":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var tag = Str(payload, "tag", "manual");
                return await Task.Run(() => _gm.BackupDatabase(dbPath, tag));
            }
            case "gm.restore":
            {
                var backupPath = Str(payload, "backupPath");
                var targetDb = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                await Task.Run(() => _gm.RestoreBackup(backupPath, targetDb));
                return await Task.Run(() => _gm.InspectDatabase(targetDb));
            }
            case "gm.createAccount":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var id = await Task.Run(() => _gm.CreateAccount(dbPath, Str(payload, "username"), Str(payload, "password")));
                return new { id, snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)) };
            }
            case "gm.resetPassword":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                await Task.Run(() => _gm.ResetPassword(dbPath, Long(payload, "accountId"), Str(payload, "password")));
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)) };
            }
            case "gm.verifyAccount":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var ok = await Task.Run(() => _gm.VerifyAccountPassword(dbPath, Str(payload, "username"), Str(payload, "password")));
                return new { verified = ok };
            }
            case "gm.createCharacter":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var id = await Task.Run(() => _gm.CreateCharacter(dbPath, Long(payload, "accountId"), Str(payload, "name"), Bool(payload, "initPrologue")));
                return new { id, snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)) };
            }
            case "gm.updatePosition":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                await Task.Run(() => _gm.UpdatePosition(dbPath, roleId, Int(payload, "town", 38), Int(payload, "area", 0), Int(payload, "x", 561), Int(payload, "y", 234)));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "position");
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)), liveSync };
            }
            case "gm.upsertItem":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                var space = Str(payload, "space", "bag");
                if (string.Equals(space, "avatar", StringComparison.OrdinalIgnoreCase))
                    await Task.Run(() => _gm.UpsertAvatarItem(dbPath, roleId, Int(payload, "slot"), Long(payload, "templateId"), Long(payload, "data")));
                else
                    await Task.Run(() => _gm.UpsertInventoryItem(dbPath, roleId, Int(payload, "slot"), Long(payload, "templateId"), Long(payload, "data"), Int(payload, "durability")));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "items");
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)), liveSync };
            }
            case "gm.deleteItem":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                var space = Str(payload, "space", "bag");
                if (string.Equals(space, "avatar", StringComparison.OrdinalIgnoreCase))
                    await Task.Run(() => _gm.DeleteAvatarItem(dbPath, roleId, Int(payload, "slot")));
                else
                    await Task.Run(() => _gm.DeleteInventoryItem(dbPath, roleId, Int(payload, "slot")));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "items");
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)), liveSync };
            }
            case "gm.grantAuto":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                var tplId = Long(payload, "templateId");
                var explicitSpace = Str(payload, "explicitSpace", "");
                int? explicitSlot = payload.TryGetProperty("explicitSlot", out var es) && es.ValueKind == JsonValueKind.Number && es.TryGetInt32(out var esv) && esv > 0
                    ? esv : null;
                var route = await Task.Run(() => _catalog.ResolvePlacementRoute(tplId));
                var routed = await Task.Run(() => _gm.GrantItemRouted(
                    dbPath,
                    roleId,
                    tplId,
                    Long(payload, "data"),
                    Int(payload, "durability"),
                    route,
                    explicitSlot,
                    string.IsNullOrWhiteSpace(explicitSpace) ? null : explicitSpace));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "items");
                return new
                {
                    assignedSlot = routed.AssignedSlot,
                    space = routed.Space,
                    bagTab = routed.BagTab,
                    tabLabel = routed.TabLabel,
                    snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)),
                    liveSync
                };
            }
            case "gm.batchGrant":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                var items = payload.TryGetProperty("items", out var arr)
                    ? JsonSerializer.Deserialize<List<GrantItemRequest>>(arr.GetRawText(), JsonDefaults.Options) ?? []
                    : [];
                var routed = await Task.Run(() => _gm.BatchGrantItemsRouted(dbPath, roleId, items, _catalog.ResolvePlacementRoute));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "items");
                return new
                {
                    assignedSlots = routed.AssignedSlots,
                    bagTab = routed.PrimaryBagTab,
                    bagCount = routed.BagCount,
                    avatarCount = routed.AvatarCount,
                    snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)),
                    liveSync
                };
            }
            case "gm.repairInventory":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                var res = await Task.Run(() => _gm.RepairMisplacedItems(dbPath, roleId, _catalog.ResolvePlacementRoute));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "items");
                return new
                {
                    movedToAvatar = res.MovedToAvatar,
                    relocatedInBag = res.RelocatedInBag,
                    normalized = res.Normalized,
                    snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)),
                    liveSync
                };
            }

            // Item Catalog (PVF cached in SQLite)
            case "catalog.status":
                return await Task.Run(() => _catalog.GetStatus());
            case "catalog.rebuild":
                return await _catalog.BuildFromPvfAsync((pct, msg) =>
                    PushEvent("catalogProgress", new { percent = pct, message = msg }));
            case "catalog.query":
            {
                var req = JsonSerializer.Deserialize<CatalogQueryRequest>(payload.GetRawText(), JsonDefaults.Options) ?? new CatalogQueryRequest();
                return await Task.Run(() => _catalog.Query(req));
            }
            case "catalog.resolveNames":
            {
                var ids = payload.TryGetProperty("ids", out var arr)
                    ? JsonSerializer.Deserialize<List<long>>(arr.GetRawText(), JsonDefaults.Options) ?? []
                    : [];
                return await Task.Run(() => _catalog.ResolveNames(ids));
            }
            case "catalog.resolveItems":
            {
                var ids = payload.TryGetProperty("ids", out var arr)
                    ? JsonSerializer.Deserialize<List<long>>(arr.GetRawText(), JsonDefaults.Options) ?? []
                    : [];
                return await Task.Run(() => _catalog.ResolveItems(ids));
            }

            // Avatar Dynamic Preview (pure C# NPK/IMG decoder + PVF catalog enrichment)
            case "avatar.jobs":
                return await Task.Run(() => _sprites.GetJobs(_config.Current.ClientDir));
            case "avatar.parts":
                return await Task.Run(() => _sprites.ListParts(
                    _config.Current.ClientDir,
                    Str(payload, "job", "swordman"),
                    Str(payload, "slot", "coat"),
                    Str(payload, "keyword", ""),
                    Int(payload, "page", 1),
                    Int(payload, "pageSize", 48)));
            case "avatar.catalog":
            {
                var req = JsonSerializer.Deserialize<AvatarCatalogQueryRequest>(payload.GetRawText(), JsonDefaults.Options)
                    ?? new AvatarCatalogQueryRequest();
                return await Task.Run(() =>
                {
                    var catRes = _catalog.QueryAvatarCatalog(req);
                    if (catRes.FromCatalog)
                    {
                        // Populate IMG v6 palette counts lazily for the current page
                        foreach (var p in catRes.Parts)
                            p.PaletteCount = _sprites.ProbePartPaletteCount(_config.Current.ClientDir, req.Job, p.Slot, p.Code);
                        return catRes;
                    }
                    // Fallback to direct NPK listing if PVF catalog has not been synced yet
                    return _sprites.ListParts(_config.Current.ClientDir, req.Job, req.Slot, req.Keyword, req.Page, req.PageSize);
                });
            }
            case "avatar.sets":
                return await Task.Run(() => _catalog.GetAvatarSets(Str(payload, "job", "swordman"), Int(payload, "rarity", -1)));
            case "avatar.setPieces":
                return await Task.Run(() => _catalog.GetAvatarSetPieces(Str(payload, "job", "swordman"), Int(payload, "partSetIndex", 0)));
            case "avatar.setVariants":
                return await Task.Run(() => _catalog.GetAvatarSetVariants(
                    Str(payload, "job", "swordman"),
                    Int(payload, "partSetIndex", 0),
                    _sprites,
                    _config.Current.ClientDir));
            case "avatar.animations":
            {
                var job = Str(payload, "job", "swordman");
                var fc = Int(payload, "frameCount", 179);
                return await Task.Run(() => _catalog.GetJobAnimations(job, fc));
            }
            case "gm.toggleCoat10400":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                await Task.Run(() => _gm.ToggleCoat10400(dbPath, roleId, Int(payload, "bagSlot", 9), Bool(payload, "equip", true)));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "items");
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)), liveSync };
            }
            case "gm.setOption198":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                await Task.Run(() => _gm.SetOption198(dbPath, Long(payload, "accountId"), Int(payload, "value", 1)));
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)) };
            }
            case "gm.setTutorial":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                await Task.Run(() => _gm.SetTutorialFlag(dbPath, Long(payload, "roleId"), Int(payload, "guideIndex"), Bool(payload, "completed", true)));
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)) };
            }
            case "gm.updateVitals":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                await Task.Run(() => _gm.UpdateVitals(dbPath, roleId, Long(payload, "hp"), Long(payload, "hpMax"), Long(payload, "mp"), Long(payload, "mpMax")));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "stats");
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)), liveSync };
            }
            case "gm.updateProfile":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                int? spVal = payload.TryGetProperty("sp", out var spEl) && spEl.ValueKind == JsonValueKind.Number && spEl.TryGetInt32(out var spn) ? spn : null;
                int? tpVal = payload.TryGetProperty("tp", out var tpEl) && tpEl.ValueKind == JsonValueKind.Number && tpEl.TryGetInt32(out var tpn) ? tpn : null;
                await Task.Run(() => _gm.UpdateCharacterProfile(
                    dbPath,
                    roleId,
                    Int(payload, "job"),
                    Int(payload, "adv"),
                    Int(payload, "awakening"),
                    Int(payload, "level", 1),
                    Long(payload, "exp"),
                    Long(payload, "gold"),
                    Long(payload, "cera"),
                    Long(payload, "fame"),
                    Int(payload, "fatigueUsed"),
                    Int(payload, "fatigueMax", 156),
                    spVal,
                    tpVal));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "profile");
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)), liveSync };
            }
            case "gm.updateStats":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                var statsObj = payload.TryGetProperty("stats", out var stEl)
                    ? JsonSerializer.Deserialize<GmCharacterStats>(stEl.GetRawText(), JsonDefaults.Options) ?? new GmCharacterStats()
                    : new GmCharacterStats();
                bool syncVitals = Bool(payload, "syncVitals", true);
                await Task.Run(() => _gm.UpdateCharacterStats(dbPath, roleId, statsObj, syncVitals));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "stats");
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)), liveSync };
            }
            case "gm.setQuest":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                await Task.Run(() => _gm.SetQuestStatus(
                    dbPath,
                    roleId,
                    Int(payload, "questId"),
                    Str(payload, "status", "completed"),
                    Long(payload, "progress", 1),
                    Bool(payload, "grantRewards", false)));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "quests");
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)), liveSync };
            }
            case "gm.completeAllQuests":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                int count = await Task.Run(() => _gm.CompleteAllQuests(
                    dbPath,
                    roleId,
                    Bool(payload, "includeCatalog", true),
                    Bool(payload, "grantRewards", false)));
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, "quests");
                return new { completedCount = count, snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)), liveSync };
            }
            case "gm.liveSync":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                var roleId = Long(payload, "roleId");
                var scope = Str(payload, "scope", "all");
                var liveSync = await _runtime.SyncLiveGmAsync(dbPath, roleId, scope);
                return new { liveSync, snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)) };
            }
            case "gm.completeAllTutorials":
            {
                var dbPath = Str(payload, "dbPath", _config.Current.ActiveDbPath);
                await Task.Run(() => _gm.CompleteAllTutorials(dbPath, Long(payload, "roleId")));
                return new { snapshot = await Task.Run(() => _gm.InspectDatabase(dbPath)) };
            }

            // MOD Module
            case "mod.scan":
                return await Task.Run(() => _mods.ScanClientAndMods(_config.Current.ClientDir));
            case "mod.import":
            {
                var entry = await Task.Run(() => _mods.ImportMod(
                    Str(payload, "sourcePath"),
                    Str(payload, "name"),
                    Str(payload, "category", "npk"),
                    Str(payload, "description")));
                return new { mod = entry, scan = await Task.Run(() => _mods.ScanClientAndMods(_config.Current.ClientDir)) };
            }
            case "mod.toggle":
            {
                await Task.Run(() => _mods.ToggleMod(_config.Current.ClientDir, Str(payload, "modId"), Bool(payload, "enable")));
                return await Task.Run(() => _mods.ScanClientAndMods(_config.Current.ClientDir));
            }
            case "mod.delete":
            {
                await Task.Run(() => _mods.DeleteMod(_config.Current.ClientDir, Str(payload, "modId")));
                return await Task.Run(() => _mods.ScanClientAndMods(_config.Current.ClientDir));
            }
            case "mod.togglePlugin":
            {
                await Task.Run(() => _mods.ToggleClientPlugin(_config.Current.ClientDir, Str(payload, "pluginName"), Bool(payload, "enable")));
                return await Task.Run(() => _mods.ScanClientAndMods(_config.Current.ClientDir));
            }
            case "mod.saveNgsStub":
            {
                var ngs = JsonSerializer.Deserialize<NgsStubConfig>(payload.GetRawText(), JsonDefaults.Options)
                    ?? throw new ArgumentException("无效 ngs_stub 配置");
                await Task.Run(() => _mods.SaveNgsStub(_config.Current.ClientDir, ngs));
                return await Task.Run(() => _mods.ScanClientAndMods(_config.Current.ClientDir));
            }
            case "mod.deployNgsStub":
            {
                await Task.Run(() => _mods.DeployNgsStub115(_config.Current.ClientDir));
                return await Task.Run(() => _mods.ScanClientAndMods(_config.Current.ClientDir));
            }
            case "mod.restoreNgs":
            {
                await Task.Run(() => _mods.RestoreOriginalNgs(_config.Current.ClientDir));
                return await Task.Run(() => _mods.ScanClientAndMods(_config.Current.ClientDir));
            }
            case "mod.rebuildNpkIndex":
                return await Task.Run(() => _mods.RebuildNpkIndex(_config.Current.ClientDir));

            default:
                throw new NotSupportedException($"未知指令: {action}");
        }
    }
}
