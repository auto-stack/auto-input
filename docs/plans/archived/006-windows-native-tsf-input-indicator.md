---
plan_id: PLAN-006
status: archived
feature_name: AutoInput Windows 原生 TSF 输入指示器与右键菜单
author: [Codex]
created_at: 2026-11-30
updated_at: 2026-11-30
plan_revision: 1
current_step: 7
total_steps: 7
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/input-preferences.md, docs/specs/autoime/personal-chinese-lexicon.md]
new_spec_components: []
touched_goals: []
---

# PLAN-006 AutoInput Windows 原生 TSF 输入指示器与右键菜单

## 0. 变更摘要

按小狼毫的原生 TSF 路径，让 Windows 输入指示器分别显示 AutoInput 品牌和「中／英」模式。按 Shift 或点击模式图标后即时刷新。原生右键菜单打开设置与快速收词，菜单打开、取消和关闭时保留普通文本框的焦点。修复完成后构建离线安装包并在本机验收。 [路线图](../../ROADMAP.md) · [故障台账](../DEBTS.md#autoime-mode-feedback)

## 1. 目标

- 在本机 Windows 11 25H2 x64 中，选中 AutoInput 并聚焦普通文本框时，系统输入指示器显示两个可区分的图标。品牌项标识 AutoInput，模式项显示当前「中」或「英」。常用入口直接在原生指示器上可达。
- 单击 Shift 和左键点击模式图标均通过同一条切换路径。每次只切换一次，图标、实际输出和当前会话一致。在两个普通文本窗口间切换时刷新真实模式。
- 右键点击原生模式图标可见「输入设置…」「添加到个人词库…」。仅查看或取消菜单时，原文本框的焦点、组合及正文保持，任务栏不出现「输入法已禁用」的 ×。选择菜单命令后，交互对话框可以正常获得焦点。密码框和宿主明确禁用场景沿系统规则处理。
- 用同一冻结构建打包、安装并在本机记事本与 WinForms 文本框验证。已有词条、设置、升级身份及按键行为通过回归。

本案主改面为 AutoInput 独立仓的 Windows TSF、安装注册和 Windows 交互。设置和快速收词沿 PLAN-004、PLAN-003 的业务与数据合同。

## 2. 架构方案

- Windows 输入指示器从现有 TSF profile 读取品牌图标。
- TSF 文本服务为当前线程管理器注册 `GUID_LBI_INPUTMODE` 项。该项提供按钮、菜单及 `ITfSource`，由 Windows 订阅图标、菜单和状态。
- Shift 事件和模式按钮左键调用同一服务动作，读取引擎确认后的状态，再同步系统转换位与模式图标。原生右键菜单在当前输入上下文中路由。只有选中设置或收词命令后才转给共享所有者打开对话框。

## 3. 技术栈

Windows 11 x64、现有 C++17 TSF DLL、Win32、共享引擎与 librime、Inno Setup 离线包。首个真机目标为本机 Windows 11 25H2 26200.9974，开工时复核实际 Build 与已安装版本。实施及独立复审在 `D:/autostack/auto-input` 的 `main` 顺序复用，证据放 `D:/autostack/plan-artifacts/plan-006-auto-input/`。自动回归使用隔离用户档案。

## 4. 需求分析与背景调查

用户于 2026-11-30 要求新立原生 TSF 计划，并明确双图标、两种切换方式、原生右键菜单、焦点与本机安装验收。使用 `6980c93769fbbdb3c67745be58075602c5b7357d` 作为规划基线。用户告知 PLAN-002 已完工归档，本机检出仍记录为 `executing`。本案独立接收原生输入指示器范围，后续核对旧计划归档记录。

| 已查证事实 | 本案决策 |
|---|---|
| v0.3.8 的 TSF profile 已启用。已注册键盘、系统托盘及输入模式 compartment 类别。旧 `CLangBarItem` 使用私有 GUID，`QueryInterface` 缺少 `ITfSource`。菜单样式使用的 `0x2` 实际是 `SHOWNINTRAY`。 | 保留原 profile、CLSID、安装器 AppId 与用户数据目录，改用命名样式常量和系统模式项。 [现有注册](../../../windows/ime/register.cpp) · [语言栏项](../../../windows/ime/lang_bar_item.cpp) · [样式常量](https://learn.microsoft.com/en-us/windows/win32/tsf/tf-lbi-style--constants) |
| Windows 11 26200.9974 的同 profile 对照中，无 `ITfSource` 的四组均返回 `E_FAIL`，实现该接口的四组均成功，且收到 `AdviseSink`，`GetItem` 和 `OnUpdate` 均通过。 | 缺失的 COM 接口是现有注册失败的本机原因。探针只验证注册和订阅，T-01、T-06 还要观察系统实际渲染。证据副本 `D:/autostack/plan-artifacts/plan-006-auto-input/tsf-indicator-recheck/matrix.log`，SHA-256 `10F00302388ADB7962C82C52A81246B3B96DCF1FADEEA9957936A916157A2383`。 |
| 小狼毫 0.17.4 在 TSF 层使用 `GUID_LBI_INPUTMODE`、`ITfSource`、`OnUpdate` 和转换模式 compartment。Microsoft 区分 profile 品牌图标与现代输入指示器的模式图标。 | 采用同一路径的新项，让 Windows 托管两个图标。 [小狼毫 TSF 模式项](https://github.com/rime/weasel/blob/0.17.4/WeaselTSF/LanguageBar.cpp) · [小狼毫 profile 注册](https://github.com/rime/weasel/blob/0.17.4/WeaselTSF/Register.cpp) · [Microsoft 输入指示器规范](https://learn.microsoft.com/en-us/windows/apps/design/input/input-method-editor-requirements) |
| 0.3.8 的独立引擎通知图标由 `Shell_NotifyIconW` 创建，切换文字是灰色提示。菜单显式调用 `SetForegroundWindow` 激活另一个进程中的无文本控件窗口。截图记录了 ×，尚无右键瞬时焦点对照。 | 这条普通托盘路径解释了图标位置和菜单不可切换。T-01 同步捕获前台、TSF 文档焦点与 ×，检验失焦推断。 [应用托盘实现](../../../windows/engine/engine_ui.cpp) |
| 设置、收词和读回已有实现，当前独立仓另有 PLAN-005 正在改动共享引擎与安装器。 | 接续已提交的工作基线，产品实现与另一执行者顺序使用 main。纯探针可在隔离目录准备。 [设置规范](../../specs/autoime/input-preferences.md) · [收词规范](../../specs/autoime/personal-chinese-lexicon.md) |

## 5. 详细设计

- **品牌与模式。** 品牌来自 Windows profile 及实际随包 DLL 图标资源，保留注册身份。T-01 确认证据充分的 profile 注册方式及图标索引，必要时采用 `ITfInputProcessorProfileMgr::RegisterProfile`。模式项使用 `GUID_LBI_INPUTMODE` 和明确的 `TF_LBI_STYLE_BTN_*`。按各实际 TSF 激活实例注册和移除，平衡 `AdviseSink` 与 `UnadviseSink` 的引用，测试停用、重激活和多线程宿主。T-02 以可重复激活替代进程静态一次尝试。
- **同一切换与确认。** Shift 保留已有 CUAS 和常规按键去重。按钮左键绑定有效文本上下文并调用同一路径。引擎确认生效后才更新当前模式、转换 compartment 的 `TF_CONVERSIONMODE_NATIVE` 与 `ITfLangBarItemSink::OnUpdate`。保留转换标志的其他位。`ascii_mode` 保持会话内状态，切到英文仍保留选中的 AutoInput profile。失败、失焦或过期回调不显示旧确认结果。Windows 图标绘制和实际按键上屏分别取证。
- **保焦点的原生菜单。** 在目标 Windows 上确认真实右键路径。使用 TSF 负责的 `ITfMenu`，或在系统只转发 `TF_LBI_CLK_RIGHT` 时，按小狼毫的方式用当前 TSF 文档的活动视图窗口作为菜单宿主。打开和取消均不激活独立引擎窗口，也不写禁用状态。保留设置与收词的已有打开和失败返回语义。独立应用托盘在目标原生路径下不作为默认入口，验收不依赖用户固定普通应用图标。旧入口的兼容处理由 T-01 固定并记录。
- **保护编辑与敏感范围。** 截图里的虚假禁用和真实禁用分别用普通可编辑框与密码框做正反例。菜单期间不对原文或组合做补写。模式、菜单和焦点判断绑定同一会话代次，两个窗口快速切换时不用过期目标。普通输入、选词、程序员设置和快捷键继续沿已有入口。

### 规范增量

| delta_id | add/modify/retire | 规范目标 | 前后规则 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | modify | `docs/specs/autoime/windows-daily-use.md` | 补原生两图标、引擎确认后刷新、焦点与实际安装验证；单输入法配置中系统收起品牌选择项。 | 固定系统入口和会话责任。 | AC-01–05 |
| SD-02 | modify | `docs/specs/autoime/input-preferences.md` | 把目标 Windows 的设置入口绑定到原生模式项右键菜单。 | 用户能从任务栏稳定进入已有设置。 | AC-03、AC-05 |
| SD-03 | modify | `docs/specs/autoime/personal-chinese-lexicon.md` | 通过同一原生菜单进入已有收词，记录独立应用托盘的兼容边界。 | 保留操作与已有数据。 | AC-03、AC-05 |

## 6. 测试设计

V-01–05 是实施期用例。先用 `windows/ime/test.cmd` 固定逻辑回归，再用 `windows/ime/tests/host-acceptance.ps1` 和真实桌面操作验证。新增的 HWND、TSF 文档代次、图标通知等观察只采集结构数据。对照当前 0.3.8 和修复版，记录同一窗口中打开、取消和选择菜单的差异。

| 用例 | 入口与反例 | 可观察通过条件 |
|---|---|---|
| V-01 原生两图标 | Win+Space 选 AutoInput，在记事本与 WinForms 文本框验证。比较仅托盘入口、仅注册成功这两个旧现象。 | 系统输入指示器实显品牌和模式两项，普通托盘溢出区无需参与。重建 TSF 服务后仍显示，无重复项。 |
| V-02 真实模式 | 在两宿主用 Shift 和模式按钮左键，各做「中→英→中」。同时记录模式响应与实际输入。复验 Shift 组合键、自动重复、旧焦点回调和失败设置。 | 每次有效动作只切一次。英文输入逐字直通，切回后 `nihao` 可选「你好」。图标和当前宿主一致，失败或过期结果不会刷新为错误状态。 |
| V-03 菜单与焦点 | 在普通非空文本框打开原生右键菜单，记录打开前、展示中与 Esc 取消后前台、输入焦点和 TSF 上下文。分别选设置和收词。 | 显示菜单时保留文本框输入上下文，× 不出现，取消后继续原组合。选操作后分别打开正确对话框。一次保存合成词后用真实宿主召回。 |
| V-04 禁用与回归 | 普通文本框与 WinForms 密码框比较，对有输入范围限制的上下文验证。回放 `5.4`、`auto-shell`、普通中文标点及两档程序员设置。 | 普通输入无伪禁用。真实敏感与宿主禁用依旧直通，无候选或学习。切换和右键不影响原有设置、标点及数据。 |
| V-05 安装版身份 | 原地升级并跑最后一轮 V-01–04。核对构建包、安装文件、宿主实际加载的模块、TSF 注册与锁定数据。 | 同一版本和对应哈希可追溯。既有个人词库与配置保留。实机截图、交互记录和按键回放指向同一冻结包。 |

## 7. 验收标准

| ID | owner_stage | 通过条件 |
|---|---|---|
| AC-01 | work | V-01 在两个实际宿主证明原生两图标。`AddItem`、`GetItem` 与重新激活结果具备可复验记录。 |
| AC-02 | work | V-02 证明 Shift、左键、状态变化和实际输入一致，动作恰好一次。 |
| AC-03 | work | V-03 证明原生右键的两项可达，菜单展示期间仍保留普通文本框焦点和组合，无虚假禁用 ×。 |
| AC-04 | work | V-04 证明真实敏感字段仍直通及既有输入和数据兼容。 |
| AC-05 | work | V-05 证明修复已打包并本机安装，检查包与实际加载身份后走完全部真实宿主用例。 |
| AC-06 | review | 独立复核冻结提交、实机证据和 SD-01–03。验证反例能区分只修注册、只改托盘和忽略编辑焦点的实现。 |

## 8. 执行步骤

实现前在可用任务面板登记任务 ID。T-01 可先在隔离目录补证。共享文件的产品写入在当前执行者完成后进行。

- [x] T-01 固定原生指示器与右键对照
  - owner_stage=work。复用隔离矩阵，固定 profile 图标材料、实际系统菜单回调、普通框与密码框的焦点轨迹。记录旧版 × 的已证实原因或剩余差异。V-01、V-03、V-04，AC-01、AC-03、AC-04。
- [x] T-02 注册品牌与原生模式项
  - owner_stage=work。依赖 T-01。在 `lang_bar_item.*`、`textservice.cpp` 与必要的 `register.cpp`、资源处完善注册、`ITfSource` 及停用清理。让安装和注册测试核对原身份。V-01，AC-01。
- [x] T-03 统一中英文切换与刷新
  - owner_stage=work。依赖 T-02。沿 `key_router.cpp`、`textservice.cpp` 和已有模式接口，绑定实际引擎状态、转换位及图标通知。V-02、V-04，AC-02、AC-04。
- [x] T-04 接入保焦点的原生右键菜单
  - owner_stage=work。依赖 T-01、T-02。实现实际右键链，复用 `OpenSettings`、`OpenQuickAdd`；协调 `engine_ui.cpp` 的应用托盘默认入口。验证菜单保存焦点及真实禁用反例。V-03、V-04，AC-03、AC-04。
- [x] T-05 跑隔离夹具和回归
  - owner_stage=work。依赖 T-02–04。沿 `windows/ime/test.cmd` 与专项回放验证注册生命周期、键鼠一致、迟到回调、敏感范围和设置。退出 0 并记录结果。V-01–04，AC-01–04。
- [x] T-06 打包安装与本机验收
  - owner_stage=work。依赖 T-05。按安装器 README 准备并调用 `windows/installer/build.cmd`，运行 `run-t07.ps1`，安装冻结版本并用 `verify_registered.exe` 核对。实际记事本、WinForms 和任务栏复验 V-01–05，记录包、DLL、所有者哈希、当前 Windows Build、实载身份及截图。AC-01–05。
- [x] T-07 独立复核
  - owner_stage=review。依赖 T-06。在同一独立 clone 复核冻结提交、失败对照和规范增量。AC-06。

## 9. 复审记录

stage: new | repository: auto-input | plan_id: PLAN-006 | plan_revision: 1 | outcome: pass | next: work T-01 | tasks: T-01–07 | acceptance: AC-01–06

已核对本机探针、上游源码、计划范围与验收映射。真机双图标、菜单焦点、产品修复及打包安装是实施期任务。

stage: work | plan_id: PLAN-006 | plan_revision: 1 | outcome: pass | worktree_path: D:/autostack/auto-input | branch: main | base_commit: d533c7047501b21d68ab400ab84b0762bd3a21b2 | code_commit: e534d1a4677ee811921c5a86f768303947003699 | dependency_revisions: windows/installer/bundle-manifest.json | task_ids: T-01–06 | next_responsible_role: review T-07

- **T-01/T-02**　安装版在记事本和 WinForms 均收到 `AdviseSink`，`AddItem` 返回 `0x00000000`。先只启用 AutoInput，系统显示模式项；临时启用第二个键盘后，两个宿主各显示独立品牌与「中／英」项，验收后恢复原输入列表。旧独立托盘菜单激活引擎窗口的代码和旧版 × 截图已保留，旧版出现 × 的瞬时焦点尚无同步记录。新版直接观测了 Win32 前台、键盘焦点、TSF 上下文和输入指示器名称。
- **T-03/T-04**　两个宿主分别用 Shift 和左键往返中英文，拉丁字母直通，取消带组合的右键菜单后仍可选「你好」。菜单期间两项可见，前台与键盘焦点不变，原生模式保持可用。两个命令打开并激活对应窗口。隔离档案的收词对话框保存「奥司他韦」并显示引擎确认，另开 WinForms 后可用 `astw` 和 `asitw` 召回。旧会话的即时恢复与真机全拼选词差异另记债务。 [收词会话验证缺口](../DEBTS.md#autoime-quickadd-live-session)
- **T-05**　`windows/ime/test.cmd` 49 例、3910 项通过，`run-plan004.ps1` 42 项通过。实际 WinForms 输入回归 26 项通过，包括 `5.`、`5.4`、`12.34`、英文标点和中文选词。标准 Win32 Edit 的 TSF 组合缓冲区读不到周边文字时，限于当前线程、前台普通 Edit 控件读取光标前一字符。安装版密码框的直接按键回归通过。
- **T-06**　Windows 11 25H2 x64，Build 26200.9974。v0.3.11 离线包升级完成，`run-t07.ps1` 27 项通过，`verify_registered.exe` 确认原档案身份与启用状态。WinForms 和记事本加载该 DLL；设置窗与已安装 CLI 均确认 PLAN-007 的简体、半角、中文标点、程序员模式开启。读取前后无设置文件。

证据目录 `D:/autostack/plan-artifacts/plan-006-auto-input/`。双宿主见 `native-checks-0311.log`（53 项通过）、`WinForms.png`、`Notepad.png`。独立 WinForms 召回见 `native-recall-checks-0311.log`（7 项通过）。安装与回放见 `install-0311.log`、`offline-package-0311.log`、`fixture-final-0311.log`、`winforms-regression-0311.log`、`settings-0311.log`、`fresh-installed-defaults-0311.log`。安装包 SHA-256 `F90909AE94DBB47D6ABEE5AC345A4EEF407A32AD0CF0757F1E4C748547295708`，安装的 DLL `AD37E1A11BA6A8DE2D7C8B38D3F6CDE79AFBE6358F40E660AA40FB1BA28E67C2`，引擎 `96A5E22CCFC976264662F7A1F925C645C630495AC3B507F365D871F5B097BC53`。

stage: review | review_scope: final | reviewer_limit: 同一 Codex 会话按冻结源码、安装文件身份和原始记录重新核验，无第二审查员 | plan_id: PLAN-006 | plan_revision: 1 | outcome: needs_fix | reviewed_commit: 532f609383b19e74c3a30b756f7b59f951a1d2c3 | branch: main | base_commit: d533c7047501b21d68ab400ab84b0762bd3a21b2 | dependency_revisions: windows/installer/bundle-manifest.json | next: work T-06

- AC-01–04：冻结的双宿主原始记录 53/53，核对了品牌与模式两项、两套往返切换、菜单展示期间的键盘焦点、组合续选和密码框直通。安装包回放 27/27，夹具 49 例、3910 项为本次复核复用证据。AC-05/06 因 F-006-01 暂缓。规范增量核对了三份已提交源文件，原生入口描述与实机证据一致。
- **F-006-01（T-06，AC-05/06）**：新增的 `windows/ime/tests/host-acceptance.ps1 -NativeIndicator` 双宿主验收入口缺少逐例计时；`native-checks-0311.log` 单从创建到最后写入已为 26.5585168 秒，尚未包括完整准备和退出。该入口违反新增测试含准备、子流程和清理 ≤10 秒的规约。原日志 SHA-256 `788338105788493BDB27FEB9E0A019FBBDFE91D76919E68836822EDCAF84B630`。修复后用同一安装 DLL、相同 WinForms/记事本与双输入法配置保留原功能断言，单独计量测试入口、各用例及准备清理。无需重跑无关引擎全套作为修复判断。

stage: review | review_scope: final | reviewer_limit: 同一会话以修复提交和实际安装版重验 | plan_id: PLAN-006 | plan_revision: 1 | outcome: pass | reviewed_commit: ab95b74504b774bb02d99926a492486bd1109870 | findings: F-006-01 closed | acceptance_results: AC-01–06 pass | next: merge

修复将两个宿主各自变为完整有界测试入口，准备已编译的隔离档案和所有者单独计时（11.8269609 秒）。`host-acceptance.ps1 -NativeIndicator -NativeHost <WinForms|Notepad> -NativeProfile <profile>` 每个进程独立检查真实任务栏双图标、Shift 双向切换、点击双向切换、英文直通、右键不抢焦点和取消后原组合提交。WinForms 另检查设置窗口、收词窗口、四项缺省和密码框。收词保存及实际召回复用同一 v0.3.12 安装版的 PLAN-008 证据。

| 安装版宿主 | 断言 | 用例 / 脚本 / 外部进程总耗时 | 原始日志 SHA-256 |
|---|---:|---|---|
| WinForms | 32/32 | 6.359354 / 6.971080 / 7.423618 秒 | `F5E5170B6889649C94FEDA29CDE4FE95FC97CD1B0503F34A96859DAE00195AA8` |
| 记事本 | 25/25 | 3.441643 / 4.146120 / 4.466796 秒 | `761BA491300FCDF186B93A4CC17DA6F944363E1ACEBDDE5FA5F8043357B01E16` |

两次修复试跑保留在证据目录。一次 WinForms 的重复菜单点击过早，调整回焦和等待后菜单选择通过。另一次实际用例 6.629263 秒、脚本 7.596127 秒，外部进程总计 24.0001069 秒，保留为慢启动对照。最终重验的进程、脚本、用例分别观察，限定入口均低于 10 秒。已安装 0.3.12 的注册、包 27/27 和 DLL/引擎身份复用 PLAN-008 同包证据。临时第二键盘已经恢复原设置。

stage: merge | plan_id: PLAN-006 | plan_revision: 1 | completion_kind: delivered | checkpoint: archived | delivery_commit: ab95b74504b774bb02d99926a492486bd1109870 | archive: docs/plans/archived/006-windows-native-tsf-input-indicator.md

本仓使用产品主检出，交付提交已在线性祖先链中。未注册原始证据目录 `plan-006-auto-input` 保留待登记对账。

## 10. 待澄清事项

实施、复核与归档完成。收词后的组字和三种拼法见 [PLAN-008](008-windows-quick-add-session-recovery.md)。
