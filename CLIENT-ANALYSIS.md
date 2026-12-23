# 115US 客户端解析与兼容矩阵

> 续验：现已直接读通这版 Script.pvf。下面旧基线中的解析拒绝是当时结果；请看[最新隔离回执](ISOLATED-115US-20261208.md)。

分析目标：`D:\DNF\client\115US\DFO261006.zip`。它是**展开目录**而不是 ZIP 文件。文件时间和 PE 版本表明这是一个带更新和运行痕迹的客户端快照；不能从 `261006` 目录名确定发行版本。原样本未启动、未修改。以下证据只覆盖该快照。

## 1. 分发清单与程序架构

| 核对项 | 当前结论 |
|---|---|
| 磁盘清点 | 22,392 个文件，共 55,658,131,204 字节；15 个文件未登记在清单，不等于文件夹损坏 |
| `package.lst` / `localpackage.lst` | 两份完全一致；LST 头部保存其后正文的 SHA-256；递归目录树内 22,377 条文件记录。路径、长度、清单内的正文 SHA-256 **全数匹配** |
| 主程序 | `DFO.exe` 原生 x64，PE 文件版本 `2.38.8.22`，259,058,728 字节，SHA-256 `4cc903fe720a702580b7e10a87bf097278046727e181016e3b0784e56ad57ca0` |
| 更新和启动层 | `NeopleLauncher.exe` x86 `2.1.1.35`，`LauncherUpdator.exe` x86 `1.1.0.2`；Launcher 进程与游戏进程分开。静态导入 WinSock / WinINet / Steam 不能确定登录消息 |
| 浏览器 | `CEF.exe` x64 `1.0.0.4`，`libcef.dll` x64 `108.4.13.0`；归属 CEF 的 `.pak` 文件单列 |
| 图形、音频、视频 | 主程序导入 D3D9 和 D3D11、FMOD、Bink2、Oodle、CEF、WinSock。这证明静态依赖，不证明某次运行选择的渲染器或媒体编码路径 |
| 安全与身份组件 | `NGClient64.aes` 是 PE x64 且出现在 DFO 导入表；`NPS.dll`、`MachineIdLib.dll`、`SecureEngineSDK64.dll`、`BlackCipher/` 单列。未改动组件或替换其检查 |
| 证据边界 | 与同包清单匹配不等于验证发行方签名。未依据日志、文件名、导入表或 PE 字符串推断实际网络状态 |

PE 资源由 REA `inspect_pe_resources` 独立输出，证据 `ev_812dcd45d39321f273ecd69a2901b47e5a50e1cc20d2c33a7531861de847b82c`；PE 版本和依赖另由离线解析脚本读取。两份证据不等同于完整反编译。

## 2. 资源层

- **NPK：**`ImagePacks2` 和 `SoundPacks` 合计 14,824 个 NPK，476,285 条索引记录。解析的是 `NeoplePack_Bill` 签名、数量与记录的 `(offset,length)`，逐项验证不越过文件边界。3,304 个包出现完全相同的数据区间，计 27,046 条重复范围；未观察到不同的非空物理区间重叠。这不是全量图像、压缩块、音频播放或逻辑资源名验收。
- **音频配置：**`audio.xml` 根 `AudioTagDatabase` 有 114,236 个顶层记录；`audiodata.xml` 有 1 个 FADE 和 3 个 SIDECHAIN。另有 933 个 `.ogg` 文件。逻辑声音路径不等于磁盘普通文件路径。
- **视频、回放、其他：**641 个 `.bk2`；抽样看到 `Neople Video Stream` 外层签名，未解码内部。5,763 个 `.rep` 归入回放素材，未当作网络包；Shader、Cursor、Fonts 单列。
- **`Script.pvf`：**769,641,477 字节，SHA-256 `570dea4f76bf1746837fd2dd02575d09c45e8a614a644ab8678002dea06df026`。明文 PVF 解析器在首个长度字段拒绝；从 100US 固定提交隔离编译的 `pvfinspect` 也返回 `unsupported archive format`。这只证明两种读法不能打开，不证明某个解密算法，也没有真实内部条目数。`dstr.dat`、`sk.dat` 和 `NpkIndex.etc` 未假定兼容旧版；本轮没有从它们导入任何 115US 物品、职业、任务或地图。

## 3. 网络静态证据

从该 `DFO.exe` 恢复五份内嵌 `FileDescriptorProto`；五份均经独立 Protobuf 运行时逐字节往返，成功装入描述符池。下表位置为**文件偏移**，完整字段和原始块 SHA-256 在 `evidence/schemas.json`。定义不是观测到的线上流量。

| 文件偏移 | 描述符 | 能证明 / 不能证明 |
|---|---|---|
| `0x09304A50` | `RelayPackets.proto` / `DNFPB.relay` | 房间、席位、序号、应用层 ACK 有静态定义。`RELAY.REQ.data`（字段 4）是 `bytes`，未确定内部消息及封包；Relay LOGIN 不是账号网关认证 |
| `0x09307450` | `streaming.proto` | 直播相关消息、数据块和反应定义，不能从中确定游戏登录或影音传输协议 |
| `0x09308420` | `streaming_common.proto` | `GroupResolution` 等共享字段，并非游戏世界布局 |
| `0x0B37CC80` | `dnf_error.proto` / `DNFPB.Errors` | `Content` 枚举 85 个值，不能据此反推命令 ID |
| `0x0B842910` | Google `descriptor.proto` | 通用框架元数据，不是业务消息 |

单独在 `libcef.dll` 中扫描到 45 个与 Perfetto 文件名和包名形式匹配的候选，不归进五份 DFO 描述符。历史抓包只保留 28 字节包头，无法代替缺失的登录正文或状态切换证据；本轮未连接官方服或采集用户账户流量。

## 4. 参考 100US 迁移什么，不迁移什么

只读对照 `D:\DNF project\service\100服务端\100us` 提交 `8a632764a335f64f44e415060462ee58ea8dde79`。100US 的旧架构文档提到 PostgreSQL / Redis，**当前源码实际使用 Go `db100` 单文件存储**，不要误按旧架构部署。

| 层 | 100US 现状 | 115US 本轮 |
|---|---|---|
| 接入与网关 | `cmd/wireprobe`、`internal/network`、`internal/game/wire`；针对 DFO `2.24.0.124` | `src/http.cpp` 是独立 C++20 回环入口，`src/main.cpp` 管理账号、会话、角色和开发场景。原生适配器未实现 |
| 存档 | `internal/storage` 和 `internal/db100` 持久化 | `src/store.cpp` 使用 SQLite 事务、独立账号和角色关系；不读取旧库 |
| 目录与规则 | 版本绑定的 PVF/生成目录 | 只使用明确标记的开发场景。真实 115US 数据导入缺源，装备/副本/任务等未启用 |
| 验收 | 有 100US 专用实机流程和探针 | 五项真实 TCP 回归覆盖归属、持久化、并发、请求校验、外来数据库保护和端口占用。未做 DFO 实机验收 |

**下一道验收门：**拿到此精确构建的可用本地协议资料，分别确认版本握手、会话、频道列表、角色列表和最小进城路径；拿到同构建可读的玩法目录用于校验角色、场景和物品 ID。两者到位后再上原生适配，不能用 100US opcode、Relay 描述符、假频道包或简易 HTTP 回包猜测替代。

