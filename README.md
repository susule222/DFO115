# DFO 115US 本地服务端（Windows x64 / C++20）

**当前是开发核心 + 断网 Sandbox 内的 C++20 常驻原生实验服务，不是完整可玩游戏服。** 原版 DFO 2.38.8.22 已验证频道、1554、CMD1 的真实 SQLite/PBKDF2 本地认证、普通男鬼剑建角、重登选角及艾尔文防线进城。2026-12-09 用户确认 Recommended Content Guide 关闭后不再重弹；原因修复为正确发送 NOTI2826 初始化账户选项，未修改客户端或强制改内存。

原生 CMD35 已校验、按地图矩形约束保存坐标并在重登恢复；只验证单客户端坐标，不宣称多人广播、移动速度或碰撞权威。`dfo115_native_service.exe` 在隔离沙箱内常驻，客户端断开不结束服务，在线期间目录频道仍可刷新；不是宿主机/公网部署，也不是 Windows SCM 服务。

**CMD2377 本轮已通过真实保存、ACK 与双进程重启回灌验收。** 原版客户端先发19项、再补1项 account/group1 设置，C++ 以整批事务保存20项（含198=1），原生ACK消费已由只读状态核验。重启C++服务和客户端后，NOTI2826从数据库回灌全部20项，Guide窗口count=0；用户确认“正常了”。R14入口时序为 ACK4→NOTI2826→NOTI2→NOTI24→NOTI124；124解除保存抑制，2826解除选项初始化门限，两者职责不同。

当前隔离工作库及R17已验收交付快照均为schema5，LabSlayer9保持town38/area0 `(1094,234)`，凭证未变，迁移前/验收后及旧稳定版均有备份。普通account/group1支持唯一索引0..285、排除特殊263；198只允许0/1，其余保留原始u16配置值。字符scope及其他组尚未支持，不假ACK；这不是完整CMD2377全部子协议。

**序章限制**：目前角色选择走显式实验城镇入口（town38/area0），没有序章副本、任务状态机或完整战斗/物品/技能操作实现，因此序章会被跳过；这不是指南修复造成的，也不代表序章完成。保留 LabSlayer9 和其现有坐标，不倒回序章、不伪造完成记录。

最新证据：[指南/选项静态来源](evidence/native-options-115-reference.md) · [69项离线回归](evidence/native-options2377-tests.txt) · [跨重启验收与备份](evidence/native-options2377-verification.json) · [迁移前角色备份回执](evidence/native-options2377-prebackup.json)。HTTP 开发核心与原生服务独立，`/v1/native` 不是原生端口。本轮未修改或重启 100US。

- [客户端解析与兼容矩阵](CLIENT-ANALYSIS.md)
- [新进展：原版启动链、下载失败、频道握手与客户端解码实测](LAUNCHER-NATIVE-20261209.md)
- [对照 100US 的启动链及原版 115US 断网实测](NATIVE-FIRST-FLIGHT-20261208.md)
- [已验证：2.38.8.22 PVF 读取、dstr.dat 阴性对照与握手进度](ISOLATED-115US-20261208.md)
- [全量文件清单](evidence/file_list.json) · [汇总与关键文件 SHA-256](evidence/inventory.json) · [NPK 索引证据](evidence/npk_indices.json)
- [Protobuf 字段](evidence/schemas.json) · [描述符验收](evidence/schema-verification.txt) · [REA PE 资源树](evidence/rea_pe_resources.json)
- [真实 TCP 回归](evidence/service-tests.txt) · [本机运行回执](runtime/active.json)

## 原生隔离服务与稳定存档

