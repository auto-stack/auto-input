# Windows 选区快查消费契约（PLAN-028 SD-02）

本文定义 AutoInput 在 Windows 上的只读选区快查消费边界。服务端接口、词典资源、出处字段和共享面板组件由 AutoLookup（`quick-lookup.fpack/1`，PLAN-001 发布件）所有；系统发现、按需启动、对端身份核验、授权策略与面板窗口生命周期由 AutoOS PLAN-087 拥有并记录在 AutoOS `docs/specs/communication/quick-lookup-featurepack.md`。本规范不重复定义服务内部 Schema，只约束本仓消费端行为。

## 1. 入口与快捷键

- 显式直达快捷键为 **`Ctrl+Shift+L`**（`0x4C`，`Ctrl+Shift` 按下且无 `Alt`/`Win`），经 TSF `PreserveKey`（GUID `{b7c3e91a-6f2d-4a85-9e41-3d8c5a70f2b6}`）与 `OnPreservedKey` / `OnTestKeyDown` / `OnKeyDown` 三路一致处理。`!repeat` 且 200ms 突发窗口内重复触发按输入法服务实例去重（不区分编辑上下文，至多一次启动交接）。
- 与既有键位无冲突：F1 语音、F2 分词、F3 表情、F4 AI 助手、F5 符号、`Ctrl+Shift+F1/F2/F4/F5`、`Ctrl+Shift+Insert` 及 AI 面板内 `Ctrl+L` 均保持原归属。
- 选区快查与 F4 普通问答（PLAN-026）、知识库/网页/AI 来源解释（PLAN-028 T-04，尚未接入）相互独立；本契约不授予快查路径任何云端问答权限。
- 共享面板仅使用 `en-zh` 和 `zh-reference`。AutoLookup 的 [知识库协议](../../../../auto-lookup/docs/specs/quick-lookup-knowledge.md) 另行协商。输入法不能把词典权限当作知识库授权，也不借用 AutoLookup 主窗凭据。

## 2. 只读选区与受限目标规则

- 显式直达只读取当前激活编辑上下文的**最小选区**（TSF 只读 `TF_ES_READ` 锁内文本切片，最多 4 个 512 码元块；无 TSF 文本流时回退 classic `EM_GETSEL` 选区片段）。离开宿主进程的只有选区切片，不递送选区外文本、文件路径或跨应用历史。classic 回退因 `EM_GETSEL` 没有区间读取接口，用 `WM_GETTEXT` 把控件文本读入本进程内存（上限 4 MiB）后本地切片。
- 密码（`ES_PASSWORD` 或 `TS_ATTR_PASSWORD`）、受限/受保护目标、IME 组合进行中的预编辑上下文、非激活文档一律拒绝，零正文读取、零 broker 调用、零面板意图。
- 空或全空白选区（与 `lookup_contract.h` 同一显式 Unicode 空白码位表）本地拒绝，零正文递送。
- UTF-16 转 UTF-8 严格转换（未配对代理项拒绝），正文超过 **512 UTF-8 字节**本地拒绝（`kTooLarge`），不截断冒充。
- 快捷键处理**不改动正文、不开始预编辑组合、不写入学习/个人词频**。`lookup` 后原文与选区保留在调用方。

## 3. 启动桥、发现与凭据边界

- 启动桥 `windows/engine/lookup_bridge.{h,cpp}` 在后台线程调用 `ql-broker.exe open --caller auto-input --stdin --origin-hwnd <hwnd> --install <install.json> --t0-ms <epoch_ms>`，通过匿名管道写入 UTF-8 正文并关闭写端 EOF。
- **查询正文绝不出现在进程命令行、环境变量、注册表值或日志中**；broker 消费 stdin 后立即退出，桥 worker 随后退出。stdout/stderr 重定向到 NUL，创建标志 `CREATE_NO_WINDOW`。
- `caller` 固定为本产品字面量 `"auto-input"`，凭据完全由 broker 按安装 `fp-policy.json` 中该 principal 的 `lookup` 权限实时读取；输入法不读取、不缓存 `cred`。
- 发现顺序（`ResolveLookupBridgeConfig`）：环境变量 `QL_BROKER_EXE` / `QL_LOOKUP_INSTALL` → HKCU `Software\AutoOS\QuickLookup` 的 `BrokerPath` / `InstallJson` → 缺省 `%APPDATA%\auto-lookup\install.json` 与同目录 `bin\ql-broker.exe`。因此桌面与宿主进程无 `QL_*` 环境变量时仍可独立发现并启动。
- 对端身份核验（映像路径、SHA-256、数据摘要、单实例回环监听、`/api/health` 接口版本）在 broker 内**先于任何正文递送**完成；核验失败时正文未到达任何服务进程，调用方选区原样保留。
- broker 与面板宿主（`ql-broker panel-host`）独立于 AutoOS 桌面运行；关闭面板时由 broker 在原窗口仍有效且面板持有前台的前提下把焦点交还原顶层 `origin_hwnd`，不抢占用户已切换的新前台窗口。

## 4. 验证证据

原生契约与桥接边界用例：`autoime_fixture.exe lookup_bridge lookup_selection lookup_contract lookup_stale sensitive_unready stale_focus tsf_segment_commit shortcuts`。
真实宿主（WinForms `TextBox` + `ES_PASSWORD` 控件、Notepad）暂存 TSF 走查：`windows/ime/tests/run-quick-lookup.ps1`（`Prepare` → `WinFormsA` / `WinFormsB` / `NotepadA` / `NotepadB` → `Cleanup`）。所有工具与测试桥接编译只发生在 `Prepare`（MSVC `cl` 预编译测试线程钩子 `ql_tsftest_hook.cpp` 为 `ql_tsftest_hook.dll`、`csc` 预编译 `QuickLookupHostProbe.exe`）；四个用例阶段只运行预编译探针并在运行前后核对探针/钩子 SHA-256 不变，每阶段 `NATIVE_CASE` 与 `NATIVE_TOTAL`（含用例内 Notepad 启停、选区准备、断言与清理）≤10s。Notepad 用例不带 `QL_*` 环境变量，验证 `HKCU Software\AutoOS\QuickLookup` 发现与真实共享面板/服务生命周期。密码用每次随机 canary 断言不出现在 IME/服务日志且零交接；Escape 走面板真实 widget MCP `autoui_keyboard` 并核对新写入 `last-focus.json` 焦点返还。当会话存在外部 `WH_KEYBOARD_LL` 过滤吞掉 `SendInput` 注入键时，探针使用微软官方 `ITfKeystrokeMgr` 模拟接口在真实焦点 `ITfContext` 上触发（Notepad 经仅挂其 TIP 线程且立即卸载的预编译钩子进入），外部输入过滤环境债见 AutoOS `OS-087-PHYSICAL-KEY-INJECTION-FILTER`。证据汇总随 AutoOS `docs/plans/evidence/087/` 与本仓 `docs/plans/evidence/028/` 登记。

PLAN-028 T-03 联合回放结论（2026-12-24）：原生契约 8 组 `failures=0`，上述四宿主阶段 4/4 通过（单例含启停与清理 3.391s / 7.391s / 4.5s / 4.906s，均 ≤10s，`NATIVE_CASE` 与 `NATIVE_TOTAL` 一致）；与 Reader 跨宿主同源联合 5/5 通过（同面板窗口 `hwnd`、同服务 PID、词头/释义/出处/版本与无 UI `lookup` 一致，Escape 焦点返还与重开同服务通过）。详见 [T-03 证据](../../plans/evidence/028/t03-host-joint-verification.json)。
