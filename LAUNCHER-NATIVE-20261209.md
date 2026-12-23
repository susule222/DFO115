# 2.38.8.22：原版启动链、下载失败、原生频道握手与解码

## 当前状态（2026-12-09 新续记优先）

以下原始轮次保留历史，不代表当前阻塞。现已达到原生本地认证、建角、进城、单客户端坐标保存/重登恢复和沙箱常驻 C++ 服务；用户确认指南关闭后不再重弹。CMD2377 接入及序章限制详见文末新续记。100US 不在本轮写入或运行范围。

## 结论边界（历史轮次）

**后续更新：灰色入口已定位，游戏前导及 CMD1554 解密校验已两次实测通过。** 详见文末“续测”。原 PVF 的 15-token 行不等于网络文本行；在 `first / type22 / 127.0.0.2` 对照中只补行尾空字符串后，Cain 变成可选高亮，原版 DFO PID 5332 连接到第二个本地游戏端口。后续 PID5504/7676 的游戏请求均解出实验用户名并通过校验。仍未发送1554业务响应、未完成登录/建角/进城。以下前一轮结果保留为历史证据，不应再把“权限提示遮挡”视作当前唯一阻塞。

本轮已经从原版 `NeopleLauncher.exe` 还原普通 DFO 启动参数结构，读出原始 `version.ini`，并让未经修改的 `DFO.exe 2.38.8.22` 在断网 Sandbox 内连接 C++ 回环探针。**此前 8/15/30 秒无连接的观察窗口不足；120 秒窗口中约 42 秒出现连接。**

随后独立 C++ 探针回复了三个频道响应，在原版客户端内验证实验频道文本由不存在变为 UTF-16 明文；实际画面到达 **Select Server**。这是频道响应解码的实证，不是游戏网关登录成功。服务器列表被防火墙权限提示遮挡，列表内容及选中行为尚未核验；账号登录、选频道后的游戏网关、建角、进城尚未验收，不能用本工程开发 HTTP API 的测试代替。

100US 仅只读参考源码，没有构建、启动、重启、预检、部署或数据库操作。115US 原始客户端、PVF、安装版工具均不写回。实测程序只在无活动非回环网卡的 Sandbox 内启动原版副本，全部地址替换为回环，账号字段使用明确无效的实验占位。

## 一、启动参数与来源

目标 launcher SHA-256：`40602e7835046342d5d97ed5b159775bafcd19e16ced0a6e9fc80bd0de303a4a`。

游戏链为 `0x41ec80 → 0x423220（参数构造）→ 0x455410 → CreateProcessA@0x455688`。另一 caller `0x41ef80` 使用 `LauncherUpdatorFileName`，是启动器自更新路径，不是 DFO 启动。

普通参数形状：

```text
"<InstallPath>\<ExecuteFileName>" <21 个字段，用 ? 连接>
```

| 下标 | 字段 | 本地实验来源 |
|---:|---|---|
| 0 | ApplicataionUniqueId（原拼写） | 原版配置为 9 |
| 1 | ChannelServerIp0_ + ServiceId | 替换为 127.0.0.1 |
| 2 | ChannelServerPort0_ + ServiceId | 探针动态分配端口 |
| 3 | UserId | LAB_NO_ACCOUNT，非官方账号 |
| 4 | UserPassword | LAB_INVALID_AUTH，非有效认证材料 |
| 5–9 | ScreenMode / SiteType / UserAge / UserSex / isUseMouseSecurity | 样本配置均为 0 |
| 10 | BuildInfo | 原版配置为 2 |
| 11–16 | 六个保留字段 | 原版 builder 固定填 0 |
| 17 | ServiceId | 人工选择配置下标 0，不是官方固定值 |
| 18–20 | ChannelingCode / VarArg1 / VarArg2 | 实验占位 0，不代表成功认证交接 |

`UseDX9` 为 `true` 时再附加 ` --graphics-api=dx9`。内部存在 `AddtionalParameter`（原拼写）分支，若该键存在便直接用其参数串；这不等于已经证明可从外部任意 CLI 开关设置它。

普通 builder 要求必要字段非空，且 `0 <= ServiceId < ChannelServerCount0`。实际原版 Launcher 的成功认证后启动命令未捕获；这里交付的是静态普通路径全字段结构，以及这组本地测试字段确实触发原生连接的实测证据。

- [机器可读参数结构](evidence/launcher-launch-schema.json)
- REA builder：`ev_4df4fe0e6f6b947f5434e97c3337c77ebf5fbb62754aeab2f152255420f36388`
- 原始 dossier、带解码标注的反编译与汇编：`build/115us-isolation/launcher-trace/`

