# AutoInput 共用核心与平台接入设计

2026-11-26 · 设计草案 · 2026-12-02 核对阶段状态

Windows 系统输入法已独立交付，当前使用 C++ 共享所有者。目标架构让它与 AutoOS Windows 桌面直连共用一个服务和一份个人词库。后续服务用 Auto 实现会话、策略和部署协调，通过薄 C ABI 封装调用 librime。Windows TSF、Linux Fcitx 5 / IBus、macOS InputMethodKit 各自适配系统的焦点、编辑和安装机制。Linux 和 macOS 以 Windows 阶段冻结的会话语义与回放用例为基础推进。

## 1. 当前 Windows 基线

现有 Windows x64 发行版由三部分组成。

- `autoime_ime.dll` 是 C++17 TSF 文本服务，处理 COM 生命周期、按键回调、编辑会话、语言栏与 Win32 候选窗。
- `autoime_engine.exe` 是 C++17 的共享引擎所有者。日用路径由 TSF 经本机命名管道请求候选和提交，引擎所有者加载 librime 1.13.1，管理会话、资源部署和可写用户词库。同一用户数据根只有一个所有者。
- `autoime_deploy.exe` 处理部署与回退。短语和术语管理的业务逻辑已在 `manager/src/` 使用 Auto 实现，由 Rust 启动器经 ACE AV 执行。迁移复用其 CLI、文件格式和部署事务。 [Windows 构建](../../windows/ime/CMakeLists.txt) · [共享引擎设计](07-auto-input-shared-engine.md) · [管理器](../../manager/README.md)

