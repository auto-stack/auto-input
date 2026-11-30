---
plan_id: PLAN-009
status: archived
completion_kind: delivered
feature_name: AutoInput AV 图形短语管理器
author: [Codex]
created_at: 2026-11-23
updated_at: 2026-11-30
plan_revision: 2
depends_on: [PLAN-072]
current_step: 6
total_steps: 6
supersedes_spec_components: [docs/specs/autoime/phrase-management.md]
new_spec_components: []
touched_goals: []
---

# PLAN-009 · AutoInput AV 图形短语管理器

## 0. 变更摘要

以新版 ACE AV 和 AutoUI 原生桌面组件构建短语管理窗口，复用 072 的 Auto 业务与事务部署能力。用户通过列表与表单增删改、导入导出并看到实际部署结果。GUI 与 CLI 消费同一份个人短语数据。

## 1. 目标

从 Windows 开始菜单打开 AutoInput 短语管理器，搜索短码或文字、编辑条目、保存并在新记事本会话中输入。保存失败可看到原因并保留当前编辑内容。界面使用 Auto 源编写，由新版 AV 执行，随现有离线安装包交付。

本包范围为个人短语及其部署状态。候选窗样式设置、全局热键、Launcher 联动、云同步、Linux UI 和 A2R 发布迁移分别留待后续规划。

## 2. 架构方案

AutoUI 视图/typed 事件 → AV 中的管理状态 → 072 的共享短语服务 → 072 原生事务应用工具 → 新会话候选验证。界面只在服务确认结果后显示已应用，busy/冲突/回滚状态沿 072 的业务合同显示。

使用 072 管理器新增的结构化命令入口。AutoInput 的桌面启动器装载 AutoUI 的受检 AV 视图，通过其公开的 typed 事件和模型接口提交和回传请求。启动器在后台使用 AutoLang 的 `auto-tool-execution` 调用包内固定管理器，保持结构化参数、超时和自有进程收尾。T-01 验证公开宿主接口可承载此接法，并固定结构化返回格式。禁止解析供人阅读的输出文本或在 UI 内复制 TSV 校验/事务逻辑。

GUI 是独立管理进程。AutoUI/AGE 的组件和宿主能力是本包的实际依赖；输入法 TSF 产品域继续独立运行。当前目标为新版 AV 的 Windows 原生窗口，A2R 由后续迁移验收。

## 3. 技术栈

新版 ACE AV、AutoUI 原生桌面入口及既有组件、072 管理模块与 helper、Inno Setup 6。实现主面在 AutoInput 的 `manager/`，实施与复审共用 `D:/autostack/.wt/input-009/auto-input`（`codex/plan-009-dev`，基线 `98c3da6`），通过复审后线性合入 `main`。

按环境变量/兄弟检出/主检出顺序解析语言和 UI 仓。若发现框架能力缺口，在 auto-ui 或 auto-lang 的对应 owner 留最小复现和关闭条件，再接续依赖任务。本计划自身消费已交接口，框架实质修改沿所属仓计划规约办理。

## 4. 需求分析与背景调查

用户 2026-11-23 要求规划下一阶段，并此前确认新版 AV 优先。2026-11-30 用户通过 `/goal 完成计划009` 授权实施、独立复审、范围内修复、合入与归档。r2 继承该授权，目标、验收、兼容承诺与可写仓库范围不变。

AutoInput 基线 `98c3da6bea280f4b8e377e974d9ae9c756edb3fa` 已包含迁入的 PLAN-072 管理代码、正式规范和 PLAN-078 共享引擎。现有 CLI 用隔离档案读回合成条目。AutoUI 受检桌面包能处理表单 typed 事件，也已用真实 AutoInput 按键完成 `nihao → 你好`，但装载 072 的业务模块或标准进程模块时失败，详见 §9。AutoUI `NodeDesktopBridge::load_package/open/states/dispatch_typed`、`AceNodeDesktopWindow` 和 `ComponentIced::view_iced` 提供公开接缝。AutoLang `auto_tool_execution::run` 提供 argv、进程树、捕获和截止时间。应用内组合这些已交接口，框架源码保持只读。