## 二、下载失败卡在哪里

静态链：`0x437df7 → 0x435d30 → 0x4355b0 → 0x453b50 → 0x4538d0`。

**断网 Sandbox 内复现的失败路径已确认：**

1. 无参数启动原版 Launcher。
2. `InternetOpenUrlA@RVA 0x539e3` 的实际 URL 为 `http://download.dfoneople.com/Patch/version.ini`。
3. `RVA 0x539e6` 返回句柄为 NULL。
4. 显示 `File download failed! Retry?`，没有到达游戏 `CreateProcessA` 调用。

因此失败停在补丁配置 URL 的打开阶段，早于此路径中的 `HttpQueryInfoA` 和 `InternetReadFile`，不是 PVF 读取失败、游戏下载正文损坏，也不是游戏网关拒绝。断网环境刻意禁止外联；没有联网验证官方 URL 当前状态，也没有把 WinINet 错误猜成 HTTP 404。具体 `GetLastError` 未取得。

运行时观察使用 WOW64 硬件执行断点，ASLR 地址按实际 image base 解析，没有软件断点写入、指令补丁或替换 API 返回。目标可见 debugger，因此与前一轮无调试提示证据分别保留。

- [真实下载调用回执](evidence/launcher-runtime-download.jsonl)
- [静态下载链及来源](evidence/launcher-download-analysis.json)
- REA 下载函数：`ev_e145b07ff04651229c081d08a2d94f0b2d12a01d93c591cccb5327e77daac828`

## 三、地址来自哪里

原始 `version.ini` 为 4,680 字节，SHA-256 `bf65ffd3636415d12b8b3c20205728dcab9880163c8d1d5b6d72f7cdd41fff77`。按原版代码验证其 32 字节 payload SHA-256、4 字节 salt 和 DWORD 变换，得到 121 项配置；这不是把猜测明文当作配置。

确认字段包括 `ApplicataionUniqueId=9`、`BuildInfo=2`、`NewServerSelection=true`、三个 `ChannelServerIp0_0/1/2` 与对应端口 `7101`。完整非认证字段见 [只读配置回执](evidence/launcher-version-config.json)。这些公网地址只是归档内历史值，实测未连接它们。

`ServiceId` 不在该文件内。Launcher 的 Banner 导航处理匹配 `dfoglobal://`，通过 vtable `+0x3c` 调入 `0x412570`，将交接串以 `/` 拆分，字段 0/1/2 写入 `ServiceId / UserId / UserPassword`。这解释了频道地址选择下标的来源；没有读取真实账号或票据，也没有把内部字段名等同于明文密码。

`launcher_setting.ini` 仅为图形配置，不是本轮发现的频道地址来源。`DownloadIndexUrl` 是另一配置字段，不能与游戏网关地址混用。

## 四、首发实测：65 字节是三帧，不是一帧

长窗口下 Mode 9 / BuildInfo 2 两次被动探针分别约 41.9 秒、39.3 秒观察到首发。第二次通过 TCP owner 表确认客户端 socket PID 与本次启动的 DFO PID 相同。服务器发送字节数为 0。

| TCP 流偏移 | direction | ID | total length（LE32） | body |
|---:|---:|---:|---:|---|
| 0 | 0 | 11 | 43 | 32 字节，语义未定 |
| 43 | 0 | 9 | 11 | 空 |
| 54 | 0 | 1 | 11 | 空 |

头长 11：方向@0、ID@1、总长@2–5、保留字节@6–9、标记 `1`@10。本次 65 字节全部被三帧消耗，无剩余。两个捕获的首发 SHA-256 相同；不能据此推断 opaque body 是随机数、密码或某种特定 hash。

- [PID 归属与合成测试原始字节](evidence/launcher-stage-wire.jsonl)
- [结构化三帧分析](evidence/native115-initial-frames.json)
- [短窗口与长窗口对照](evidence/launcher-stage-native9.jsonl)
- [旧版源码只读比较](evidence/native-reference-framing.json)

## 五、C++ 频道响应实验

新增独立 `channel_wire.hpp`：增量解析 11 字节头，处理拆包/粘包并拒绝超长和残片；候选响应为 11→12、9→10、1→3。后两种采用零填充、AES-128 ECB、zlib 包装；临时 key 由本次实验 CSPRNG 生成，不读生产 key。该前导状态不是账号认证。

