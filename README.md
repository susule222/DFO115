# 美服 115 级本地服务端（DFO 115US / C++20）

将美服 DFO 客户端 `D:\DNF\client\115US\DFO115US`（`v2.38.8.22`，Lv115 内容）接入本地自研 **C++20** 原生服务端（`dfo115_native_service.exe`）的完整工程，包含 C++20 原生游戏服务与 HTTP 开发核心、客户端 NGS 离线桩与高 DPI 补丁（`src/ngs_stub115.cpp` → `NGClient64.aes`）、Direct3D 11 像素绘画精度插件（`src/pixel_precision_plugin.cpp` → `plugins/dfo115_pixel_precision.dll`）、.NET 8 桌面登录器与 GM/MOD/换装控制台（`launcher/` → `115US登录器.exe`），以及 PVF 数据导出与中文本地化工具链（`tools/`）。

> 专题与历史证据索引：[客户端解析与兼容矩阵](CLIENT-ANALYSIS.md) · [启动链与协议解码实测](LAUNCHER-NATIVE-20261209.md) · [断网首飞实测](NATIVE-FIRST-FLIGHT-20261208.md) · [PVF/dstr 校验记录](ISOLATED-115US-20261208.md) · [R57 技能树验收](evidence/115us-r57/VERIFICATION.txt) · [选频道修复验收](evidence/115us-channel-fix/VERIFICATION.txt) · [UI/PVF 汉化验收](evidence/115us-ui-loc/VERIFICATION.json) · [Protobuf 描述符](evidence/schemas.json)

---

## 当前开发进度（2026-12-28 更新）

### 1. 基础接入、核心协议栈、账号认证与存储
- [x] **全 14 槽位原生协议加解密（`src/native_login_wire.hpp` / `src/kasumi.hpp` 等）**：按原版 `DFO.exe v2.38.8.22` `id % 14` 分派打通全部 14 槽位（XTEA、CAST5、RC6、Twofish、AES、Skipjack、KASUMI、Blowfish、LE、AREA、XOR32、Combat、Noekeon、Multi2），严格校验帧长、序号与单字节校验和。
- [x] **双端口回环架构与实时 GM 同步（`src/native_service.cpp` / `src/native_session.hpp`）**：目录频道服务（`127.0.0.1:31155`）与原生游戏服务（`127.0.0.2:31156`）分离常驻监听；支持登录器经目录通道触发运行中服务端的实时 GM 同步（`SyncLiveGmViaDirectoryAsync`）。
- [x] **账号认证与 SQLite 持久化（`src/store.hpp` / `src/store.cpp`）**：600,000 轮随机盐 PBKDF2-HMAC-SHA-256 账号认证与角色归属隔离；活动库 `runtime/native/local-host.sqlite` 持久化账号、角色档案/属性/坐标、选项（`NOTI 2826` / `NOTI 2827` / `CMD 2377`，覆盖账号 `group1` 与角色 `scope0`）、背包、装备、装扮、技能树、任务、商城限购、公会、副职业、Buff 及冒险团全量状态；支持并发 `ReadWrite` 安全访问并锁定 `runtime/native/native-lab.sqlite` 种子快照防止误写。