- R14历史已验收服务SHA256（build/Release现已更新为R17）： `a43900c33e9a9e647c2fff4acbf3f902d8df7a63f1704777f743efcbce74faea`。
- 当前稳定快照：`runtime/native/native-lab.sqlite`（schema5，账户配置20项、LabSlayer9及坐标、slot66实验草莓1个）。它是交付快照；沙箱正在运行的数据库位于对应 `guest-evidence/native-lab.sqlite`，不要用旧快照覆盖运行库。
- 服务只允许断网Windows Sandbox、仅监听loopback31155/31156；不启动或控制客户端进程。
- `New-115US-NativeSandboxConfig.ps1 -Resident` 可生成使用稳定快照的新隔离配置；该命令只生成，不会启动沙箱。不要同时连接两个同名沙箱测试。
- 客户端测试helper `--guest-native-service-client` 与服务分离，单轮上限600秒，超时仅结束自己创建的客户端；服务继续常驻。关闭Sandbox本身仍会结束该隔离环境。
- 如需复现，使用新配置返回的sandbox_id/config运行`wsb start`，再在该Sandbox中运行`C:\dfo-probe\dfo115_firstflight.exe --guest-native-service-client`。防火墙提示由用户手动取消，电脑输入由用户控制。

## R15 基础界面实测（2026-12-09）

原版客户端用户截图与只读进程状态交叉确认：HP **1310/1310**、MP **1179/1179**，血蓝球均100%；力量/体力101、智力/精神98。不是强填UI：服务按本版剑士PVF写入基础520/480及核心101.5/98.5，原版客户端按自己的计算链生成最终最大值。原始包HP5200/MP4800及只读基础/最终数值均留证。

入口新增NOTI2 mode1属性、NOTI13普通背包、NOTI19原生protobuf技能；顺序ACK4→2826→2(mode0)→2(mode1)→13→19→24→124。用户已验空背包窗口及初始技能显示。schema5真实库存表由C++按归属读写，迁移保留原六张表；目前不自动发放出生装备。

**不等于全部菜单已修复。** 物品显示/移动/穿戴/使用、技能学习/快捷栏修改/施放、战斗、任务/副本和社交等均独立待验。当前基础仅支持已核实的Lv1普通男鬼剑数据。草莓template1000已由C++ Store真实入库，新客户端4796在Use页slot65显示，用户截图通过；装备10400仍仅静态候选，未投放。二者均不冒充官方奖励。R14稳定快照未被未验收物品覆盖。

证据：[基础实测](evidence/native-basic-verification.json) · [功能验收矩阵](evidence/native-basic-feature-matrix.json) · [81项回归](evidence/native-basic-tests.txt) · [属性来源](evidence/native-stats115-reference.md)。输入完全由用户操作，服务仍在断网Sandbox，100US未改动。

## HTTP开发核心的启动、停止与复验

Windows x64，构建需要 MSVC C++20、CMake 和支持 `winsqlite3` 的 Windows SDK；已在本机 MSVC 19.51 / SDK 10.0.26100.0 编译。已构建的 EXE 使用系统 DLL，服务运行不需要 Python、Go 或外部数据库。Python 只用于离线分析和黑盒测试。

PowerShell，工作目录为本项目：

~~~powershell
.\Build-115US.ps1                 # 已启动时先停本项目实例，再重编
.\Start-115US.ps1                 # 前台运行；Ctrl+C 停止
~~~

另开 PowerShell 查服务。若后台实例已经运行，不要再启动第二份：

~~~powershell
Invoke-RestMethod -NoProxy 'http://127.0.0.1:11580/health'
.\Stop-115US.ps1 -CheckOnly       # 只核对后台 PID、路径、启动时间、端口及 SHA-256
.\Stop-115US.ps1                  # 停止上述后台实例，不停其他服务
python -X utf8 tests\test_service.py
~~~

- 只绑定 `127.0.0.1`，不是 LAN/公网接口，不配置转发、反代或域名。协议是本工程定义的 `local-dev-api/1`，不是原生 DFO 协议。
- 存档位于 `runtime\dfo115us.sqlite`。不导入 100US 存档。备份正式存档请先停本服务后复制数据库。
- 启动时校验 SQLite `application_id` / `user_version`；外来或未知版本数据库不会被迁移。密码经独立随机盐的 PBKDF2-HMAC-SHA-256 保存；重启后内存会话失效，账号和角色保留。不要用官方账号密码测试。