实验频道文本来自本版 PVF `etc/channel_info.etc` 第一块 server 1 / channel 1，保留 type 2、area `[elven_guard]` 和 11 个数值，显示名明确替换为 `Local115 Lab`。没有照搬 100US 行尾的空字符串，没有修改 PVF。只核对第一块 38 行，不能泛化其他所有块。

- [PVF 结构与候选来源](evidence/pvf-channel-source.json)
- [隔离候选频道文本](evidence/channel-lab-script.txt)
- [C++ 源码](src/channel_wire.hpp) · [C++ 测试](tests/channel_wire_selftest.cpp)
- [22 项回归](evidence/launcher-stage-all-tests.txt)：另包含 66 个 split 位置、AES NIST 向量、Python cryptography/zlib 独立 oracle。

### 原版客户端响应验证

两次原版客户端运行分别以 PID 4832、8376 连接；接收端均核验 TCP owner 与所启动 PID 一致。每次收 65 字节、发 331 字节：

| 请求 ID / 总字节 | 回复 ID / 总字节 | 结果 |
|---|---|---|
| 11 / 43 | 12 / 47 | 发送本次随机 key 前导，不是账号鉴权 |
| 9 / 11 | 10 / 182 | 发送实验频道脚本文本 |
| 1 / 11 | 3 / 102 | 发送仅含实验回环端点的候选目录 |

在第二次运行中，仅对该离线子进程私有页检索精确实验标记 `Local115 Lab`，不保存其他字符串或内存内容。发包前 ASCII/UTF-16 均为 0；发包后 ASCII 为 0、UTF-16 为 **2**。标记不在启动参数中，结合回包内容构成客户端解密、解压并转换实验文本的强证据。检索是有限覆盖，未命中不代表整个进程不存在。

该次记录的读取覆盖是 `536932352` 字节（约 512 MiB），旧实现按块允许末块超出目标上限 60 KiB；交付源码已修为严格剩余预算截断。此修正和 `--describe-template` 默认值 9/2 经重新编译及 22 项回归，但没有将新二进制冒充为上述实机运行版本。实际执行的各代探针保留在隔离目录并单列 hash。

第二次 desktop-DC 截图可见 **Select Server / Select your server**，Windows 安全中心提示遮住服务器列表。没有点击“允许”或“取消”，没有改变宿主或 guest 防火墙设置；后续 UI 验证需操作者在隔离测试重启时手动点“取消”。第一次 HWND-DC 截图为全黑，仅说明该截图方式没有获得可用画面，不能解释成客户端黑屏。

游戏端点在 20 秒后续观察内没有收到连接。当前只能确认频道文本传输和解码，**尚未确认候选目录完整兼容、选择频道、游戏网关握手或账号认证**。

- [两次真实频道交互](evidence/launcher-stage-channel.jsonl)
- [分级验证结论](evidence/channel-handshake-validation.json)
- [Select Server 实际截图，含权限提示遮挡](evidence/channel-handshake-desktop.png)
- [各代探针指纹](evidence/launcher-stage-probe-inventory.json)

## 六、收尾与下一门槛

- 本轮 Sandbox `72320263-92f9-4138-a9d3-05b96e2001e2` 已按 ID 停止并从列表消失；原始回执、截图和探针留存，不清理用户文件。[关闭回执](evidence/launcher-stage-sandbox-closed.json)
- 六个原始文件再次核对 SHA-256 全部不变；只读参考的八个 100US 源码文件也不变。没有运行 100US 组件、碰配置或数据库。
- 115US 开发核心仍是原 PID 26960 和原 SHA-256，没有重启或换包；`/v1/native` 继续返回 501，不伪报原生适配完成。[最终核验](evidence/launcher-stage-final-audit.json)
- 下一步先在同样断网条件下手动取消权限提示，确认实验服务器目录显示并选择实验频道，记录到游戏回环端点的实际连接。只有获得这一跳的证据后，才能验证游戏网关的 server-first 候选及后续登录包。不能把 100US 的游戏握手直接当作 115US 已成立的协议。

## 复验入口

```powershell
python tools\read_launcher115_config.py
python tools\trace_launcher115.py --literal 0x48e118 --literal 0x48e438
.\build\Release\dfo115_firstflight.exe --describe-template
python -m unittest discover -s tests -v
.\New-115US-NativeSandboxConfig.ps1 -WireProbe
.\New-115US-NativeSandboxConfig.ps1 -ChannelProbe
```

最后两个命令只生成新的断网 Sandbox 配置，不自动执行；实际运行使用已验证的 [Microsoft Sandbox CLI](https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-cli)。不要将 probe 切到宿主客户端或公网。

## 续测：灰色入口、网络文本行与游戏第二跳

