(() => {
  const pending = new Map();
  let reqSeq = 0;

  const state = {
    config: null,
    databases: [],
    status: null,
    gm: null,
    modScan: null,
    activeDbPath: "",
    activeRoleId: 0,
    bagTab: "equip", // equip (9..48) | consumable (65..104)
    selectedSlot: null,
    itemNames: {},
    itemMeta: {}, // id -> { name, rarity, iconPath, iconFrame, category, minLevel }
    logs: [],
    logFilter: "ALL",
    cmdPreviewText: "",

    // Catalog
    catalogStatus: null,
    cat: { keyword: "", category: "verified", slot: "", itemType: "", job: "all", rarity: -1, minLevel: 0, maxLevel: 0, sortBy: "default", page: 1, pageSize: 24, total: 0, items: [] },

    // MOD filters
    modFilterCat: "all",
    modFilterText: "",

    // Avatar Dressing Room
    avatar: {
      initialized: false,
      jobs: [],
      jobId: "swordman",
      slot: "coat",
      keyword: "",
      rarity: -1,
      minLevel: 0,
      maxLevel: 0,
      partSetIndex: 0,
      sets: [],
      setVariants: [],
      activeVariantKey: "",
      colorSuffix: "",
      page: 1,
      pageSize: 48,
      total: 0,
      parts: [],
      worn: {}, // slot -> { code, pal, paletteCount, templateId, displayName, rarity }
      animations: [],
      action: "rest",
      playing: true,
      speed: 1,
      scale: 1.5,
      flip: false,
      stepIdx: 0,
      timer: null,
      frameImgs: new Map(), // key -> HTMLImageElement
      renderToken: 0,
      bg: "dark"
    }
  };

  const SLOT_LABELS = {
    skin: "皮肤", hair: "头发", cap: "帽子", face: "脸部",
    neck: "胸部", coat: "上衣", pants: "下装", belt: "腰部", shoes: "鞋子",
    weapon: "武器装扮", aura: "光环"
  };

  const RARITY_LABELS = ["普通", "高级", "稀有", "神器", "史诗", "勇者", "传说", "神话", "太初"];

  function iconUrl(iconPath, frame = 0) {
    if (!iconPath) return "";
    return `https://assets.115us.local/icon?path=${encodeURIComponent(iconPath)}&frame=${frame || 0}`;
  }

  const CAT_LABELS = {
    consumable: "消耗品", weapon: "武器", armor: "防具", accessory: "首饰",
    special: "特殊", avatar: "时装", title: "称号", creature: "宠物", other: "其他"
  };

  function rpc(action, payload = {}) {
    return new Promise((resolve, reject) => {
      const id = String(++reqSeq);
      pending.set(id, { resolve, reject });
      window.chrome.webview.postMessage({ id, action, payload });
    });
  }

  window.chrome.webview.addEventListener("message", (ev) => {
    const msg = ev.data;
    if (!msg) return;
    if (msg.type === "event") {
      handlePushEvent(msg.event, msg.data);
      return;
    }
    const slot = pending.get(msg.id);
    if (!slot) return;
    pending.delete(msg.id);
    if (msg.ok) slot.resolve(msg.data);
    else slot.reject(new Error(msg.error || "操作失败"));
  });

  function handlePushEvent(name, data) {
    if (name === "log" && data?.line) {
      state.logs.push({ source: data.source || "SYS", line: data.line });
      if (state.logs.length > 500) state.logs.shift();
      renderLogs();
    } else if (name === "toast" && data?.message) {
      toast(data.message, data.type || "info");
    } else if (name === "gameExited") {
      toast(data?.stoppedServer ? "游戏客户端已退出，已自动停止本地服务端" : "游戏客户端进程已退出", "info");
      refreshStatus();
    } else if (name === "dbSynced" && data?.dbPath) {
      state.activeDbPath = data.dbPath;
      toast("已自动同步至原生服务端当前数据库", "ok");
      loadConfig().then(() => refreshGm());
    } else if (name === "catalogProgress" && data) {
      const wrap = document.getElementById("catProgressWrap");
      const bar = document.getElementById("catProgressBar");
      const txt = document.getElementById("catProgressText");
      wrap.classList.remove("hidden");
      bar.style.width = `${data.percent ?? 0}%`;
      txt.textContent = data.message || "";
      if ((data.percent ?? 0) >= 100) {
        setTimeout(() => wrap.classList.add("hidden"), 1800);
      }
    }
  }

  function renderLogs() {
    const el = document.getElementById("liveLogConsole");
    if (!el) return;
    const f = state.logFilter;
    const filtered = f === "ALL" ? state.logs : state.logs.filter((l) => l.source.toUpperCase().includes(f));
    el.textContent = filtered.length ? filtered.map((l) => l.line).join("\n") : (state.logs.length ? "(当前筛选无匹配日志)" : "等待服务日志输出...");
    el.scrollTop = el.scrollHeight;
  }

  function toast(message, type = "ok") {
    const host = document.getElementById("toastHost");
    const div = document.createElement("div");
    div.className = `toast ${type}`;
    div.textContent = message;
    host.appendChild(div);
    setTimeout(() => div.remove(), 3400);
  }

  function fmtBytes(n) {
    if (!n || n <= 0) return "0 B";
    const units = ["B", "KB", "MB", "GB"];
    let i = 0, v = n;
    while (v >= 1024 && i < units.length - 1) { v /= 1024; i++; }
    return `${v.toFixed(i === 0 ? 0 : 1)} ${units[i]}`;
  }

  function esc(s) {
    return String(s ?? "").replace(/[&<>"']/g, (m) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[m]));
  }

  function debounce(fn, ms) {
    let t = null;
    return (...args) => { clearTimeout(t); t = setTimeout(() => fn(...args), ms); };
  }

  // ==================== Modals ====================
  function openModal(id) {
    const back = document.getElementById("modalBackdrop");
    back.classList.remove("hidden");
    back.querySelectorAll(".modal-card").forEach((c) => c.classList.toggle("hidden", c.id !== id));
  }
  function closeAllModals() {
    document.getElementById("modalBackdrop").classList.add("hidden");
    document.querySelectorAll(".modal-card").forEach((c) => c.classList.add("hidden"));
  }
  document.getElementById("modalBackdrop").addEventListener("click", (e) => {
    if (e.target.id === "modalBackdrop" || e.target.closest("[data-close-modal]")) closeAllModals();
  });

  // ==================== Navigation ====================
  function switchView(viewId) {
    document.querySelectorAll(".nav-btn").forEach((b) => b.classList.toggle("active", b.dataset.view === viewId));
    document.querySelectorAll(".view").forEach((v) => v.classList.toggle("active", v.id === `view-${viewId}`));
    document.querySelector(".app-shell").classList.toggle("dim-bg", viewId !== "home");
    if (viewId === "gm") {
      refreshGm();
      refreshCatalogStatusAndQuery();
    }
    if (viewId === "mod") refreshMods();
    if (viewId === "service") refreshStatus();
  }

  document.getElementById("navItems").addEventListener("click", (e) => {
    const btn = e.target.closest(".nav-btn");
    if (btn) switchView(btn.dataset.view);
  });
  document.querySelectorAll("[data-jump]").forEach((el) => {
    el.addEventListener("click", () => switchView(el.dataset.jump));
  });

  function bindSubTabs(containerId, onChange) {
    const box = document.getElementById(containerId);
    box.addEventListener("click", (e) => {
      const tab = e.target.closest(".sub-tab");
      if (!tab) return;
      const scope = box.parentElement;
      box.querySelectorAll(".sub-tab").forEach((t) => t.classList.toggle("active", t === tab));
      scope.querySelectorAll(".sub-panel").forEach((p) => p.classList.toggle("active", p.id === tab.dataset.sub));
      if (onChange) onChange(tab.dataset.sub);
    });
  }
  bindSubTabs("gmSubTabs", async (sub) => {
    if (sub === "gm-avatar") {
      if (!state.avatar.initialized) {
        await initAvatarRoomIfNeeded();
      } else {
        await loadAvatarSets();
        await loadAvatarParts();
      }
    }
  });
  bindSubTabs("modSubTabs");

  // ==================== Window Chrome ====================
  document.getElementById("topBar").addEventListener("mousedown", (e) => {
    if (e.button !== 0 || e.target.closest(".top-controls") || e.target.closest(".status-pills")) return;
    if (e.detail === 2) { rpc("window.toggleMaximize"); return; }
    rpc("window.drag");
  });
  document.getElementById("btnMinimize").addEventListener("click", () => rpc("window.minimize"));
  document.getElementById("btnMaximize").addEventListener("click", () => rpc("window.toggleMaximize"));
  document.getElementById("btnClose").addEventListener("click", () => rpc("window.close"));
  document.getElementById("btnRefreshAll").addEventListener("click", async () => {
    await refreshAll();
    toast("全局状态已刷新", "ok");
  });
  document.getElementById("topAccountChip").addEventListener("click", () => switchView("settings"));
  document.getElementById("btnHomeToSettings").addEventListener("click", () => switchView("settings"));
  document.getElementById("btnOpenClientDir").addEventListener("click", () => {
    if (state.config?.clientDir) rpc("system.openFolder", { path: state.config.clientDir });
  });
  document.getElementById("btnOpenServerDir").addEventListener("click", () => {
    if (state.config?.serverRootDir) rpc("system.openFolder", { path: state.config.serverRootDir });
  });
  document.getElementById("btnCopyHomeCmd").addEventListener("click", async () => {
    const cmd = state.cmdPreviewText || document.getElementById("homeCmdPreview").textContent;
    if (!cmd) return;
    try { await navigator.clipboard.writeText(cmd); toast("已复制当前启动命令", "ok"); }
    catch {
      const bar = document.getElementById("homeCmdPreview");
      bar.classList.toggle("hidden");
    }
  });

  // ==================== Config ====================
  async function loadConfig() {
    const res = await rpc("config.get");
    state.config = res.config;
    state.databases = res.databases || [];
    if (!state.activeDbPath) state.activeDbPath = state.config.activeDbPath || (state.databases[0]?.path ?? "");
    renderConfigViews(res.commandPreview);
  }

  function renderConfigViews(cmdPreview) {
    const c = state.config;
    if (!c) return;
    state.cmdPreviewText = cmdPreview || "";
    document.getElementById("topAccountName").textContent = c.launchArgs?.userId || "LAB115_ACCOUNT";
    document.getElementById("homeLaunchMode").value = c.launchMode || "direct";
    document.querySelectorAll(".dx-opt").forEach((b) => b.classList.toggle("active", b.dataset.dx === (c.graphicsApi || "dx11")));

    const modeLabels = {
      direct: `${c.launchArgs.channelServerIp}:${c.launchArgs.channelServerPort} · ${(c.graphicsApi || "dx11").toUpperCase()}`,
      sandbox_replay: "Windows Sandbox · 序章回放",
      sandbox_resident: "Windows Sandbox · 常驻配置",
      http_core: `127.0.0.1:${c.httpPort} · HTTP 核心`
    };
    document.getElementById("launchBtnSub").textContent = modeLabels[c.launchMode] || "";
    document.getElementById("homeCmdPreview").textContent = cmdPreview || "";
    document.getElementById("settingsCmdPreview").textContent = cmdPreview || "";
    document.getElementById("svcHttpPortText").textContent = c.httpPort || 11580;

    document.getElementById("cfgClientDir").value = c.clientDir || "";
    document.getElementById("cfgServerDir").value = c.serverRootDir || "";
    document.getElementById("cfgHttpPort").value = c.httpPort || 11580;
    document.getElementById("cfgCloseAction").value = c.closeAction || "minimize";
    document.getElementById("cfgShowOnExit").checked = !!c.showMainWindowOnGameExit;
    document.getElementById("cfgAutoStopServer").checked = c.autoStopServerOnGameExit !== false;
    document.getElementById("cfgAutoBackup").checked = !!c.autoBackupBeforeGmWrite;

    const a = c.launchArgs || {};
    document.getElementById("argAppId").value = a.appUniqueId || "9";
    document.getElementById("argIp").value = a.channelServerIp || "127.0.0.1";
    document.getElementById("argPort").value = a.channelServerPort || 31155;
    document.getElementById("argUser").value = a.userId || "";
    document.getElementById("argPass").value = a.userPassword || "";
    document.getElementById("argScreen").value = a.screenMode || "0";
    document.getElementById("argBuild").value = a.buildInfo || "2";
    document.getElementById("argServiceId").value = a.serviceId || "0";
    document.getElementById("argChanneling").value = a.channelingCode || "0";

    const sel = document.getElementById("gmDbSelect");
    sel.innerHTML = "";
    state.databases.forEach((d) => {
      const opt = document.createElement("option");
      opt.value = d.path;
      opt.textContent = d.label;
      sel.appendChild(opt);
    });
    const matchedDb = state.databases.find((d) => normPath(d.path) === normPath(state.activeDbPath));
    if (matchedDb) {
      state.activeDbPath = matchedDb.path;
      sel.value = matchedDb.path;
    } else if (state.activeDbPath) {
      const opt = document.createElement("option");
      opt.value = state.activeDbPath;
      opt.textContent = `自定义 (${state.activeDbPath.split(/[\\/]/).pop()})`;
      sel.appendChild(opt);
      sel.value = state.activeDbPath;
    }
  }

  function normPath(p) {
    return String(p || "").replace(/\//g, "\\").toLowerCase();
  }

  function getPreferredLiveDb() {
    if (state.status?.liveNativeDbPath) return state.status.liveNativeDbPath;
    const hostEntry = state.databases.find((d) => d.category === "native" && !d.isProtectedSnapshot);
    return hostEntry?.path || "";
  }

  function gmFeedback(baseMsg, liveSync) {
    if (liveSync?.pushed) {
      toast(`${baseMsg} · 已实时生效${liveSync.note ? `（${liveSync.note}）` : ""}`, "ok");
    } else if (liveSync?.attempted && liveSync.message) {
      toast(`${baseMsg}（${liveSync.message}）`, "info");
    } else if (liveSync?.message) {
      toast(`${baseMsg}（${liveSync.message}）`, "info");
    } else {
      toast(baseMsg, "ok");
    }
  }

  function updateGmDbSyncBanner() {
    const banner = document.getElementById("gmDbMismatchBanner");
    const text = document.getElementById("gmDbMismatchText");
    if (!banner || !text) return;

    const curNorm = normPath(state.activeDbPath);
    const curEntry = state.databases.find((d) => normPath(d.path) === curNorm);
    const liveDb = state.status?.liveNativeDbPath || "";
    const liveNorm = normPath(liveDb);
    const nativeOnline = Boolean(state.status?.nativeServiceRunning);

    let mismatchMsg = "";
    if (curEntry?.isProtectedSnapshot) {
      mismatchMsg = "当前选中的是只读稳定快照 (native-lab.sqlite)，与原生服务端实际运行的 local-host.sqlite 不一致，在此处查看/修改不会同步到游戏内！";
    } else if (nativeOnline && liveNorm && curNorm && liveNorm !== curNorm) {
      mismatchMsg = `当前 GM 库与在线原生服务端运行库不一致！服务端当前使用：${liveDb.split(/[\\/]/).pop()}`;
    }

    if (mismatchMsg && getPreferredLiveDb()) {
      text.textContent = mismatchMsg;
      banner.classList.remove("hidden");
    } else {
      banner.classList.add("hidden");
    }

    const badge = document.getElementById("gmDbBadge");
    if (badge && state.gm?.exists) {
      const synced = nativeOnline && liveNorm && curNorm === liveNorm;
      badge.className = `badge ${mismatchMsg ? "warn" : (state.gm.isSupported115Us ? "ok" : "warn")}`;
      badge.textContent = `${state.gm.isSupported115Us ? "DF15" : "自定义"} · v${state.gm.schemaVersion} · ${state.gm.integrityCheck}${synced ? " · 已同步在线服" : ""}`;
    }
  }

  async function saveConfigPartial(mutator) {
    const clone = JSON.parse(JSON.stringify(state.config));
    mutator(clone);
    const res = await rpc("config.save", clone);
    state.config = res.config;
    state.databases = res.databases || [];
    renderConfigViews(res.commandPreview);
  }

  document.getElementById("homeLaunchMode").addEventListener("change", (e) => saveConfigPartial((c) => { c.launchMode = e.target.value; }));
  document.getElementById("dxSwitch").addEventListener("click", (e) => {
    const btn = e.target.closest(".dx-opt");
    if (btn) saveConfigPartial((c) => { c.graphicsApi = btn.dataset.dx; });
  });

  document.getElementById("btnLaunchGame").addEventListener("click", async () => {
    const btn = document.getElementById("btnLaunchGame");
    const txt = document.getElementById("launchBtnText");
    btn.disabled = true;
    txt.textContent = "启动中...";
    try {
      const res = await rpc("runtime.launchGame");
      toast(res.message || "启动指令已执行", "ok");
      await refreshStatus();
    } catch (err) { toast(err.message, "error"); }
    finally { btn.disabled = false; txt.textContent = "启动游戏"; }
  });

  // ==================== Status & Service ====================
  async function refreshStatus() {
    try {
      const s = await rpc("runtime.status");
      state.status = s;
      state.cmdPreviewText = s.launchCommandPreview || state.cmdPreviewText;

      const pHttp = document.getElementById("pillHttp");
      pHttp.className = `pill ${s.httpCoreRunning ? "ok" : "warn"}`;
      pHttp.innerHTML = `<i class="dot"></i>HTTP: ${s.httpCoreRunning ? "在线" : "离线"}`;
      const httpBadge = document.getElementById("svcHttpBadge");
      httpBadge.className = `badge ${s.httpCoreRunning ? "ok" : "warn"}`;
      httpBadge.textContent = s.httpCoreRunning ? `运行中 (${s.httpPort})` : "未启动";

      const nativeAny = s.nativeServiceRunning || s.port31155Open || s.port31156Open || s.port31165Open || s.port31166Open;
      const pNative = document.getElementById("pillNative");
      pNative.className = `pill ${nativeAny ? "ok" : ""}`;
      pNative.innerHTML = `<i class="dot"></i>原生: ${nativeAny ? "在线" : "离线"}`;
      const natBadge = document.getElementById("svcNativeBadge");
      natBadge.className = `badge ${nativeAny ? "ok" : "warn"}`;
      natBadge.textContent = nativeAny ? "运行中 (31155/31156)" : "未启动";

      const pSb = document.getElementById("pillSandbox");
      pSb.className = `pill ${s.sandboxes.length > 0 ? "ok" : ""}`;
      pSb.innerHTML = `<i class="dot"></i>沙箱: ${s.sandboxes.length}`;

      const fails = s.preflight.filter((p) => p.status === "fail").length;
      const warns = s.preflight.filter((p) => p.status === "warn").length;
      document.getElementById("homePreflightLabel").textContent = fails > 0 ? `${fails} 项阻塞` : (warns > 0 ? `就绪 (${warns} 提示)` : "全部就绪");
      document.getElementById("homePreflightMeta").textContent = s.dfoProcessRunning ? `DFO.exe PID ${s.dfoPid}` : "点击查看预检与日志";

      document.getElementById("preflightList").innerHTML = s.preflight.map((it) => `
        <div class="pf-item">
          <span class="badge ${esc(it.status)}">${it.status.toUpperCase()}</span>
          <div><div class="pf-title">${esc(it.title)}</div><div class="pf-detail">${esc(it.detail)}</div></div>
        </div>
      `).join("");

      const ports = [
        { num: s.httpPort, lbl: "HTTP", open: s.httpCoreRunning },
        { num: 31155, lbl: "目录", open: s.port31155Open },
        { num: 31156, lbl: "游戏", open: s.port31156Open },
        { num: 31165, lbl: "回放目录", open: s.port31165Open },
        { num: 31166, lbl: "回放游戏", open: s.port31166Open }
      ];
      document.getElementById("portGrid").innerHTML = ports.map((p) => `
        <div class="port-box ${p.open ? "open" : ""}">
          <div class="p-num">${p.num}</div>
          <div class="p-lbl">${p.lbl} · ${p.open ? "监听" : "空闲"}</div>
        </div>
      `).join("");

      const sbBox = document.getElementById("sandboxList");
      sbBox.innerHTML = !s.sandboxes.length
        ? `<div class="pf-item"><span class="pf-detail">当前无运行中的 Windows Sandbox 实例</span></div>`
        : s.sandboxes.map((sb) => `
          <div class="pf-item">
            <span class="badge ok">RUNNING</span>
            <div><div class="pf-title">${esc(sb.id)}</div><div class="pf-detail">${esc(sb.status)} ${esc(sb.created)}</div></div>
          </div>
        `).join("");
      updateGmDbSyncBanner();
    } catch (err) { toast("刷新状态失败: " + err.message, "error"); }
  }

  document.getElementById("btnSvcStartNative").addEventListener("click", async () => {
    try { const r = await rpc("runtime.startNative"); toast(r.message, "ok"); setTimeout(refreshStatus, 400); } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnSvcStopNative").addEventListener("click", async () => {
    try { const r = await rpc("runtime.stopNative"); toast(r.message, "ok"); setTimeout(refreshStatus, 400); } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnSvcStartHttp").addEventListener("click", async () => {
    try { const r = await rpc("runtime.startHttp"); toast(r.message, "ok"); refreshStatus(); } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnSvcStopHttp").addEventListener("click", async () => {
    try { const r = await rpc("runtime.stopHttp"); toast(r.message, "ok"); refreshStatus(); } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnSvcBuild").addEventListener("click", async () => {
    toast("开始编译 C++20 服务端，请在日志中查看进度...", "info");
    try { await rpc("runtime.buildServer"); toast("C++20 Release 编译完成", "ok"); refreshStatus(); } catch (e) { toast("编译失败: " + e.message, "error"); }
  });
  document.getElementById("btnRunReplay").addEventListener("click", async () => {
    await saveConfigPartial((c) => { c.launchMode = "sandbox_replay"; });
    try { await rpc("runtime.launchGame"); toast("已启动沙箱隔离回放", "ok"); refreshStatus(); } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnGenResident").addEventListener("click", async () => {
    await saveConfigPartial((c) => { c.launchMode = "sandbox_resident"; });
    try { await rpc("runtime.launchGame"); toast("已生成常驻隔离配置", "ok"); } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnClearLogs").addEventListener("click", () => { state.logs = []; renderLogs(); });
  document.getElementById("logSourceFilters").addEventListener("click", (e) => {
    const chip = e.target.closest(".f-chip");
    if (!chip) return;
    state.logFilter = chip.dataset.lsrc;
    document.querySelectorAll("#logSourceFilters .f-chip").forEach((c) => c.classList.toggle("active", c === chip));
    renderLogs();
  });

  // ==================== GM DATABASE ====================
  async function refreshGm() {
    const dbPath = state.activeDbPath || document.getElementById("gmDbSelect").value;
    if (!dbPath) return;
    try {
      const snap = await rpc("gm.inspect", { dbPath });
      state.gm = snap;
      await resolveMissingItemNames(snap);
      renderGm(snap);
    } catch (e) { toast("读取数据库失败: " + e.message, "error"); }
  }

  const BAG_TAB_DEFS = {
    equip:      { space: "bag",    start: 9,   count: 40, label: "装备栏" },
    consumable: { space: "bag",    start: 65,  count: 40, label: "消耗品" },
    material:   { space: "bag",    start: 121, count: 40, label: "材料" },
    quest:      { space: "bag",    start: 177, count: 40, label: "任务" },
    profession: { space: "bag",    start: 233, count: 40, label: "副职业" },
    emblem:     { space: "bag",    start: 289, count: 40, label: "徽章" },
    avatar:     { space: "avatar", start: 1,   count: 40, label: "装扮栏" }
  };

  async function resolveMissingItemNames(snap) {
    const ids = new Set();
    (snap.inventory || []).forEach((i) => { if (!state.itemMeta[i.templateId]) ids.add(i.templateId); });
    (snap.avatarInventory || []).forEach((i) => { if (!state.itemMeta[i.templateId]) ids.add(i.templateId); });
    (snap.equipment || []).forEach((i) => { if (!state.itemMeta[i.templateId]) ids.add(i.templateId); });
    if (ids.size === 0) return;
    try {
      const map = await rpc("catalog.resolveItems", { ids: Array.from(ids) });
      Object.entries(map || {}).forEach(([k, v]) => {
        state.itemMeta[k] = v;
        if (v?.name) state.itemNames[k] = v.name;
      });
    } catch {}
  }

  function itemName(tplId) {
    return state.itemMeta[tplId]?.name || state.itemNames[tplId] || (tplId === 1000 ? "草莓" : tplId === 10400 ? "残破的牛皮背心" : `#${tplId}`);
  }

  function renderGm(snap) {
    const shortName = snap.dbPath ? snap.dbPath.split(/[\\/]/).pop() : "未选择";
    document.getElementById("homeDbLabel").textContent = snap.exists ? shortName : "不存在";
    document.getElementById("homeDbMeta").textContent = snap.exists
      ? `v${snap.schemaVersion} · 账号 ${snap.accounts.length} / 角色 ${snap.characters.length}`
      : "请在 GM 工具选择存档";

    const badge = document.getElementById("gmDbBadge");
    if (!snap.exists) {
      badge.className = "badge fail";
      badge.textContent = "库文件不存在";
      return;
    }
    badge.className = `badge ${snap.isSupported115Us ? "ok" : "warn"}`;
    badge.textContent = `${snap.isSupported115Us ? "DF15" : "自定义"} · v${snap.schemaVersion} · ${snap.integrityCheck}`;
    updateGmDbSyncBanner();

    // Maintain active role
    if (!snap.characters.some((c) => c.id === state.activeRoleId)) {
      state.activeRoleId = snap.characters[0]?.id || 0;
    }
    const roleSel = document.getElementById("gmActiveRole");
    roleSel.innerHTML = snap.characters.map((c) => `<option value="${c.id}">#${c.id} ${esc(c.name)} (Lv.${c.level})</option>`).join("") || `<option value="0">(无角色)</option>`;
    roleSel.value = String(state.activeRoleId);

    const accOpts = snap.accounts.map((a) => `<option value="${a.id}">#${a.id} ${esc(a.name)}</option>`).join("") || `<option value="">(无账号)</option>`;
    document.getElementById("gmNewRoleAcc").innerHTML = accOpts;
    document.getElementById("gmResetAccId").innerHTML = accOpts;

    renderGmBagAndEquip();
    renderGmRoles();
    renderGmAccounts();
    renderGmBackups();
  }

  function renderGmBagAndEquip() {
    const snap = state.gm;
    if (!snap) return;
    const roleId = state.activeRoleId;

    // Equipment strip
    const equips = snap.equipment.filter((e) => e.roleId === roleId);
    const eqWrap = document.getElementById("gmEquipSlots");
    if (!equips.length) {
      eqWrap.innerHTML = `<span class="equip-empty">当前角色未穿戴装备</span>`;
    } else {
      eqWrap.innerHTML = equips.map((eq) => `
        <button class="equip-slot-pill" data-equip-slot="${eq.slot}" data-equip-tpl="${eq.templateId}" data-equip-space="${esc(eq.space || "equip")}" title="点击查看或卸下">
          <span class="badge ${eq.space === "worn_avatar" ? "info" : "ok"}">${eq.space === "worn_avatar" ? "装扮" : "槽"}${eq.slot}</span>
          <span>${esc(itemName(eq.templateId))}</span>
          ${eq.space === "worn_avatar" ? "" : `<span style="opacity:.6">(${eq.durability})</span>`}
        </button>
      `).join("");
    }

    // Bag 8x5 grid (supports Space 0 tabs + Space 1 avatar bag)
    const tabDef = BAG_TAB_DEFS[state.bagTab] || BAG_TAB_DEFS.equip;
    const sourceList = tabDef.space === "avatar" ? (snap.avatarInventory || []) : (snap.inventory || []);
    const roleItems = sourceList.filter((i) => i.roleId === roleId);
    const itemsMap = new Map();
    let maxSlot = tabDef.start + tabDef.count - 1;
    roleItems.forEach((i) => {
      itemsMap.set(i.slot, i);
      if (tabDef.space === "avatar" && i.slot > maxSlot) maxSlot = Math.ceil(i.slot / 8) * 8;
    });
    const start = tabDef.start;
    const end = maxSlot;

    let html = "";
    for (let s = start; s <= end; s++) {
      const it = itemsMap.get(s);
      const isSel = state.selectedSlot === s;
      if (it) {
        const nm = itemName(it.templateId);
        const meta = state.itemMeta[it.templateId];
        const rar = meta?.rarity ?? 0;
        const ic = meta?.iconPath ? iconUrl(meta.iconPath, meta.iconFrame || 0) : "";
        html += `
          <div class="bag-cell occupied rar-${rar} ${isSel ? "selected" : ""}" data-bag-slot="${s}" title="[槽 ${s}] ${esc(nm)} (ID:${it.templateId}, 数量:${it.data}, 耐久:${it.durability})">
            <span class="cell-slot">${s}</span>
            ${ic ? `<img class="cell-icon" loading="lazy" src="${ic}" alt="" onerror="this.remove()" />` : `<span class="cell-name">${esc(nm.slice(0, 6))}</span>`}
            ${it.data > 0 ? `<span class="cell-qty">${it.data}</span>` : ""}
          </div>`;
      } else {
        html += `
          <div class="bag-cell ${isSel ? "selected" : ""}" data-bag-slot="${s}" title="空槽位 ${s}（点击指定为发放目标）">
            <span class="cell-slot">${s}</span>
          </div>`;
      }
    }
    document.getElementById("gmBagGrid").innerHTML = html;

    const activeRole = snap.characters.find((c) => c.id === roleId);
    const sendTarget = document.getElementById("avatarSendTarget");
    if (sendTarget) sendTarget.textContent = activeRole ? `实时发送至：#${activeRole.id} ${activeRole.name}` : "实时发送至：未选择角色";

    const tag = document.getElementById("gmSelectedSlotTag");
    tag.textContent = state.selectedSlot ? `目标槽位 #${state.selectedSlot}` : "自动寻空槽";
    renderSlotInspector();
  }

  function renderSlotInspector() {
    const box = document.getElementById("gmSlotInspector");
    const s = state.selectedSlot;
    if (!s || !state.gm) {
      box.innerHTML = `<div class="inspector-empty">点击左侧物品一键发放，或点击任意背包格子查看详情、修改数量/耐久、穿戴或删除。</div>`;
      return;
    }
    const tabDef = BAG_TAB_DEFS[state.bagTab] || BAG_TAB_DEFS.equip;
    const curSpace = tabDef.space;
    const sourceList = curSpace === "avatar" ? (state.gm.avatarInventory || []) : (state.gm.inventory || []);
    const it = sourceList.find((x) => x.roleId === state.activeRoleId && x.slot === s);
    if (!it) {
      box.innerHTML = `
        <div class="inspector-head">
          <strong>${tabDef.label} · 空槽位 #${s}</strong>
          <button class="btn-sm" id="btnClearSelSlot">取消指定</button>
        </div>
        <div class="inspector-empty">已将${tabDef.label}槽位 #${s} 设为发放目标；点击左侧对应物品的「发放」按钮将直接写入此槽位。</div>`;
      document.getElementById("btnClearSelSlot")?.addEventListener("click", () => { state.selectedSlot = null; renderGmBagAndEquip(); });
      return;
    }

    const canEquip10400 = curSpace === "bag" && it.templateId === 10400 && s >= 9 && s <= 48;
    box.innerHTML = `
      <div class="inspector-head">
        <strong>${tabDef.label} #${s} · ${esc(itemName(it.templateId))}</strong>
        <span class="badge info">ID ${it.templateId} · Rev ${it.revision}</span>
      </div>
      <div class="inspector-inputs">
        <div><label>模板 ID</label><input type="number" id="inspTpl" value="${it.templateId}" /></div>
        <div><label>${curSpace === "avatar" ? "选项值" : "数量 / Data"}</label><input type="number" id="inspData" value="${it.data}" /></div>
        <div><label>耐久</label><input type="number" id="inspDura" value="${it.durability}" ${curSpace === "avatar" ? "disabled" : ""} /></div>
      </div>
      <div class="btn-row">
        <button class="btn-gold btn-sm-h" id="btnInspSave">保存修改</button>
        ${canEquip10400 ? `<button class="btn-gold-outline btn-sm-h" id="btnInspEquip">穿戴到槽14</button>` : ""}
        <button class="btn-danger-sm" id="btnInspDel">删除物品</button>
        <button class="btn-sm" id="btnClearSelSlot" style="margin-left:auto">取消选中</button>
      </div>`;

    document.getElementById("btnClearSelSlot")?.addEventListener("click", () => { state.selectedSlot = null; renderGmBagAndEquip(); });
    document.getElementById("btnInspSave")?.addEventListener("click", async () => {
      try {
        const r = await rpc("gm.upsertItem", {
          dbPath: state.activeDbPath, roleId: state.activeRoleId, space: curSpace, slot: s,
          templateId: Number(document.getElementById("inspTpl").value),
          data: Number(document.getElementById("inspData").value),
          durability: Number(document.getElementById("inspDura").value)
        });
        state.gm = r.snapshot;
        await resolveMissingItemNames(r.snapshot);
        renderGm(r.snapshot);
        gmFeedback(`${tabDef.label}槽位 #${s} 已更新`, r.liveSync);
      } catch (e) { toast(e.message, "error"); }
    });
    document.getElementById("btnInspEquip")?.addEventListener("click", async () => {
      try {
        const r = await rpc("gm.toggleCoat10400", { dbPath: state.activeDbPath, roleId: state.activeRoleId, bagSlot: s, equip: true });
        state.gm = r.snapshot;
        renderGm(r.snapshot);
        gmFeedback("已穿戴 10400 上衣至装备槽 14", r.liveSync);
      } catch (e) { toast(e.message, "error"); }
    });
    document.getElementById("btnInspDel")?.addEventListener("click", async () => {
      try {
        const r = await rpc("gm.deleteItem", { dbPath: state.activeDbPath, roleId: state.activeRoleId, space: curSpace, slot: s });
        state.gm = r.snapshot;
        state.selectedSlot = null;
        renderGm(r.snapshot);
        gmFeedback(`已移除${tabDef.label}槽位 #${s} 物品`, r.liveSync);
      } catch (e) { toast(e.message, "error"); }
    });
  }

  const JOB_DEFS = [
    { id: 0, name: "男鬼剑士", advs: ["未转职", "剑魂", "鬼泣", "狂战士", "阿修罗", "剑影"] },
    { id: 1, name: "女格斗家", advs: ["未转职", "气功师", "散打", "街霸", "柔道家"] },
    { id: 2, name: "男神枪手", advs: ["未转职", "漫游枪手", "枪炮师", "机械师", "弹药专家", "合金战士"] },
    { id: 3, name: "女魔法师", advs: ["未转职", "元素师", "召唤师", "战斗法师", "魔道学者", "小魔女"] },
    { id: 4, name: "男圣职者", advs: ["未转职", "圣骑士", "蓝拳圣使", "驱魔师", "复仇者"] },
    { id: 5, name: "女神枪手", advs: ["未转职", "漫游枪手", "枪炮师", "机械师", "弹药专家"] },
    { id: 6, name: "暗夜使者", advs: ["未转职", "刺客", "死灵术士", "忍者", "影舞者"] },
    { id: 7, name: "男格斗家", advs: ["未转职", "气功师", "散打", "街霸", "柔道家"] },
    { id: 8, name: "男魔法师", advs: ["未转职", "元素爆破师", "冰结师", "血法师", "逐风者", "次元行者"] },
    { id: 9, name: "黑暗武士", advs: ["黑暗武士"] },
    { id: 10, name: "缔造者", advs: ["缔造者"] },
    { id: 11, name: "女鬼剑士", advs: ["未转职", "驭剑士", "暗殿骑士", "契魔者", "流浪武士", "刃影"] },
    { id: 12, name: "守护者", advs: ["未转职", "精灵骑士", "混沌魔灵", "帕拉丁", "龙骑士"] },
    { id: 13, name: "魔枪士", advs: ["未转职", "征战者", "决战者", "狩猎者", "暗枪士"] },
    { id: 14, name: "女圣职者", advs: ["未转职", "圣骑士", "异端审判者", "巫女", "诱魔者"] },
    { id: 15, name: "枪剑士", advs: ["未转职", "特工", "战线佣兵", "暗刃", "源能专家"] },
    { id: 16, name: "弓箭手", advs: ["未转职", "缪斯", "旅人", "猎人", "妖护使", "奇美拉"] },
    { id: 17, name: "帝国骑士", advs: ["帝国骑士"] }
  ];
  const AWAK_LABELS = ["未觉醒", "一觉", "二觉", "三觉"];

  function populateProfJobSelect() {
    const sel = document.getElementById("gmProfJob");
    if (!sel || sel.options.length > 0) return;
    sel.innerHTML = JOB_DEFS.map((j) => `<option value="${j.id}">${esc(j.name)}</option>`).join("");
  }

  function populateProfAdvSelect(jobId, selectedAdv = 0) {
    const sel = document.getElementById("gmProfAdv");
    if (!sel) return;
    const def = JOB_DEFS.find((j) => j.id === Number(jobId)) || JOB_DEFS[0];
    sel.innerHTML = def.advs.map((label, idx) => `<option value="${idx}">${esc(label)}</option>`).join("");
    sel.value = String(selectedAdv >= 0 && selectedAdv < def.advs.length ? selectedAdv : 0);
  }

  function formatRoleClassBadge(prof) {
    if (!prof) return "男鬼剑士 · 未转职";
    const def = JOB_DEFS.find((j) => j.id === prof.job) || JOB_DEFS[0];
    const advName = def.advs[prof.adv] || def.advs[0];
    const awak = prof.awakening > 0 ? ` · ${AWAK_LABELS[prof.awakening] || ""}` : "";
    return `${def.name} · ${advName}${awak}`;
  }

  function renderGmRoles() {
    const snap = state.gm;
    if (!snap) return;
    populateProfJobSelect();
    const grid = document.getElementById("gmRoleCards");
    grid.innerHTML = snap.characters.map((c) => {
      const sel = c.id === state.activeRoleId;
      const p = c.profile || { level: c.level, gold: 0, cera: 0, fame: 0 };
      const hpPct = c.vitals?.hpMax ? Math.min(100, Math.round((c.vitals.hp / c.vitals.hpMax) * 100)) : 100;
      const mpPct = c.vitals?.mpMax ? Math.min(100, Math.round((c.vitals.mp / c.vitals.mpMax) * 100)) : 100;
      return `
        <div class="role-card ${sel ? "selected" : ""}" data-select-role="${c.id}">
          <div class="role-card-head">
            <strong>${esc(c.name)}</strong>
            <span class="badge ${sel ? "ok" : "info"}">Lv.${p.level}</span>
          </div>
          <div class="role-card-sub">${esc(formatRoleClassBadge(c.profile))} · 账号 ${esc(c.accountName)}</div>
          <div class="role-card-meta-row">
            <span>金币 ${(p.gold || 0).toLocaleString()}</span>
            <span class="cera">点券 ${(p.cera || 0).toLocaleString()}</span>
            <span class="fame">名望 ${(p.fame || 0).toLocaleString()}</span>
          </div>
          <div class="role-card-sub">${c.town != null ? `Town ${c.town} · Area ${c.area} (${c.nativeX}, ${c.nativeY})` : `(${c.x}, ${c.y})`}</div>
          ${c.vitals ? `
            <div class="bar-row"><span>HP</span><div class="bar-track"><div class="bar-fill hp" style="width:${hpPct}%"></div></div><span>${c.vitals.hp}/${c.vitals.hpMax}</span></div>
            <div class="bar-row"><span>MP</span><div class="bar-track"><div class="bar-fill mp" style="width:${mpPct}%"></div></div><span>${c.vitals.mp}/${c.vitals.mpMax}</span></div>
          ` : ""}
        </div>`;
    }).join("") || `<div class="card">暂无角色，请点击右上角「+ 新建角色」。</div>`;

    const active = snap.characters.find((c) => c.id === state.activeRoleId);
    document.getElementById("gmTpRoleName").textContent = active ? `#${active.id} ${active.name}` : "--";
    document.getElementById("gmProfRoleBadge").textContent = active ? `#${active.id} ${active.name}` : "--";
    if (active) {
      document.getElementById("gmTpTown").value = active.town ?? 38;
      document.getElementById("gmTpArea").value = active.area ?? 0;
      document.getElementById("gmTpX").value = active.nativeX ?? active.x ?? 561;
      document.getElementById("gmTpY").value = active.nativeY ?? active.y ?? 234;

      const p = active.profile || {};
      document.getElementById("gmProfJob").value = String(p.job ?? 0);
      populateProfAdvSelect(p.job ?? 0, p.adv ?? 0);
      document.getElementById("gmProfAwak").value = String(p.awakening ?? 0);
      document.getElementById("gmProfLevel").value = p.level ?? active.level ?? 1;
      document.getElementById("gmProfExp").value = p.exp ?? 0;
      document.getElementById("gmProfFame").value = p.fame ?? 0;
      document.getElementById("gmProfGold").value = p.gold ?? 100000;
      document.getElementById("gmProfCera").value = p.cera ?? 0;
      document.getElementById("gmProfSp").value = p.sp ?? 0;
      document.getElementById("gmProfTp").value = p.tp ?? 0;
      document.getElementById("gmProfFatUsed").value = p.fatigueUsed ?? 0;
      document.getElementById("gmProfFatMax").value = p.fatigueMax ?? 156;

      const st = active.stats || {};
      document.getElementById("gmStatsEnabled").checked = Boolean(st.enabled);
      document.getElementById("gmStHpMax").value = st.hpMax ?? active.vitals?.hpMax ?? 5200;
      document.getElementById("gmStMpMax").value = st.mpMax ?? active.vitals?.mpMax ?? 4800;
      document.getElementById("gmStStr").value = st.str ?? 1015;
      document.getElementById("gmStInt").value = st.intl ?? 1015;
      document.getElementById("gmStVit").value = st.vit ?? 985;
      document.getElementById("gmStSpr").value = st.spr ?? 985;
      document.getElementById("gmStFire").value = st.elemFire ?? 0;
      document.getElementById("gmStWater").value = st.elemWater ?? 0;
      document.getElementById("gmStLight").value = st.elemLight ?? 200;
      document.getElementById("gmStDark").value = st.elemDark ?? -200;
      document.getElementById("gmStMove").value = st.moveSpeed ?? 8500;
      document.getElementById("gmStAtk").value = st.attackSpeed ?? 8500;
      document.getElementById("gmStCast").value = st.castSpeed ?? 7000;
      document.getElementById("gmStHr").value = st.hitRecovery ?? 6000;
      document.getElementById("gmStJump").value = st.jumpPower ?? 4300;
      document.getElementById("gmStInv").value = st.inventoryLimit ?? 480000;

      document.getElementById("gmVHp").value = active.vitals?.hp ?? st.hpMax ?? 5200;
      document.getElementById("gmVMp").value = active.vitals?.mp ?? st.mpMax ?? 4800;
      document.getElementById("gmVHpMax").value = active.vitals?.hpMax ?? st.hpMax ?? 5200;
      document.getElementById("gmVMpMax").value = active.vitals?.mpMax ?? st.mpMax ?? 4800;
    }

    const qBody = document.getElementById("gmQuestsTbody");
    if (qBody) {
      const qs = (snap.quests || []).filter((q) => q.roleId === state.activeRoleId);
      qBody.innerHTML = qs.map((q) => {
        const badgeCls = q.status === "completed" ? "ok" : q.status === "active" ? "warn" : "info";
        const statusTxt = q.status === "completed" ? "已完成" : q.status === "active" ? "进行中" : "可接取";
        const rewardTxt = (q.expReward || q.goldReward) ? `+${q.expReward}EXP / +${q.goldReward}金` : "--";
        return `
          <tr>
            <td><code>#${q.questId}</code></td>
            <td>${esc(q.title)} <span class="sub-text">Lv.${q.minLevel}</span></td>
            <td class="sub-text">${rewardTxt}</td>
            <td><span class="badge ${badgeCls}">${statusTxt}</span></td>
            <td>
              <div class="btn-row">
                ${q.status !== "completed" ? `<button class="btn-gold btn-sm-h" data-quest-act="completed" data-qid="${q.questId}">完成</button>` : ""}
                ${q.status === "available" ? `<button class="btn-sm" data-quest-act="active" data-qid="${q.questId}">接取</button>` : ""}
                ${q.status !== "available" ? `<button class="btn-sm" data-quest-act="reset" data-qid="${q.questId}">重置</button>` : ""}
              </div>
            </td>
          </tr>`;
      }).join("") || `<tr><td colspan="5">暂无任务记录</td></tr>`;
    }
  }

  function renderGmAccounts() {
    const snap = state.gm;
    if (!snap) return;
    document.getElementById("gmAccountsTbody").innerHTML = snap.accounts.map((a) => `
      <tr>
        <td>${a.id}</td>
        <td><strong>${esc(a.name)}</strong></td>
        <td>${a.characterCount}</td>
        <td>
          <label class="switch" title="关闭 Recommended Content Guide 弹窗 (Option198)">
            <input type="checkbox" data-opt198-acc="${a.id}" ${a.option198 === 1 ? "checked" : ""} /><i></i>
          </label>
        </td>
        <td>${a.optionCount}</td>
        <td><button class="btn-sm" data-use-acc="${esc(a.name)}">设为启动账号</button></td>
      </tr>
    `).join("") || `<tr><td colspan="6">暂无账号记录</td></tr>`;

    const tuts = snap.tutorials.filter((t) => t.roleId === state.activeRoleId);
    document.getElementById("gmTutChips").innerHTML = tuts.length
      ? tuts.map((t) => `<span class="badge ${t.completed ? "ok" : "warn"}">Guide #${t.guideIndex} · ${t.completed ? "已完成" : "未完成"}</span>`).join("")
      : `<span class="sub-text">当前角色暂无已保存引导标记</span>`;
  }

  function renderGmBackups() {
    const snap = state.gm;
    if (!snap) return;
    document.getElementById("gmBackupsTbody").innerHTML = snap.backups.map((b) => `
      <tr>
        <td>${esc(b.fileName)}</td>
        <td>${esc(b.createdAt)}</td>
        <td>${fmtBytes(b.sizeBytes)}</td>
        <td><code>${esc(b.sha256.slice(0, 14))}</code></td>
        <td><button class="btn-sm" data-restore-bak="${esc(b.path)}">回滚恢复</button></td>
      </tr>
    `).join("") || `<tr><td colspan="5">尚无快照备份</td></tr>`;
  }

  // GM events
  document.getElementById("gmDbSelect").addEventListener("change", async (e) => {
    state.activeDbPath = e.target.value;
    await saveConfigPartial((c) => { c.activeDbPath = state.activeDbPath; });
    refreshGm();
  });
  document.getElementById("btnGmSwitchLiveDb")?.addEventListener("click", async () => {
    const target = getPreferredLiveDb();
    if (!target) { toast("未找到可用的宿主机工作库", "error"); return; }
    state.activeDbPath = target;
    await saveConfigPartial((c) => { c.activeDbPath = target; });
    await refreshGm();
    toast(`已切换至 ${target.split(/[\\/]/).pop()}`, "ok");
  });
  document.getElementById("gmActiveRole").addEventListener("change", (e) => {
    state.activeRoleId = Number(e.target.value) || 0;
    state.selectedSlot = null;
    renderGmBagAndEquip();
    renderGmRoles();
    renderGmAccounts();
  });
  document.getElementById("btnGmRefresh").addEventListener("click", refreshGm);
  document.getElementById("btnGmLiveSync")?.addEventListener("click", async () => {
    try {
      const r = await rpc("gm.liveSync", { dbPath: state.activeDbPath, roleId: state.activeRoleId, scope: "all" });
      if (r.snapshot) { state.gm = r.snapshot; renderGm(r.snapshot); }
      gmFeedback("在线同步完成", r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnGmBrowseDb").addEventListener("click", async () => {
    const r = await rpc("dialog.pickFile", { title: "选择 115US SQLite 数据库", filter: "SQLite (*.sqlite;*.db)|*.sqlite;*.db|所有文件 (*.*)|*.*" });
    if (r.path) { state.activeDbPath = r.path; await saveConfigPartial((c) => { c.activeDbPath = r.path; }); refreshGm(); }
  });
  async function doBackup() {
    try { const b = await rpc("gm.backup", { dbPath: state.activeDbPath, tag: "manual" }); toast(`已备份: ${b.fileName}`, "ok"); refreshGm(); }
    catch (e) { toast(e.message, "error"); }
  }
  document.getElementById("btnGmRepairBag")?.addEventListener("click", async () => {
    if (!state.activeRoleId) { toast("请先选择目标角色", "error"); return; }
    try {
      const r = await rpc("gm.repairInventory", { dbPath: state.activeDbPath, roleId: state.activeRoleId });
      state.gm = r.snapshot;
      await resolveMissingItemNames(r.snapshot);
      if (r.movedToAvatar > 0) state.bagTab = "avatar";
      document.querySelectorAll(".bag-tab").forEach((t) => t.classList.toggle("active", t.dataset.bag === state.bagTab));
      renderGm(r.snapshot);
      const total = (r.movedToAvatar || 0) + (r.relocatedInBag || 0) + (r.normalized || 0);
      if (total === 0) toast("当前角色背包分类全部正确，无需修复", "ok");
      else gmFeedback(`已修复错位：${r.movedToAvatar} 件装扮移至装扮栏，${r.relocatedInBag} 件归位，${r.normalized} 件规范字段`, r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  });

  document.getElementById("btnGmBackupNow").addEventListener("click", doBackup);
  document.getElementById("btnGmBackupNow2").addEventListener("click", doBackup);

  document.getElementById("gmBagTabs").addEventListener("click", (e) => {
    const tab = e.target.closest(".bag-tab");
    if (!tab) return;
    state.bagTab = tab.dataset.bag;
    state.selectedSlot = null;
    document.querySelectorAll(".bag-tab").forEach((t) => t.classList.toggle("active", t === tab));
    renderGmBagAndEquip();
  });
  document.getElementById("gmBagGrid").addEventListener("click", (e) => {
    const cell = e.target.closest(".bag-cell");
    if (!cell) return;
    const slot = Number(cell.dataset.bagSlot);
    state.selectedSlot = state.selectedSlot === slot ? null : slot;
    renderGmBagAndEquip();
  });
  document.getElementById("gmEquipSlots").addEventListener("click", async (e) => {
    const pill = e.target.closest("[data-equip-slot]");
    if (!pill) return;
    if (pill.dataset.equipSpace === "worn_avatar") return;
    const tpl = Number(pill.dataset.equipTpl);
    if (tpl === 10400 && Number(pill.dataset.equipSlot) === 14) {
      if (!confirm("将 10400 测试上衣从装备槽 14 卸下到背包首个空槽 (9..48)？")) return;
      // find free bag slot 9..48
      const used = new Set(state.gm.inventory.filter((i) => i.roleId === state.activeRoleId).map((i) => i.slot));
      let bagSlot = 9;
      while (bagSlot <= 48 && used.has(bagSlot)) bagSlot++;
      try {
        const r = await rpc("gm.toggleCoat10400", { dbPath: state.activeDbPath, roleId: state.activeRoleId, bagSlot, equip: false });
        state.gm = r.snapshot;
        renderGm(r.snapshot);
        gmFeedback(`已卸下至背包槽 #${bagSlot}`, r.liveSync);
      } catch (err) { toast(err.message, "error"); }
    }
  });

  // Role cards & modals
  document.getElementById("gmRoleCards").addEventListener("click", (e) => {
    const card = e.target.closest("[data-select-role]");
    if (!card) return;
    state.activeRoleId = Number(card.dataset.selectRole);
    document.getElementById("gmActiveRole").value = String(state.activeRoleId);
    renderGmBagAndEquip();
    renderGmRoles();
    renderGmAccounts();
  });
  document.getElementById("btnOpenNewRoleModal").addEventListener("click", () => openModal("modalNewRole"));
  document.getElementById("btnOpenNewAccModal").addEventListener("click", () => openModal("modalAccount"));
  document.getElementById("btnOpenModImportModal").addEventListener("click", () => openModal("modalModImport"));

  document.getElementById("btnGmCreateRole").addEventListener("click", async () => {
    try {
      const r = await rpc("gm.createCharacter", {
        dbPath: state.activeDbPath,
        accountId: Number(document.getElementById("gmNewRoleAcc").value),
        name: document.getElementById("gmNewRoleName").value.trim(),
        initPrologue: document.getElementById("gmNewRolePrologue").checked
      });
      state.activeRoleId = r.id;
      state.gm = r.snapshot;
      renderGm(r.snapshot);
      closeAllModals();
      toast(`角色创建成功 (#${r.id})`, "ok");
    } catch (e) { toast(e.message, "error"); }
  });

  document.querySelectorAll(".tp-card[data-tp]").forEach((btn) => {
    btn.addEventListener("click", () => {
      const [t, a, x, y] = btn.dataset.tp.split(",");
      document.getElementById("gmTpTown").value = t;
      document.getElementById("gmTpArea").value = a;
      document.getElementById("gmTpX").value = x;
      document.getElementById("gmTpY").value = y;
    });
  });
  document.getElementById("btnGmTeleport").addEventListener("click", async () => {
    try {
      const r = await rpc("gm.updatePosition", {
        dbPath: state.activeDbPath, roleId: state.activeRoleId,
        town: Number(document.getElementById("gmTpTown").value),
        area: Number(document.getElementById("gmTpArea").value),
        x: Number(document.getElementById("gmTpX").value),
        y: Number(document.getElementById("gmTpY").value)
      });
      state.gm = r.snapshot;
      renderGm(r.snapshot);
      gmFeedback("角色坐标传送已保存", r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("gmProfJob").addEventListener("change", (e) => {
    populateProfAdvSelect(e.target.value, 0);
  });
  document.querySelectorAll("[data-set-lvl]").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.getElementById("gmProfLevel").value = btn.dataset.setLvl;
    });
  });
  document.querySelectorAll("[data-add-gold]").forEach((btn) => {
    btn.addEventListener("click", () => {
      const el = document.getElementById("gmProfGold");
      el.value = String(Math.min(4294967295, (Number(el.value) || 0) + Number(btn.dataset.addGold)));
    });
  });
  document.querySelectorAll("[data-set-gold]").forEach((btn) => {
    btn.addEventListener("click", () => { document.getElementById("gmProfGold").value = btn.dataset.setGold; });
  });
  document.querySelectorAll("[data-add-cera]").forEach((btn) => {
    btn.addEventListener("click", () => {
      const el = document.getElementById("gmProfCera");
      el.value = String(Math.min(4294967295, (Number(el.value) || 0) + Number(btn.dataset.addCera)));
    });
  });
  document.getElementById("btnGmFullFatigue").addEventListener("click", () => {
    document.getElementById("gmProfFatUsed").value = "0";
    if ((Number(document.getElementById("gmProfFatMax").value) || 0) < 156)
      document.getElementById("gmProfFatMax").value = "156";
  });
  document.getElementById("btnGmMaxSpTp").addEventListener("click", () => {
    document.getElementById("gmProfSp").value = "30000";
    document.getElementById("gmProfTp").value = "120";
  });
  document.getElementById("btnGmSaveProfile").addEventListener("click", async () => {
    try {
      const r = await rpc("gm.updateProfile", {
        dbPath: state.activeDbPath,
        roleId: state.activeRoleId,
        job: Number(document.getElementById("gmProfJob").value),
        adv: Number(document.getElementById("gmProfAdv").value),
        awakening: Number(document.getElementById("gmProfAwak").value),
        level: Number(document.getElementById("gmProfLevel").value),
        exp: Number(document.getElementById("gmProfExp").value),
        fame: Number(document.getElementById("gmProfFame").value),
        gold: Number(document.getElementById("gmProfGold").value),
        cera: Number(document.getElementById("gmProfCera").value),
        sp: Number(document.getElementById("gmProfSp").value),
        tp: Number(document.getElementById("gmProfTp").value),
        fatigueUsed: Number(document.getElementById("gmProfFatUsed").value),
        fatigueMax: Number(document.getElementById("gmProfFatMax").value)
      });
      state.gm = r.snapshot;
      renderGm(r.snapshot);
      gmFeedback("角色等级、转职与货币已保存", r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  });

  document.querySelectorAll("[data-stat-preset]").forEach((btn) => {
    btn.addEventListener("click", () => {
      const p = btn.dataset.statPreset;
      const presets = {
        default: { enabled: false, hpMax: 5200, mpMax: 4800, str: 1015, intl: 1015, vit: 985, spr: 985, ef: 0, ew: 0, el: 200, ed: -200, ms: 8500, as: 8500, cs: 7000, hr: 6000, jp: 4300, inv: 480000 },
        max:     { enabled: true,  hpMax: 185000, mpMax: 140000, str: 5200, intl: 5200, vit: 4800, spr: 4800, ef: 350, ew: 350, el: 350, ed: 350, ms: 12000, as: 12000, cs: 11000, hr: 9000, jp: 5200, inv: 1200000 },
        god:     { enabled: true,  hpMax: 999999, mpMax: 999999, str: 30000, intl: 30000, vit: 30000, spr: 30000, ef: 1000, ew: 1000, el: 1000, ed: 1000, ms: 20000, as: 20000, cs: 20000, hr: 20000, jp: 6500, inv: 9999999 }
      };
      const v = presets[p];
      if (!v) return;
      document.getElementById("gmStatsEnabled").checked = v.enabled;
      document.getElementById("gmStHpMax").value = v.hpMax;
      document.getElementById("gmStMpMax").value = v.mpMax;
      document.getElementById("gmVHp").value = v.hpMax;
      document.getElementById("gmVMp").value = v.mpMax;
      document.getElementById("gmStStr").value = v.str;
      document.getElementById("gmStInt").value = v.intl;
      document.getElementById("gmStVit").value = v.vit;
      document.getElementById("gmStSpr").value = v.spr;
      document.getElementById("gmStFire").value = v.ef;
      document.getElementById("gmStWater").value = v.ew;
      document.getElementById("gmStLight").value = v.el;
      document.getElementById("gmStDark").value = v.ed;
      document.getElementById("gmStMove").value = v.ms;
      document.getElementById("gmStAtk").value = v.as;
      document.getElementById("gmStCast").value = v.cs;
      document.getElementById("gmStHr").value = v.hr;
      document.getElementById("gmStJump").value = v.jp;
      document.getElementById("gmStInv").value = v.inv;
      toast("已填充属性预设，请点击「保存属性与 HP/MP」生效", "info");
    });
  });

  document.getElementById("btnGmSaveStats").addEventListener("click", async () => {
    try {
      const stats = {
        enabled: document.getElementById("gmStatsEnabled").checked,
        hpMax: Number(document.getElementById("gmStHpMax").value),
        mpMax: Number(document.getElementById("gmStMpMax").value),
        str: Number(document.getElementById("gmStStr").value),
        intl: Number(document.getElementById("gmStInt").value),
        vit: Number(document.getElementById("gmStVit").value),
        spr: Number(document.getElementById("gmStSpr").value),
        elemFire: Number(document.getElementById("gmStFire").value),
        elemWater: Number(document.getElementById("gmStWater").value),
        elemLight: Number(document.getElementById("gmStLight").value),
        elemDark: Number(document.getElementById("gmStDark").value),
        moveSpeed: Number(document.getElementById("gmStMove").value),
        attackSpeed: Number(document.getElementById("gmStAtk").value),
        castSpeed: Number(document.getElementById("gmStCast").value),
        hitRecovery: Number(document.getElementById("gmStHr").value),
        jumpPower: Number(document.getElementById("gmStJump").value),
        inventoryLimit: Number(document.getElementById("gmStInv").value)
      };
      const r = await rpc("gm.updateStats", { dbPath: state.activeDbPath, roleId: state.activeRoleId, stats, syncVitals: true });
      state.gm = r.snapshot;
      renderGm(r.snapshot);
      gmFeedback("角色属性与 HP/MP 已保存", r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  });

  document.getElementById("btnGmSaveVitals").addEventListener("click", async () => {
    try {
      const hpMax = Number(document.getElementById("gmStHpMax").value);
      const mpMax = Number(document.getElementById("gmStMpMax").value);
      const r = await rpc("gm.updateVitals", {
        dbPath: state.activeDbPath, roleId: state.activeRoleId,
        hp: Math.min(hpMax, Number(document.getElementById("gmVHp").value)),
        hpMax,
        mp: Math.min(mpMax, Number(document.getElementById("gmVMp").value)),
        mpMax
      });
      state.gm = r.snapshot;
      renderGm(r.snapshot);
      gmFeedback("HP / MP 已保存", r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  });

  async function applyQuestAction(qid, status) {
    try {
      const grantRewards = document.getElementById("gmQuestGrantRewards").checked;
      const r = await rpc("gm.setQuest", {
        dbPath: state.activeDbPath, roleId: state.activeRoleId,
        questId: Number(qid), status, progress: 1, grantRewards
      });
      state.gm = r.snapshot;
      renderGm(r.snapshot);
      gmFeedback(`任务 #${qid} 已${status === "completed" ? "完成" : status === "active" ? "接取" : "重置"}`, r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  }
  document.getElementById("gmQuestsTbody").addEventListener("click", (e) => {
    const btn = e.target.closest("[data-quest-act]");
    if (!btn) return;
    applyQuestAction(btn.dataset.qid, btn.dataset.questAct);
  });
  document.getElementById("btnGmQuestAcceptCustom").addEventListener("click", () => {
    const id = Number(document.getElementById("gmQuestCustomId").value);
    if (!id) { toast("请输入有效的任务 ID", "error"); return; }
    applyQuestAction(id, "active");
  });
  document.getElementById("btnGmQuestFinishCustom").addEventListener("click", () => {
    const id = Number(document.getElementById("gmQuestCustomId").value);
    if (!id) { toast("请输入有效的任务 ID", "error"); return; }
    applyQuestAction(id, "completed");
  });
  document.getElementById("btnGmQuestResetCustom").addEventListener("click", () => {
    const id = Number(document.getElementById("gmQuestCustomId").value);
    if (!id) { toast("请输入有效的任务 ID", "error"); return; }
    applyQuestAction(id, "reset");
  });
  document.getElementById("btnGmFinishActiveQuests").addEventListener("click", async () => {
    try {
      const grantRewards = document.getElementById("gmQuestGrantRewards").checked;
      const r = await rpc("gm.completeAllQuests", { dbPath: state.activeDbPath, roleId: state.activeRoleId, includeCatalog: false, grantRewards });
      state.gm = r.snapshot; renderGm(r.snapshot);
      gmFeedback(`已完成 ${r.completedCount} 个进行中任务`, r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnGmFinishAllQuests").addEventListener("click", async () => {
    try {
      const grantRewards = document.getElementById("gmQuestGrantRewards").checked;
      const r = await rpc("gm.completeAllQuests", { dbPath: state.activeDbPath, roleId: state.activeRoleId, includeCatalog: true, grantRewards });
      state.gm = r.snapshot; renderGm(r.snapshot);
      gmFeedback(`已一键完成全部主线任务（${r.completedCount} 项）`, r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnGmSkipAllTut").addEventListener("click", async () => {
    try {
      const r = await rpc("gm.completeAllTutorials", { dbPath: state.activeDbPath, roleId: state.activeRoleId });
      state.gm = r.snapshot; renderGm(r.snapshot);
      toast("已一键跳过新手引导", "ok");
    } catch (e) { toast(e.message, "error"); }
  });

  document.getElementById("btnGmCreateAcc").addEventListener("click", async () => {
    try {
      const r = await rpc("gm.createAccount", {
        dbPath: state.activeDbPath,
        username: document.getElementById("gmNewAccUser").value.trim(),
        password: document.getElementById("gmNewAccPass").value
      });
      state.gm = r.snapshot;
      renderGm(r.snapshot);
      toast(`账号创建成功 (#${r.id})`, "ok");
    } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnGmVerifyAcc").addEventListener("click", async () => {
    try {
      const r = await rpc("gm.verifyAccount", {
        dbPath: state.activeDbPath,
        username: document.getElementById("gmNewAccUser").value.trim(),
        password: document.getElementById("gmNewAccPass").value
      });
      toast(r.verified ? "PBKDF2 密码校验通过！" : "校验失败：账号或密码不匹配", r.verified ? "ok" : "error");
    } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnGmResetPass").addEventListener("click", async () => {
    try {
      const r = await rpc("gm.resetPassword", {
        dbPath: state.activeDbPath,
        accountId: Number(document.getElementById("gmResetAccId").value),
        password: document.getElementById("gmResetAccPass").value
      });
      state.gm = r.snapshot;
      renderGm(r.snapshot);
      toast("密码已重置", "ok");
    } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("gmAccountsTbody").addEventListener("click", async (e) => {
    const btn = e.target.closest("[data-use-acc]");
    if (btn) {
      await saveConfigPartial((c) => { c.launchArgs.userId = btn.dataset.useAcc; });
      toast(`已将启动账号设为 ${btn.dataset.useAcc}`, "ok");
    }
  });
  document.getElementById("gmAccountsTbody").addEventListener("change", async (e) => {
    const sw = e.target.closest("[data-opt198-acc]");
    if (!sw) return;
    const val = sw.checked ? 1 : 0;
    try {
      const r = await rpc("gm.setOption198", { dbPath: state.activeDbPath, accountId: Number(sw.dataset.opt198Acc), value: val });
      state.gm = r.snapshot;
      renderGm(r.snapshot);
      toast(`Option198 已设为 ${val}`, "ok");
    } catch (err) { toast(err.message, "error"); sw.checked = !sw.checked; }
  });

  async function setTutorial(done) {
    try {
      const r = await rpc("gm.setTutorial", {
        dbPath: state.activeDbPath, roleId: state.activeRoleId,
        guideIndex: Number(document.getElementById("gmTutIdx").value), completed: done
      });
      state.gm = r.snapshot;
      renderGmAccounts();
      toast("引导标记已更新", "ok");
    } catch (e) { toast(e.message, "error"); }
  }
  document.getElementById("btnGmTutDone").addEventListener("click", () => setTutorial(true));
  document.getElementById("btnGmTutUndo").addEventListener("click", () => setTutorial(false));

  document.getElementById("gmBackupsTbody").addEventListener("click", async (e) => {
    const btn = e.target.closest("[data-restore-bak]");
    if (!btn) return;
    if (!confirm("确定用该快照覆盖当前数据库？（覆盖前会自动备份当前状态）")) return;
    try {
      const snap = await rpc("gm.restore", { backupPath: btn.dataset.restoreBak, dbPath: state.activeDbPath });
      state.gm = snap;
      renderGm(snap);
      toast("已回滚数据库", "ok");
    } catch (err) { toast(err.message, "error"); }
  });

  // HTTP API debugger
  document.querySelectorAll("[data-api]").forEach((btn) => {
    btn.addEventListener("click", () => {
      const [m, p, b] = btn.dataset.api.split("|");
      document.getElementById("httpMethod").value = m;
      document.getElementById("httpPath").value = p;
      document.getElementById("httpBody").value = b;
    });
  });
  document.getElementById("btnHttpSend").addEventListener("click", async () => {
    const out = document.getElementById("httpOutput");
    out.textContent = "请求发送中...";
    try {
      const r = await rpc("runtime.httpApi", {
        method: document.getElementById("httpMethod").value,
        path: document.getElementById("httpPath").value,
        formBody: document.getElementById("httpBody").value,
        bearerToken: document.getElementById("httpToken").value
      });
      out.textContent = `HTTP ${r.status} ${r.reason}\n\n${r.body}`;
      try {
        const parsed = JSON.parse(r.body);
        if (parsed.token) { document.getElementById("httpToken").value = parsed.token; toast("已提取 Bearer Token", "ok"); }
      } catch {}
    } catch (e) { out.textContent = "请求失败: " + e.message; }
  });

  // ==================== ITEM CATALOG & FILTERING ====================
  async function refreshCatalogStatusAndQuery() {
    try {
      state.catalogStatus = await rpc("catalog.status");
      const btn = document.getElementById("btnSyncPvf");
      if (state.catalogStatus.indexedFromPvf) {
        btn.textContent = `重同步 PVF (${state.catalogStatus.totalItems.toLocaleString()})`;
      } else {
        btn.textContent = state.catalogStatus.pvfAvailable ? "同步 PVF 物品库" : "PVF 组件未就绪";
      }
      await queryCatalog();
    } catch (e) { toast("物品库读取失败: " + e.message, "error"); }
  }

  async function queryCatalog() {
    const c = state.cat;
    const res = await rpc("catalog.query", {
      keyword: c.keyword,
      category: c.category,
      slot: c.slot,
      itemType: c.itemType,
      job: c.job,
      rarity: c.rarity,
      minLevel: c.minLevel,
      maxLevel: c.maxLevel,
      sortBy: c.sortBy,
      onlyVerified: c.category === "verified",
      page: c.page,
      pageSize: c.pageSize
    });
    c.total = res.total;
    c.items = res.items || [];
    c.items.forEach((it) => {
      state.itemNames[it.id] = it.name;
      state.itemMeta[it.id] = { id: it.id, name: it.name, rarity: it.rarity, iconPath: it.iconPath, iconFrame: it.iconFrame, category: it.category, minLevel: it.minLevel };
    });

    const slotSel = document.getElementById("catSlotSelect");
    const slots = res.slots || [];
    const prevSlot = c.slot;
    if (slots.length === 0) {
      slotSel.innerHTML = `<option value="">无部位</option>`;
      slotSel.value = "";
      slotSel.disabled = true;
      c.slot = "";
    } else {
      slotSel.disabled = false;
      slotSel.innerHTML = `<option value="">全部部位</option>` + slots.map((s) => `<option value="${esc(s)}">${esc(s)}</option>`).join("");
      c.slot = slots.includes(prevSlot) ? prevSlot : "";
      slotSel.value = c.slot;
    }

    const typeSel = document.getElementById("catTypeSelect");
    const types = res.itemTypes || [];
    const prevType = c.itemType;
    if (types.length === 0) {
      typeSel.innerHTML = `<option value="">无类型</option>`;
      typeSel.value = "";
      typeSel.disabled = true;
      c.itemType = "";
    } else {
      typeSel.disabled = false;
      typeSel.innerHTML = `<option value="">全部类型</option>` + types.map((t) => `<option value="${esc(t)}">${esc(t)}</option>`).join("");
      c.itemType = types.includes(prevType) ? prevType : "";
      typeSel.value = c.itemType;
    }

    const totalPages = Math.max(1, Math.ceil(c.total / c.pageSize));
    document.getElementById("catCountLabel").textContent = `${c.total.toLocaleString()} 条`;
    document.getElementById("catPageInfo").textContent = `${c.page} / ${totalPages}`;
    document.getElementById("btnCatPrev").disabled = c.page <= 1;
    document.getElementById("btnCatNext").disabled = c.page >= totalPages;

    const grid = document.getElementById("gmCatalogGrid");
    if (!c.items.length) {
      grid.innerHTML = `<div class="inspector-empty" style="grid-column:1/-1;padding:18px;text-align:center;">
        未找到匹配物品。${!state.catalogStatus?.indexedFromPvf ? "点击右上角「同步 PVF 物品库」即可索引全量 115US 物品、图标、稀有度与套装。" : "可尝试切换分类、稀有度或清空筛选条件。"}
      </div>`;
      return;
    }

    grid.innerHTML = c.items.map((it) => {
      const rar = Math.max(0, Math.min(8, it.rarity || 0));
      const rarTxt = RARITY_LABELS[rar] || "普通";
      const ic = it.iconPath ? iconUrl(it.iconPath, it.iconFrame || 0) : "";
      const fallbackTag = (CAT_LABELS[it.category] || "物").slice(0, 2);
      const slotTypeTag = (it.itemSlot && it.itemType && it.itemSlot !== it.itemType)
        ? (it.category === "weapon" ? it.itemType : `${it.itemSlot}·${it.itemType}`)
        : (it.itemType || it.itemSlot || "");
      return `
      <div class="item-card rar-${rar}" data-item-id="${it.id}">
        <div class="item-card-top">
          <div class="item-icon-box rar-${rar}">
            ${ic ? `<img loading="lazy" src="${ic}" alt="" onerror="this.parentElement.textContent='${esc(fallbackTag)}'" />` : esc(fallbackTag)}
          </div>
          <div class="item-card-info">
            <div class="item-card-name" title="${esc(it.name)}${it.setName ? ` · ${esc(it.setName)}` : ""}">${esc(it.name)}</div>
            <div class="item-card-meta">
              <span>#${it.id}</span>
              ${it.minLevel > 0 ? `<span>Lv.${it.minLevel}</span>` : ""}
              ${slotTypeTag ? `<span class="item-tag-pill" title="${esc(slotTypeTag)}">${esc(slotTypeTag)}</span>` : ""}
              <span class="badge ${it.verified ? "ok" : "info"}">${it.verified ? "已核实" : esc(rarTxt)}</span>
            </div>
          </div>
        </div>
        <div class="item-card-actions">
          <input type="number" class="item-qty" value="${it.category === "consumable" ? (it.defaultData || 10) : (it.defaultDurability || 0)}" title="${it.category === "consumable" ? "数量" : "耐久"}" min="0" />
          ${it.category === "avatar" && it.job !== "common" ? `<button class="btn-sm" data-try-avatar="${esc(it.job)}" data-try-slot="${esc(it.avatarSlot || "")}" data-try-code="${esc(it.variationCode || "")}" data-try-tpl="${it.id}" data-try-name="${esc(it.name)}">试穿</button>` : ""}
          <button class="btn-gold" data-grant-idx="${it.id}" data-cat="${esc(it.category)}" data-btab="${esc(it.bagTab || "")}" data-tsp="${esc(it.targetSpace || "bag")}" ${it.targetSpace === "unsupported" ? 'title="该物品属于未支持的独立空间"' : ""}>${it.targetSpace === "unsupported" ? "暂不支持" : "发放"}</button>
        </div>
      </div>`;
    }).join("");
  }

  document.getElementById("catRarityChips").addEventListener("click", (e) => {
    const chip = e.target.closest(".r-chip");
    if (!chip) return;
    document.querySelectorAll("#catRarityChips .r-chip").forEach((c) => c.classList.toggle("active", c === chip));
    state.cat.rarity = Number(chip.dataset.rar);
    if (state.cat.category === "verified" && state.cat.rarity >= 0) {
      state.cat.category = "all";
      document.querySelectorAll("#catCategoryChips .f-chip").forEach((c) => c.classList.toggle("active", c.dataset.cat === "all"));
    }
    state.cat.page = 1;
    queryCatalog();
  });
  document.getElementById("catLevelSelect").addEventListener("change", (e) => {
    const [mn, mx] = e.target.value.split(",").map(Number);
    state.cat.minLevel = mn || 0; state.cat.maxLevel = mx || 0; state.cat.page = 1;
    queryCatalog();
  });
  document.getElementById("catSortSelect").addEventListener("change", (e) => {
    state.cat.sortBy = e.target.value || "default"; state.cat.page = 1;
    queryCatalog();
  });

  document.getElementById("btnSyncPvf").addEventListener("click", async () => {
    const btn = document.getElementById("btnSyncPvf");
    btn.disabled = true;
    document.getElementById("catProgressWrap").classList.remove("hidden");
    try {
      const st = await rpc("catalog.rebuild");
      state.catalogStatus = st;
      toast(`PVF 物品库同步完成，共 ${st.totalItems.toLocaleString()} 条！`, "ok");
      state.cat.page = 1;
      await refreshCatalogStatusAndQuery();
      await refreshGm();
      if (state.avatar.initialized) {
        await loadAvatarSets();
        await loadAvatarParts();
      }
    } catch (e) {
      toast("同步 PVF 失败: " + e.message, "error");
      document.getElementById("catProgressWrap").classList.add("hidden");
    } finally { btn.disabled = false; }
  });

  const debouncedCatSearch = debounce(() => {
    state.cat.keyword = document.getElementById("catSearchInput").value.trim();
    document.getElementById("btnCatClear").classList.toggle("hidden", !state.cat.keyword);
    state.cat.page = 1;
    queryCatalog();
  }, 220);
  document.getElementById("catSearchInput").addEventListener("input", debouncedCatSearch);
  document.getElementById("btnCatClear").addEventListener("click", () => {
    document.getElementById("catSearchInput").value = "";
    state.cat.keyword = "";
    document.getElementById("btnCatClear").classList.add("hidden");
    state.cat.page = 1;
    queryCatalog();
  });
  document.getElementById("catCategoryChips").addEventListener("click", (e) => {
    const chip = e.target.closest(".f-chip");
    if (!chip) return;
    document.querySelectorAll("#catCategoryChips .f-chip").forEach((c) => c.classList.toggle("active", c === chip));
    state.cat.category = chip.dataset.cat;
    state.cat.slot = "";
    state.cat.itemType = "";
    state.cat.page = 1;
    queryCatalog();
  });
  document.getElementById("catJobSelect").addEventListener("change", (e) => {
    state.cat.job = e.target.value; state.cat.slot = ""; state.cat.itemType = ""; state.cat.page = 1; queryCatalog();
  });
  document.getElementById("catSlotSelect").addEventListener("change", (e) => {
    state.cat.slot = e.target.value; state.cat.itemType = ""; state.cat.page = 1; queryCatalog();
  });
  document.getElementById("catTypeSelect").addEventListener("change", (e) => {
    state.cat.itemType = e.target.value; state.cat.page = 1; queryCatalog();
  });
  document.getElementById("btnCatPrev").addEventListener("click", () => { if (state.cat.page > 1) { state.cat.page--; queryCatalog(); } });
  document.getElementById("btnCatNext").addEventListener("click", () => { state.cat.page++; queryCatalog(); });

  document.getElementById("gmCatalogGrid").addEventListener("click", async (e) => {
    const tryBtn = e.target.closest("[data-try-avatar]");
    if (tryBtn) {
      document.querySelector('#gmSubTabs .sub-tab[data-sub="gm-avatar"]')?.click();
      await initAvatarRoomIfNeeded();
      const job = tryBtn.dataset.tryAvatar;
      const slot = tryBtn.dataset.trySlot;
      const code = tryBtn.dataset.tryCode;
      const tplId = Number(tryBtn.dataset.tryTpl) || 0;
      const dName = tryBtn.dataset.tryName || code;
      if (job && job !== state.avatar.jobId) {
        state.avatar.jobId = job;
        document.getElementById("avatarJobSelect").value = job;
        await onAvatarJobChanged();
      }
      if (slot && code) {
        state.avatar.slot = slot;
        state.avatar.worn[slot] = { code, pal: 0, paletteCount: 1, templateId: tplId > 0 ? tplId : null, displayName: dName, rarity: 0 };
        document.querySelectorAll(".a-tab").forEach((t) => t.classList.toggle("active", t.dataset.slot === slot));
        renderAvatarWornChips();
        reloadAvatarCompositeFrames();
        loadAvatarParts();
      }
      return;
    }

    const grantBtn = e.target.closest("[data-grant-idx]");
    if (!grantBtn) return;
    if (!state.activeRoleId) { toast("请先选择目标角色", "error"); return; }

    const card = grantBtn.closest(".item-card");
    const numVal = Number(card.querySelector(".item-qty")?.value) || 0;
    const isConsumable = grantBtn.dataset.cat === "consumable";
    const tplId = Number(grantBtn.dataset.grantIdx);
    const curTabDef = BAG_TAB_DEFS[state.bagTab] || BAG_TAB_DEFS.equip;
    const targetTab = grantBtn.dataset.btab || "";
    const allowExplicit = state.selectedSlot && targetTab && targetTab === state.bagTab;

    try {
      const r = await rpc("gm.grantAuto", {
        dbPath: state.activeDbPath,
        roleId: state.activeRoleId,
        templateId: tplId,
        data: isConsumable ? Math.max(1, numVal) : 0,
        durability: isConsumable ? 0 : Math.max(0, numVal),
        explicitSlot: allowExplicit ? state.selectedSlot : null,
        explicitSpace: allowExplicit ? curTabDef.space : ""
      });
      state.gm = r.snapshot;
      if (r.bagTab && BAG_TAB_DEFS[r.bagTab]) {
        state.bagTab = r.bagTab;
        document.querySelectorAll(".bag-tab").forEach((t) => t.classList.toggle("active", t.dataset.bag === state.bagTab));
      }
      await resolveMissingItemNames(r.snapshot);
      renderGm(r.snapshot);
      gmFeedback(`已发放「${itemName(tplId)}」至${r.tabLabel || "背包"} #${r.assignedSlot}`, r.liveSync);
    } catch (err) { toast(err.message, "error"); }
  });

  document.getElementById("btnCustomGrant").addEventListener("click", async () => {
    if (!state.activeRoleId) { toast("请先选择目标角色", "error"); return; }
    const slotRaw = document.getElementById("customItemSlot").value.trim();
    const tplId = Number(document.getElementById("customItemId").value);
    const data = Number(document.getElementById("customItemData").value) || 0;
    const dura = Number(document.getElementById("customItemDura").value) || 0;
    try {
      const r = await rpc("gm.grantAuto", {
        dbPath: state.activeDbPath, roleId: state.activeRoleId,
        templateId: tplId, data, durability: dura,
        explicitSlot: slotRaw ? Number(slotRaw) : null
      });
      state.gm = r.snapshot;
      if (r.bagTab && BAG_TAB_DEFS[r.bagTab]) {
        state.bagTab = r.bagTab;
        document.querySelectorAll(".bag-tab").forEach((t) => t.classList.toggle("active", t.dataset.bag === state.bagTab));
      }
      await resolveMissingItemNames(r.snapshot);
      renderGm(r.snapshot);
      gmFeedback(`已发放 #${tplId} 至${r.tabLabel || "背包"} #${r.assignedSlot}`, r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  });

  // ==================== AVATAR DYNAMIC PREVIEW ====================
  async function initAvatarRoomIfNeeded() {
    if (state.avatar.initialized) return;
    state.avatar.initialized = true;
    try {
      const jobs = await rpc("avatar.jobs");
      state.avatar.jobs = jobs || [];
      const sel = document.getElementById("avatarJobSelect");
      sel.innerHTML = jobs.map((j) => `<option value="${esc(j.id)}" ${j.available ? "" : "disabled"}>${esc(j.DisplayName || j.displayName)}${j.available ? "" : " (未找到NPK)"}</option>`).join("");
      const firstAvail = jobs.find((j) => j.available);
      if (firstAvail) {
        state.avatar.jobId = firstAvail.id;
        sel.value = firstAvail.id;
      }
      await onAvatarJobChanged();
      startAvatarLoop();
    } catch (e) { toast("初始化时装预览失败: " + e.message, "error"); }
  }

  async function onAvatarJobChanged() {
    const jInfo = state.avatar.jobs.find((j) => j.id === state.avatar.jobId);
    const defaultSkin = jInfo?.defaultSkinCode || "0000";
    state.avatar.worn = { skin: { code: defaultSkin, pal: 0, paletteCount: 1, displayName: "默认皮肤" } };
    state.avatar.page = 1;
    state.avatar.partSetIndex = 0;
    state.avatar.setVariants = [];
    state.avatar.activeVariantKey = "";
    state.avatar.colorSuffix = "";
    state.avatar.stepIdx = 0;
    renderAvatarSetColorBar();

    try {
      const anims = await rpc("avatar.animations", { job: state.avatar.jobId, frameCount: jInfo?.frameCount || 179 });
      state.avatar.animations = anims || [];
      if (!anims.some((a) => a.action === state.avatar.action)) {
        state.avatar.action = anims.find((a) => a.action === "rest")?.action || anims[0]?.action || "rest";
      }
      renderAvatarAnimPresets();
      renderAvatarWornChips();
      await loadAvatarSets();
      await loadAvatarParts();
      reloadAvatarCompositeFrames();
    } catch (e) { toast("加载职业动作失败: " + e.message, "error"); }
  }

  function renderAvatarAnimPresets() {
    const wrap = document.getElementById("avatarAnimPresets");
    wrap.innerHTML = state.avatar.animations.map((a) => `
      <button class="f-chip ${a.action === state.avatar.action ? "active" : ""}" data-anim="${esc(a.action)}">${esc(a.label)}</button>
    `).join("");
    const cur = getActiveAnim();
    const slider = document.getElementById("avatarFrameSlider");
    slider.max = String(Math.max(0, (cur?.frames?.length || 1) - 1));
    slider.value = String(Math.min(state.avatar.stepIdx, Number(slider.max)));
  }

  function getActiveAnim() {
    return state.avatar.animations.find((a) => a.action === state.avatar.action) || state.avatar.animations[0] || { frames: [0], delays: [200] };
  }

  async function loadAvatarSets() {
    const av = state.avatar;
    try {
      const sets = await rpc("avatar.sets", { job: av.jobId, rarity: av.rarity });
      av.sets = sets || [];
      const sel = document.getElementById("avatarSetSelect");
      sel.innerHTML = `<option value="0">${av.sets.length ? `全部套装 (${av.sets.length})` : "同步PVF后可筛选套装"}</option>` +
        av.sets.map((s) => `<option value="${s.partSetIndex}">[${RARITY_LABELS[s.rarity] || ""}] ${esc(s.setName)} (${s.pieceCount}部位)</option>`).join("");
      sel.value = av.sets.some((s) => s.partSetIndex === av.partSetIndex) ? String(av.partSetIndex) : "0";
      document.getElementById("btnAvatarWearSet").classList.toggle("hidden", Number(sel.value) <= 0);
      if (Number(sel.value) > 0) await loadAvatarSetVariants();
      else {
        av.setVariants = []; av.activeVariantKey = ""; av.colorSuffix = "";
        renderAvatarSetColorBar();
      }
    } catch (e) { toast("加载时装套装失败: " + e.message, "error"); }
  }

  async function loadAvatarSetVariants() {
    const av = state.avatar;
    if (!av.partSetIndex) {
      av.setVariants = []; av.activeVariantKey = ""; av.colorSuffix = "";
      renderAvatarSetColorBar();
      return;
    }
    try {
      const variants = await rpc("avatar.setVariants", { job: av.jobId, partSetIndex: av.partSetIndex });
      av.setVariants = variants || [];
      if (!av.setVariants.some((v) => v.key === av.activeVariantKey)) {
        av.activeVariantKey = av.setVariants[0]?.key || "";
      }
      renderAvatarSetColorBar();
    } catch (e) { toast("加载套装配色失败: " + e.message, "error"); }
  }

  function renderAvatarSetColorBar() {
    const av = state.avatar;
    const bar = document.getElementById("avatarSetColorBar");
    if (!bar) return;
    if (!av.partSetIndex || !av.setVariants.length) {
      bar.classList.add("hidden");
      bar.innerHTML = "";
      return;
    }
    bar.classList.remove("hidden");
    const isMulti = av.setVariants.length > 1;
    bar.innerHTML =
      `<span class="set-color-lbl">套装颜色${isMulti ? ` (${av.setVariants.length}款)` : ""}：</span>` +
      av.setVariants.map((v) => `
        <button class="set-color-btn ${v.key === av.activeVariantKey ? "active" : ""}" data-set-vkey="${esc(v.key)}" title="${esc(v.label)} · ${v.pieceCount} 部位">
          <i style="background:${esc(v.swatchHex || "#d4a843")}"></i>${esc(v.label)}
        </button>
      `).join("") +
      (av.colorSuffix ? `<button class="set-color-btn" data-set-vkey="__all__" title="网格显示该套装所有颜色">全部颜色</button>` : "");
  }

  function applySetVariant(variant, showToast = true) {
    if (!variant || !variant.pieces?.length) return;
    const av = state.avatar;
    const seen = new Set();
    for (const p of variant.pieces) {
      if (!p.slot || seen.has(p.slot) || !p.code) continue;
      seen.add(p.slot);
      av.worn[p.slot] = {
        code: p.code,
        pal: variant.paletteIndex || 0,
        paletteCount: variant.key.startsWith("p:") ? av.setVariants.length : 1,
        templateId: p.templateId,
        displayName: p.displayName,
        rarity: p.rarity
      };
    }
    renderAvatarWornChips();
    reloadAvatarCompositeFrames();
    if (showToast) toast(`已切换至「${variant.label}」（${seen.size} 个部位）`, "ok");
  }

  async function loadAvatarParts() {
    const av = state.avatar;
    const hasFilter = av.rarity >= 0 || av.minLevel > 0 || av.maxLevel > 0 || av.partSetIndex > 0;
    const res = await rpc("avatar.catalog", {
      job: av.jobId, slot: av.slot, keyword: av.keyword,
      rarity: av.rarity, minLevel: av.minLevel, maxLevel: av.maxLevel, partSetIndex: av.partSetIndex,
      colorSuffix: av.colorSuffix || "",
      page: av.page, pageSize: av.pageSize
    });
    av.total = res.total;
    av.parts = res.parts || [];

    const totalPages = Math.max(1, Math.ceil(av.total / av.pageSize));
    document.getElementById("avatarPartCount").textContent = `${av.total.toLocaleString()} 件${res.fromCatalog ? "" : " (NPK)"}`;
    document.getElementById("avatarPageInfo").textContent = `${av.page} / ${totalPages}`;
    document.getElementById("btnAvatarPrev").disabled = av.page <= 1;
    document.getElementById("btnAvatarNext").disabled = av.page >= totalPages;

    const wornCode = av.worn[av.slot]?.code;
    const grid = document.getElementById("avatarThumbGrid");
    if (!av.parts.length) {
      grid.innerHTML = `<div class="inspector-empty" style="grid-column:1/-1;padding:18px;text-align:center;">
        ${hasFilter ? "当前稀有度/等级/套装筛选无匹配件。" : "当前部位未找到可用时装精灵。"}
      </div>`;
      return;
    }

    grid.innerHTML = av.parts.map((p) => {
      const rar = p.rarity >= 0 ? p.rarity : -1;
      const src = p.iconPath && !p.code
        ? iconUrl(p.iconPath, p.iconFrame || 0)
        : `https://assets.115us.local/avatar/thumb?job=${encodeURIComponent(av.jobId)}&slot=${encodeURIComponent(av.slot)}&code=${encodeURIComponent(p.code)}&pal=0&icon=${encodeURIComponent(p.iconPath || "")}&ifrm=${p.iconFrame || 0}`;
      const active = p.code && wornCode === p.code;
      const label = p.displayName || p.code;
      return `
        <div class="thumb-card ${rar >= 0 ? `rar-${rar}` : ""} ${active ? "active" : ""}"
             data-part-code="${esc(p.code)}" data-pal-count="${p.paletteCount || 1}"
             data-tpl-id="${p.templateId || 0}" data-part-name="${esc(p.displayName || p.code)}" data-part-rar="${rar}"
             title="${esc(p.displayName || p.code)}${p.templateId ? ` (#${p.templateId})` : ""}${p.minLevel > 0 ? ` · Lv.${p.minLevel}` : ""}${p.setName ? ` · ${esc(p.setName)}` : ""}">
          ${rar >= 0 ? `<span class="thumb-rar-dot"></span>` : ""}
          ${p.templateId ? `<button class="thumb-send-btn" data-quick-send="${p.templateId}" data-send-name="${esc(p.displayName || p.code)}" title="实时发送到当前角色背包">发</button>` : ""}
          <img loading="lazy" src="${src}" alt="${esc(p.code)}" />
          <span class="t-code">${esc(label)}</span>
        </div>`;
    }).join("");
  }

  function renderAvatarWornChips() {
    const av = state.avatar;
    const wrap = document.getElementById("avatarWornChips");
    const slots = ["skin", "hair", "cap", "face", "neck", "coat", "pants", "belt", "shoes", "weapon", "aura"];
    const activeSlots = slots.filter((s) => av.worn[s]);
    wrap.innerHTML = activeSlots.map((s) => {
      const w = av.worn[s];
      return `
        <span class="worn-chip ${s === av.slot ? "active" : ""}" data-jump-slot="${s}" title="${esc(w.displayName || w.code)}${w.templateId ? ` (#${w.templateId})` : ""}">
          ${SLOT_LABELS[s]}: ${esc((w.code || "").slice(0, 12))}${w.pal > 0 ? `(P${w.pal})` : ""}
          ${s !== "skin" ? `<span class="x" data-rm-slot="${s}" title="卸下">×</span>` : ""}
        </span>`;
    }).join("");

    const activeRole = state.gm?.characters?.find((c) => c.id === state.activeRoleId);
    const sendTarget = document.getElementById("avatarSendTarget");
    if (sendTarget) sendTarget.textContent = activeRole ? `实时发送至：#${activeRole.id} ${activeRole.name}` : "实时发送至：未选择角色";

    const palBar = document.getElementById("avatarPaletteBar");
    const curWorn = av.worn[av.slot];
    if (curWorn && (curWorn.paletteCount || 1) > 1) {
      palBar.classList.remove("hidden");
      let h = `<span>${SLOT_LABELS[av.slot]}配色:</span>`;
      for (let i = 0; i < Math.min(curWorn.paletteCount, 12); i++) {
        h += `<button class="pal-btn ${curWorn.pal === i ? "active" : ""}" data-set-pal="${i}">${i + 1}</button>`;
      }
      palBar.innerHTML = h;
    } else {
      palBar.classList.add("hidden");
    }
  }

  function buildLayersParam() {
    return Object.entries(state.avatar.worn)
      .filter(([, info]) => Boolean(info.code))
      .map(([slot, info]) => `${slot}:${info.code}:${info.pal || 0}`)
      .join(",");
  }

  function reloadAvatarCompositeFrames() {
    const av = state.avatar;
    av.renderToken++;
    const token = av.renderToken;
    av.frameImgs.clear();
    const anim = getActiveAnim();
    const layers = buildLayersParam();
    const hasAura = Boolean(av.worn.aura?.code);
    const frames = anim.frames?.length ? anim.frames : [0];

    const firstKey = hasAura ? `${frames[av.stepIdx % frames.length]}|${av.stepIdx}` : `${frames[av.stepIdx % frames.length]}`;
    loadFrameImage(frames[av.stepIdx % frames.length], av.stepIdx, firstKey, layers, token, () => drawCurrentAvatarFrame());

    if (!hasAura) {
      Array.from(new Set(frames)).slice(0, 24).forEach((fi) => {
        if (`${fi}` !== firstKey) loadFrameImage(fi, 0, `${fi}`, layers, token);
      });
    }
  }

  function loadFrameImage(frameIdx, step, cacheKey, layers, token, onLoad) {
    const av = state.avatar;
    if (av.frameImgs.has(cacheKey)) { if (onLoad) onLoad(); return; }
    const img = new Image();
    img.onload = () => {
      if (token !== av.renderToken) return;
      av.frameImgs.set(cacheKey, img);
      if (onLoad) onLoad();
    };
    img.src = `https://assets.115us.local/avatar/frame?job=${encodeURIComponent(av.jobId)}&frame=${frameIdx}&step=${step}&layers=${encodeURIComponent(layers)}`;
  }

  function drawCurrentAvatarFrame() {
    const av = state.avatar;
    const canvas = document.getElementById("avatarCanvas");
    if (!canvas) return;
    const ctx = canvas.getContext("2d");
    const anim = getActiveAnim();
    const frames = anim.frames?.length ? anim.frames : [0];
    const frameIdx = frames[av.stepIdx % frames.length];
    const hasAura = Boolean(av.worn.aura?.code);
    const key = hasAura ? `${frameIdx}|${av.stepIdx}` : `${frameIdx}`;
    const img = av.frameImgs.get(key);

    if (!img) {
      loadFrameImage(frameIdx, hasAura ? av.stepIdx : 0, key, buildLayersParam(), av.renderToken, () => drawCurrentAvatarFrame());
    }

    ctx.clearRect(0, 0, canvas.width, canvas.height);
    if (img) {
      ctx.save();
      ctx.imageSmoothingEnabled = false;
      ctx.translate(canvas.width / 2, canvas.height / 2);
      if (av.flip) ctx.scale(-1, 1);
      const dw = canvas.width * (av.scale / 1.5);
      const dh = canvas.height * (av.scale / 1.5);
      ctx.drawImage(img, -dw / 2, -dh / 2, dw, dh);
      ctx.restore();
    }
    document.getElementById("avatarFrameBadge").textContent = `${anim.label || ""} · 帧 ${frameIdx}`;
    document.getElementById("avatarFrameSlider").value = String(av.stepIdx % frames.length);
  }

  function startAvatarLoop() {
    stopAvatarLoop();
    const tick = () => {
      const av = state.avatar;
      if (av.playing) {
        const anim = getActiveAnim();
        const frames = anim.frames?.length ? anim.frames : [0];
        const delay = (anim.delays?.[av.stepIdx % anim.delays.length] || 140) / (av.speed || 1);
        av.stepIdx = (av.stepIdx + 1) % frames.length;
        // Only redraw if avatar sub-panel is active
        if (document.getElementById("gm-avatar")?.classList.contains("active")) {
          drawCurrentAvatarFrame();
        }
        av.timer = setTimeout(tick, Math.max(35, delay));
      } else {
        av.timer = setTimeout(tick, 180);
      }
    };
    state.avatar.timer = setTimeout(tick, 180);
  }
  function stopAvatarLoop() {
    if (state.avatar.timer) { clearTimeout(state.avatar.timer); state.avatar.timer = null; }
  }

  document.getElementById("avatarJobSelect").addEventListener("change", (e) => {
    state.avatar.jobId = e.target.value;
    onAvatarJobChanged();
  });
  document.getElementById("avatarSlotTabs").addEventListener("click", (e) => {
    const tab = e.target.closest(".a-tab");
    if (!tab) return;
    state.avatar.slot = tab.dataset.slot;
    state.avatar.page = 1;
    document.querySelectorAll(".a-tab").forEach((t) => t.classList.toggle("active", t === tab));
    renderAvatarWornChips();
    loadAvatarParts();
  });
  document.getElementById("avatarPartSearch").addEventListener("input", debounce(() => {
    state.avatar.keyword = document.getElementById("avatarPartSearch").value.trim();
    state.avatar.page = 1;
    loadAvatarParts();
  }, 200));
  document.getElementById("btnAvatarPrev").addEventListener("click", () => { if (state.avatar.page > 1) { state.avatar.page--; loadAvatarParts(); } });
  document.getElementById("btnAvatarNext").addEventListener("click", () => { state.avatar.page++; loadAvatarParts(); });

  document.getElementById("avatarRaritySelect").addEventListener("change", (e) => {
    state.avatar.rarity = Number(e.target.value); state.avatar.page = 1;
    loadAvatarSets(); loadAvatarParts();
  });
  document.getElementById("avatarLevelSelect").addEventListener("change", (e) => {
    const [mn, mx] = e.target.value.split(",").map(Number);
    state.avatar.minLevel = mn || 0; state.avatar.maxLevel = mx || 0; state.avatar.page = 1;
    loadAvatarParts();
  });
  document.getElementById("avatarSetSelect").addEventListener("change", async (e) => {
    state.avatar.partSetIndex = Number(e.target.value) || 0;
    state.avatar.page = 1;
    state.avatar.activeVariantKey = "";
    state.avatar.colorSuffix = "";
    document.getElementById("btnAvatarWearSet").classList.toggle("hidden", state.avatar.partSetIndex <= 0);
    await loadAvatarSetVariants();
    await loadAvatarParts();
  });
  document.getElementById("avatarSetColorBar").addEventListener("click", (e) => {
    const btn = e.target.closest("[data-set-vkey]");
    if (!btn) return;
    const key = btn.dataset.setVkey;
    if (key === "__all__") {
      state.avatar.colorSuffix = "";
      state.avatar.page = 1;
      renderAvatarSetColorBar();
      loadAvatarParts();
      return;
    }
    const v = state.avatar.setVariants.find((x) => x.key === key);
    if (!v) return;
    state.avatar.activeVariantKey = v.key;
    state.avatar.colorSuffix = v.key.startsWith("v:") ? v.suffix : "";
    state.avatar.page = 1;
    renderAvatarSetColorBar();
    applySetVariant(v, true);
    loadAvatarParts();
  });
  document.getElementById("btnAvatarWearSet").addEventListener("click", async () => {
    if (!state.avatar.partSetIndex) return;
    const activeV = state.avatar.setVariants.find((v) => v.key === state.avatar.activeVariantKey) || state.avatar.setVariants[0];
    if (activeV) {
      applySetVariant(activeV, true);
      return;
    }
    try {
      const pieces = await rpc("avatar.setPieces", { job: state.avatar.jobId, partSetIndex: state.avatar.partSetIndex });
      if (!pieces?.length) { toast("该套装暂无可试穿部件", "info"); return; }
      const seen = new Set();
      for (const p of pieces) {
        if (!p.slot || seen.has(p.slot) || !p.code) continue;
        seen.add(p.slot);
        state.avatar.worn[p.slot] = { code: p.code, pal: 0, paletteCount: 1, templateId: p.templateId, displayName: p.displayName, rarity: p.rarity };
      }
      renderAvatarWornChips();
      reloadAvatarCompositeFrames();
      toast(`已试穿套装（${seen.size} 个部位）`, "ok");
    } catch (e) { toast(e.message, "error"); }
  });

  document.getElementById("avatarThumbGrid").addEventListener("click", async (e) => {
    const sendBtn = e.target.closest("[data-quick-send]");
    if (sendBtn) {
      e.stopPropagation();
      if (!state.activeRoleId) { toast("请先在顶栏选择目标角色", "error"); return; }
      const tplId = Number(sendBtn.dataset.quickSend);
      try {
        const r = await rpc("gm.grantAuto", {
          dbPath: state.activeDbPath, roleId: state.activeRoleId,
          templateId: tplId, data: 0, durability: 0, explicitSlot: null
        });
        state.gm = r.snapshot;
        if (r.bagTab && BAG_TAB_DEFS[r.bagTab]) {
          state.bagTab = r.bagTab;
          document.querySelectorAll(".bag-tab").forEach((t) => t.classList.toggle("active", t.dataset.bag === state.bagTab));
        }
        await resolveMissingItemNames(r.snapshot);
        renderGm(r.snapshot);
        gmFeedback(`已实时发送「${sendBtn.dataset.sendName}」至${r.tabLabel || "装扮栏"} #${r.assignedSlot}`, r.liveSync);
      } catch (err) { toast(err.message, "error"); }
      return;
    }

    const card = e.target.closest(".thumb-card");
    if (!card) return;
    const code = card.dataset.partCode;
    const palCount = Number(card.dataset.palCount) || 1;
    const tplId = Number(card.dataset.tplId) || 0;
    const dName = card.dataset.partName || code;
    const rar = Number(card.dataset.partRar);
    state.avatar.worn[state.avatar.slot] = { code, pal: 0, paletteCount: palCount, templateId: tplId > 0 ? tplId : null, displayName: dName, rarity: rar };
    document.querySelectorAll("#avatarThumbGrid .thumb-card").forEach((c) => c.classList.toggle("active", c === card));
    renderAvatarWornChips();
    reloadAvatarCompositeFrames();
  });

  document.getElementById("btnAvatarSendAll").addEventListener("click", async () => {
    if (!state.activeRoleId) { toast("请先在顶栏选择目标角色", "error"); return; }
    const sendList = Object.entries(state.avatar.worn)
      .filter(([slot, info]) => slot !== "skin" && info.templateId > 0)
      .map(([, info]) => ({ templateId: info.templateId, data: 0, durability: 0 }));
    if (!sendList.length) {
      toast("当前搭配暂无真实模板 ID，请先在「物品发放与筛选」点击「同步 PVF 物品库」后选择时装再发送", "info");
      return;
    }
    try {
      const r = await rpc("gm.batchGrant", { dbPath: state.activeDbPath, roleId: state.activeRoleId, items: sendList });
      state.gm = r.snapshot;
      if (r.bagTab && BAG_TAB_DEFS[r.bagTab]) {
        state.bagTab = r.bagTab;
        document.querySelectorAll(".bag-tab").forEach((t) => t.classList.toggle("active", t.dataset.bag === state.bagTab));
      }
      await resolveMissingItemNames(r.snapshot);
      renderGm(r.snapshot);
      gmFeedback(`已实时发送 ${sendList.length} 件时装至装扮栏 ${r.assignedSlots.map((x) => "#" + x).join(", ")}`, r.liveSync);
    } catch (e) { toast(e.message, "error"); }
  });

  document.getElementById("avatarWornChips").addEventListener("click", (e) => {
    const rm = e.target.closest("[data-rm-slot]");
    if (rm) {
      delete state.avatar.worn[rm.dataset.rmSlot];
      renderAvatarWornChips();
      loadAvatarParts();
      reloadAvatarCompositeFrames();
      return;
    }
    const chip = e.target.closest("[data-jump-slot]");
    if (chip) {
      const s = chip.dataset.jumpSlot;
      state.avatar.slot = s;
      state.avatar.page = 1;
      document.querySelectorAll(".a-tab").forEach((t) => t.classList.toggle("active", t.dataset.slot === s));
      renderAvatarWornChips();
      loadAvatarParts();
    }
  });

  document.getElementById("avatarPaletteBar").addEventListener("click", (e) => {
    const btn = e.target.closest("[data-set-pal]");
    if (!btn || !state.avatar.worn[state.avatar.slot]) return;
    state.avatar.worn[state.avatar.slot].pal = Number(btn.dataset.setPal);
    renderAvatarWornChips();
    reloadAvatarCompositeFrames();
  });

  document.getElementById("avatarAnimPresets").addEventListener("click", (e) => {
    const chip = e.target.closest("[data-anim]");
    if (!chip) return;
    state.avatar.action = chip.dataset.anim;
    state.avatar.stepIdx = 0;
    renderAvatarAnimPresets();
    reloadAvatarCompositeFrames();
  });

  document.getElementById("btnAvatarPlay").addEventListener("click", () => {
    state.avatar.playing = !state.avatar.playing;
    document.getElementById("btnAvatarPlay").textContent = state.avatar.playing ? "暂停" : "播放";
  });
  document.getElementById("avatarFrameSlider").addEventListener("input", (e) => {
    state.avatar.stepIdx = Number(e.target.value) || 0;
    state.avatar.playing = false;
    document.getElementById("btnAvatarPlay").textContent = "播放";
    drawCurrentAvatarFrame();
  });
  document.getElementById("avatarSpeedSelect").addEventListener("change", (e) => { state.avatar.speed = Number(e.target.value) || 1; });
  document.getElementById("avatarScaleSelect").addEventListener("change", (e) => { state.avatar.scale = Number(e.target.value) || 1.5; drawCurrentAvatarFrame(); });
  document.getElementById("btnAvatarFlip").addEventListener("click", () => { state.avatar.flip = !state.avatar.flip; drawCurrentAvatarFrame(); });
  document.getElementById("avatarBgSwitch").addEventListener("click", (e) => {
    const dot = e.target.closest(".bg-dot");
    if (!dot) return;
    state.avatar.bg = dot.dataset.bg;
    document.querySelectorAll(".bg-dot").forEach((d) => d.classList.toggle("active", d === dot));
    const wrap = document.getElementById("avatarStageWrap");
    wrap.className = `canvas-stage bg-${state.avatar.bg}`;
  });
  document.getElementById("btnAvatarClearSlot").addEventListener("click", () => {
    if (state.avatar.slot === "skin") { toast("皮肤为基底图层，不可清空", "info"); return; }
    delete state.avatar.worn[state.avatar.slot];
    renderAvatarWornChips();
    loadAvatarParts();
    reloadAvatarCompositeFrames();
  });
  document.getElementById("btnAvatarReset").addEventListener("click", () => onAvatarJobChanged());
  document.getElementById("btnAvatarRandom").addEventListener("click", async () => {
    const slots = ["hair", "cap", "face", "neck", "coat", "pants", "belt", "shoes"];
    toast("正在随机搭配时装...", "info");
    try {
      for (const s of slots) {
        const res = await rpc("avatar.parts", { job: state.avatar.jobId, slot: s, keyword: "", page: 1, pageSize: 60 });
        if (res.parts && res.parts.length) {
          const pick = res.parts[Math.floor(Math.random() * res.parts.length)];
          state.avatar.worn[s] = { code: pick.code, pal: 0, paletteCount: pick.paletteCount || 1 };
        }
      }
      renderAvatarWornChips();
      loadAvatarParts();
      reloadAvatarCompositeFrames();
      toast("随机搭配完成", "ok");
    } catch (e) { toast(e.message, "error"); }
  });

  // ==================== MOD MANAGER ====================
  async function refreshMods() {
    try {
      const scan = await rpc("mod.scan");
      state.modScan = scan;
      renderMods(scan);
    } catch (e) { toast("扫描 MOD 失败: " + e.message, "error"); }
  }

  function renderMods(scan) {
    const enabledCount = scan.managedMods.filter((m) => m.enabled).length;
    document.getElementById("homeModCountTag").textContent = `MOD: ${enabledCount}`;
    document.getElementById("homeModLabel").textContent = `${enabledCount} / ${scan.managedMods.length} 已启用`;
    document.getElementById("homeNgsMeta").textContent = scan.ngsStub.exists
      ? `ngs_stub 5=${scan.ngsStub.flag5} · 插件 ${scan.pluginsCount}`
      : `NPK ${scan.imagePacks2Count} · 未配置桩`;

    document.getElementById("stNpkCount").textContent = scan.imagePacks2Count;
    document.getElementById("stSndCount").textContent = scan.soundPacksCount;
    document.getElementById("stManagedMods").textContent = `${scan.managedMods.length} / ${enabledCount}`;
    document.getElementById("stConflictCount").textContent = scan.conflicts.length;

    const banner = document.getElementById("modConflictBanner");
    if (scan.conflicts.length > 0) {
      banner.classList.remove("hidden");
      banner.innerHTML = `<strong>检测到 ${scan.conflicts.length} 处文件冲突：</strong>` +
        scan.conflicts.map((c) => `<code>${esc(c.targetRelPath)}</code> (${c.modNames.map(esc).join(" vs ")})`).join("；");
    } else banner.classList.add("hidden");

    const catLabels = { npk: "NPK", sound: "音效", plugin: "插件", patch: "补丁" };
    const filtered = scan.managedMods.filter((m) =>
      (state.modFilterCat === "all" || m.category === state.modFilterCat) &&
      (!state.modFilterText || m.name.toLowerCase().includes(state.modFilterText.toLowerCase()))
    );

    document.getElementById("modListTbody").innerHTML = filtered.map((m) => `
      <tr>
        <td>
          <label class="switch">
            <input type="checkbox" data-toggle-mod="${esc(m.id)}" ${m.enabled ? "checked" : ""} /><i></i>
          </label>
        </td>
        <td><strong>${esc(m.name)}</strong>${m.description ? `<div class="sub-text">${esc(m.description)}</div>` : ""}</td>
        <td><span class="badge info">${catLabels[m.category] || esc(m.category)}</span></td>
        <td>${m.files.length} 个 · ${fmtBytes(m.totalBytes)}</td>
        <td><code>${esc(m.files[0]?.targetRelPath || "")}${m.files.length > 1 ? ` 等${m.files.length}项` : ""}</code></td>
        <td><button class="btn-danger-sm" data-del-mod="${esc(m.id)}">移除</button></td>
      </tr>
    `).join("") || `<tr><td colspan="6">暂无匹配 MOD，点击右上角「+ 导入 MOD」添加</td></tr>`;

    document.getElementById("modPluginsTbody").innerHTML = scan.plugins.map((p) => `
      <tr>
        <td>
          <label class="switch">
            <input type="checkbox" data-toggle-plugin="${esc(p.name)}" ${p.enabled ? "checked" : ""} /><i></i>
          </label>
        </td>
        <td><strong>${esc(p.name)}</strong></td>
        <td>${fmtBytes(p.sizeBytes)}</td>
        <td><code>${esc(p.sha256.slice(0, 16))}</code></td>
      </tr>
    `).join("") || `<tr><td colspan="4">客户端 plugins 目录暂无 DLL 插件</td></tr>`;

    const ngs = scan.ngsStub;
    document.getElementById("ngsFlag5").value = "0";
    document.getElementById("ngsNetIsolate").checked = !!ngs.netIsolate;
    document.getElementById("ngsFastChannel").checked = !!ngs.fastChannelSelect;
    document.getElementById("ngsImeFix").checked = !!ngs.imeFix;
    document.getElementById("ngsPluginsEnabled").checked = !!ngs.pluginsEnabled;
    document.getElementById("ngsPluginsDir").value = ngs.pluginsDir || "plugins";
    document.getElementById("ngsRawPreview").textContent = ngs.exists ? ngs.rawContent : "(尚未创建 ngs_stub.ini)";
    document.getElementById("ngsInfoKv").innerHTML = `
      <div class="kv-row"><span>状态</span><span class="badge ${ngs.ngClientStubDeployed ? "ok" : "warn"}">${ngs.ngClientStubDeployed ? "115US 桩已部署" : "原版或缺失"}</span></div>
      <div class="kv-row"><span>原版备份</span><span class="badge ${ngs.ngClientOrigBackupExists ? "ok" : "info"}">${ngs.ngClientOrigBackupExists ? "已保全 .orig.bak" : "未备份"}</span></div>
      <div class="kv-row"><span>5=0 护栏</span><span class="badge ${ngs.flag5 === "0" ? "ok" : "fail"}">5=${esc(ngs.flag5)}</span></div>
      <div class="kv-row"><span>SHA-256</span><code>${esc(ngs.ngClientAesSha256 ? ngs.ngClientAesSha256.slice(0, 22) + "..." : "-")}</code></div>
    `;

    document.getElementById("modCoreTbody").innerHTML = scan.coreFiles.map((f) => `
      <tr>
        <td><strong>${esc(f.name)}</strong></td>
        <td><span class="badge ${f.exists ? "ok" : "fail"}">${f.exists ? "存在" : "缺失"}</span></td>
        <td>${fmtBytes(f.sizeBytes)}</td>
        <td><code>${esc(f.sha256 ? (f.sha256.length > 22 ? f.sha256.slice(0, 22) + "..." : f.sha256) : "-")}</code></td>
        <td>${esc(f.note)}</td>
      </tr>
    `).join("");
  }

  document.getElementById("modCatFilter").addEventListener("click", (e) => {
    const chip = e.target.closest(".f-chip");
    if (!chip) return;
    state.modFilterCat = chip.dataset.mcat;
    document.querySelectorAll("#modCatFilter .f-chip").forEach((c) => c.classList.toggle("active", c === chip));
    if (state.modScan) renderMods(state.modScan);
  });
  document.getElementById("modSearchInput").addEventListener("input", () => {
    state.modFilterText = document.getElementById("modSearchInput").value.trim();
    if (state.modScan) renderMods(state.modScan);
  });
  document.getElementById("btnModRescan").addEventListener("click", refreshMods);
  document.getElementById("btnRebuildNpkIndex").addEventListener("click", async () => {
    toast("正在重建 NpkIndex.etc...", "info");
    try {
      const r = await rpc("mod.rebuildNpkIndex");
      toast(`索引完成：${r.indexedNpks} 个 NPK（新增 ${r.addedNpks}）`, "ok");
    } catch (e) { toast("重建失败: " + e.message, "error"); }
  });

  async function importModPrompt(isFolder) {
    const pick = isFolder
      ? await rpc("dialog.pickFolder", { title: "选择 MOD 目录" })
      : await rpc("dialog.pickFile", { title: "选择 MOD 文件或 ZIP", filter: "DNF MOD (*.npk;*.zip;*.dll;*.ogg;*.pvf;*.dat)|*.npk;*.zip;*.dll;*.ogg;*.pvf;*.dat|所有文件 (*.*)|*.*" });
    if (!pick.path) return;
    try {
      const res = await rpc("mod.import", {
        sourcePath: pick.path,
        name: document.getElementById("modImportName").value.trim(),
        category: document.getElementById("modImportCategory").value,
        description: document.getElementById("modImportDesc").value.trim()
      });
      document.getElementById("modImportName").value = "";
      document.getElementById("modImportDesc").value = "";
      closeAllModals();
      state.modScan = res.scan;
      renderMods(res.scan);
      toast(`MOD「${res.mod.name}」已入库`, "ok");
    } catch (e) { toast(e.message, "error"); }
  }
  document.getElementById("btnModImportFile").addEventListener("click", () => importModPrompt(false));
  document.getElementById("btnModImportFolder").addEventListener("click", () => importModPrompt(true));
  document.getElementById("btnOpenPluginsDir").addEventListener("click", () => {
    if (state.config?.clientDir) rpc("system.openFolder", { path: state.config.clientDir + "\\plugins" });
  });

  document.getElementById("modListTbody").addEventListener("change", async (e) => {
    const sw = e.target.closest("[data-toggle-mod]");
    if (!sw) return;
    try {
      const scan = await rpc("mod.toggle", { modId: sw.dataset.toggleMod, enable: sw.checked });
      state.modScan = scan;
      renderMods(scan);
      toast(sw.checked ? "MOD 已备份并启用" : "MOD 已禁用并还原", "ok");
    } catch (err) { toast(err.message, "error"); sw.checked = !sw.checked; }
  });
  document.getElementById("modListTbody").addEventListener("click", async (e) => {
    const dBtn = e.target.closest("[data-del-mod]");
    if (!dBtn) return;
    if (!confirm("确定移除该 MOD？（若已启用将自动还原原文件）")) return;
    try {
      const scan = await rpc("mod.delete", { modId: dBtn.dataset.delMod });
      state.modScan = scan;
      renderMods(scan);
      toast("MOD 已移除", "ok");
    } catch (err) { toast(err.message, "error"); }
  });
  document.getElementById("modPluginsTbody").addEventListener("change", async (e) => {
    const sw = e.target.closest("[data-toggle-plugin]");
    if (!sw) return;
    try {
      const scan = await rpc("mod.togglePlugin", { pluginName: sw.dataset.togglePlugin, enable: sw.checked });
      state.modScan = scan;
      renderMods(scan);
      toast("插件状态已切换", "ok");
    } catch (err) { toast(err.message, "error"); sw.checked = !sw.checked; }
  });
  document.getElementById("btnDeployNgsStub").addEventListener("click", async () => {
    try { const scan = await rpc("mod.deployNgsStub"); state.modScan = scan; renderMods(scan); toast("115US NGS 桩已部署 (5=0)", "ok"); refreshStatus(); }
    catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnRestoreNgsOrig").addEventListener("click", async () => {
    try { const scan = await rpc("mod.restoreNgs"); state.modScan = scan; renderMods(scan); toast("已还原原版 NGClient64.aes", "ok"); refreshStatus(); }
    catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnSaveNgsStub").addEventListener("click", async () => {
    try {
      const scan = await rpc("mod.saveNgsStub", {
        flag5: "0",
        netIsolate: document.getElementById("ngsNetIsolate").checked,
        fastChannelSelect: document.getElementById("ngsFastChannel").checked,
        imeFix: document.getElementById("ngsImeFix").checked,
        pluginsEnabled: document.getElementById("ngsPluginsEnabled").checked,
        pluginsDir: document.getElementById("ngsPluginsDir").value.trim() || "plugins"
      });
      state.modScan = scan;
      renderMods(scan);
      toast("ngs_stub.ini 已保存", "ok");
    } catch (e) { toast(e.message, "error"); }
  });

  // ==================== SETTINGS ====================
  document.getElementById("btnBrowseClientDir").addEventListener("click", async () => {
    const r = await rpc("dialog.pickFolder", { title: "选择 115US 客户端目录", initialDir: document.getElementById("cfgClientDir").value });
    if (r.path) document.getElementById("cfgClientDir").value = r.path;
  });
  document.getElementById("btnBrowseServerDir").addEventListener("click", async () => {
    const r = await rpc("dialog.pickFolder", { title: "选择 115US 服务端根目录", initialDir: document.getElementById("cfgServerDir").value });
    if (r.path) document.getElementById("cfgServerDir").value = r.path;
  });
  document.getElementById("btnSaveSettings").addEventListener("click", async () => {
    try {
      await saveConfigPartial((c) => {
        c.clientDir = document.getElementById("cfgClientDir").value.trim();
        c.serverRootDir = document.getElementById("cfgServerDir").value.trim();
        c.httpPort = Number(document.getElementById("cfgHttpPort").value) || 11580;
        c.closeAction = document.getElementById("cfgCloseAction").value;
        c.showMainWindowOnGameExit = document.getElementById("cfgShowOnExit").checked;
        c.autoStopServerOnGameExit = document.getElementById("cfgAutoStopServer").checked;
        c.autoBackupBeforeGmWrite = document.getElementById("cfgAutoBackup").checked;
        c.launchArgs.appUniqueId = document.getElementById("argAppId").value.trim() || "9";
        c.launchArgs.channelServerIp = document.getElementById("argIp").value.trim() || "127.0.0.1";
        c.launchArgs.channelServerPort = Number(document.getElementById("argPort").value) || 31155;
        c.launchArgs.userId = document.getElementById("argUser").value.trim() || "LAB115_ACCOUNT";
        c.launchArgs.userPassword = document.getElementById("argPass").value || "Lab115-Only-Test-9";
        c.launchArgs.screenMode = document.getElementById("argScreen").value.trim() || "0";
        c.launchArgs.buildInfo = document.getElementById("argBuild").value.trim() || "2";
        c.launchArgs.serviceId = document.getElementById("argServiceId").value.trim() || "0";
        c.launchArgs.channelingCode = document.getElementById("argChanneling").value.trim() || "0";
      });
      toast("设置已保存", "ok");
      await refreshStatus();
    } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnCreateDesktopLnk").addEventListener("click", async () => {
    try { const r = await rpc("system.createShortcut", { where: "desktop" }); toast("已创建桌面快捷方式: " + r.path, "ok"); } catch (e) { toast(e.message, "error"); }
  });
  document.getElementById("btnCreateWorkspaceLnk").addEventListener("click", async () => {
    try { const r = await rpc("system.createShortcut", { where: "workspace" }); toast("已创建目录快捷方式: " + r.path, "ok"); } catch (e) { toast(e.message, "error"); }
  });

  // ==================== INIT ====================
  async function refreshAll() {
    await loadConfig();
    await Promise.all([refreshStatus(), refreshGm(), refreshMods()]);
  }

  refreshAll();
  setInterval(refreshStatus, 8000);
})();