## 本地开发 API

POST 表单使用 `application/x-www-form-urlencoded`。除健康检查、注册、登录外，使用 `Authorization: Bearer <token>`。账号名限 3–24 位 ASCII 字母、数字或下划线，角色名限 2–16 位；密码 12–128 字节。

| 方法、路径 | 输入与结果 |
|---|---|
| GET /health | 服务、目标构建号、开发目录、原生协议状态 |
| POST /v1/accounts | username、password；注册独立账号 |
| POST /v1/session | username、password；返回 30 分钟会话 |
| GET /v1/channels | 返回本项目开发频道 1 |
| GET /v1/characters | 仅列当前账号的角色 |
| POST /v1/characters | name；建角并持久化 |
| POST /v1/enter | channel、character；校验归属后进入开发场景 |
| GET /v1/world | 当前会话选中角色及坐标 |
| POST /v1/world | x、y，范围 ±4096；写入角色存档 |
| POST /v1/logout | 撤销会话 |
| GET /v1/native | 固定 `501 native_adapter_unverified`；没有原生 DFO 端口 |

## 复验客户端

~~~powershell
python -X utf8 tools\inspect_client.py 'D:\DNF\client\115US\DFO261006.zip' --output evidence --full-hash
~~~

`--full-hash` 逐文件读取清单登记内容（约 52 GiB）。Python 的可选 `pefile` 模块用于打印 PE 导入和版本；不需要运行 DFO。分析仅写入 `--output`，不得指定原客户端目录内路径。`tools\verify_schemas.py` 使用独立的 Google protobuf 运行时复验提取结果，本次使用 6.33.5。


R15库存展示检查点见`evidence/native-basic-r15-checkpoint.json`，新增独立备份，不覆盖R14稳定快照。用户进一步确认草莓悬停“有说明”；具体本地化字段未逐项验图，使用/移动仍待接通。一次HTTP畸形请求回归出现WinError10054，失败日志独立保留；未改代码的全量重跑81项通过，未将失败记录删除。

## R16 历史候选（结果已由下文R17覆盖）

C++新增原生CMD19严格解析与ACK19（注意不同于技能NOTI19），Store以BEGIN IMMEDIATE原子移动已有物品，不复制发放。仅已核实的草莓template1000、space0消耗品初始槽65..104、整堆移至空目标；归属/模板/数量/耐久/源存在/目标空/槽范围均验证。未知字段、拆分、堆叠、互换和装备不伪造成功。

提交后只发送一次原版12字节成功ACK，客户端原生槽交换会同时清空旧格；发送失败不回滚已提交结果、不重发交换ACK，断开后重登由NOTI13回灌权威存档。失败错误码语义尚未确认，业务拒绝目前记录原因并断开，不猜错误码。服务仅在用户退出游戏后切换；启动前七表与备份逐行一致。

88项离线回归通过，包括库存事务失败回滚、两连接竞争无复制、ACK前落库、ACK丢失后重登恢复以及原坐标/设置保全。当前R16真实移动尚待用户反馈，不以离线测试代替实机。证据：`evidence/native-inventory-move-tests.txt`、`evidence/native-inventory-move-r16-start.json`、`evidence/inventory-move-layout.md`。装备穿戴/属性重算和消耗品使用仍在单独逆向，没有提前开启。


## R17 最终验收：真实背包移动与服务/客户端双重重启

本节覆盖R16“候选待验”的中间状态。初轮R16因只接受occupied-first而拒绝了原版empty-first请求，服务主动断连，用户反馈闪退；当时未落库、未发ACK。真实CMD19已通过Skipjack解密和checksum，32B中的padding为零。修正为识别两端模板（恰有一端1000、另一端0），数据库按occupied→empty执行事务，ACK保持原始wire端点顺序，不把字段名误当拖动方向。