### 2. 角色成长、技能树、装备、背包、商城与冒险团
- [x] **全 18 职业技能树（R57，`src/native_skill_catalog.hpp` / `src/native_skills_mutation.hpp`）**：从 115US 原版 `Script.pvf` 导出全部 18 个基础职业（`0..17`）、全转职/觉醒共 **3,322** 个技能及 `etc/sptable.etc`（Lv1–115），完整实现学习（`CMD/ACK 29`）、洗点重置（`CMD/ACK 483`）、技能栏移动（`CMD/ACK 28`）、VP/自定义批量同步（`CMD/ACK 331`）、双技能页切换（`CMD 260`）及升级自动发放 SP。
- [x] **背包分区、装备与装扮穿卸、宠物系统及分解（`src/native_item_catalog.hpp` / `src/native_equipment_layout.hpp` / `src/native_creature.hpp` / `src/native_disjoint.hpp` / `src/native_misc_systems.hpp`）**：基于 `DFO.exe` 核实的 Space 0 槽位边界（快捷栏 `1..8`、装备 `9..64`、消耗 `65..120`、材料 `121..176`、任务 `177..232`、副职 `233..288`、徽章 `289..360`）、Space 1 装扮栏（`1..511` 槽位，含 12B `option_val`/`expire_unix` 尾段）与 Space 7 宠物栏（`NOTI 13/14`、`ACK 19` 穿卸/移动、`CMD/ACK 247/248/272` 及宠物/三色装备名望计入），支持物品移动/互换、整理（`CMD 20 PB`）、销毁（`CMD 18 PB`）、装备穿卸与重登 `NOTI 14` 全量回灌、装扮穿卸/互换与外观广播（`NOTI 328`）、NPC 与副职分解机（`CMD/ACK 26`、`CMD/ACK 235`，产出各色小晶块/魔力溶解剂/红色徽章）及称号簿（`NOTI 345` / `CMD 409`）。
- [x] **商城、NPC 商店、契约与礼包（`src/native_shop.hpp` / `tools/PvfShopExport/`）**：CERA 商城（`NOTI 53` 权限位 `account_privilege=1`）、积分商城（Mileage）、NPC 商店买卖与限购（`CMD/ACK 21`、`ACK 707`）、单件/购物车批量购买（`CMD/ACK 64`）、角色栏扩展直购/使用券（`23..100` 槽位，`NOTI 66` subtype 8）、账号契约/黑钻导出与实时同步（`contracts_115us.tsv`、`ACK 4` `+17` 激活列表、`NOTI 66` subtype 2）、回购与礼盒开启（`NOTI 53/413/693`、`ACK 2122`）。
- [x] **冒险团（Explorer Club，`src/native_adventure.hpp` / `tools/PvfAdventureExport/`）**：基于 PVF 导出的 **60** 级冒险团成长、**26** 项冒险团商店商品、**707** 项成就与 **55** 项声望/收集进度；支持 1–16 字 UTF-8 中文冒险团名称（48 字节上限），打通 `NOTI 1331/1337/1343/1363/2168/2169/2170/2425`、`ACK 1395/1406/1430/1431/1436/1468/1469/1470/1491/1983/1984/2139` 及冒险团小队通知。
- [x] **名望、成长、公会、副职业、Buff 与本地活动**：冒险家名望计算与对账引擎（`src/native_fame.hpp` + `tools/PvfItemExport/` 导出 `etc/famevalueinfo.etc` 真实装备/时装名望、`NOTI 2257` 同步、GM 编辑锚定 `fame_bonus` 与单调 `max_fame` 持久化）、完整 Lv1–115 `exptable.tbl` 升级/击杀/通关/任务回退经验与契约加成曲线（`src/native_progression.hpp`：64 位经验同步、升级券 `CMD 160/510`、满级封顶与成长胶囊保护、公会成员等级与 GM EXP/SP 自动对齐）、公会创建/信息/金库/公会 Buff（`src/native_guild.hpp`：`NOTI 70/237/308`、`CMD 67/68/753/1499`）、四大副职业（附魔/炼金/分解/控偶，`src/native_profession.hpp`：`NOTI 205`、`ACK 236/239/240/603`）、通用 Buff（`src/native_buff.hpp`：`NOTI 473/474`）及本地常驻活动（`src/native_events.hpp`：`NOTI 108/559`、`CMD 680/681`）。

