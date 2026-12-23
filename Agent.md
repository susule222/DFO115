汉化遵行原则：1.只汉化文字不改动界面 2.汉化后不要出现红叉、马赛克、模糊等问题 3.汉化贴近日常，尽量避免机翻。
对客户端进行全面解析,生成一个dump文件.服务端以C++语言为核心框架
客户端必须替换 `NGClient64.aes` 并配置 `ngs_stub.ini` 才能跳过 NGS 检测、抑制 `RUN ERROR` 弹窗并阻断公网回连。
1. **（仅修改源码后）重新编译客户端桩**：
2. **部署 `NGClient64.aes` 与 `ngs_stub.ini` 到客户端目录**（先完全关闭 `DFO.exe`）：
   - 写入/补全 `ngs_stub.ini` 并做 SHA-256 核验。
   - **关键配置核对**（[ngs_stub.ini](ngs_stub/ngs_stub.ini)）：
     - `5=0`：**强制为 0**（若为 `1` 会导致客户端每帧分配图像，内存泄漏至 20+ GB，预检会直接 `FAIL`）。
     - `net_isolate=1`：开启进程内公网隔离钩子（不影响本机浏览器）。
     - `fast_channel_select=1` / `ime_fix=1`：频道去黑屏优化与输入法修复。
     - `plugins_enabled=1` / `plugins_dir=plugins`：启用客户端外置 DLL 插件目录。
3. **配置客户端级 Windows 防火墙公网隔离**（以**管理员权限**运行）：
彻底阻断 `NeopleLauncher.exe` / `LauncherUpdator.exe` / `CEF.exe` 等更新器出站，阻断 `DFO.exe` 访问公网 IPv4/IPv6，同时完整放行回环（`127.0.0.0/8`）与局域网私网段（`10.0.0.0/8`、`172.16.0.0/12`、`192.168.0.0/16`），且不会破坏系统浏览器访问外网。
   - 若旧环境遗留过 `hosts` 屏蔽项，按预检提示运行 `python tools/us100_net_isolate.py --remove-hosts` 清理；若注册表 `HKCU\Software\Neople_DFO\Path` 指向本客户端目录，建议改指它处以防官方启动器误覆盖。
	4.启动前预检:
   预期关键项均为 `[ ok ]`：
- 客户端路径与 `DFO.exe` / `Script.pvf` / `sk.dat` 完整；
- `NGClient64.aes` 与 `ngs_stub/NGClient64.aes` SHA-256 一致且 `ngs_stub.ini` 中 `5=0`；
- 客户端级防火墙公网隔离已生效（`net_isolate=1`）；
- 服务端二进制与固定版本匹配（`server binary matches pinned release`）或比所有 Go 源码新；
- `0.0.0.0:7001` 端口空闲；