R17服务9060、客户端8184实测五次移动，用户确认“可以移动了”。最终库存仅一行：role1、slot66、template1000、quantity1、durability0、revision6。只读RPM确认slot65为空、slot66模板1000；runtime数量字段未解析，数量1以服务器数据库为准。ACK19仅一次原生槽交换，不额外发NOTI13、不重复减量。

用户退出后，**同一服务二进制重启为PID476，客户端新PID6176**。NOTI13从持久库恢复第二格；只读RPM再次确认65空/66模板1000，用户确认“在第2格”。HP1310/1310、MP1179/1179，Guide窗口count0。LabSlayer9仍Lv1，town38/0坐标(1094,234)，位置revision19（随进城回报递增）；账号凭证、角色、tutorial和两组选项表与移动前逐行一致，20项设置保留。初次重启helper准备约一分钟；CreateProcess回执不等于界面已就绪，以后的交互提示需先核验窗口状态。

89项回归通过，包含新增移动事务/布局/Session与使用穿戴纯布局测试。原生服务SHA256：`46fdba38abda1583ae83c532e6b2c554db1e6772bf8a4df069ab22847497cb4a`；已验收schema5稳定快照SHA256：`53f6021ae8176bcbae9f9d885c034c3be910d049c2df0c9b43d9ead3f5e73962`。旧稳定快照先备份，再通过SQLite backup和关闭句柄后的原子替换发布交付副本；没有替换沙箱运行库。当前快照含这一个明确标记的实验草莓，不是官方出生奖励。

### 当前支持边界
- 已验：template1000，普通space0，消耗品初始槽65..104，完整一堆移动到空目标，校验/事务/ACK/重登。
- 未开放：堆叠、拆分、非空互换、快捷栏、扩展锁槽、未知模板、装备穿戴与使用。失败码语义未定，拒绝路径目前断开而不是猜错误ACK。
- 后续已有可运行C++纯布局：CMD44十五字节解码、十二字节token/template精确回显；NOTI14 space3/coat15完整181字节记录。它们的测试不等于游戏可用，`live_enabled=false`。
- 装备品质/随机/防御换算、消耗品权威HP恢复/冷却/扣量事务仍待实现。不能直接把PVF -11和45当最终防御，也不能仅ACK让客户端自行回血。
- 仍仅断网Sandbox，电脑由用户操作，100US和原客户端/PVF未修改。

证据：[移动实测与双重重启](evidence/native-inventory-move-r17-verification.json) · [89项回归](evidence/native-inventory-move-tests.txt) · [首次拒绝原因](evidence/native-inventory-move-r16-reversed-endpoints.json) · [装备/使用下一阶段证据](evidence/inventory-use-wear-reference.md)。

## R19 装备实机通过；R20 消耗品仍是候选

- 10400 普通上衣真实槽位为 **space3 / slot14**，不是 PVF 条目末尾的 15。穿卸由 C++ 在数据库事务内完成，提交后只发送一次 ACK19。新服务进程 3268 与新客户端进程 1848 经 NOTI14 回灌穿戴；槽位、耐久 60 与上衣对象同时核验。穿戴 HP 1321/1321、MP 1179/1179、物防 547；卸下 HP 1310/1310、物防 505。仅此 Lv.1 男鬼剑和单件测试上衣实测通过。
- R20 候选新增服务端狭义属性投影：单件指定上衣 seed0 的已测物防贡献为 37，原版初始技能 511 给体力 +1，按原版体力系数 5 算得物防 547。重登、穿戴与卸下记录投影，**不修改属性包，不写 current HP/MP，不等于通用装备品质或战斗公式**。
- 实机满血城镇右键草莓只显示说明，未观察到 CMD44；没有消耗。源 PVF 含 `[stackable dungeon limit]`，当前证据不能用来将失败单独归因于满血。草莓原版实例冷却 10000ms、恢复效果为 1000ms 累计 +60。C++ 持久化在离线夹具中验证扣量一次、分段回血、10 秒边界、重开进程；候选 CMD44 分支只校验和记日志，不扣量、不发 ACK。单人城镇没有有效 peer，原版独立 current HP/MP 回灌仍未接通。
- LabSlayer9 坐标 (1096,207)、20 项设置保留。草莓因一次已确认的拖动移至第三格，数量仍 1。R19 运行库保持 schema7；schema8 在独立副本完成迁移，并逐行比对旧八张表一致。R20 候选没有覆盖 R19 或正式备份，100US、原始客户端/PVF 不动。