### 3. 城镇世界、任务链与副本系统
- [x] **城镇区域与世界传送（`src/native_world.hpp`）**：支持赛丽亚房间（`38/1`）、艾尔文防线（`38/0`）、公会大厅（`8/0`）及全部 38 个 `seriaroomwarpinfo.etc` 传送点；实现 `CMD 35` 移动校验、`CMD 36` 切图、`CMD 462` 光环传送、`CMD 1418` 返回来源城镇及重登原位恢复。
- [x] **PVF 任务系统（`src/native_quest.hpp` / `tools/PvfQuestExport/`）**：加载 PVF 真实任务目录与剩余计数倒计时协议（`0` 表示可交付，避免客户端接取后误自动提交）；完整实现 `CMD/ACK 31`（接取）、`32`（放弃）、`33`（NPC/区域检查结算）、`34`（交付与经验/金币/物品发奖）、`NOTI 21/291/342/561` 同步及刷图击杀/通关/子任务联动。
- [x] **普通副本与序章闭环（`src/native_dungeon.hpp` / `tools/PvfDungeonExport/`）**：从 PVF 导出 **976** 个副本与 **9,008** 张地图元数据，覆盖选图入场/退出（`NOTI 5/27/28`、`ACK 17`、`NOTI 132`）、逐房切图与回访（`NOTI 29/30`、`CMD/ACK 37/45`）、怪物击杀上报（`CMD/ACK 39`、`NOTI 38`）、末房通关使能与结算评级/最佳纪录持久化（`CMD 475` / `NOTI 31`、`CMD 46` `SSS..F` 评级与 `NOTI 34/35` 契约/通关任务经验拆分）与序章 7115 四房通关回城完整链路。

### 4. 客户端补丁、高 DPI/画质插件、桌面登录器与中文本地化
- [x] **客户端 NGS 离线桩（`src/ngs_stub115.cpp` → `NGClient64.aes`）**：6 个序号导出（强制锁死 `5=0` 防止 20+ GB 内存泄漏）、NGS 校验跳过、5 处 `MultiByteToWideChar` UTF-8 补丁、选服→选频道（`0x50E → 0x145`）去黑屏/空页/卡片居中缩放与“开始游戏”按钮修复、进程级 `PerMonitorV2` 高 DPI 感知（`high_dpi=1`）及 `plugins/` 外置 DLL 加载器。
- [x] **D3D11 像素绘画精度插件（`src/pixel_precision_plugin.cpp` → `plugins/dfo115_pixel_precision.dll`）**：零硬编码 RVA，采用安全 COM 虚表挂钩（`IDXGISwapChain::Present` / `ResizeBuffers`、`ID3D11Device::CreateSamplerState`），提供方向感知 2D 像素轮廓收紧 + 无振铃 AMD FidelityFX CAS 对比度自适应锐化（边缘梯度实测 `+14.2%`、`max_halo_lsb=0`）+ 16× 各向异性采样升级（`MipLODBias=-0.5`，`POINT` 采样器原样保留）；支持游戏内 `F9` 开关、`F10` 切换模式（`pixel_precision` / `cas_ultra` / `xbr_crisp`）、`Ctrl+F11/F12` 调强度并自动落盘至 `pixel_precision.ini`。
- [x] **桌面登录器与 GM/MOD/换装控制台（`launcher/` → `115US登录器.exe`，.NET 8 + WebView2）**：一键拉起原生服务并以 21 字段参数启动 `DFO.exe`（自动确保 `~ HIGHDPIAWARE` 兼容标记与客户端退出自动停服）；支持账号/角色/Lv.115/转职觉醒/自定义属性/任务/批量物品按 Space 0/1/7 权威路由发放、7 页签背包管理与「修复错位」一键归位、实时 GM 同步；内置 MOD/NPK/外置插件冲突检测与安全回滚、纯 C# NPK/IMG 解码 16 职业时装试衣间与动作预览，以及装备/武器（44 子类）/宠物/消耗品正交筛选目录。
- [x] **UI 与 PVF 中文本地化工具链（`tools/localize115_*.py` / `tools/cera_shop_zh_catalog.py` / `tools/item_families_zh.py` / `tools/beads_refund_boxes_zh.py` / `tools/quest_zh_catalog.py` / `tools/security_shop_zh_catalog.py` / `tools/localize115_loading_screens.py` / `tools/patch_windowcommon_armory.py` / `tools/PvfStringSync115/` / `tools/patch_iconmark_badges.py` / `tools/patch_security_banner.py`）**：已无损汉化 **814** 个 UI NPK（2,111 个 IMG、14,646 条 NpkIndex 全校验，含背包右侧「装备库」按钮修复，及 `nowloading.img` Oodle Leviathan 统一编码与 9 个过图/地图标题 NPK 共 215 个 IMG / 2,008 帧汉化，见 [stage_loading_screens.json](evidence/115us-ui-loc/stage_loading_screens.json)）、`dstr.dat`（30,209 行中文，格式符 0 偏差）、**31** 个 `Script.pvf` 字符串表共 **77,736** 条严格校验词条（覆盖主线/剧情/使命/对话说话人标签校正、安全印章商店/丹青币/太初转换卷、CERA/冒险团商城、全量跨界石、白金/彩色徽章、增幅/强化/升级券、附魔宝珠、退换礼罐、契约与 Lv115 道具家族），以及商城标签/物品角标/安全卡横幅 1:1 像素级替换；校验回执见 [evidence/115us-ui-loc/VERIFICATION.json](evidence/115us-ui-loc/VERIFICATION.json)（`all_ok: true`）。