新的断网实例为 `56c63400-7dd0-4a15-b88c-cfa501b4df81`。初次观察权限提示没有遮挡，不曾自动处理任何安全权限。旧版 ServerKey 的映射来自 `internal/channelrefresh/server_test.go:46–48`：`first` 是枚举键，不是任意显示名。改为 `first` 后显示 Cain，但服务器行仍灰色；用户手动点击也确认无反应。

| PID | ServerKey | type | 游戏回环地址 | 行尾空字符串 | 实测 |
|---:|---|---:|---|---|---|
| 8032 | first | 2 | 127.0.0.1 | 无 | Cain 灰色；无第二跳 |
| 8132 | first | 2 | 127.0.0.2 | 无 | Cain 灰色；无第二跳 |
| 6712 | first | 22 | 127.0.0.2 | 无 | Cain 灰色；用户手动点击也无反应 |
| 5332 | first | 22 | 127.0.0.2 | 有 | Cain 可选高亮；游戏端口收到同 PID 连接 |

最后两组使用同一个 `dfo115_typeflight.exe`，仅网络脚本文本行末增加一个空字符串 token。成功行如下：

```text
1 `Local115 Lab` 22 `[elven_guard]` 10 0 0 0 0 0 0 0 0 0 0 ``
```

该修正不是修改原 PVF，也不是已证明 type22 是唯一有效类型；`type2 + 行尾空字符串` 等其他组合尚未验证。精确客户端解析函数仍未定位。之前“PVF 没有该 token，所以网络文本也省略”的假设已被此次单变量实测否定。

PID 5332 的游戏连接归属已验证；被动观察 1 秒无客户端首发，服务端发送 0 字节。这个结果支持继续测试 server-first 候选，不能独自证明游戏协议兼容。客户端由探针保存截图后终止，不是自行崩溃。

- [四组对照及用户反馈](evidence/native-channel-route-matrix.json)
- [成功路由原始回执](evidence/native-preview-type22-tail-ip2.jsonl)
- [Cain 可选高亮截图](evidence/native-preview-type22-tail-ip2.png)
- [成功网络文本 fixture](evidence/channel-lab-script-type22-tail.txt)

复现该路由的配置生成入口为 `New-115US-NativeSandboxConfig.ps1 -ChannelRoute`；`-GamePreface` 则启用独立的游戏前导候选实验。均只生成断网配置，不自动启动，且显式记录脚本/EXE 指纹。预览最多等待 600 秒，或收到该实例证据目录内的 `finish-preview.flag` 后结束；不操作安全权限提示，不发送登录成功 ACK。

### 游戏前导与 CMD 1554

新增 `src/game_preface.hpp` 和 `src/game_request.hpp`，未链接到活动开发核心。前导候选先从 100US 只读源码恢复：16 字节服务器头、ChannelInfo protobuf、XOR/ROL2 变换、自定义 CRC 折叠；每个连接用 BCryptGenRandom 新生成 1024 字节实验材料，不读取或保存生产 key。客户端请求使用独立的 13 字节头；只对 kind1 / ID1554 实现 XTEA BE 单槽解密及校验，其他 ID 明确 unsupported。

**原版 2.38.8.22 实测 PID 5504：**

- 游戏连接 TCP owner 与本次 DFO PID 相同。
- C++ 先发 1067 字节 NOTI1 前导。
- 客户端返回一帧 **45 字节 CMD1554**，sequence 0，32 字节密文 body。
- 解密后的 `header[11:13] + padded plaintext` 校验值与头内校验值同为 **183**。
- 明文以 LE32 长度 14 和 `LAB_NO_ACCOUNT` 开头，与本次无效实验账号参数对应；其余尾部未猜测业务语义。
- 没有发送 1554 ACK，没有宣告身份通过，也未处理游戏 CMD1 登录。

因此，旧版来源的前导及这一种请求的 framing/cipher/checksum 已获得本版运行时支持，但不能扩大成所有 opcode、完整账号鉴权或角色协议都兼容。

- [首轮游戏前导原始回执](evidence/native-game-preface-run1.jsonl)
- [前导 C++ 固定向量](evidence/game-preface-selftest.json)
- [请求 C++ 拆包和反例自测](evidence/game-request-selftest.json)
- [独立 Python XTEA/CRC oracle](evidence/game-request-oracle.txt)

离线最后一轮共 29 项测试通过；另有 C++ 自测内的 30 种请求拆分位置、粘包/截断/非法长度等断言。须保留一个独立问题：此前一次全量回归中，原有 HTTP 大请求拒绝用例遇到 WinError10054（期待413），原样记录在 `evidence/native-preview-tests-http-reset.txt`；其后 27 项及最终 29 项重跑通过。未修改该测试来接受 reset，也未据重跑宣称已修复这个间歇问题；活动开发核心未更换。