证据：[R19 重登入库与备份](evidence/equipment-r19-relogin-verification.json) · [原版属性取证](evidence/item-effects-r19-equipped-restart-followup.json) · [current HP/MP 载体复核](evidence/health-town-world-reassessment.md) · [124 项回归](evidence/r20-candidate-tests.txt)。

## 序章候选：原版已发起请求，旧服务未响应

- 115US 普通男鬼剑的 PVF 指定前置片头 `intro01_ghost_M.bk2`、序章副本 **7115**、四房间 `53127→53128→53129→53130`，末房为 Boss 房，不扣疲劳。走完按源路线进入 `town38 / area0 / (1677,222)`；这是资源定义，非实机通关结论。
- C++ schema9 带独立出生状态。旧角色不回填「完成」，无记录即旧角色；仅显式创建新序章角色才进入 Pending。只有匹配路线和服务端本次副本实例的已验证通关才允许事务提交完成与返城坐标。重放已接受通关不会重新传送已移动角色。
- 三次历史实机均在 NOTI124 之后发送 CMD15、CMD16，再保存 guide30。旧服务将两个入场命令都记为未处理；guide30 是开始标记，不是通关。原版发送器和接收模板均已从 2.38.8.22 核对：CMD15 为 `u32` 路线（CAST5/pad8），CMD16 共 26B（RC6/pad32）。历史日志没有保存明文，不能从旧日志认证路线号或 CMD16 字段。
- 隔离观察服务用独立端口与 `prologue-lab.sqlite`，待序章测试角色仅临时初始化，不落城镇坐标，不发入场 ACK。原版选角阶段的读探针已确认普通副本模块和预建 Stage 非空，未调用游戏函数。`NOTI27→28→29` 有按原版接收器重建的 C++ 离线布局、密文封包和测试；未知业务值仍未当作可靠默认值发给客户端。片头、加载确认 CMD37、房间推进及通关均待实机验收。
- 139 项构建回归通过。用当前 115US 备份副本验证 schema7→9，旧八张表逐行相同；LabSlayer9 没有新增出生记录，坐标、库存、装备、设置不变。在用沙箱库、客户端/PVF 和 100US 均未改。

证据：[原版路线与迁移](evidence/prologue115-route-and-migration.json) · [原版入口与历史日志](evidence/prologue115-trigger-reference.md) · [隔离观测与旧档比对](evidence/prologue115-isolated-observation.json) · [首房间接收布局](evidence/prologue115-first-room-reference.md) · [139 项回归](evidence/prologue115-bootstrap-tests.txt)。

### R22 / R23：LabSlayer9 原存档副本的黑色选图界面

R22 只用原角色的独立副本。原版实机连续通过 CMD15 和 CMD16 校验：两者路线都是 7115，CMD16 的难度、选项和模式都是 0。服务端已发送副本信息，但当时没有发布首房间放行指令，日志明确为 `room_released:false`。用户看到空白选图页面后连接结束；不是没选角色，也没有收到可据以确认首房间加载的 CMD37。