### 5. 最新自动化验收基线（2026-12-28）
| 验收套件 | 命令 / 目标 | 结果 |
|---|---|---|
| Python + C++ 全量回归 | `python -X utf8 -m unittest discover -s tests` | **144 / 144** PASS |
| 装备与装扮穿卸自测 | `build/Release/dfo115_native_equip_selftest.exe` | **PASS**（含 `NOTI 14`/`328` 回灌） |
| 宠物 Space 7 系统自测 | `build/Release/dfo115_native_creature_selftest.exe` | **PASS**（`NOTI 13/14`、`ACK 19`、`CMD 247/248/272`） |
| 装备与装扮分解机自测 | `build/Release/dfo115_native_disjoint_selftest.exe` | **PASS**（`CMD/ACK 26`、`CMD/ACK 235`） |
| 冒险团自测 | `build/Release/dfo115_native_adventure_selftest.exe` | **PASS**（`levels=60, shop=26, ach=707, rep=55`） |
| 商城、契约与 NPC 商店自测 | `build/Release/dfo115_native_shop_selftest.exe` | **PASS** |
| Lv1–115 成长与契约加成自测 | `build/Release/dfo115_native_progression_selftest.exe` | **PASS**（64 位 EXP、升级券、`CMD 1491` 封顶） |
| 副本系统自测 | `build/Release/dfo115_native_dungeon_selftest.exe` | **PASS**（`dungeons=976, maps=9008`） |
| 城镇世界与任务自测 | `build/Release/dfo115_native_world_selftest.exe` | **PASS** |
| 全 18 职业技能树自测 | `build/Release/dfo115_native_skill_tree_selftest.exe` | **PASS**（`jobs=18, skills=3322, vp_batch_sync=true`） |
| 公会/副职/Buff/活动自测 | `build/Release/dfo115_native_systems_selftest.exe` | **PASS** |
| D3D11 像素精度插件 GPU 自测 | `build/Release/dfo115_pixel_precision_selftest.exe` | **PASS**（`modes=3, gain=1.142, halo=0, aniso=16`） |
| .NET 8 桌面登录器自测 | `dotnet launcher/.../115US登录器.dll --self-test .` | **104 / 104** PASS |

### 6. 待完善事项
- [ ] 多人组队同步、房间广播、P2P 联机及高阶团本（军团/攻坚战）阶段状态机与竞拍机制
- [ ] 拍卖行、邮件系统与玩家间交易完整闭环
- [ ] 通用战斗数值与装备养成闭环（随机词条/品质/强化增幅/附魔/护石符文属性投影与副本权威血量/冷却结算）
- [ ] 决斗场及更多特殊频道玩法
- [ ] 频道页顶栏运行期明文 `North America(Cain)` 与 `Script.pvf` 剩余英文词条的增量汉化

---

## 关键技术规格