### 独立随机材料复测与本轮收尾

PID7676 使用新的随机材料再次测试，操作者手动点击金色 Cain 的 Connect to Server 后，收到相同长度的 CMD1554 并解码、校验通过。两轮前导 SHA-256 不同、请求密文不同，明文相同；校验字节均为183。随机seed未保存。这个复测排除了复用固定测试密文的情况，但不能用它宣布1554之后的业务状态机完成。

- [两轮游戏握手分级验证](evidence/native-game-handshake-verification.json)
- [第二轮完整原始回执](evidence/native-game-preface-run2.jsonl)
- [第二轮金色可选 Cain](evidence/native-game-preface-repeat-ready.png)
- [最终29项回归](evidence/native-preview-tests-final.txt)
- [本轮原始文件/活动核心核验](evidence/native-preview-final-audit.json)
- [本轮沙箱关闭回执](evidence/native-preview-sandbox-closed.json)
- [新生成但未启动的游戏前导复现配置](evidence/native-game-preface-repro-config.json)

六次原版客户端运行均在本轮断网 Sandbox 中，退出由探针按边界收尾，不作为客户端崩溃证据。本轮 Sandbox 已按精确ID停止，列表确认无遗留。原始客户端六个关键文件hash未变，115US开发核心二进制也仍为原hash。

**最终活体核验发现状态漂移：** 原登记PID26960已不在运行，11580连接被拒绝；前一轮的“活动核心在线、native返回501”不能作为当前事实。本轮没有停止或重启该活动核心，退出原因未确定，也没有擅自重启。29项隔离回归使用的是临时数据库和动态端口，不能替代活动实例在线证明；其中native未实现状态仍按501验过。

下一验收门槛为：1554业务语义及响应、CMD1登录解码与本地账号验证；不能把“客户端发送了用户名”当作账号鉴权。

## 2026-12-09 续记：C++ 本地认证、持久化建角与首次可见进城

本节覆盖上文“1554之后业务尚未实现”的旧边界；不把本节最小场景验收扩大为完整游戏服。

### 实测结果

| 环节 | 当前证据 |
|---|---|
| 1554业务响应 | 原版PID7984收到XTEA加密的4B预检查成功响应后，发送85B CMD1；CAST5解密与自定义checksum一致。预检查不是账号认证。 |
| 真正本地认证 | CMD1前两个长度前缀字段分别是账号和密码。C++调用独立SQLite库的PBKDF2-HMAC-SHA256、随机盐、600000次验证；PID7600及后续正确密码通过，PID3360错误密码不回ACK1并断开。不存在100US旧默认处理器那种无条件成功。未知账号另有离线测试，未冒称原客户端实测。 |
| 名单/建角 | CMD8 `ffff020000000000`触发NOTI2名单。PID7272的CMD684查名和CMD5创建普通男鬼剑LabSlayer9通过；account1/character1/Lv1真实入库。只支持这一已观测普通男鬼剑配置，不是所有职业/活动角色。 |
| 重登和选角 | 新进程PID8128重新认证后从同一独立库读出1个角色，收到CMD4槽位0。场景actor采用非零1，不能误用槽位0。 |
| 可见进城 | 一次性预编码并依次发送ACK4、NOTI2 mode0、NOTI24。原版客户端显示艾尔文防线场景及角色。操作者原话：“可以走动，但通知关不掉”。 |
| 未完成 | Recommended Content Guide无法关闭；服务端移动同步和坐标持久化未实现；完整属性、装备/背包、技能、任务、教程、副本及多人状态不在本轮验收内。 |

**第一次“闪退”的定位：** PID4076 CMD5校验正确，但请求options第9字节为1，被当时过严的全零实验门禁拒绝，异常展开了带KILL_ON_JOB_CLOSE的自有客户端作业。SQLite确认当时角色数0。因此不是已证实的原客户端崩溃。按实际12B选项`000000000000ff0001000000`修正后，PID7272成功入库。现在实验异常进入明确的失败回执，正常300秒截止也记录主动结束与退出码125，不混作崩溃。

**“没有返回角色列表”的定位：** 创建响应和单行名单之后，客户端已经自动发送CMD4，原实验端当时尚未回选角/入城初始化，所以仍停留命名UI。下一轮补齐三包后进入城镇；这不是重复创建或丢档。

### 当前115 PVF入口依据