AutoUI 的 RQ 协议已有预编辑、提交和取消事件，AutoDown 编辑器能消费预编辑与提交。桌面接入还需把内部输入法接进焦点路由，获取编辑目标及光标位置，并以实际正文应用结果驱动学习确认。系统输入模式沿 Windows 事件桥接入 AutoUI，外部应用沿 TSF 接入。 [AutoUI 输入桥](https://github.com/auto-stack/auto-ui/blob/master/docs/specs/runtime/rq-execution-input-and-host-services.md) · [AutoOS RQHost 装配规范](https://github.com/auto-stack/auto-os/blob/main/docs/specs/shell/rqhost-assembly-and-fidelity.md)

## 2. 共用核心和原生边界

```mermaid
flowchart TD
    desktop["AutoOS 宿主和 AutoUI<br/>焦点输入路由与桌面候选层"]
    tsf["Windows TSF<br/>系统应用"]
    linux["Linux Fcitx 5 或 IBus<br/>系统应用"]
    wayland["AutoOS Wayland compositor<br/>标准 Wayland 客户端"]
    mac["macOS InputMethodKit<br/>系统应用"]
    service["AutoInput 服务<br/>Auto 会话和策略 · 单一词库所有者"]
    bridge["薄 C ABI 封装"]
    rime["librime · Rime 方案和词库"]
    desktop <--> service
    tsf <--> service
    linux <--> service
    wayland <--> service
    mac <--> service
    service <--> bridge
    bridge <--> rime
```

| 层 | 职责 |
|---|---|
| librime | 负责拼音分段、候选排序、翻页和用户学习。与发行资源清单一起记录引擎版本、所用模块和方案版本。 |
| C ABI 封装 | 使用锁定版头文件调用 `rime_get_api`，检查结构体版本与所需函数。管理原生句柄、调用线程、库返回的对象及其释放。 |
| AutoInput 服务 | 用 Auto 实现共享按键策略、会话生命周期、候选快照、提交结果、学习协调和部署流程。每个编辑目标有独立的组合会话。同一用户数据根由一个用户权限进程持有和写入。 |
| 平台宿主和适配层 | 将本地按键、修饰键与输入范围映射为会话输入。掌握编辑目标、选区、光标和坐标，应用正文事务，负责候选呈现和系统注册。 |

### Auto 调用 librime

首版采用 ACE AV 调用薄 C 封装，保持现有 Windows x64 库与资源版本。封装对外使用定宽标量、不透明会话句柄、有界的调用方缓冲和显式状态码。初始化、维护、创建和销毁会话、处理按键、读取快照、选词及清空组成最小调用面。封装在本侧配对释放 `get_context`、`get_commit` 和 `get_status` 返回的对象，Auto 侧持有复制后的 UTF-8 文本与结构化数据。使用返回所需容量的读取接口时，读取针对同一份快照，重复读取只返回缓存，不重复取走提交或推进引擎。部署维护和生命周期操作在所有者内排序，UI 线程从有界请求中取结果。

ACE 已验证 Windows C provider 导入和有界输出缓冲。产品准入以真实 librime 的初始化、候选与提交读取、部署、错误处理、释放和打包为准。若某个必要操作超出现有 AV ABI 形状，先用受检的宿主接口承接那个操作，保持同一份 Auto 策略。后续 AC / A2R 和其他平台各自用正式产物通过同一批回放。 [librime 1.13.1 C API](https://github.com/rime/librime/blob/1.13.1/src/rime_api.h) · [ACE C FFI 和宿主资源规范](https://github.com/auto-stack/auto-lang/blob/master/docs/specs/ace-migration/m2-host.md)

### 会话、提交和学习

共享语义以归一化按键、会话状态、候选快照和编辑结果为边界。适配层为每次焦点激活生成一个代次，绑定输入席位、窗口或表面及文本控件。翻页和候选点击携带快照版本及页内索引。结果只投向原代次，编辑器在应用正文前复核目标与选区或文档版本。失焦、禁用组合和所有者断开时清理预编辑与候选。编辑器保留最终文本、选区和撤销记录。

一次选词可能同时返回提交文本和剩余预编辑。编辑器先应用前缀提交，再在同一目标开启或更新剩余组合。桌面直连为正文编辑分配提交 ID，重复消息只返回已知结果。进程内以真实编辑返回值确认成功。跨进程 RQ 目标通过带提交 ID 与焦点代次的应用回执确认，发送成功只表示送达队列。已确认失败才走经验证的补偿，超时且结果未知时停止重放并清理组合，避免重复上屏或再次学习。

librime 可能在选词时已写入学习状态。现有 Windows `Confirm` / `Forget` 行为作为迁移基线，其中 `Forget` 删除对应用户候选。验收必须覆盖已有词频的候选、失败和重复回执，精确恢复到历史词频需要另有证据。系统框架若只能报告向客户端发出提交，就按该框架的可观察结果验收，并单独记录客户端是否已应用文本的证据。敏感字段、密码和宿主禁用输入法的上下文在路由入口直通，日志仅记录阶段、结果和耗时。 [提交和学习现值](07-auto-input-shared-engine.md#5-提交与学习确认)

### 文本、按键和坐标

共用快照包含预编辑文本，光标和范围以 UTF-8 字节偏移表示。librime 1.13.1 从字符串字节长度计算这些偏移。当前 C++ `GetContext` 按码点转换，是多字节预编辑场景需要验证和修正的差异。保留旧协议的 UTF-16 字段单位，在兼容适配器中按来源单位转换。复测中文已转换前缀、剩余拼音、emoji、组合字符和跨代理对选区，并区分 Rime 预编辑范围与宿主文档替换范围。 [当前 Windows 转换](../../windows/ime/rime_engine.cpp) · [librime 偏移实现](https://github.com/rime/librime/blob/1.13.1/src/rime/composition.cc)

平台负责把 Windows VK、Linux XKB 或 macOS 按键映射到 Rime keysym。共用策略处理 Shift 单击、中英文切换和组合期间的选词键。系统快捷键、Ctrl / Alt / Super / Command 或 AltGr 的判定结合目标平台菜单与布局。光标矩形由编辑器提供，宿主将其映射到所属窗口和屏幕工作区。候选窗保持编辑焦点，使用同一快照完成绘制、点击命中和选词。

## 3. Windows 首发实现

### AutoOS 桌面直连

AutoOS 的 PLAN-080 仍为草案。直连产品验收在 AutoOS 仓执行。 [AutoOS PLAN-080](../../../auto-os/docs/plans/080-windows-desktop-autoinput-direct.md)

先让 AutoOS 宿主通过现有 v1 命名管道接入 C++ 所有者。Windows 兼容层保留帧版本、消息边界、旧字段编码和生命周期语义。跨平台接口从这些帧映射出会话与状态对象，各平台可以使用自己的本机传输。首个真实控件选用支持组合输入的 AutoUI 编辑器。宿主维护当前输入来源，并在组合结束或清理后切换。桌面直连时只处理焦点文本控件的原始按键，消费后同时拦住由同一按键产生的字符事件；系统 IME 模式沿现有系统组合事件路径。服务未就绪且本次按键尚未消费时走原有直通路径。已消费且结果未知的编辑操作按提交 ID 处理，避免用原始按键补放。

编辑器消费预编辑、提交和取消，返回编辑是否应用与候选锚点。桌面壳按当前主题和 DPI 渲染候选层。对内嵌控件与独立 RQ 客户端分别验收，优先复用现有文本事件；RQ 端缺少的编辑回执和字段级焦点信息通过受控的协议扩展提供。外部 TSF 应用继续通过系统注册的 DLL 连接同一个所有者。 [现有引擎 IPC](../../windows/engine/protocol.h) · [AutoUI 输入桥](https://github.com/auto-stack/auto-ui/blob/master/docs/specs/runtime/rq-execution-input-and-host-services.md)

### C++ 到 Auto 的替换边界

| 现有实现 | 迁移方式 |
|---|---|
| `key_router.*` | 先拆开 Windows VK 映射与输入策略。把组合键消费、中英文切换、重复事件去重和焦点代次等规则提取为 Auto 状态机，用现有夹具和中立按键回放逐条比对。TSF 适配器继续处理 `OnTestKeyDown` 的查询和真正 `OnKeyDown` 的执行，重复查询不推进引擎。 |
| `edit_model.*`、`candidate_layout.*` | 把纯编辑决策和可共用的候选布局规则移入 Auto。选区原子应用由 AutoUI 编辑器或 TSF adapter 执行。AutoOS 使用 AutoUI 候选层，Windows 原生候选窗继续处理外部应用的 HWND、消息循环、DPI 和绘制。 |
| `rime_engine.*`、`engine_server.cpp` | 先通过真实库探针跑通 C 封装，再逐步迁移会话注册、按键调用、快照、提交及学习协调。新服务先承接现有 Windows v1 客户端的实际请求并产出兼容帧。命名管道、用户身份校验、单实例互斥、生命周期启动与 Windows 文件操作保留在薄平台层。 |
| `deployment.*`、部署和管理工具 | 保持内容哈希、锁、原子发布、上一可用版本和回滚，先复用现有部署入口。待新所有者复现故障和恢复语义后迁移流程编排。当前打开词库的所有者统一协调词表发布及重新部署。 |
| `textservice.cpp`、注册与语言栏 | 首发保留 C++ TSF DLL，负责 COM ABI、TSF 编辑会话、回调、副作用归属和语言栏。待 Auto 生成产物实证支持所需的 DLL 导出、调用约定、对象生命周期与线程约束，再单独评估更换包装实现。 |

首发保留 TSF CLSID、Profile GUID、安装器 AppId、Windows 安装和用户数据路径、`autoime_pinyin`、`autoime-config` 及现有个人文件格式。C++ 停写并完成关闭后才切换所有者，回退时用相同顺序交还词库。新旧引擎只在隔离数据根运行对照。桌面先上线直连，随后替换所有者，两个切换点各有回退。Windows 发布前验证普通权限引擎进程不被提权宿主带入 High IL，写入与部署入口沿可信所有者权限执行。 [Windows 使用约定](../../windows/README.md) · [离线安装形式](../../windows/installer/README.md) · [所有者完整性边界](../plans/DEBTS.md#autoime-owner-integrity) · [Microsoft TSF 架构](https://learn.microsoft.com/en-us/windows/win32/tsf/architecture)

## 4. Linux 和 macOS 适配

| 目标场景 | 适配边界 |
|---|---|
| AutoOS 在现有 Linux 桌面中运行 | AutoUI 内部场景沿桌面直连，通过 Linux 宿主获取焦点、按键和坐标。系统输入模式消费宿主提供的组合事件。 |
| 现有 Linux 桌面的系统应用 | 优先验证目标桌面。以 KDE Plasma 为首发目标时先做 Fcitx 5 addon，以 GNOME 为首发目标时先验证 IBus engine。框架适配层处理上下文与按键、预编辑、候选交互、提交和安装发现，再连接共用服务。以 GTK、Qt 和浏览器覆盖原生 Wayland，按支持范围单测 XWayland。 |
| 未来 AutoOS 自有 Wayland compositor | compositor 持有 seat 和 surface 焦点，为支持 `text-input` 的客户端提供预编辑与提交。与内部 AutoUI 路径共用 AutoInput 服务，协议与合成器由 AutoOS 负责。接入外置 Fcitx 5 或其他 IM 的协议按目标客户端另验。 |
| AutoOS 在 macOS 中运行 | 先验证桌面直连。选择系统输入模式时，由 AppKit 或宿主 UI 框架将 marked text、提交及光标范围转换为现有文本事件。 |
| macOS 的系统应用 | 使用薄的 Swift 或 Objective-C InputMethodKit 前端，`IMKServer` / `IMKInputController` 承担输入源、每客户会话、文本范围和候选定位。按目标 macOS 与 CPU 架构独立构建和发布，实测签名、公证、安装与输入源切换。 |

Linux 可用 `fcitx5-rime`、`ibus-rime`，macOS 可用鼠须管作方案与词表的早期对照。这些前端各自初始化 librime，试验使用独立档案。正式接入共用学习时，平台适配器连接 AutoInput 所有者。跨系统迁移先验证个人短语和术语的导入导出，再验证选定 librime 版本的用户词库备份和恢复。锁定的 YAML 和文本词表按平台重新部署，编译产物随目标库和资源版本重新生成。 [Fcitx 5 Wayland 接入](https://fcitx-im.org/wiki/Using_Fcitx_5_on_Wayland) · [fcitx5-rime](https://github.com/fcitx/fcitx5-rime) · [ibus-rime](https://github.com/rime/ibus-rime) · [Wayland text-input v3](https://raw.githubusercontent.com/wayland-mirror/wayland-protocols/main/unstable/text-input/text-input-unstable-v3.xml) · [Apple InputMethodKit](https://developer.apple.com/documentation/inputmethodkit) · [鼠须管 IMK 前端](https://github.com/rime/squirrel/blob/master/sources/SquirrelInputController.swift) · [Apple 公证文档](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution)

## 5. 迁移顺序与验收

| 阶段 | 当前状态 | 交付内容 | 验收与回退 |
|---|---|---|---|
| **W0 Windows 基线** | 已交付。 [Windows 日用规范](../specs/autoime/windows-daily-use.md) | 固定当前 DLL、所有者、方案与包的身份，记录 TSF 和 C++ 引擎行为。 | 使用现有夹具、候选语料、共享进程探针、部署事务和包验收。记录真实宿主和离线安装证据，准备可回退的旧包。 |
| **W1 Windows 桌面直连** | 待实施，AutoOS PLAN-080 为草案。 | 用现有 C++ 所有者接通 AutoOS 直连，先做真实 AutoUI 编辑器的预编辑、上屏和候选窗。接口稳定后再覆盖 RQ 窗口。 | 两个 AutoOS 文本目标与一个真实 TSF 应用测切焦、共享学习、重复按键、选区替换、取消和故障恢复。对照桌面系统输入模式和直连模式，验证每次只消费一次。按设置退出直连后可切回系统输入。 |
| **W2 Auto 逻辑与真实 FFI** | ACE AV 真库探针已验收，规则和服务迁移待实施。 [PLAN-001](../plans/archived/001-windows-ace-av-librime-probe.md) | 在隔离档案移植纯规则，验证 ACE AV 调实际 librime 和本机服务原语。保留 C++ 所有者作为交付基线。 | 同一份语料对照消费标志、预编辑范围、候选页及标签、提交和学习结果。测错误版本、释放、冷启、重进和多字节光标，模拟超时和过期焦点。 |
| **W3 Windows Auto 所有者** | 待实施。Windows 发行版继续使用 C++ 所有者。 | 包装 Auto 所有者，继续接现有 Windows DLL、桌面客户端和管理器。完成安装、原地升级和回退。 | 验证旧 TSF DLL 对新所有者、桌面直连对新所有者和管理器事务。检查 TSF 注册、生效文件哈希、已学习词和个人配置。在无小狼毫的干净 Windows 11 x64 环境用标准用户经 UAC 首装，并在已有旧版的机器验证原地升级、失败回退和普通权限所有者。 |
| **L Linux 核心与首个前端** | 已确定首发目标为 Aunix（NixOS 26.05 + COSMIC Wayland）+ Fcitx 5 + C++17 共享引擎，设计见 [08-auto-input-linux.md](08-auto-input-linux.md)，分期立项为 [PLAN-021](../plans/021-linux-shared-engine-and-nix-flake.md) 与 [PLAN-022](../plans/022-linux-fcitx5-addon-and-aunix-trial.md)。 | 先交 Linux 的核心构建和 AutoOS 内直连，再按目标桌面选 Fcitx 5 或 IBus。自有 compositor 接入另按其阶段验收。 | 固定发行版、桌面、显示协议和架构，运行共用语料及 GTK、Qt、浏览器真宿主。验证候选定位、焦点、隐私字段和档案迁移，逐项记录受支持的 Wayland / XWayland 组合。 |
| **M macOS 核心与系统输入源** | 待实施和独立发布验收。 | 先交 macOS 核心构建和直连，再交 InputMethodKit 前端。 | 按目标 macOS 版本和架构实测发行包的安装与输入源切换。在 TextEdit 和浏览器验证组合、替换、Emoji、快捷键、候选定位以及升级后词库保留。 |

### 可复用的验收证据

- **日用行为基线**随 Windows 产品计划演进。已交付的上下文标点、中英文模式切换、个人词库和档案恢复纳入 W2/W3 与 Linux / macOS 的共享对照。语言栏、托盘和独立设置入口由各平台验证，配置含义在核心层保持一致。 [Windows 日用能力盘点](05-auto-input-windows.md#8-日用能力盘点)
- **行为回放**采用 [TSF 夹具](../../windows/ime/test.cmd)、[跨平台语料](../../shared/tests/) 与 [双进程共享探针](../../windows/probe/shared_probe.cpp)。新增用例覆盖多字节偏移、过期快照、重复提交、打开后未提交即断线、候选点击不夺焦以及隔离档案互不学习。仅确认编辑已应用的路径才记录学习成功。
- **持久化和回退**采用 [部署套件](../../windows/ime/tests/run-t04.ps1)、[术语套件](../../windows/ime/tests/run-t05.ps1) 与 [离线包检查](../../windows/installer/run-t07.ps1)。真机安装及宿主验收还需实际验证注册、载入的新二进制、个人资料保留与回退后的加载。 [Windows 宿主验收脚本](../../windows/ime/tests/host-acceptance.ps1)
- **性能**沿用共享引擎预热后的按键到候选快照 P95 10 ms 预算。分别采集冷启、按键到候选绘出的桌面延迟、切焦与断线时的最长等待。新旧实现在同一硬件、资源与前端上对照，并记录失败和降级次数。 [现有引擎性能口径](07-auto-input-shared-engine.md)
- **交付边界**由 AutoInput 负责共享核心、数据和各系统前端，AutoUI 负责文本组件与 RQ 事件，AutoOS 负责宿主装配和桌面策略，AutoLang 负责实际用到的 ACE FFI 能力。后续分别按主改仓登记实施计划。 [AutoInput 路线](../ROADMAP.md)