- **客户端（`D:\DNF\client\115US\DFO115US`）**：美服 DFO `v2.38.8.22`（Direct3D 11 模式 `UseDX9=0`，支持 `PerMonitorV2` 高 DPI 与 `3200×1800` / 4K 高清输出），`Script.pvf` 共 5,724,509 条目，启动参数为 21 字段 `?` 分隔串。
- **原生服务端（`build/Release/dfo115_native_service.exe`，C++20 / MSVC x64）**：仅使用 Windows SDK 系统库（`Ws2_32`、`Bcrypt`、`Winsqlite3`、`Advapi32`、`Iphlpapi`），运行零 Python/Go/外部数据库依赖；默认回环监听目录端口 `127.0.0.1:31155` 与游戏端口 `127.0.0.2:31156`，活动库位于 `runtime/native/local-host.sqlite`。
- **附属客户端插件**：
  - `NGClient64.aes` + `ngs_stub.ini`（强锁 `5=0`、`high_dpi=1`、`net_isolate=1`、`fast_channel_select=1`、`ime_fix=1`、`plugins_enabled=1`、`plugins_dir=plugins`）
  - `plugins/dfo115_pixel_precision.dll` + `plugins/pixel_precision.ini`（Direct3D 11 实时画质/像素轮廓增强）
- **桌面登录器（`launcher/DFO115USLauncher.csproj`，.NET 8 WinForms + WebView2）**：编译产物为 `launcher/bin/Release/net8.0-windows/win-x64/115US登录器.exe`（工作区快捷方式 `地下城与勇士 115US 登录器.lnk`）。

---

## 构建、启动与复验

Windows x64 环境需要 MSVC C++20、CMake、Windows SDK（含 `winsqlite3`）与 .NET 8 SDK（编译登录器与 PVF 导出工具）；Python 3 仅用于离线分析与黑盒回归测试。

```powershell
# 1. 编译 C++20 服务端、NGS 桩、像素精度插件及全部 C++ 自测
.\Build-115US.ps1

# 2. 编译 .NET 8 桌面登录器并运行自动化自测
.\Build-115US-Launcher.ps1

# 3. 推荐：直接打开桌面登录器一键启动本地服务端与 115US 客户端
.\地下城与勇士 115US 登录器.lnk

# 4. 运行全量 Python + C++ 回归测试
python -X utf8 -m unittest discover -s tests
```

---

## 目录结构

| 目录 / 文件 | 说明 |
|---|---|
| `src/` | C++20 原生服务端核心（`native_service.cpp`、`native_session.hpp`、`store.cpp`）、各系统协议模块（`native_dungeon/quest/shop/adventure/world/skill_catalog/item_catalog/guild/profession/buff/events/fame/misc_systems`）、客户端桩（`ngs_stub115.cpp`）与 D3D11 像素精度插件（`pixel_precision_plugin.cpp`） |
| `launcher/` | .NET 8 + WebView2 桌面登录器源码（GM 数据库管理、Space 0/1/7 路由发放与错位修复、实时同步、MOD/插件管理、纯 C# NPK/IMG 时装试衣间、全量物品目录与 104 项自测） |
| `tests/` | C++ 独立自测与 Python 黑盒/协议/密码学/存储回归测试套件 |
| `tools/` | PVF 导出工具（`PvfDungeonExport`、`PvfQuestExport`、`PvfShopExport`、`PvfAdventureExport`、`PvfItemExport`、`PvfStringSync115`、`PvfInterop`）、UI/NPK/`dstr.dat`/PVF 汉化与校验脚本、静态分析脚本 |
| `third_party/` | 密码学算法来源清单与许可证明（CAST5、Twofish、Blowfish、RC6、Skipjack、Noekeon、Multi2、XOR32、Combat） |
| `evidence/` | 协议取证、频道/R57 补丁回执、Protobuf 描述符与 UI/PVF 汉化校验报告 |
| `build/` / `runtime/` | 本地编译产物与运行期 SQLite 存档/日志（已由 `.gitignore` 排除，不入库） |

---

## HTTP 开发核心与隔离回放工具（历史工具参考）