不是盲用100US的世界ID。直接只读核验当前115原包：
- `list/town.lst`：38 -> `Town/new_Elvengard.twn`。
- `town/new_elvengard.twn`：area0 -> `Cataclysm/Town/Elvengard/new_Elvengard.map`，最低Lv1；区域定义出现gate坐标561/234。
- 对应map的virtual movable area包含该坐标。作为显式本地测试出生点，不称为官方新手剧情入口。
- 三份条目SHA、矩形检查及参数见[入口证据](evidence/native-entry-scenario-verification.json)。本次才确认可见场景；此前旧2.38.2.34文档仅用于候选布局，未用V224的127B角色前缀替代2.38的160B前缀。

### C++实现与边界

- `src/native_login_wire.hpp`：受限opcode的服务端16B帧与客户端13B帧，XTEA-BE/LE、CAST5、custom RC6、AES、Skipjack、DFO Noekeon、Multi2、XOR32。XOR32按4B对齐。
- `src/native_auth.hpp`：精确长度前缀身份/密码解析、precheck身份绑定、阶段/序号门禁、异常路径擦除。CMD1剩余metadata仅有界保留，语义尚未完整恢复；不假装设备绑定已实现。
- `src/store.cpp/.hpp`：复用真实账号验证和角色SQLite持久化，新增跨账号全局姓名占用查询。不修改现有数据库schema，不导入100US库。
- `src/native_character_layout.hpp`：2.38名单、查名/创建解析和ACK5，普通男鬼剑Lv1限定；非空名单的实际采用范围仍是一名角色。
- `src/native_entry_layout.hpp`：240B ACK4、307+name字节mode0、19B城镇通知。未知字段仍是显式实验默认值，不是完整角色状态。
- `src/firstflight.cpp`：只允许断网Windows Sandbox，验证自有原客户端PID/loopback连接，独立实验库，单连接限时300秒。schema-only不能进入认证后业务；序号重复/跳跃fail-closed。支持`--guest-native-login`、`--guest-native-auth`、`--guest-native-auth-bad`、`--guest-native-auth-missing`、`--guest-native-entry`。
- 算法来源/许可和原生向量见`third_party/`与`tests/fixtures/`。CAST5有RFC向量/百万轮与独立OpenSSL oracle；其他新增codec有上游留存向量和独立Python算术oracle。离线总计**45项测试通过**，wire组合1270组长度roundtrip及损坏checksum拒绝通过。

### 复现与当前运行状态

原生实验端不是`dfo115us.exe`的HTTP `/v1/native`实现。不要把HTTP开发API和原版游戏协议混为一谈，也不要用正式/官方凭据测试。

```powershell
# 仅生成一个新的、断网、只读映射原包的实验配置；使用新的独立本地测试库。
$m = .\New-115US-NativeSandboxConfig.ps1 -NativeEntry
wsb start --id $m.sandbox_id --config (Get-Content -LiteralPath $m.config -Raw) --raw
wsb connect --id $m.sandbox_id --raw
# 原版客户端由操作者连接Cain，普通男鬼剑建角后可触发最小入城链。
# 每轮游戏连接最多300秒，probe结束自有客户端；不会提供持续游玩服务。
```

`-NativeAuth Good/Bad/Missing`分别提供本地测试账号的正例、错密码、未知账号模式；这些是公开实验fixture，不是生产账号管理入口。`-NativeLogin`只采集原始无效测试身份的CMD1 schema，不认证。

本轮精确Sandbox已在限时会话结束后关闭，账号/角色库和全部证据保留在`build/115us-isolation/firstflight-a7bee818-2057-40ef-9711-15d022bdf288/guest-evidence/`，没有删掉LabSlayer9。最后检查HTTP开发核心不在线、11580无监听，二进制仍是原SHA；未擅自启动它。当前构建的原生探针SHA与已实测r5相同。100US只读对照源码/文档，未启动、构建、部署、读取配置/数据库或写入。六个原客户端关键文件SHA未变。

### 交付证据

- [本地认证/建角/进城分级验收](evidence/native-login-verification.json)
- [完整原生业务日志](evidence/native-login-final-journal.jsonl) / [客户端与退出回执](evidence/native-login-final-receipt.jsonl)
- [实测可见城镇画面](evidence/native-entry-r5-visible-town.png)
- [45项回归](evidence/native-login-tests-final.txt)
- [原客户端指纹复核](evidence/native-login-original-hash-audit.json)
- [最终运行状态与构建配对](evidence/native-login-runtime-final.json) / [沙箱关闭核验](evidence/native-login-sandbox-after.json)

