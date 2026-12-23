# 2.38.8.22 原版启动与首包隔离实测

> 后续实测已推进：原始配置确定模式 9 / BuildInfo 2，约 42 秒出现原生回环连接；早期短窗口阴性不能当作不存在本地入口。见 [2026-12-09 启动链与三帧首发报告](LAUNCHER-NATIVE-20261209.md)。本文件保留当时的短窗口证据。

## 100US 启动链：只读对照

当前参考提交为 `1b899a972e788747cdf3adba83ae58279237f940`。`tools/us100_client.py` 从 `ready.json` 读取实际监听地址：模式 3 先去频道目录，模式 13 取游戏网关地址。两条路径均使用旧版客户端的完整参数串，工程也有定制组件。旧代码只作为比较资料，未运行、复制其定制组件或改动 100US。

115US 的 `CONFIG_CHANNEL_SELECT_SERVER` 是客户端保存的整数选择项，不是可配置的 IP 地址。对官方 `NeopleLauncher.exe` 的 REA/Ghidra 静态证据确认了三个边界：

| 证据 | 结论 |
|---|---|
| `ev_37b7d90378d607ae16f4470a1365b6296b3de7c013315baea6a54b9ea75efd54` | `0x421420` 引用 `DFO.exe` 和 `Script.pvf`；不能据此确定启动入口 |
| `ev_048f8d185455c0d248715893197c2790a1fcec43ac0b5f399cfcd03542b5cdd0` | `0x455410` 组装运行时命令缓冲区，调用 `CreateProcessA`；未确认完整的游戏参数或可用本地地址 |
| `ev_437ac88d5b5fc89273c0d0851f18ff524429370d625a8a0ba8e8786c4c1bb9a8` | `0x430a20` 的 `ShellExecuteA` 邻近本地文件生成与批处理逻辑；不是已验证的本地网关入口 |

原始 REA 记录保存在 `build/115us-isolation/rea-launcher-*.json`。

## 原版启动实测：没有连接到探针

Windows Sandbox 设为断网，原始数据和探针二进制只读映射；只有专用证据目录可写。探针在启动前还检查不存在有单播地址的活动非回环网卡。原版程序根文件在沙箱内复制，资源链接到只读目录；没有提供账号或实际认证字段、没有改原文件、没有改系统网络设置。配置语义参考 [Microsoft Learn](https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-configure-using-wsb-file)。

| 用例 | 次数 | 结果 |
|---|---:|---|
| `DFO.exe` 无参数 | 2 | 启动并观察到 Dungeon Fighter Online 标题，探针未接到连接 |
| 仅提供模式 3、回环地址与端口 | 2 | 启动，探针未接到连接 |
| 仅提供模式 13、回环地址与端口 | 2 | 启动，探针未接到连接；较长一次返回码 1，原因未证实 |
| `NeopleLauncher.exe` 无参数 | 1 | 断网环境提示 `File download failed! Retry?`；探针未接到连接 |

DFO 两轮观察上限分别为 8 秒和 15 秒。仅地址的测试故意不提供完整启动字段，不能据此断言这版删除了模式 3 或 13。断网导致的下载提示不等于游戏网关拒绝。没有回环 TCP 连接，就没有原生首包、握手或业务阶段证据。

## C++ 探针与验收门

新增 `dfo115_firstflight.exe`，仅绑定 IPv4 回环，不发送响应；区分未连接、连接后静默、对端关闭和收到数据。最多读取 128 字节并记录长度与 SHA-256，不保存正文。四项合成探针测试与原开发网关五项回归通过；原生入口保持 501。本轮专用 Sandbox 已关闭。

- [实际启动回执](evidence/native-guest-detail.jsonl) · [首轮回执](evidence/native-guest-baseline.jsonl)
- [探针合成回归](evidence/native-firstflight-synthetic-tests.txt) · [网关回归](evidence/native-stage-service-tests.txt) · [收尾校验](evidence/native-stage-post-check.json)
- `./New-115US-NativeSandboxConfig.ps1 -Detailed` 生成断网测试配置和独立回执路径，不启动客户端。

下一步需要该构建可指向本地地址的官方或授权测试启动配置。先确认实际连接和首包，再验握手、登录、选频道、建角和进城，不填猜测的包格式或状态码。