HTTP 开发核心（`dfo115us.exe`，协议 `local-dev-api/1`，绑定 `127.0.0.1:11580`，存档 `runtime\dfo115us.sqlite`）与原生服务完全独立，`/v1/native` 固定返回 `501 native_adapter_unverified`：

```powershell
.\Start-115US.ps1                 # 前台运行 HTTP 开发核心；Ctrl+C 停止
Invoke-RestMethod -NoProxy 'http://127.0.0.1:11580/health'
.\Stop-115US.ps1 -CheckOnly       # 核对后台 PID、路径、端口与 SHA-256
.\Stop-115US.ps1                  # 停止 HTTP 开发核心实例
python -X utf8 tests\test_service.py
```

| 方法、路径 | 输入与结果 |
|---|---|
| `GET /health` | 服务、目标构建号、开发目录、原生协议状态 |
| `POST /v1/accounts` | `username`、`password`；注册独立账号 |
| `POST /v1/session` | `username`、`password`；返回 30 分钟会话 |
| `GET /v1/channels` | 返回开发频道 1 |
| `GET /v1/characters` | 仅列当前账号角色 |
| `POST /v1/characters` | `name`；建角并持久化 |
| `POST /v1/enter` | `channel`、`character`；校验归属后进入开发场景 |
| `GET /v1/world` / `POST /v1/world` | 读取或更新角色坐标（±4096） |
| `POST /v1/logout` | 撤销会话 |

断网 Windows Sandbox 隔离序章回放脚本（使用 `runtime/native/native-lab.sqlite` 独立副本，不污染活动库）：

```powershell
.\Start-115US-Replay.ps1 -LaunchClient
.\New-115US-NativeSandboxConfig.ps1 -Resident
python -X utf8 tools\inspect_client.py 'D:\DNF\client\115US\DFO261006.zip' --output evidence --full-hash
```

---

## 历史里程碑档案（2026-12-08 ～ 2026-12-12，R14–R31）

<details>
<summary>展开查看早期 R14–R31 断网沙箱协议破冰与实机验收记录</summary>

- **R14（2026-12-09）**：原版 DFO `2.38.8.22` 首次打通频道握手、`CMD 1554`、`CMD 1` 真实 SQLite/PBKDF2 认证、普通男鬼剑建角、选角进艾尔文防线（`town 38 / area 0`）与 `CMD 35` 坐标持久化；通过 `ACK4 → NOTI2826 → NOTI2 → NOTI24 → NOTI124` 时序与 `CMD 2377` 整批事务保存（20 项，含 `198=1`）彻底解决 Recommended Content Guide 重弹问题。
- **R15**：接入 `NOTI2 mode1` 属性、`NOTI13` 普通背包、`NOTI19` 原生 Protobuf 技能，原版实机交叉确认 HP `1310/1310`、MP `1179/1179` 与空背包/初始技能显示。
- **R16–R17**：完成 `CMD/ACK 19` 消耗品槽（`space0`, `65..104`）原子事务移动（兼容 `occupied-first` 与 `empty-first` 端点顺序）及双进程重启回灌实机验收。
- **R19–R20**：确认普通上衣 `10400` 真实线槽位为 `space3 / slot14`，完成穿卸事务与 `NOTI 14` 重登回灌验收（穿戴 HP `1321` / 物防 `547`，卸下 HP `1310` / 物防 `505`），并建立消耗品冷却与恢复持久化离线夹具。
- **R22–R31**：围绕序章副本 `7115`（四房 `53127 → 53128 → 53129 → 53130`）逐步打通 `CMD 15/16` 入场校验、`NOTI 27/28/29` 首房下发、`CMD/ACK 37` + `NOTI 30` 首房加载可操控、`CMD/ACK 39` + `NOTI 38` 怪物死亡通知、`NOTI 3` + `CMD/ACK 45` 四房正向过图（共 16 只怪）与末房 `CMD 475` → `NOTI 31`（`ENABLE_CLEAR_DUNGEON`）结算放行。

</details>