历史case回执顶层`account_authenticated:false`属于channel-directory阶段；实际账号结果在嵌套`game_endpoint`和`native-login`日志中。不可只摘顶层字段判断游戏认证失败。

下一工程门槛：先定位通知关闭相关的115原始请求及响应、补齐必要入城状态，再做真正的服务器移动同步/坐标保存和常驻native gateway。旧代码CMD143的教程状态处理只提供候选线索，现有115日志里的143/623等未解码请求不能直接证明弹窗根因。

已另生成且未启动[最新原生进城复现配置](evidence/native-entry-repro-config.json)，确认Networking禁用、guest mode及入口参数SHA配对。当前已验收构建与r5实际运行文件同SHA。


## 新续记：指南验收、CMD2377 持久化与序章边界

### 指南与坐标

用户于本轮确认 Recommended Content Guide 关闭后不再重弹。此前失败不是关闭按钮失效，而是选项管理器未收到 NOTI2826，setter 被 ready 门限挡住，option198 仍为0，周期检查重新打开。现在按原版默认3648字节账户选项布局初始化，客户端自行设198；不强制隐藏或修改客户端。

迁移前 SQLite 在线 backup 已保留 LabSlayer9、账户凭证与 town38/area0 `(1094,234)`（revision10）。此前 CMD35 移动保存及新服务/客户端重登恢复已验证；本轮客户端进城再次回报相同坐标，revision11，未移动角色位置。只验证单客户端，不等于完整移动同步体系。

### CMD2377 接入范围

- `combat.hpp` 接入 slot11，key offset262，8字节块/填充；native wire 离线测试扩展到16个ID、2032次往返。
- account/group1 严格单项198、值0/1支持；其他选项/组不写库、不伪造成功ACK。
- Store显式迁移schema3，账户选项外键绑定认证账户，同值保存幂等；HTTP fresh仍schema1。迁移失败回滚。
- 持久事务返回后发送19字节ACK2377，非通用`{1,0}`。198路径忽略的头/尾字段规范化0，不泛化为其他选项结果码。
- 选角时读取账户持久选项，稀疏回灌NOTI2826（顺序ACK4→2826→NOTI2→NOTI24）。未保存账户仍发原版默认值，不预写198=1。
- C++ `/W4 /WX` 编译及65项离线回归通过。真实沙箱 schema2→3 后 accounts/characters/native_positions/native_tutorials 逐行相同，integrity_check=ok。

本轮r12 PID9044，客户端PID6692已由用户手动进城。只读RPM确认ready=1、current option198=1/base=0且Guide窗口已关闭；此时尚无CMD2377，正在定位原版正常flush触发点。**当前不能将代码接入与SQLite迁移宣称为实包保存/ACK/重登完成。**

### 序章为何跳过

`native_service.cpp` 固定PVF校验过的实验Scenario38/0，`NativeSession::select` 对新角色直接选择该town spawn并发送进城包。当前没有序章副本/任务状态机；ACK4中的任务条目和tutorial列表仍是最小占位。此行为来自实验服务的直接进城路线，不是原客户端完整新手流程。没有把序章完成写库，不能把CMD143 UI教程标记当作序章任务完成。

本轮保留现有LabSlayer9及坐标，不倒回序章，不通过清库重建掩盖。以后序章要用独立新角色/测试库验证原版birth与dungeon流程，不能拿现有验收角色重置。

### 操作与边界

用户要求自行控制电脑后，停止所有鼠标/键盘/切窗输入。只后台构建、DB核验、协议日志及只读RPM；游戏操作逐步交用户。原始EXE/PVF不写回，100US不修改、不重启。后台常驻服务仍限断网Sandbox loopback，不是宿主部署。


## 最终续记：CMD2377 整批保存、原生 ACK 与服务/客户端双重重启验收（12:51 SGT）

本节覆盖上文r12“尚无2377”及单198范围的中间结论。