| 来源 | 使用边界 |
|---|---|
| [072 归档](072-autoime-ace-phrase-manager.md) | AutoOS 交付 `f37fe474`，AutoInput 在 `08b9bfa` 迁入，现行 [短语规范](../../specs/autoime/phrase-management.md) 覆盖 list/add/remove/import/export/deploy、共享 Auto 逻辑和事务恢复。 |
| [设计 05](../../design/05-auto-input-windows.md) | 已将图形词组管理列为后续扩展。 |
| [AutoUI 104 归档](https://github.com/auto-stack/auto-ui/blob/master/docs/plans/archived/104-autoui-u02-pages-and-forms-av-vue.md) | 有 AV 页面、表单和事件的交付证据；具体应用中的动态数据与服务调用需实证。 |
| `auto-ui/crates/auto-ui-runtime/examples/ace_node_desktop_window.rs` | 已有 --source/--package/--entry 和 NodeDesktopBridge::load_package 入口，供 T-01 核对。 |
| `auto-ui/crates/auto-ui-runtime/src/ui/ace_node_desktop.rs` 及其 widgets 模块 | 复用既有宿主/组件；示例窗口或平铺显示成功不能替代本应用完整控件行为。 |

## 5. 详细设计

拟新增 `manager/src/ui/app.at`、`store.at` 和 `manager/tests/phrase-ui.case.ad`，按 T-01 的真实 pac/工程结构调整。`store.at` 只持有搜索、选择、表单草稿和操作状态；数据规则与提交职责复用 072。

窗口采用列表加编辑区。列表展示短码、文字、权重，支持搜索与选择；编辑区提供新增/编辑/删除、保存、取消；导入/导出提供文件选择及可编辑路径。初始状态显示真实数据与当前用户目录，错误直接呈现在对应字段或操作结果处。

修改短码等同于修改复合键，由业务层在一次操作中处理原条目和新条目；若 072 接口尚无此原子操作，由本计划扩展该共享业务模块和 CLI 同源用例，禁止 UI 分两次提交造成旧条目丢失。取消、关闭和切换条目对未保存草稿给出保留/放弃选择。删除需确认目标条目，重复点击保存只触发一次有效操作。导入整批成功后刷新列表，非法文件显示行号和原因。

每次后台操作关联当前请求版本。耗时部署不阻塞 UI 事件循环；离开窗口、修改草稿、重复请求后的迟到结果不得覆盖新草稿。文件被 CLI/外部编辑修改时，按 072 冲突语义提示重新加载，保留用户尚未提交的文字。成功状态区分已写入、部署成功、新宿主可见以及明确需要重开宿主的状态。

管理器自身文本框必须支持中文 IME 组合、选区替换和取消。中文组合中的 Enter 只按输入控件的组合语义处理；保存和快捷键不得导致半截拼音保存或重复提交。测试包括用 AutoInput 在短语文字框输入中文，从而覆盖输入法与管理器的真实配合。

新增开始菜单“AutoInput 短语管理器”入口，随 071/072 安装脚本和 AV 运行材料打包。启动定位包内资源，用户数据定位当前账户；关闭管理窗口后退出其进程。CLI/GUI 共用版本和数据格式，升级与卸载沿现有保留合同处理。

### 规范增量

| delta_id | add/modify/retire | docs/specs 目标 | before/after rule | rationale | acceptance IDs |
|---|---|---|---|---|---|
| SD-01 | modify | docs/specs/autoime/phrase-management.md | 在 072 已交管理合同上补 GUI/CLI 同源、草稿和异步结果、IME 编辑与离线窗口入口 | 两个入口使用同一份用户数据 | AC-01–04 |

规范目标已核实存在，T-04 更新内容并交独立复审。

## 6. 测试设计

本轮均为拟定用例，owner_stage=work。按 072 的 AutoDown 作者源新增 UI 状态与真实控件验证，用新版 AV 和合成数据运行。准备/构建显式执行；执行期间只消费预构建工具。T-01 将既有生产入口的具体命令与 SDK 身份写回本节。

| Case | AC | 入口与操作 | 预期 |
|---|---|---|---|
| V-01 | AC-01 | 实际 AV 窗口加载 072 数据，选择条目、编辑一个字段、保存，再由 CLI 读取 | 真实列表/输入框/按钮可交互，实际文件和 CLI 值一致；业务变更经同一服务路径 |
| V-02 | AC-02 | 新增、同码两词、修改复合键、取消、删除、搜索、导入/导出 | UI 和磁盘符合 072 规则；取消无写入，改键原子完成，错误定位字段/行号 |
| V-03 | AC-02 | 双击保存、部署延迟、失败、CLI 并发编辑、关闭再打开 | 有明确忙碌/冲突/失败状态，草稿可恢复或明确放弃，迟到结果不覆盖新编辑 |
| V-04 | AC-03 | AutoInput 在管理器文字框中组合中文、Enter 选词、Esc 取消、替换选区 | 完整中文进入草稿，组合期间无隐式保存；仅一次显式保存生效 |
| V-05 | AC-03 | 在 UI 增加唯一合成短码，保存部署后从新记事本/Edge 输入；再删除复验 | 新宿主提交目标文字，删除后目标消失；失败/需重启提示与事实一致 |
| V-06 | AC-04 | 安装包在普通用户账户打开开始菜单入口，脱离开发目录运行；升级/卸载 | 包内材料足以加载窗口和服务，个人数据保留；关闭窗口后管理进程退出 |

早期比较与回归采用源码阅读及自动控件/事件验证，完成后集中进行 V-04/05 与键盘导航、缩放、窗口尺寸体验。事件级验证与真实 OS 输入分别记录，不能以直接赋值替代 IME 输入。071 的干净快照/双账户待测按真实环境继续列出。

## 7. 验收标准

| ID | owner_stage | 关闭条件 |
|---|---|---|
| AC-01 | work | 正式 072 代码/规范可消费，最小真实 AV 表单贯通服务与磁盘，启动命令和依赖锁定。 |
| AC-02 | work | V-02/03 通过，GUI/CLI 数据一致，错误和异步状态正确，编辑复合键具有原子语义。 |
| AC-03 | work | V-04/05 真实输入与宿主上屏通过，草稿、组合、保存各自状态正确。 |
| AC-04 | work | V-06 离线发布入口可用，072 CLI/数据与受影响输入测试回归通过，文档说明实际刷新行为。 |
| AC-05 | review | 同一树复审功能、发布包与 SD-01；明确未执行和失败项。 |
| AC-06 | merge | 落地规范和通过复审的实现，归档并记录包身份与待测环境。 |

## 8. 执行步骤

有 harness TODO 时按 ID 登记。T-01 先核上游交付，再启动最小 UI 探针；T-02 起依赖真实探针通过。与 073 共用的 installer/README 采用单写入者顺序合入，073 的输入质量不是本包硬前置。

- [x] T-01 核对 072 并跑通最小 AV 表单

  owner_stage=work。核实 072 的提交、规范、运行入口及实际返回格式；在新增 ui 工程通过现有 AutoUI 原生入口读列表并完成一次真实保存，执行 V-01。固定模块导入或结构化命令适配方式，登记所需框架能力。AC-01。

- [x] T-02 实现列表与编辑操作

  owner_stage=work，依赖 T-01。新增 Auto 视图和 UI 状态，连接 072 业务，补必要共享改键操作，执行 V-02。AC-02。

- [x] T-03 完成状态反馈与中文输入

  owner_stage=work，依赖 T-02。完善草稿、并发/异步结果和失败提示，执行 V-03/04/05。AC-02/03。

- [x] T-04 集成离线包与回归

  owner_stage=work，依赖 T-03。修改现有 installer 和 manager 的运行准备入口，加入开始菜单项，执行 V-06 与 072 受影响用例，更新 README 和 SD-01 草稿。AC-04。

- [x] T-05 最终复审

  owner_stage=review，依赖 T-04。同一树审核原子改键、异步草稿保护、IME 输入和用户权限发布，完成 AC-05。

- [x] T-06 合入与归档

  owner_stage=merge，依赖 T-05。交付经复审的代码和规范，归档计划并按规约清理。AC-06。

## 9. 复审记录

2026-11-30 按用户确认，在 AutoInput 独立仓由 PLAN-074 改号为 PLAN-009。计划修订与任务状态沿用，以下记录保留当时的编号。

2026-11-23 静态规划，未跑产品或 UI 测试。当时尚未确认 072 的正式交付身份。取号与 073 在独占分配锁下完成，下一号 075。

stage: new | plan_id: PLAN-074 | plan_revision: 1 | outcome: blocked（待确认 072 正式交付，界面需求草案已可审阅） | next: 核对072交付位置与提交，再执行T-01 | task_ids: T-01..T-06 | acceptance_ids: AC-01..AC-06

2026-11-30 T-01 前置探针。CLI `autoime-config.exe phrases list --user-data-dir <隔离档案>` 退出 0，1.158 s，读回 `综合探针 / zqplan / 812`，已按准备身份核对三个 Auto 源哈希。AV 预构建宿主 `ace_node_desktop_window.exe --package … --entry app::main`（SHA256 `BAD7041FCA41AF10FDFD02178360723E92582B6D8DA50729C5BA97D17595C9C8`）使用已备 ui980 provider；对照 `--script 3:type:0:0:合成短语,10:clickmsg:0:Save` 退出 0，2.164 s，稿件和结果均为「合成短语」。真实输入补充探针使用安装版 0.3.14，从原生 AV 输入框逐键输入 `nihao`，观察候选窗后按 1。AV 证据 `Draft=你好`，随后脚本 Save 把同一值写入探针状态，未调用短语服务。WinForms 冷启动对照首轮直通，预热后同一隔离档案 3.196 s 通过。实际 AV 输入证据 `D:/autostack/plan-artifacts/plan-009/ime-sky.json` SHA256 `D8E92E4992A7D3DCDCBA2277B5AF76D1E962378165B77AED8153FB017F412809`。此轮为环境与接缝探查，未新增提交级测试。

原生包直接带入 `manager/src/phrases.at` 时在 `parse_weight` 的 `?int` 处拒绝（退出 4，0.152 s）。`use std.process.spawn5` 在 `--package` 和 `--project` 均报 `source.module-missing`（0.142 / 0.159 s），显式附加现有 `std::process` 源被 `ace.stdlib-reserved` 拒绝（0.124 s）。原始探针源和输出位于 `D:/autostack/plan-artifacts/plan-009/`。AutoUI 和 AutoLang 主检出在探查期间更新，预构建宿主身份仅由二进制哈希和准备工件绑定。下一构建须记录实际依赖提交。

stage: goal | plan_id: PLAN-009 | plan_revision: r1 | round: 1 | from: work | to: new | status: executing | outcome: needs_replan | worktree: D:/autostack/.wt/input-009/auto-input | commit: 98c3da6 | next: new

stage: new | plan_id: PLAN-009 | plan_revision: 2 | outcome: pass | task_ids: T-01,T-04 | acceptance_ids: AC-01..AC-06 unchanged | next: work

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 2 | from: new | to: work | status: executing | outcome: pass | worktree: D:/autostack/.wt/input-009/auto-input | commit: 98c3da6 | next: work

2026-11-30 T-01/V-01。原生 Iced 窗口加载受检 AV 视图，初始结构化读取返回隔离档案的 `zqoriginal`。等初次加载结束后，夹具通过包帧的文本输入与 Save 激活事件提交 `zqplanvone / 图形保存探针 / 1000`。服务回传部署成功，AV 帧列表刷新，独立 CLI 与磁盘回读均一致。夹具退出 0，端到端 11.996 s，作为探索性原生链路证据。首轮固定节拍在异步初载期间点击，未写入。成功轮改由初载完成排定事件。未使用物理点击或代替 V-04/05。原始结果 `D:/autostack/plan-artifacts/plan-009/v01-fixture.log`，SHA256 `AA3DFF050554AF0D405ED1A75B5D44CED901432B06A4ABCAFCB224EA284F60CE`。

构建入口 `manager/scripts/prepare-ui.ps1 -BuildDirectory <构建目录> -OutputDirectory <准备目录>`。离线 debug Cargo 构建及 ui980 准备通过，Cargo 构建 5m 02s。AutoLang `58e12bf6bbed51770fbb78a3de7eeb619933b432`，AutoUI `b436658a8dc860219b1ddf17e8cf6660ba1ce5fb`，解析锁 SHA256 `30BDC509C777E030E340E77B406444AB70FD5301A707128390B1259040623B75`。开发启动需给 `AUTOIME_CONFIG_EXE` 和 `AUTOIME_PHRASE_PROVIDER_ROOT` 指向已准备启动器和 provider，测试另设置 `AUTOIME_RIME_USER_DATA_DIR` 为隔离目录。T-02 将机器接口收敛为带修订标记的结构化读取和带响应的 argv 请求。

2026-11-30 实施检查点 `72744f93ea23ee89221fa01c329b4733ea7a746b`。V-02 原生 AV 事件夹具从同一隔离数据读取、搜索和选择复合键。通过可编辑路径验证坏文件第 2 行、整批导入、导出 TSV 精确回读及确认删除，5 个结果均通过，27.767 s（端到端探索）。CLI 同码不同文字并存，复合改键后原词退出，另条同码词保留。日志 `v02-io.log` SHA256 `B878BC349A7E940328D4658B9A335E9D14DF40147D73AF06C006387420538D80`。原生文件选择器待在安装版走查。

V-03 部分通过。原生事件夹具验证取消无落盘、重复保存只分配一个请求序号、部署后新编辑仍保留，独立磁盘读回旧键消失、新键存在，12.452 s（端到端探索），`v03-fixture.log` SHA256 `3144C036AB61A7B765451FEEF78978F75DEF164B0317C239797FA079CB2D0595`。原子改键回归 T3.19 与旧修订冲突 T3.20 各 1/1 通过，分别 11.347 s 和 6.961 s（发行编译并行，T3.19 需低负载复测时长）。前次改键试跑暴露旧键命中状态污染新键插入，事务按校验失败回滚，修复后同时校验新键存在和旧键消失。

2026-11-30 用户说明无隔离测试机，建议以 AutoInputTest 并行安装。计划保持正式版 AppId、TSF 标识和数据契约。V-04/05/06 的本机试装使用基于同一源码检查点生成的专用包，在 scratch 中分配独立 AppId、TSF CLSID/语言档案、安装目录、数据目录、引擎进程名、管道、互斥锁和日志。输入法列表只追加测试项，移除时只删测试标识，保留原输入法的顺序。测试包不得停正式版所有者，生产包仍需独立构建和材料校验。

离线生产包首次编译成功（34,163,126 字节，SHA256 `83770280EFCC055F6844B7FA9E8F422A3F7DF496C874427B5EEF7F2522862E8D`）。从安装暂存布局、不同工作目录与独立用户数据启动，随包 CLI 读回合成记录，普通令牌下打开 GUI，原生关闭后进程退出（21.339 s，发行构建并行）。`dumpbin /dependents` 确认桌面启动器和 provider DLL 无额外 Visual C++ CRT 依赖。历史离线包回归 32/32，16.6 s。既有 CLI 范围回归 4/4（BOM/CRLF/注释、非法导入、导出、删除缺失条目），逐例 5.247–14.933 s。

并行包预检在空 LocalAppData 中发现原生部署仅创建末级目录。检查点 `28b590049cea705fab3db6083be2a2501485ff3f` 修复并扩展包回归到缺失父目录场景，正式包待重出。修复后的 AutoInputTest 独立根预部署退出 0，`autoime_pinyin` 可用、无 fallback，工具报告 12.455 s，旧生产变量的哨兵路径未创建。测试包 SHA256 `2F8D06E81469DE653AAA6DFB0D808C17C6083BC6A5EDBFBC41E9DC72CAB38857`。测试安装器已启动，等待本机交互确认。安装前保存正式 COM 路径、DLL 哈希和输入法顺序证据，尚未判定实际安装/升级/卸载。

AutoInputTest 0.3.14 已完成并行安装并从开始菜单启动。正式版 COM 路径、DLL 哈希和输入法顺序与安装前一致，测试项追加在末位，注册器在原登录账户下读回测试 CLSID、语言档案和独立 DLL 路径，退出 0。实际安装窗确认文件选择器选中的 TSV 路径回填管理器。安装走查发现旧行按钮在原生渲染时标签为空，`9a64a93` 把条目文本和编辑按钮分开；相同 AV 渲染探针已返回短码、文字、权重完整标签。升级后窗口行显示仍需实机走查。

V-03 补充验证通过。实际 AV 状态和安装版结构化服务验证未保存关闭会询问，保留草稿可继续编辑，真实并发冲突保留后台期间续写的字段，确认放弃释放会话（9.376 s，`v03-close-conflict.log` SHA256 `DF06F5315B2158F052F7102669196FA70B3BEA8CDD8289BCFD64ED2E10BA2811`）。测试版命名互斥锁对照返回 7，源文件保持逐字节一致（4.414 s）。缺失资源的实际部署返回 6 且回滚到逐字节相同的源文件（5.362 s）。T3.19/20 发布工件回归分别 8.273 s、4.647 s，各 1/1 通过。

实际试装日志中，安装器在首次加入当前用户的输入法列表前枚举档案，返回 1；加入后同一验证器返回 0。检查点 `b5a4692` 将枚举移至加入列表后，并在启动安装的原账户下执行。正式离线包 SHA256 `69248C67B20E1718AD2CB73AC4FCE1350D47D3367E9E6674DC32C7E6F32FF80A`。AutoInputTest 0.3.15 升级包 SHA256 `85E770879C78154B9537B7C75ADE0C41DCE3CDAEBB8DF1BB8B43639BD57DCC2B`。通过测试版 CLI 写入升级留存短语，读取及版本检查成功，正式版短语文件哈希一致。升级、卸载的旁路隔离和数据保留核对脚本已准备，尚未执行实际升级或卸载。

对正式包最终哈希执行 `windows/installer/run-t07.ps1 -StagedOnly -Keep`，28/28，18.2 s。冷目录部署 4.274 s，冻结候选回放 10.334 s，模拟升级保留数据通过。升级审计预检确认正式版注册、输入法顺序和测试留存词，当前已安装测试版仍为 0.3.14。实机验收需恢复桌面操作。

V-05 补充验证。用最终 AutoInputTest 0.3.15 暂存包的 `request-json save/delete` 操作独立临时档案，CLI 读回与两次新 Rime 进程回放均通过。`rime_probe --cases-only --require-prepared --keep` 每次核对事务产物的构建戳并直接加载，探针前后源文件哈希一致。保存后目标排名 1/4136（72.5 ms），删除后全表 4135 个候选均无目标（71.4 ms）。日志位于 `D:/autostack/plan-artifacts/plan-009/v05-packaged-rime-37224/profile-replay-64340/`，`final-save-prepared.log` SHA256 `9AC46892E9EC5671DB8C57EF34D8252B82FECBA1CEAB25485688080E79D78ACD`，`final-delete-prepared.log` SHA256 `9F11819CD09C8E8550047AD37629811ED7861A9A9554ACE55864302B7295D55A`。V-05 仍需实机窗口保存及新宿主上屏和删除复验。

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 3 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-009/auto-input | commit: b5a4692 | next: user

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 4 | from: work | to: work | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-009/auto-input | commit: b5a4692 | next: user

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 5 | from: work | to: work | status: executing | outcome: blocked | worktree: D:/autostack/.wt/input-009/auto-input | commit: b5a4692 | next: user

用户恢复目标后从实际安装的 AutoInputTest 0.3.14 升级到 0.3.15，安装器退出 0、无需重启。日志中测试 TSF 注册、原账户下的部署、输入法列表更新和注册验证依次退出 0。安装后审核确认四个关键二进制与暂存包逐一同哈希，正式版 COM 路径、DLL 和输入法顺序维持原样，测试词库 SHA256 与升级前完全相同。通过开始菜单快捷方式打开新版管理器，实际窗口显示升级留存词的短码、文字和权重，进程令牌检查 `elevated=false`。宿主为可提权账户，本次启动使用其普通令牌。升级日志 `sxs-upgrade-20261130-181506.log` SHA256 `F3788415C8604E4C7F75EDA5CA027A8245FC4DE357F0FA3013FAE95B677EDF97`，隔离核对 `sxs-upgraded-audit.json` SHA256 `11E3441675081D9960E7B0DB153026302051C28CD3C0ED831C9DB249EC0AF678`，令牌证据 `sxs-manager-token.json` SHA256 `A0D0DAA24BC09F0B1C358F3AD863C0A27B2FC705BE1C3554E383366B8C092C6A`。

2026-11-30 实机 V-04/05/06 通过，交付检查点 `5ea8887ba6d8136d38b81d5afec9fca979b7a293`。正式发布包 SHA256 `67557398C28A7821894F044E0812D524910CB54F78977E5499440D6DD87232FB`，最终试装用 AutoInputTest 0.3.19 包 SHA256 `2E3D5A3F2626A251B551AAE95C89F1A3A0B7480DB897E213CB45A53B8283FE45`。正式包保持既有产品标识，未在这台机器覆盖正式安装。测试会话按需临时切换输入法，结束后恢复原档案。

- V-04。0.3.17 安装版管理器用测试 TSF 组合 `zaijian`，Enter 选择「再见」并替换原选区，用 Esc 取消接着输入的组合，已提交的草稿内容保留。点击保存前的实际档案哈希与升级留存档案相同，单击后 CLI 查得唯一 `zqdesktoptrial / 再见 / 1000`。测试 TSF commit/restore 和磁盘回读分别见 `v04-before-save.json` SHA256 `231B6BBE2FAC1CC004B6FBFB321612E4B2C2E110C620E35AD78DD81F2A45FDD9` 与 `v04-saved-once.json` SHA256 `47DE1AAF029D57E2EAFEFD16D41FFDD30B986BA5CFFE5ACB5613EC07A0250AAE`。安装版在原窗口和最大化窗口中通过列表呈现及 Tab 焦点走查。
- V-05。0.3.17 对照发现本地部署工具验证通过，但共享引擎仍持旧候选。手动走既有 owner 部署后首候选立即刷新（`v05-live-owner-contrast.json` SHA256 `F3940BE98FE3DDEE03CB735362259C37FE7F567CF6B4E2FD0769FAB4F53AC586`）。最终共享引擎在事务锁内应用并核验同一输入服务，旧 owner 缺能力或输入仍在组合时返回忙碌。0.3.18 窗口把原条目改键为 `zqnowtest`，同一个测试 owner 下旧键退出、新键首候选为「再见」。新记事本 PID 35468 逐键输入并按 1 上屏「再见」，`v05-notepad-commit.json` SHA256 `5E41478C17F0F673B4882DB6BDD1D70C5272AE3362EFABA72316A6EDB1DE9A0D`。在管理器确认删除后，共享 owner 的新会话核对通过，磁盘回到升级前的哈希。再打开的新记事本 PID 59840 中目标不在首屏，Enter 仍按该宿主原有规则提交 `zqnowtest`。`v05-owner-delete.json` SHA256 `F70658E0DAB7F41EB1C700160655BBAF45D2008AAB536A222E07E6988851BE21`，`v05-notepad-after-delete.json` SHA256 `73BF81EBA818A765595D07C826B8C586E3756796FB91716022AD78F9AA5E582F`。0.3.19 相比 0.3.18 仅变更卸载脚本，应用和引擎二进制相同。
- V-06。实际升级、开始菜单启动、正常关闭后进程退出均已核实。首轮卸载复现仍运行的引擎锁住程序，修复为撤销注册与输入法列表项后停止本包引擎。0.3.19 复验中测试 owner 在卸载前已监听，卸载器与停止命令分别退出 0，测试 owner、注册、快捷方式、启动器和现行 TSF 模块均移除，独立词库逐字节保留。正式注册、DLL、输入法次序和短语文件与验收前一致。首轮卸载留下的 `rime.dll` 和其他宿主仍映射的旧 TSF DLL 留在测试目录。安装/卸载日志 `sxs-install-0319.log`、`sxs-uninstall-0319.log` SHA256 `8E964A353CC4AA13293FFA1EF41976918C50292538775DADF5203EC138269CFA`、`6EE1AB9FDE3A4F39617ADBB97CC81B95B2E20B4B69F735923CB224B78AE92A86`。`sxs-uninstalled-audit.json` SHA256 `E3C103752CECA548F8647654E66AFDB728FB39857C86E0490F813A6C6F73E4E3`。
- 实机首次激活曾出现共享 owner 在第 16 个连接后 `CreateNamedPipe` 返回 231、进程异常退出。24 个正常空闲连接的独立档案复现 `16/24`，修复后 `24/24` 且正常退出。Debug 共享探针 689 检查全绿，新增的 20 个后台连接加原宿主用例用时 36.921 ms。旧协议客户端连接带可选能力字段的现行 owner 同样通过 689 检查。最终事务试验先验证运行中的 owner 回滚后恢复旧候选，再验证删除，探索链路 26.589 s（`t321-live-owner-detail.log` SHA256 `1C3138F37E36DE6E1E7C5825AA9243026ED534EF3E9F567A9EA11570748E6771`）。使用预备档案的提交级 T3.21 覆盖本次可见性回归，其 Debug 测试体为 4.765 s。

| 回归范围 | 已执行结果 | 准备与执行时间 | 证据 |
|---|---|---|---|
| Windows Debug 定向 `autoime_fixture` | `composing_keys`、`idle_keys`、`composition_plan`、`candidate_digit_selection`、`remote_engine_session`、`diagnostics_payload_free` 共 6/6，215 检查，其他 44 案未运行 | 显式配置/编译 7.940 s，测试体 4.234 s，进程总计 4.316 s | `key-router-native-debug.log` |
| Windows `rime_shared_probe` Debug 与旧客户端 | 各 689 检查通过，涵盖连接、跨进程学习、会话隔离和恢复 | 显式 Debug 配置/编译 3.075 s，测试进程分别 5.637 s、5.343 s，该新增用例 36.921 ms | `shared-engine-native-debug.log` / `shared-engine-older-client.log` |
| `manager/tests/txn.ps1` 定向 | T3.21、T3.19、T3.20、T3.9 各 1/1。其它事务场景沿用无关历史证据 | T3.21 Debug 预备档案 3.490 s、测试 4.765 s，发布件对应 4.109 s。发布件 T3.19 原子改键 7.469 s、T3.20 并发冲突 3.731 s、T3.9 验证失败回滚 3.416 s，逐次隔离档案 | `T3.21-native-debug.log` 及 `T3.*-final-focused.log` |
| 正式包 `windows/installer/run-t07.ps1 -StagedOnly -Keep` | 28/28，离线布局、冻结候选和模拟升级 | 测试 16.3 s，含新档案部署 3.437 s、候选回放 9.119 s | `t07-final-release.log` SHA256 `8D602F182CC9B7D90A104ACC855FF80FD3B08FE11FF689EE7C1A9C26E56EDCB0` |

stage: work | plan_id: PLAN-009 | plan_revision: r2 | task_ids: T-03,T-04 | acceptance_ids: AC-01..AC-04 | outcome: pass | worktree: D:/autostack/.wt/input-009/auto-input | commit: 5ea8887ba6d8136d38b81d5afec9fca979b7a293 | next: final review

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 6 | from: work | to: review | status: execution_done | outcome: pass | worktree: D:/autostack/.wt/input-009/auto-input | commit: 5ea8887ba6d8136d38b81d5afec9fca979b7a293 | next: review

stage: review | review_scope: final | reviewer: final_review（独立上下文，最终报告中断，采用已返回的实证发现） | plan_id: PLAN-009 | plan_revision: r2 | outcome: needs_fix | reviewed_commit: 5ea8887ba6d8136d38b81d5afec9fca979b7a293 | finding: F-01 | task_ids: T-03,T-04 | acceptance_ids: AC-02,AC-03 | next: work

F-01。实际运行的 Debug owner 和隔离档案中，候选验证失败且源文件被其他句柄占用时，`RestorePhrase` 忽略还原失败并删除事务日志和备份，CLI 返回 6 与 `rolled_back=1`，实际仍保留失败版本的字节和候选。独立复审的临时验证总计 10.932 s（含 owner 启动和观察），路径 `D:/autostack/plan-artifacts/plan-009/review-rollback-8a31244f/`。修复要求依据字节与实际共享引擎状态报告恢复结果，在无法恢复时保留后续重试所需的材料。V-04/05/06 的原始实机记录保留，重新核对受影响的事务和正式包。

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 7 | from: review | to: work | status: executing | outcome: needs_fix | worktree: D:/autostack/.wt/input-009/auto-input | commit: 5ea8887 | next: work

F-01 修复 `913fedeea9c602ef192dca546d2a64a9e2aa8d91`。还原改用备份字节原子替换，检查实际还原、清理失败编译产物、重载共享引擎和处理日志的结果。占用等 I/O 错误返回 4，保留备份和日志，恢复完成后才清理。共享引擎在同一部署锁内完成还原与重载，恢复阻塞时停止服务失败候选。CLI 的 6 和界面「已回滚」只用于已完成的回滚。重新计算解释执行的 `main.at` 哈希，包内 Rust 启动器及 AV 界面身份不变。最终正式离线包 SHA256 `A85F9FB6CCEDFF9C483431F94AD3A156A1FD6955E0B890C4013493B4F15E41D3`。

| F-01 定向验证 | 结果与耗时 | 证据 |
|---|---|---|
| Debug native fixture `phrase_rollback_retains_recovery remote_engine_session` | 2/2，136 检查。文件占用时不谎报回滚，备份/日志保持，释放后恢复旧字节并重载才清理。新增用例 17.989 ms，远端会话 4.404 s。显式 Debug 重编 3.193 s | `f01-native-debug.log` SHA256 `73D9C95D0AA140C6B671E1CCB7E84426B81190A09D41F25CCF4D70385CDB9874` |
| Debug `txn.ps1 -Case T3.5/T3.6/T3.9/T3.21` | 各 1/1，分别验证发布后/前中断恢复、正常失败回滚和共享引擎可见性；测试体分别 5.451 s、5.315 s、4.748 s、9.449 s，准备档案分别 4.467 s、5.298 s、4.948 s、4.122 s | `f01-T3.*-debug.log` |
| 同一运行中 Debug owner 的候选回滚对照 | 验证失败返回 6 并在同一 owner 中观察到旧候选。源字节完全一致，失败候选消失，恢复文件仅在恢复后清理。探索用时 15.624 s，含独立 owner 冷启动 | `f01-live-recovery-48784/result.json` SHA256 `77A6027DF268257AE8861450750065A330A15380CDF07A940BCAC833D6FC5CDE` |
| 修复后正式包 `run-t07.ps1 -StagedOnly -Keep` 与随包 CLI T3.19 | 28/28，15.7 s（冷部署 3.360 s，候选回放 8.803 s）。T3.19 为 1/1，4.719 s（预备档案 3.295 s、读版本 1.150 s）。发行原生编译 3.767 s，Inno 打包 33.753 s | `f01-t07-final.log` / `f01-t319-packaged.log` |

stage: work | plan_id: PLAN-009 | plan_revision: r2 | finding: F-01 | task_ids: T-03,T-04 | outcome: pass | worktree: D:/autostack/.wt/input-009/auto-input | commit: 913fedeea9c602ef192dca546d2a64a9e2aa8d91 | next: final review

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 8 | from: work | to: review | status: execution_done | outcome: pass | worktree: D:/autostack/.wt/input-009/auto-input | commit: 913fede | next: review

stage: review | review_scope: final | reviewer: acceptance_review（独立上下文，只读，复用已执行测试） | plan_id: PLAN-009 | plan_revision: r2 | outcome: needs_fix | reviewed_commit: 913fedeea9c602ef192dca546d2a64a9e2aa8d91 | spec_blob: a8e0106c64aeac7ca4df0ec81ad3ea273ae6b77c | finding: F-02 | task_ids: T-03,T-04 | acceptance: AC-01 与 AC-04 通过，F-01 已关闭，AC-02/03 部署恢复兄弟路径待修 | next: work

F-02 诊断。普通部署经运行中的 owner 执行 `kDeploy`。F-01 给短语事务传入停止和重载回调，普通维护只传停止回调，并在恢复函数清日志和备份、放开部署锁后重载。先前测试覆盖了短语事务和没有 owner 的恢复，遗漏运行中 owner 接收普通部署请求的组合。修复采用同一锁内的恢复与重载，并新增针对该真实入口的对照。第一次重载失败应保留材料，第二次在同一 owner 解除故障重试，验证旧源字节、旧候选和材料清理。保持其它已通过验收证据。

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 9 | from: review | to: work | status: executing | outcome: needs_fix | worktree: D:/autostack/.wt/input-009/auto-input | commit: 913fede | next: work

F-02 修复 `37a72004ad71940d96a94191545f4178532838c0`。普通部署和短语事务使用同一对停止和重载回调，恢复成功后才清日志与备份并对外报告就绪。普通部署在同一引擎锁内验证档案身份并获取本次结果。有失败的恢复仍保留材料，停止未验证的新引擎。SD-01 规则与 F-01 的版本相同。未重新执行未受影响的真实桌面输入和安装卸载；最终包再次执行全部暂存检查。

| F-02 定向验证 | 结果与耗时 | 证据 |
|---|---|---|
| 同一真实 Debug owner 普通部署 | 1/1。预备隔离档案中的待恢复日志正常进入 `via=owner`。不可用资源首次重载退出 2、`ready=0`，旧字节、日志和备份均核对一致。给回正确资源后同一 PID 退出 0、显示旧候选，日志和备份清理。探索用时 15.207 s，含冷启动和两次维护 | `f02-owner-maintenance-29608/result.json` SHA256 `38A442D3408DFD9B7EC71FF765FE8D6D99D36B1DE604D73A3FD3328551E52FE9` |
| Debug native fixture `phrase_rollback_retains_recovery remote_engine_session` | 2/2，142 检查。新增用例验证文件占用与重载失败均保留材料，随后重试清理，20.949 ms。远端会话 4.183 s。增量 Debug 构建 2.725 s | `f02-native-debug.log` SHA256 `DBCFE64714963BAFCE06AC2E554A3A45D79AC082C4273EF010FA0901ECD4A7F9` |
| 定向 T3.19 / T3.20 | 各 1/1，5.494 s、3.913 s，使用正式包预制 CLI 解释器与当前 Debug 原生部署工具。T3.19 预备档案 3.472 s、读版本 1.903 s；T3.20 预备档案 3.704 s | `f02-T3.19-debug.log` / `f02-T3.20-debug.log` |
| 正式包 `run-t07.ps1 -StagedOnly -Keep` | 28/28，19.7 s；冷部署 4.993 s，冻结候选回放 10.306 s。发行原生增量编译 3.002 s，Inno 打包 27.521 s | `f02-t07-final.log` |

正式离线包最终 SHA256 `D042357B90D26DF271BFE0B810F67EAABBAE8AE53099054F15869A324EAFC1A5`，34,179,906 字节。包内 CLI 启动器使用 AutoLang `0ac3eabe25c570a742b89b479384d6f43ca7c3df`，AV 宿主使用 AutoLang `444d891755c290344bd0b8df0de01e973749eca3`、AutoUI `b436658a8dc860219b1ddf17e8cf6660ba1ce5fb`，AV 解析锁 SHA256 `9D3B8343F738B18BE368450F5AF69A2B6C08C8F0B25EA286574B29FE32EF8365`。正式包仅在暂存布局验证，实际并行安装经过的是 AutoInputTest。

stage: work | plan_id: PLAN-009 | plan_revision: r2 | finding: F-02 | task_ids: T-03,T-04 | outcome: pass | worktree: D:/autostack/.wt/input-009/auto-input | commit: 37a72004ad71940d96a94191545f4178532838c0 | next: final review

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 10 | from: work | to: review | status: execution_done | outcome: pass | worktree: D:/autostack/.wt/input-009/auto-input | commit: 37a7200 | next: review

stage: review | review_scope: final | reviewer: acceptance_review（独立上下文，只读） | plan_id: PLAN-009 | plan_revision: r2 | outcome: pass | branch: codex/plan-009-dev | worktree: D:/autostack/.wt/input-009/auto-input | reviewed_commit: 37a72004ad71940d96a94191545f4178532838c0 | reviewed_tree: d966ffe1bd1543f110cdb4e7cdf98b30614702b7 | base: 98c3da6bea280f4b8e377e974d9ae9c756edb3fa | spec_blob: a8e0106c64aeac7ca4df0ec81ad3ea273ae6b77c | next: merge

AC-01 与 AC-04 的 AV/离线包和同机并行安装证据通过。AC-02 与 AC-03 的正常事务、实际 IME 和记事本证据继续有效。独立复审比较本次三文件差异，核对 F-02 的同一 owner 失败/重试原始证据确实走 `via=owner`，重载失败保留日志及备份，重试恢复旧源和旧候选后清理，F-01 保持关闭。复核 Debug 新增用例 20.949 ms、T3.19/T3.20 5.494/3.913 s 及最终包 28/28、19.7 s，复审未重新执行产品测试、桌面或安装。SD-01 与上述行为一致。`touched_goals` 为空，因为本次更新模块规范和短语管理产品入口，没有独立项目目标实体发生变化。AC-06 合入后核实。

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 11 | from: review | to: merge | status: reviewed | outcome: pass | worktree: D:/autostack/.wt/input-009/auto-input | commit: 37a7200 | next: merge

stage: merge | checkpoint: prepared | plan_id: PLAN-009 | plan_revision: r2 | reviewed_commit: 37a72004ad71940d96a94191545f4178532838c0 | delivery_commit: 37a72004ad71940d96a94191545f4178532838c0 | canonical: docs/specs/autoime/phrase-management.md | expected_spec_sha256: 56F2CD28B1C2975505FE992CAF0B9441A39F05961D4FAC4871A263A60B7F041E | next: land

stage: merge | checkpoint: landed | plan_id: PLAN-009 | plan_revision: r2 | branch: main | method: fast-forward | before: 98c3da6bea280f4b8e377e974d9ae9c756edb3fa | delivery_commit: 37a72004ad71940d96a94191545f4178532838c0 | next: canonical verification

stage: merge | checkpoint: canonical_verified | plan_id: PLAN-009 | plan_revision: r2 | canonical: docs/specs/autoime/phrase-management.md | spec_blob: a8e0106c64aeac7ca4df0ec81ad3ea273ae6b77c | spec_sha256: 56F2CD28B1C2975505FE992CAF0B9441A39F05961D4FAC4871A263A60B7F041E | next: archive

合入前后提交、规范 blob 与发布工件的哈希逐一相同。`git diff --check` 通过，复用同一交付提交的 Debug 定向验证和 28/28 暂存结果。最终已验证安装包保存在主检出 `windows/installer/dist/AutoInput-PLAN-009-Setup-x64.exe`，使用单独的文件名保留原本的本地安装包。SHA256 `D042357B90D26DF271BFE0B810F67EAABBAE8AE53099054F15869A324EAFC1A5`，34,179,906 字节。正式版实机保留原安装；交付包待用户按需安装。

stage: merge | checkpoint: archived | plan_id: PLAN-009 | plan_revision: r2 | completion_kind: delivered | archive: docs/plans/archived/009-auto-input-av-phrase-ui.md | checks: archive path, 4 local links, roadmap, 5/6 tasks with cleanup pending | next: cleanup

stage: merge | checkpoint: cleaned | plan_id: PLAN-009 | plan_revision: r2 | outcome: pass | delivery_commit: 37a72004ad71940d96a94191545f4178532838c0 | archive_commit: aae9ac15efef815585a1ad958cbaa9d8bb29ca47 | archive: docs/plans/archived/009-auto-input-av-phrase-ui.md | removed: codex/plan-009-dev, D:/autostack/.wt/input-009, D:/autostack/plan-artifacts/plan-009 | registry: D:/autostack/plan-artifacts/.retention/policy.json | next: done

清理前校验实际检出、已合入祖先、暂存目录属主和 reparse guard。证据摘要已沉淀于本文件。清理后仅保留主检出，正式离线包再次核对同一 SHA256。AC-06 通过，6/6。合入阶段只核对已有结果、代码与工件哈希、归档/链接和临时目录状态，本阶段未重新运行产品测试或新增测试。

stage: goal | plan_id: PLAN-009 | plan_revision: r2 | round: 12 | from: merge | to: done | status: archived | outcome: pass | delivery_commit: 37a7200 | next: done

## 10. 待澄清事项

用户选定 AutoInputTest 并行验收。实机使用原登录账户的普通令牌启动管理器。071 的干净快照、独立标准账户及双账户交叉验证依旧属于其待测环境。已通过最终复审并交付。


### 迁入 AutoInput

保留迁入时的历史调研。实施前核对了 078 交付和[共享引擎架构](../../design/07-auto-input-shared-engine.md)。计划按独立仓编号维护。