R23 保留选角、存档和普通服务路径不变；仅在断网 Sandbox 的回放模式，通过只读检查确认当前 LabSlayer9 会话、对应客户端连接、已绑定的 7115 和四个房间后，才原子发布本次尝试的放行指令。随后 C++ 仅对已发送首房间的当前尝试接收 CMD37、校验请求并返回 ACK37；不据此发奖、写通关或覆盖城镇坐标。ACK37 是加载回执，不是客户端可见画面的证明。端到端结果以该次实机日志及用户反馈为准。

证据：[R22 现场](evidence/prologue-r22-select-screen-diagnosis.json) · [源存档与副本逐表比对](evidence/prologue-r22-save-copy.json) · [R23 回归](evidence/prologue-r23-tests.txt)。

R23 回放实测：LabSlayer9 副本的原版客户端选中 7115、绑定普通副本模块，读回 4 个房间槽。C++ 放行 53127 后收到客户端 CMD37 并完成 ACK37。用户纠正：画面只是进副本插画，卡在这里，没有播放序章片头。R23 未发 NOTI30。不能用 ACK37 证明已进可操作房间、片头已播或序章通关。[原版加载回执与用户纠正](evidence/prologue-r23-first-room-intro.json)。

### R24：首房加载完成通知

仅在隔离序章回放中，本次首房已发出且 CMD37 校验通过后，C++ 依次发送 ACK37、NOTI30；重复 CMD37 不再触发第二次通知。此步骤不写通关或城镇坐标。139 项离线测试通过；已将隔离服务切换到 R24，重开原版客户端，原角色库哈希未变。片头是否实际播放、是否能操控首房角色，需分别观察，不能从服务端发包推断。

证据：[原版通知读取](evidence/prologue-r24-noti30-reader.json) · [离线回归](evidence/prologue-r24-tests.txt) · [隔离重启回执](evidence/prologue-r24-isolated-restart.json)。

### R25 起：LabSlayer9 序章隔离回放

仅使用现有 115US 角色的**独立副本**，不把回放进度写回城镇库。新沙盒取已关闭的 R24 快照，核对固定哈希、schema 9、唯一角色、未通关状态和原存档八张表。坐标为 town 38 / area 0 / (1096,207)。已运行的回放沙盒使用自身的数据库，不重新播种。不要同时启动多个客户端。

```powershell
# 没有运行中沙盒：在项目根目录用 PowerShell 启动断网沙盒、常驻服务及一个测试客户端
.\Start-115US-Replay.ps1 -LaunchClient
# 有运行中回放沙盒：先从 wsb list --raw 确认 ID，检查服务，不重开游戏
.\Start-115US-Replay.ps1 -SandboxId $id
# 只在前一个客户端已有 client_finished 回执后，在同一沙盒中重开
.\Start-115US-Replay.ps1 -SandboxId $id -LaunchClient
```

目录探测只验证回环服务，不计入游戏验收。监听脚本按进程、连接、角色和尝试版本匹配绑定票据，确认 7115 和四个房间槽后才放行首房 53127。CMD37 → ACK37 → NOTI30 后，用户已在 R25 实机确认能操作角色；这不证明片头已播放。R25 退出时记录了 110 个未处理的 CMD39，不是 110 只怪。R26 的 27 条上报均通过校验，但格式检查失败，未发死亡通知。详见[首房记录](evidence/115us-r25/first-room.json)、[存档核验](evidence/115us-r25/r26-preserved.json)、[首轮报文假设](evidence/115us-r25/r26-monster-contract.json)。

### R28：首房怪物死亡通知

R27 记录了 25 个通过校验的 128 字节单人 CMD39。编号为 0、1、2，偏移 121 到 127 的非零位置掩码为 0x0F（24 次）和 0x0D（1 次），推翻了 R26 对最后七字节全零的假设。R28 保留 121..124 的四字节为未解释字段，只对最后三字节做零填充检查；不把这四字节当作战斗结算依据。