1. **时序根因**：NOTI2826令options+c=1，指南可以关闭；但保存wrapper仍受options+36抑制。原版NOTI124 handler1453f1ea0经1453f38ff→1404726e0清除+36。同连接补发124后，RPM实证+36从1→0。resident服务现在在有效进城batch后立即显式调用complete_entry；复用NativeSession仍保留显式API用于单测。
2. **不能只保存198**：r12/r13真实CMD2377在Combat解密、校验通过后是普通account/group1的19/20/21项稀疏批次，不是固定单项。原先窄处理器明确未写库/未ACK，正是跨重启仍出现指南的持久化缺口。用户截图及反馈记录为失败证据，不与同会话关闭验收混淆。Settings没有改动时Save灰色，不能把“不改设置点击Save”作为可靠操作。
3. **schema4批量事务**：支持0..285普通u16索引，拒绝特殊263及重复/越界，198只接受bool。整批校验→原子提交→逐项ACK，未出现的既存项保留，同值不增revision。schema3的198迁入通用表并维持旧镜像一致；迁移失败、第二项写失败均在临时库验证完整回滚。配置不用于授予游戏权限或修改角色状态。
4. **真实保存与ACK消费**：r14服务PID3904、原版客户端8340首次请求19项（含198=1），随后230=1，共20项落库。ACK采用13+6N布局，成功位及scope/group/valid/count按原版读取链编码。RPM raw-account与current198均为1，说明客户端已消费，不仅是socket发送。记录见`evidence/native-options2377-r14-first-save.json`。
5. **双重重启**：用户正常退出客户端后，服务也正常停止；相同r14二进制以新PID5720启动，客户端以新PID4304启动。日志`account_option198_loaded present=true,value=1`；NOTI2826稀疏回灌全部20项；RPM Guide3576 count=0。用户进城观察后回答“正常了”，本次跨重启视觉验收通过。
6. **角色保全**：LabSlayer9仍为role1/account1/level1，town38/area0 `(1094,234)`；每次进入客户端回报相同坐标，当前revision14。账户凭证与迁移前逐行一致，完整性ok、foreign_key_check为空。旧稳定快照先备份，再以SQLite在线backup生成新的稳定副本，未覆盖运行中的数据库。

最终稳定数据库`runtime/native/native-lab.sqlite` SHA256：
`401066be341e5ca83c50eaecf16a254d5c65446e1a78551a1917e09c154048cc`。
服务SHA256：`a43900c33e9a9e647c2fff4acbf3f902d8df7a63f1704777f743efcbce74faea`。
详细备份路径、源码指纹、进程证据、支持边界统一在`evidence/native-options2377-verification.json`。

C++ `/W4 /WX`构建通过；69项离线回归通过，含批量ACK、稀疏回灌、事务失败、跨账号隔离、同值幂等、ACK发送失败后重新读取以及坐标保全。离线回归与本轮上述实机证据分开存档。

未完成范围不变：字符选项/其他CMD2377组（如scope0/group18）、263特殊语义、序章副本/任务状态机、多人移动与战斗系统。不能因为本轮指南持久化通过就声称完整可玩。序章仍是实验直接进城，未重置现有角色，未伪造序章完成。100US没有本轮写入或重启；原版客户端/PVF未修改。当前服务留在断网Sandbox中运行；helper测试客户端仍有600秒单轮时限。


## R15 续记：基础属性、空背包与初始技能视觉验收

原版客户端用户截图与只读进程状态交叉确认：HP **1310/1310**、MP **1179/1179**，血蓝球均100%；力量/体力101、智力/精神98。不是强填UI：服务按本版剑士PVF写入基础520/480及核心101.5/98.5，原版客户端按自己的计算链生成最终最大值。原始包HP5200/MP4800及只读基础/最终数值均留证。

入口新增NOTI2 mode1属性、NOTI13普通背包、NOTI19原生protobuf技能；顺序ACK4→2826→2(mode0)→2(mode1)→13→19→24→124。用户已验空背包窗口及初始技能显示。schema5真实库存表由C++按归属读写，迁移保留原六张表；目前不自动发放出生装备。

**不等于全部菜单已修复。** 物品显示/移动/穿戴/使用、技能学习/快捷栏修改/施放、战斗、任务/副本和社交等均独立待验。当前基础仅支持已核实的Lv1普通男鬼剑数据。草莓template1000已由C++ Store真实入库，新客户端4796在Use页slot65显示，用户截图通过；装备10400仍仅静态候选，未投放。二者均不冒充官方奖励。R14稳定快照未被未验收物品覆盖。

证据：[基础实测](evidence/native-basic-verification.json) · [功能验收矩阵](evidence/native-basic-feature-matrix.json) · [81项回归](evidence/native-basic-tests.txt) · [属性来源](evidence/native-stats115-reference.md)。输入完全由用户操作，服务仍在断网Sandbox，100US未改动。


R15库存展示检查点见`evidence/native-basic-r15-checkpoint.json`，新增独立备份，不覆盖R14稳定快照。用户进一步确认草莓悬停“有说明”；具体本地化字段未逐项验图，使用/移动仍待接通。一次HTTP畸形请求回归出现WinError10054，失败日志独立保留；未改代码的全量重跑81项通过，未将失败记录删除。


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