仅在已完成加载、尝试版本仍有效、UID 属于当前房间的情况下发送 ACK39 和无掉落 NOTI38。同一对象重复报告只回 ACK，不重发死亡通知。没有发经验、道具或伪造通关，不能从三条通知推断门已打开。单测穷举 128 种尾部掩码，另测校验失败、跨尝试、乱序和重复上报。详见[诊断记录](evidence/115us-r25/r27-wire-findings.json)、[隔离回归](evidence/115us-r25/r28-all-tests.txt)。

R28 实机：三条报告顺序 2、0、1，无重复或拒绝；用户确认怪物消失、门开启，但无法过图。该连接未收到 CMD45。只读检查显示房间 (0,0)、4×1 布局、右门连接位为 1，当前用户的地图移动状态为 0。[首房验收](evidence/115us-r25/r28-live.json) · [截至 R28 的存档核验](evidence/115us-r25/save-compare-through-r28.json)

### R29：首房到第二房

仅回放模式补发 NOTI3（场景 actor，不是角色栏序号）。只接受当前尝试中首房已加载、三个已发 UID 都有回执、目标为 (1,0) 的合法 CMD45。ACK45 后才下发地图 53128 的 NOTI29，按本版 PVF 顺序使用 62965、62965、62970，使用独立的运行时编号 3、4、5。后续需等新 CMD37；第二房不是序章终点，不写结算进度。详见[换房字段来源及验证范围](evidence/115us-r25/r29-transition.json)。

R29 实机：原版客户端发出目标 (1,0) 的 CMD45，服务发 ACK45、NOTI29 后，收到第二次 CMD37。两次只读快照均确认角色状态字段已非零；房间坐标从 (0,0) 变为 (1,0)。用户确认能正常过图，第二房清怪后怪物消失、右门开启。[实机验收](evidence/115us-r25/r29-live.json) · [存档比对](evidence/115us-r25/save-compare-through-r29.json)

### R30：四房正向路线

沿 53127 → 53128 → 53129 → 53130，每房分别分配 3、3、5、5 个普通怪物对象，运行时编号分别为 0–2、3–5、6–10、11–15。每次换房都等新加载确认，拒绝重复、跳房、跨房旧编号、未清怪换房和第五房。只处理正向相邻门；不支持回头重入。53129 的 APC 316/317、53130 的隐藏对象和剧情脚本不计为普通怪物；脚本、片头、结算及通关后回城单独验收。不要用游戏界面上门已打开来判断已通关。

[地图条目](evidence/115us-r25/r30-rooms.json) · [R30 回归](evidence/115us-r25/r30-all-tests.txt)

R30 实机：共 3 次换房、4 次加载、16 个不同的对象死亡通知。用户确认已打完第四房 Boss，但没有结算。最后一个编号 13 的死亡通知后 10 ms 收到空 CMD475，R30 没有处理。CMD585 在前面房间也出现过，不能作为通关依据。副本正常退出后比对，跟 R29 相比教程表新增 (1,38,1)，没有写通关记录，城镇坐标仍是 (1096,207)。[第四房记录](evidence/115us-r25/r30-live.json) · [存档核验](evidence/115us-r25/save-compare-through-r30.json)

### R31：序章末房允许结算通知

只在隔离回放中处理空 CMD475。检查帧长度、序号、校验、当前角色和尝试版本，以及 Boss 房加载和全部已下发的对象报告。条件满足时只发一次 NOTI31（ENABLE_CLEAR_DUNGEON，u32 取 0），请求过早、重复或尝试已被替换均不会推进。不发送未经验证的 ACK475，不因此写入通关、发奖或覆盖原坐标。日志 `replay_clear_enabled` 只代表已发通知，仍需观察客户端后续命令和画面。[字段依据](evidence/115us-r25/r31-clear-evidence.json) · [离线回归](evidence/115us-r25/r31-all-tests.txt)
