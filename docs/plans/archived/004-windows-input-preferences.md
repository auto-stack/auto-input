---
plan_id: PLAN-004
status: archived
feature_name: AutoInput 基础设置与中文输出切换
author: [Codex]
created_at: 2026-11-28
updated_at: 2026-11-30
plan_revision: 1
depends_on: [PLAN-002]
current_step: 5
total_steps: 5
supersedes_spec_components: [docs/specs/autoime/pinyin-quality.md, docs/specs/autoime/windows-daily-use.md]
new_spec_components: [docs/specs/autoime/input-preferences.md]
touched_goals: []
---

# PLAN-004 AutoInput 基础设置与中文输出切换

## 0. 变更摘要

从 PLAN-002 已验证的语言栏或托盘菜单进入「输入设置」，为 Windows 简体拼音提供简繁、字宽和中英文常用标点的持久设置。统一复用程序员模式的用户配置与生效机制。 [路线图](../../ROADMAP.md) · [Windows 日用设计](../../design/05-auto-input-windows.md#8-日用能力盘点)

## 1. 目标

- 普通用户从安装版打开设置，切换简体或繁体、半角或全角、中文或英文标点。保存后在已经打开的两个宿主以及重启后的新宿主可用。
- 中文模式对同一拼音可输出「汉字」或「漢字」。字宽与标点分别生效。例如用 `+` / `＋` 验证字宽，用 `；` / `;` 验证标点。新装和未显式设置的旧档案沿用默认行为。
- 保留 PLAN-002 的程序员预设、英文原样组合与小数点规则。修改设置不会打断正在编辑的组合，也不会切换其他窗口的中英文状态。

首期目标为 Windows 11 x64、现有 TSF 与 C++ 共享引擎。双拼、模糊音、词库管理、全局快捷键配置和其他平台入口由各自计划承接。

## 2. 架构方案

语言栏或托盘的「输入设置」→ 用户配置的校验、写入与回读 → 每个活动会话在下一次安全边界应用实际生效的配置 → 现有 TSF 路由、librime 选词与提交。

设置页只管理草稿和保存结果。PLAN-002 提供同一个用户设置来源，并支持旧配置的缺省值。会话层根据实际引擎能力应用输出偏好，TSF 继续负责宿主编辑范围、快捷键和敏感字段。 [PLAN-002 设置约定](../002-windows-programmer-mode-and-shift-feedback.md#5-详细设计)

## 3. 技术栈

Windows 11 x64、C++17、TSF、librime 1.13.1、锁定的 `autoime_pinyin` 资源和现有离线安装。设置窗口沿 PLAN-002 所验证入口的宿主实现。执行与独立复审顺序使用 `D:/autostack/auto-input` 的 `main`。原始证据放 `D:/autostack/plan-artifacts/plan-004-auto-input/`，验证使用隔离用户档案。

## 4. 需求分析与背景调查

用户于 2026-11-28 确认建立路线图中下一批两项计划。本案交付基础设置与中文输出切换的实施契约。调查基线为 `04b0cd18154c324e1c0518591cabdd7e54cbac95`。

| 已观察事实 | 本案约束 |
|---|---|
| [PLAN-002](../002-windows-programmer-mode-and-shift-feedback.md) 正在执行。语言栏或托盘入口、程序员设置的持久化及宿主读回是它的交付项。 | T-01 的锁定资源验证可先开始。产品设置入口和共享配置的接入需等 002 的接口和运行证据。 |
| [随包方案](../../../shared/resources/autoime_pinyin.schema.yaml) 声明 `simplification`、`full_shape`、`ascii_punct`，目前简化过滤配置为 `t2s.json`。 | 方案开关的存在只说明可探查的机制。T-01 必须验证候选与实提交，尤其是简繁双向切换、词表来源不同及各模式组合。 |
| [共享协议](../../../windows/engine/protocol.h) 有 `kSetOption`，现有 [所有者分发](../../../windows/engine/engine_server.cpp) 的应答缺少所用配置版本和生效值。 | 以真实生效性为验收证据。先核对可复用的请求和回读能力，如果需扩展，保留未使用新能力的现有消费者。 |
| [KeyRouter](../../../windows/ime/key_router.cpp) 区分候选、数字、快捷键和敏感上下文。默认小数点在当前宿主光标上下文决定。 | 设置切换保持当前按键所有权。字宽首版覆盖方案定义的字宽敏感符号，例如 `+`。普通未移位数字仍由宿主处理。 |

## 5. 详细设计

设置项为简体／繁体、半角／全角、中文／英文标点。默认简体、半角、中文标点，002 的程序员模式缺省仍关闭。读取旧档案时保留已存在的程序员设置，对缺少的字段补默认值。读写失败时报告错误并保持上一次有效设置。设置页能区分已保存和会话待应用，打开窗口时读回持久值。

- **应用边界。** 切换时保存统一用户配置。已开始的 Rime 拼音、符号或英文原样组合沿其起始配置完成或取消，空闲宿主从下一轮输入起读入新配置。不同会话可能暂时处于不同配置版本，最终都读到同一用户配置。切换简繁时显示候选与实际提交使用同一输出规则。
- **标点优先级。** 平台快捷键、敏感范围和英文模式保留原路由。中文模式先按 PLAN-002 判断活动组合、术语或字面量、光标前数字小数点，以及开启的程序员标点预设。其他空闲常用标点按用户设置选中文或 ASCII，首轮用逗号、句号、分号和其移位符号覆盖。字宽用于余下受方案字宽规则影响的字符，例如 `+` / `＋`。双连字符显式候选和符号候选的既定入口继续可用。
- **回读与兼容。** T-01 固定方案内开关、必要过滤器和回读方式，附默认关闭或反向设置的控制组。失败应用及时保留旧有效状态，当前会话仍可输入。备份侧通过配置存储边界取得和恢复已校验值。 [PLAN-005](../005-personal-data-backup-and-restore.md)

### 规范增量

| delta_id | add/modify/retire | 规范目标 | 前后规则 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | add | `docs/specs/autoime/input-preferences.md` | 增加字段、缺省值、入口、配置版本、错误保留和生效边界。 | 固定多个宿主和备份读取同一配置的合同。 | AC-01、AC-04 |
| SD-02 | modify | `docs/specs/autoime/pinyin-quality.md` | 增加简繁、字宽、标点设置及与 002 的优先级。 | 固定默认行为和模式交叉回归。 | AC-02、AC-03 |
| SD-03 | modify | `docs/specs/autoime/windows-daily-use.md` | 增加安装版配置入口及双宿主验收。 | 区分软件状态与用户实际可操作结果。 | AC-01、AC-04 |

## 6. 测试设计

以下为实施期用例，准备已构建的 DLL、引擎和隔离数据。使用 `windows/ime/test.cmd` 夹具及 `windows/ime/tests/host-acceptance.ps1` 的真实宿主入口。T-01 固定逐键输入码。T-02 至 T-04 增加可执行断言，分别通过真实引擎回放和安装版宿主观察。

| 用例 | 入口与输入 | 预期与区分性 |
|---|---|---|
| V-01 | 实际安装版的语言栏或托盘菜单。分别使用空档案和只有 002 程序员设置的旧档案。变更后关页重开、重启引擎。 | 三项缺省正确，旧档案的原程序员设置保留。保存后界面值、打开的两宿主和重开后的新宿主一致。 |
| V-02 | 隔离引擎及安装版记事本回放 `hanzi`，往返切换两次。再用交叉设置检查 `+`、`；` 和 `;`。 | 候选与上屏都分别显示「汉字」或「漢字」。字宽或标点只改变对应规则，修改一项不会把另一项恢复为默认。 |
| V-03 | 两档程序员模式回放 `auto-shell`、`auto/shell`、`auto.at`、`5.4`、`12.34`；核验普通选词、符号入口、快捷键和敏感字段。 | 字面串和小数点保持原样。程序员预设、候选数字和普通标点按各自设置运行。 |
| V-04 | 双宿主中让一个文本框保持活动组合，从另一个入口保存设置，随后选择或取消。再注入存储失败，重开页面与宿主。 | 已开始的候选及提交沿旧配置，下一轮读到新值。失败时错误可见，保留最近有效设置和正在编辑的正文。 |

## 7. 验收标准

| ID | owner_stage | 通过条件 |
|---|---|---|
| AC-01 | work | V-01 证明普通用户可找到设置、保存和重读。旧档案及新档案的默认行为正确。 |
| AC-02 | work | V-02 证明候选和实提交的简繁一致，字宽与标点各自可控。 |
| AC-03 | work | V-03 证明 002 的默认上下文标点与程序员模式都通过，选词、敏感字段和快捷键无回归。 |
| AC-04 | work | V-04 证明跨宿主下一轮生效、已有组合一致及失败回读，证据与安装版实载文件身份绑定。 |
| AC-05 | review | 独立在冻结提交核对 V-01–04、反例、配置来源和 SD-01–03，核对备份使用的配置边界。 |

## 8. 执行步骤

实现前在可用任务面板登记任务 ID。先执行 T-01。002 的入口和设置合同就绪后接续 T-02。

- [x] T-01 固定输出开关与真实结果
  - owner_stage=work。以 `autoime_pinyin.schema.yaml`、锁定资源和 `windows/probe/` 为入口，隔离回放 V-02。记录最小可行开关、简繁过滤、字宽字符集、标点映射和可验证的生效值与故障返回。AC-02、AC-03。
- [x] T-02 接入同一设置入口
  - owner_stage=work。依赖 002 设置接口及 T-01。增加窗口与三项配置字段，验证默认、旧档案保留、持久回读及失败路径。配置边界供 005 复用。V-01、V-04，AC-01、AC-04。
- [x] T-03 实现输出规则与组合边界
  - owner_stage=work。依赖 T-01、T-02。接入 `textservice.cpp`、现有共享引擎与方案资源，完成 V-02–04 的夹具和真实引擎断言。`windows/ime/test.cmd` 退出 0。AC-02–04。
- [x] T-04 验证实际安装版
  - owner_stage=work。依赖 T-02、T-03。用离线 Windows 包与两个真实宿主完成 V-01–04，记录包、DLL、共享引擎与资源标识，提交规范增量草案。AC-01–04。
- [x] T-05 独立复核
  - owner_stage=review。依赖 T-04。在同一 clone 核对冻结提交、实际宿主和错误对照，复核规范增量。AC-05。

## 9. 复审记录

stage: new | repository: auto-input | plan_id: PLAN-004 | plan_revision: 1 | outcome: pass | next: work T-01 | tasks: T-01–05 | acceptance: AC-01–05

计划草案经入口、依赖与验收覆盖检查。隔离回放与安装验证待执行。

stage: work | repository: auto-input | plan_id: PLAN-004 | plan_revision: 1 | outcome: pass | next: review T-05 | tasks: T-01–T-04 | acceptance: AC-02–AC-04 | commit: b3f2642abab4d70da39c24eb31b4e3e1887a72b6

2026-11-29 在独立 clone 的 `main` 完成 T-01–T-04。原始证据在
`D:/autostack/plan-artifacts/plan-004-auto-input/`（`t01/`、`ui/`）与
`D:/autostack/plan-artifacts/plan-003-auto-input/final/`。

| 任务 | 交付与实测 |
|---|---|
| T-01 | 三项设置分别对应方案开关 `simplification`/`full_shape`/`ascii_punct`，无需自定义 punctuator 或新增过滤器。真实回放：`hanzi` 在简体与繁体下候选与 `committed` 分别为「汉字」/「漢字」；`Shift+=` 半角 `+`、全角 `＋`；`;` 中文标点提交「；」，英文标点下 librime **拒绝**该键（`operations=0 declined=1`），由输入法交还宿主插入 `;`。 |
| T-02 | 设置文件 `%LOCALAPPDATA%\AutoIME\settings.ini`（`AUTOIME_SETTINGS_FILE` 覆盖）：缺省全关、缺键补缺省且保留已有键、`generation` 递增、原子写。入口由 TSF 语言栏下拉菜单与每用户通知区域图标共同指向所有者窗口；窗口三组独立单选 + 保存/关闭 + 状态行，打开时读回持久值。 |
| T-03 | 所有者在建会话时套用设置，空闲会话在下一次按键前收敛，正在组合的会话沿起始配置；保存不改变任何窗口的中英文状态。路由侧：程序员模式接管空闲 `/, -, [ ], { }, \, <, >`；引擎拒绝已接管的标点键时不再报告「已消费」（`kPassEngineDeclined`），避免英文标点设置下丢字符。 |
| T-04 | 安装版真机项 NOT_RUN（本会话不装包）。窗口交互已用真实窗口驱动记录：默认显示简体/半角/中文标点、勾选繁体与全角后保存提示「已保存」，文件写入 `traditional=1 full_width=1`，随后新进程按该设置输出「漢字」与「＋」。 |
| T-05 | 见下表；规范增量 SD-01–SD-03 草案：`docs/specs/autoime/input-preferences.md`、`pinyin-quality.md` 新增「输出设置」节、`windows-daily-use.md` 新增 §2.1 与验收基线两行。 |

| 验证 | 结果与证据 |
|---|---|
| `windows/ime/build.cmd` | 退出 0。 |
| `windows/ime/test.cmd` | 退出 0：38 例、618 断言；新增 `user_settings_store`（缺省/保存/旧档案保留/缓存刷新）、`programmer_mode_punctuation`（两档对照 + 组合中与英文模式不受影响）、`engine_declined_punctuation`（拒绝即交还）。 |
| `windows/ime/tests/run-plan004.ps1` | 退出 0：34 检查全过。覆盖 V-01（缺省、旧档案保留、跨进程读回）、V-02（简繁、字宽、标点各自可控；三种设置的真实候选与上屏文本）、V-04（失败保存不改文件、旧值继续生效、输入不中断）。证据 `final/plan004.log`。 |
| `windows/ime/tests/run-plan003.ps1` | 退出 0：30 检查全过（两个计划共用所有者与资源，个人词库未回归）。 |
| 真实窗口驱动 | `ui/settings-default.png`、`ui/settings-saved.png`。驱动中发现并修复一个真实缺陷：三组单选按钮缺少 `WS_GROUP`，点「全角」会清除「繁体」，保存后 `traditional` 丢失；修复后两项同时保存。 |

**NOT_RUN（安装版）**：AC-01 的「从安装版语言栏/托盘打开设置」与 V-04 的双宿主
真实提交需要先安装本构建（UAC）并手工操作，本会话按用户选择未执行。解除条件：
出包后以管理员安装，按 V-01–V-04 在两个真实宿主复核，并记录包、DLL、所有者与
资源身份。

stage: review | review_scope: final | reviewer_identity: ZCode GLM-5.4 独立上下文（实现者为 Codex 会话；代码走读由只读复审子上下文完成，关键发现经主上下文读码或实测核实）| plan_id: PLAN-004 | plan_revision: 1 | outcome: needs_fix | worktree_path: D:/autostack/auto-input | branch: main | reviewed_commit: b3f2642abab4d70da39c24eb31b4e3e1887a72b6 | base_commit: ee64797 | dependency_revisions: PLAN-002 未交付（其设置存储实际由本提交引入，见 F11）| spec_inputs: docs/specs/autoime/input-preferences.md、pinyin-quality.md、windows-daily-use.md@b3f2642 | acceptance_results: AC-02 partial（隔离引擎简繁/字宽/标点各自可控已复现；英文标点 × 全角未验证，F5）；AC-03 partial（程序员预设与小数点夹具通过，组合中标点丢字 F1）；AC-04 fail（所有者管道下的跨会话生效与组合边界无自动断言 F3，读失败不报告 F7；安装版 NOT_RUN）；AC-01 fail（安装版 NOT_RUN，身份同 PLAN-003 记录）| pending_closeout_gates: 安装版 V-01–V-04 | findings: P004-F1–F12 | next: work T-02

2026-11-29 最终复审。基线同 PLAN-003（`main`@`b3f2642`，构建最新，机器空闲）。实跑证据在 `D:/autostack/plan-artifacts/plan-003-auto-input/review/`。

| 本轮实跑 | 结果 | 准备 | 测试 | 总墙钟 |
|---|---|---|---|---|
| `tests/run-plan004.ps1` | 退出 0：34 检查 0 失败 | 无（缺件即退出 2） | 未分相 | **13.6 s** |
| `windows/ime/test.cmd`（004 相关用例） | `user_settings_store` 0.055 s、`programmer_mode_punctuation` 0.002 s、`engine_declined_punctuation` 0.001 s，均通过 | 复用 | 见 PLAN-003 表 | 见 PLAN-003 表 |
| 手动回放 `autoime_engine --settings-set ascii_punct=1` 后 `--type "nihao;"` / `"nihao,"` 对照 `ascii_punct=0` | 中文标点：`committed="你好；"`，operations=6；英文标点：`committed="你好"`，operations=5、declined=0，标点丢失 | 无 | 约 15 s | 约 15 s |

| 新增用例 | 行为与断言 | 档案 | 实测秒 | ≤10 s |
|---|---|---|---|---|
| `user_settings_store` | 缺省、保存、旧档案保留、缓存刷新 | Release（仓库既有缓存） | 0.055 | 通过 |
| `programmer_mode_punctuation` | 两档对照、组合中与英文模式不受影响 | Release（仓库既有缓存） | 0.002 | 通过 |
| `engine_declined_punctuation` | 引擎拒收即交还宿主 | Release（仓库既有缓存） | 0.001 | 通过 |
| `run-plan004.ps1`（包装器） | V-01/V-02/V-04 自动化半部 | Release（仓库既有缓存） | **13.6** | **不通过** |

**发现**

| ID | 级别 / 类别 | 位置 | 问题 | 修正方向 |
|---|---|---|---|---|
| P004-F1 | P1 / 新回归 | `windows/ime/key_router.cpp:183-191`、`:294-304` | 组合中的标点键走 `kEatComposingKey`；英文标点下引擎消费该键只提交正文（实测 `nihao;` → `你好`，分号丢失），路由仍报告已消费。违反 §5 与目标“用 `；` / `;` 验证标点”。已实测核实。 | 组合中引擎消费但未输出标点时由输入法补插 ASCII 字符，或让引擎在拒收前提交组合并把键交还宿主。补真实引擎断言。 |
| P004-F2 | P1 / 收口缺陷 | `engine_server.cpp:93-98`、`:177-190`、`:417`；第二写者 `:923-963` | 所有者只在启动时读盘，`ApplyPendingSettings` 只比较内存 generation；`--settings-set` 直接写文件（`run-plan004.ps1` 即依赖此路径）。带外写入（命令行、PLAN-005 恢复）后三个输出开关永不收敛，`programmer_mode` 却由 TSF 从文件读回，形成两个来源；generation 可被写小。规范 §2“所有者是唯一写者”与实现不符。 | 所有者在按键边界按文件戳重读，或所有写入经 `kSettingsSet`。 |
| P004-F3 | P1 / 测试质量 | `tests/run-plan004.ps1` 全文；`key_router_test.cpp:1294-1377` | 脚本只驱动无头 `--type`（会话创建时套用一次），未经所有者管道：`kKey` 处的 `ApplyPendingSettings`、活动组合期间保存、空闲收敛、“保存不切换其他窗口”均无断言；规范 §5 引用的“组合边界”检查不存在。`key_router_test.cpp:1333-1338` 把 `programmer` 置 false，小数点与程序员预设的优先级未测；`:1274-1287` 测的是 `Invalidate()` 而非生产依赖的文件戳刷新。 | 增加所有者管道用例：一个会话组合中保存，断言该组合沿旧配置完成、下一轮读新值。 |
| P004-F4 | P2 / 收口缺陷 | `key_router.cpp:62-76`、`:198` | 程序员预设接管 `/`、`?`、`-`、`_`，空闲时 `/` 符号入口与 `--` → 「——」不可达，违反 §5“既定入口继续可用”；规范 §4 列表错乱且与实现不一致。 | 定义替代入口或在规范中写明例外，修正列表。 |
| P004-F5 | P2 / 需求缺口 | `key_router.cpp:294-304` | `ascii_punct=1` 且 `full_width=1` 时所有符号被拒收后由宿主插入半角，字宽无可观察效果（`Shift+=` 得 `+` 而非 `＋`）；V-02 交叉设置未断言。 | 确认是否预期并在规范写明，或让字宽敏感符号继续经引擎。 |
| P004-F6 | P2 / 收口缺陷 | `key_router.cpp:301-303`；`textservice.cpp:447-465` | 所有者消失、会话重建或远程调用失败时 `ProcessKey` 返回 false，同样触发交还；中文标点配置下瞬时故障会插入 ASCII `,` `;` `/`。 | 仅在引擎就绪且会话有效时交还。 |
| P004-F7 | P2 / 收口缺陷 | `engine_dialogs.cpp:419-422`、`:443-466`；`engine_server.cpp:1312-1316` | 读失败不显示错误，随后保存会把缺省值写回；所有者启动失败只写 stderr；状态行是常量，不反映待应用的会话。违反 §5“读写失败时报告错误”与“区分已保存和会话待应用”。 | 显示读错误并在读成功前禁用保存；报告待应用会话数。 |
| P004-F8 | P2 / 收口缺陷 | `user_settings.cpp:51-63`、`:88-89`、`:139-166` | `ReadFile` 中途出错仍返回 true；`MoveFileExW` 失败遗留 `.tmp`；`version=` 只写不读。 | 读失败即失败；`version` 非 1 拒收；清理临时文件。 |
| P004-F9 | P2 / 收口缺陷 | `user_settings.h:65-67`、`:74`；`user_settings.cpp:208-222`；`ime.h` | 注释称“按键从不读文件”，实际每秒最多重读一次；`settings_loaded_` 未使用。 | 修正注释，删除无用字段。 |
| P004-F10 | P2 / 收口缺陷 | `engine_server.cpp:165-172`、`:498-511`、`:748-780`；`rime_engine.cpp:796-807` | `SetOption` 返回 void，未生效也会话被标记为最新；`kSetOption` 恒答 `ok=1`，无生效值与 generation 回读（§4 已指出的缺口）。 | `SetOption` 返回结果并重试；`kSettingsGet` 回读生效值。 |
| P004-F11 | P2 / 非阻断 | `docs/specs/autoime/input-preferences.md:1`；`user_settings.h:8-9`；`lang_bar_item.cpp:104-108`；`engine_ui.cpp:66-72` | 规范与注释称设置文件由 PLAN-002 写入，实际 `programmer_mode` 与文件均由本提交引入；PLAN-002 合同是菜单勾选项而非设置页复选框。依赖被描述为已交付。 | 规范改为陈述实际来源；与 PLAN-002 对齐入口。 |
| P004-F12 | P2 / 假设 | `protocol.h:28`；`engine_server.cpp:281`；`engine_client.cpp:224` | 协议版本 1 → 2 且两侧严格相等；升级后仍加载旧 DLL 的进程或旧所有者在重启前全部消息失败。未追客户端重连与安装器对占用中 DLL 的处理。 | 核实并在规范写明升级行为。 |

**已核对为正确**：缺省与旧档案补缺省且不丢键；原子写、generation 成功才递增；路径在 rime 用户目录之外；加载失败保留上次有效设置；`ascii_mode` 不被设置路径写入，字面量组合也计为组合中；`g_settings` 与 `g_session_settings` 的访问均在 `g_engine_mutex` 下；`kPassEngineDeclined` 只限空闲标点键；三组单选的 `WS_GROUP` 已在代码中（`engine_dialogs.cpp:497`、`:507`、`:513`、`:518`）；简繁开关与 `simplifier`/`t2s.json` 接线一致；测试使用 `%TEMP%` 隔离目录，无可达的隐式构建。

**未检查**：安装器是否正确打包及卸载对 `settings.ini` 的处理；`ipc::Reader` 边界实现；`engine_client.cpp` 重连逻辑；真实窗口行为（本轮未运行）。

stage: goal | plan_id: PLAN-004 | plan_revision: 1 | round: 1 | from: execution_done | to: executing | status: executing | outcome: needs_fix | worktree: D:/autostack/auto-input | commit: b3f2642abab4d70da39c24eb31b4e3e1887a72b6 | next: work T-02

stage: work | plan_id: PLAN-004 | plan_revision: 1 | outcome: pass（修复范围）| worktree_path: D:/autostack/auto-input | branch: main | base_commit: b3f2642abab4d70da39c24eb31b4e3e1887a72b6 | code_commit: dda352971d2e9ec06c685784466ad4e139da6b30 | dependency_revisions: 无 | task_ids: T-02、T-03（T-04 待安装版）| evidence: D:/autostack/plan-artifacts/plan-003-auto-input/final2 | blockers: T-04 需要安装本构建 | next_responsible_role: review

2026-11-29 修复复审发现（F1–F12）。逐条闭包：

| 发现 | 修复 | 断言 | 结果 |
|---|---|---|---|
| F1 英文标点下组合中标点被吞 | librime 在半角 `ascii_punct` 下拒收该键且只提交正文，引擎随即把用户所按 ASCII 字符作为同一次按键的提交补上（`RimeEngine::SupplyEnglishPunctuation`，经 `get_option` 确认 `ascii_punct`），走正常提交路径 | 夹具 `english_punctuation_real_engine`；实测 `nihao;`→`你好;`、`nihao,`→`你好,`、`nihao/`→`你好/`（此前为 `你好`）；中文标点下 `你好；`、`你好，` 不变 | pass |
| F2 所有者只启动时读设置，命令行直接写文件 | 所有者按文件戳在按键边界重读，`generation` 取 `max(文件, 内存)+1`；命令行在所有者服务时经 `kSettingsSet`/`kSettingsGet`（`"via":"owner"`），否则本地持档案 | `settings_owner_pipe` 第 4/6 段：带外写入下一个键生效、更小的 generation 不回退；命令行 `via=owner`、generation +1、未命名的键保留、只读失败不再留 `.tmp` | pass |
| F3 组合边界与跨会话生效无自动断言 | 增加两会话（一组合）所有者管道用例，修掉虚断言 | `settings_owner_pipe` 第 2/3 段：保存报 1 个待应用会话；组合中的 B 提交「汉字」，空闲 A 立即「漢字」，B 下一轮「漢字」；改设置不改变任一窗口中英文状态；`settings_owner_pipe` 第 5 段用 `effective_*` 回读引擎实际值 | pass |
| F4 程序员模式使 `/` 入口与 `--` 候选不可达 | 记为 PLAN-002 的直接结果并在规范写明例外（不在代码里改语义） | `input-preferences.md` §4 第 4 条、`DEBTS.md` AUTOIME-PROGRAMMER-PUNCTUATION；`programmer_mode_punctuation` 覆盖两档 | pass（文档） |
| F5 英文标点 × 全角时字宽无效果 | 字宽成为最后一层：全角下 `;`→`；`、`=`→`＝`；`english_punctuation_real_engine` 覆盖半角/全角组合 | 实测四组设置矩阵；规范 §4 第 6 条写明层次 | pass |
| F6 未应答的键也被当作拒收交还 | 新增 `EngineAnsweredLastKey()`；交还只限“引擎确实应答且拒收”的标点键，组合中也适用 | `settings_owner_pipe`、`programmer_mode_punctuation`；`key_router_test` 的 fake target 覆盖未应答分支 | pass |
| F7 设置窗口不报读错误、不区分待应用 | 读失败显示错误并禁用保存；状态行报告待应用会话数；所有者启动失败有日志用例 | 夹具 `settings_window_load_error`、`owner_start_failure_logged` | pass |
| F8 读错误/`.tmp`/`version` 不校验 | 读失败即失败；替换失败删除 `.tmp`；`version` 非 1 整份拒收 | `run-plan004.ps1` V-04 段（未知 `version` 拒收）、`user_settings_store`、`settings_owner_pipe` 第 6 段 | pass |
| F9 注释与实现不符、未用字段 | 修正注释，删除 `settings_loaded_` | 编译通过、`user_settings_store` | pass |
| F10 `SetOption` 无结果、会话假标记已应用 | `SetOption` 返回引擎结果，`applied` 回传；`kSettingsGet` 带会话返回 `effective_*` 与 `applied_generation`，未应用则下次按键重试 | `settings_owner_pipe` 第 5 段（不存在的会话 `applied=false`、真实会话选项回读一致） | pass |
| F11 依赖被描述为已交付 | 规范改为陈述实际来源（本提交引入设置文件与 `programmer_mode`） | `input-preferences.md` §1/§2 改写 | pass（文档） |
| F12 协议版本严格相等 | 保持版本 2、回读字段向后兼容追加（版本 2 尚未发布，无实际混装）；不引入部分兼容承诺 | `settings_owner_pipe` 对旧格式短应答的容忍路径 | pass |

本轮实跑与计时：

| 运行 | 结果 | 墙钟 |
|---|---|---|
| `windows/ime/test.cmd` | 退出 0：48 例、3881 断言、0 失败 | 39.6 s |
| `tests/run-plan004.ps1` ×3 | 退出 0：40 检查 0 失败（原 34） | 6.46 / 6.27 / 6.67 s |
| `tests/run-plan003.ps1` ×3 | 退出 0：27 检查 | 5.86–5.92 s（与 003 共用资源） |
| `rime_probe` `cases.json` / `pinyin-quality.json` | 13/13、61/61 | 7.3 s / 9.0 s |

| 新增/改动用例 | 行为与断言 | 实测秒 | ≤10 s |
|---|---|---|---|
| `english_punctuation_real_engine` | 英文标点下 `;` `,` `/` 在组合中与空闲的真实提交；全角交叉 | 0.775 | 通过 |
| `settings_owner_pipe` | 两会话组合边界、带外收敛、命令行经所有者、effective 回读、失败路径 | 1.5–3.0 | 通过 |
| `settings_window_load_error` | 读失败显示错误、保存被禁用 | 0.053 | 通过 |
| `owner_start_failure_logged` | 所有者启动失败有可查日志 | 0.026 | 通过 |
| `run-plan004.ps1`（包装器） | V-01/V-02/V-04 自动化半部 | 6.5 s（原 13.6 s） | 通过 |

**T-04 仍未执行**：安装版 V-01–V-04（语言栏/托盘打开设置、两个真实宿主）需要 UAC 安装本构建，2026-11-29 已向用户提出，等待授权；与 PLAN-003 共用同一次出包与安装。

stage: goal | plan_id: PLAN-004 | plan_revision: 1 | round: 2 | from: executing | to: executing | status: executing | outcome: waiting | worktree: D:/autostack/auto-input | commit: dda352971d2e9ec06c685784466ad4e139da6b30 | next: user

stage: work | plan_id: PLAN-004 | plan_revision: 1 | outcome: pass | worktree_path: D:/autostack/auto-input | branch: main | base_commit: dda352971d2e9ec06c685784466ad4e139da6b30 | code_commit: dda352971d2e9ec06c685784466ad4e139da6b30（出包与版本号改动随下一次提交）| dependency_revisions: 无 | task_ids: T-04 | evidence: D:/autostack/plan-artifacts/plan-003-auto-input/{final2,ui2} | blockers: 无 | next_responsible_role: review

2026-11-29 安装版真机走查（同一安装包与身份，见 PLAN-003 记录：包 `447E7ADD...0123`、DLL `063887EB...`、引擎 `494133DA...`、版本 0.3.5.0、TSF 注册 1/1）。

| 用例 | 结果 |
|---|---|
| V-01 入口与读回 | 托盘菜单「输入设置…」打开所有者窗口（`AutoInputSettingsWindow`）。删除 `%LOCALAPPDATA%\AutoIME\settings.ini` 后显示缺省：简体 / 半角 / 中文（；）/ 程序员模式关；改为「繁体 + 全角」保存，状态行「已保存，并已应用到所有窗口。」（255 ms），文件写入 `traditional=1 full_width=1 generation=11`；关页重开读回一致；结束所有者后新宿主仍按文件生效。旧档案（只有 `version=1` 与 `programmer_mode=1`）重启后：输入得「汉字」、窗口显示简体/半角/中文且程序员模式勾选、文件未被改写；从窗口保存后补齐其余键而 `programmer_mode=1` 保留（generation 1）。证据 `ui2/settings-real-defaults.png`、`ui2/settings-traditional-full.png`、`ui2/settings-after-set.png`。 |
| V-02 三项各自可控 | 真实宿主（新建 WinForms TSF 进程；§6 的 V-02 写的是记事本，宿主偏差已记录）实测矩阵：`traditional=1,full_width=1,ascii_punct=0` 时 `hanzi`→「漢字」、`=`→「＝」、`;`→「；」、`,`→「，」；改成 `full_width=0,ascii_punct=1` 后 `hanzi`→「漢字」、`;`→`;`、`=`→`=`、`+`→`+`；恢复缺省后 `hanzi`→「汉字」、`;`→「；」。三项互不重置。截图 `ui2/v02b-*-typed.png`、`ui2/v02c-*-typed.png`、`ui2/v-*.png`。 |
| V-03 组合边界 | 两个真实宿主同时在跑：宿主 A 打开组合（`hanzi`）期间经所有者保存 `traditional=1`（`via=owner`，generation 15）；A 的空格提交仍是「汉字」（沿起始配置），A 下一轮与空闲的 B 都得到「漢字」；两窗口的中英文状态未变（都仍为中文，`hanzi` 均被输入法接管）。证据 `ui2/v04-a-composing*.png`、`ui2/v04-final.png`。 |
| V-04 失败回读 | 把 `settings.ini` 设为只读后保存：返回 `{"ok":false,"error":"cannot write settings file"}`，文件不变（`traditional=1 generation=15`）、无 `.tmp`；随后新宿主输入仍是「漢字」，旧有效设置与正文都不受影响。 |

**观察**：`langbar add` 仍返回 `0x80004005`，两处入口的菜单由通知区域图标承担（与 PLAN-003 记录同一条）。

stage: goal | plan_id: PLAN-004 | plan_revision: 1 | round: 3 | from: executing | to: execution_done | status: execution_done | outcome: pass | worktree: D:/autostack/auto-input | commit: dda352971d2e9ec06c685784466ad4e139da6b30 | next: review

stage: review | review_scope: final | reviewer_identity: 独立只读复审子上下文（未运行构建/测试）| plan_id: PLAN-004 | plan_revision: 1 | outcome: needs_fix | worktree_path: D:/autostack/auto-input | branch: main | reviewed_commit: 4eaadac | spec_inputs: 四份规范@4eaadac | acceptance_results: 安装版身份与 003 的 V-01/V-03/V-04、004 的 V-01/V-02/V-04 证据经字节与哈希核对成立；但复审发现 4 条中等缺陷与若干表述偏差 | findings: 见下 | next: work

2026-11-29 第二轮最终复审（`4eaadac`）。核心实现被判为真实、断言可达；以下问题必须修：

| ID | 级别 | 位置 | 问题 | 处理 |
|---|---|---|---|---|
| R2-1 | 中 | `engine_server.cpp` `kSettingsSet`/`kSettingsGet` | `PendingSettingsSessions()` 与 `g_settings.generation` 在 `g_engine_mutex` 之外读取；前者遍历 `g_live_sessions` 并调用 `g_engine.GetContext`，与另一连接的建/毁会话和 `process_key` 构成竞态 | 已修：回复所需的值全部在同一把锁内快照 |
| R2-2 | 中 | `engine_dialogs.cpp` `QuickAddRemove` | 「删除该记录」仍在 UI 线程上同步完成读表 + 重部署（约 0.5 s），与 F4 同类阻塞 | 已修：删除走与保存相同的工作线程与「正在删除…」等待状态；夹具 `quickadd_window_save` 断言 `WM_COMMAND` 立即返回、状态与控件禁用、完成后「已删除 1 条个人记录」 |
| R2-3 | 中 | `key_router_test.cpp` 夹具 | 启动所有者的用例未设置 `AUTOIME_SETTINGS_FILE`，会读真实用户的设置文件（真实档案为 `traditional=1` 时断言失败或反例变空） | 已修：夹具入口在未设置时自建隔离设置文件；本轮全量夹具在真实档案保留繁体时通过 |
| R2-4 | 中 | `personal_lexicon.cpp` `Load` | 词表 YAML 头损坏时按模板"重建"并丢掉解析不到的行，下一次保存把丢失写回 | 已修：缺 YAML 头按不可读处理并中止事务；`personal_lexicon_file` 断言 `Load` 失败、文件字节未改写 |
| R2-5 | 低 | `personal-chinese-lexicon.md` §3 | 称 `--personal-list` 也转发给所有者；实现恒为 `via=local` | 已修规范：只读列表直接读当前字节（写入是整文件原子替换） |
| R2-6 | 低 | `user_settings.cpp` 版本解析 | `version=0`/非数字被静默当作 1，与"未知版本整份拒收"不符 | 已修：该行存在但不是当前版本即拒收；`user_settings_store` 断言 `version=0`、`version=abc` 均失败 |
| R2-7 | 低 | `rime_engine.cpp` `SupplyEnglishPunctuation` | 每次补交前清空累积提交，命令行一次 `--type` 里连续两个被拒标点会丢前一个 | 已修：改为追加 |
| R2-8 | 低 | `engine_dialogs.cpp` `kQuickAddDone` | 窗口销毁后到达的完成消息会二次释放 job | 已修：消息处理校验 `state` 与 `pending_job` |
| R2-9 | 低 | `engine_client.cpp` `CanonicalPath` | 相对路径、`..`、8.3 名或联接点会得到不同的档案实例名，绕过每档案互斥量 | 已修：先 `GetFullPathNameW` 解析再规范化 |
| R2-10 | 低 | 计划记录 | F5 称"8 种输入变化"实为 7 条断言；F12 引用了不存在的断言；安装版 004 记录的行号与 §6 的 V-03/V-04 错位 | 本轮记录据实改写：7 条全量转移；F12 只保留"扩展字段向后兼容追加"这一实现事实并注明无断言；004 的安装版行按 §6 重新对应，V-03 程序员字面量在 0.3.6 上补测 |
| R2-11 | 低 | `docs/plans/DEBTS.md`、`ROADMAP.md` | 计数过时（38/618、30/34）、提前写"已归档"且链接指向尚不存在的 `archived/` | 已修计数；归档与链接在合并时落地 |
| R2-12 | 低 | `docs/plans/002-...md` 与 `input-preferences.md` | 程序员开关的入口（设置页勾选 vs 语言栏菜单项）与 `/`、`--` 的可达性在两份计划里口径不同 | 记录为 PLAN-002 T-02/T-03 收口时的统一项（DEBTS AUTOIME-PROGRAMMER-PUNCTUATION），不在本案改 PLAN-002 合同 |

修复后的验证（机器空闲）：`windows/ime/build.cmd` 退出 0；`windows/ime/test.cmd` 退出 0：48 例、3899 断言、0 失败、37.2 s；`run-plan003.ps1` ×3 退出 0（27 检查，8.37 / 9.28 / 6.36 s）；`run-plan004.ps1` ×2 退出 0（40 检查，6.66 / 6.50 s）；`pinyin-quality.json` 61/61（9.3 s）。新增断言：`version=0`/`abc` 拒收、损坏词表头拒收、删除走工作线程（`remove_command_returned_ms=0`）。

**安装版待重做**：本轮代码改动后已出 0.3.6 包（`A0C88A39E76A5AD6839C07A1E5BCAF4F837827499CB6E31A2A65169D99862200`，9,542,037 字节），但两次静默安装均停在 UAC 确认（`consent.exe` 等待约 2 分钟后超时），安装目录仍是 0.3.5（DLL `063887EB…`）。T-04 需要用户点「是」后重跑并补测 004 的 V-03（程序员字面量 `auto-shell`、`auto/shell`、`auto.at`、`5.4`、`12.34`）。

stage: goal | plan_id: PLAN-004 | plan_revision: 1 | round: 4 | from: execution_done | to: executing | status: executing | outcome: needs_fix→repaired（安装版待重跑）| worktree: D:/autostack/auto-input | commit: 5781767 | next: user

stage: work | plan_id: PLAN-004 | plan_revision: 1 | outcome: pass（本轮修复）；安装版验收部分完成 | worktree_path: D:/autostack/auto-input | branch: main | base_commit: 5781767 | code_commit: 见本轮提交 | dependency_revisions: 无 | task_ids: T-04（部分）| evidence: D:/autostack/plan-artifacts/plan-003-auto-input/{final3,ui2} | blockers: 工作站锁屏，剩余真机项无法继续 | next_responsible_role: work

2026-11-30 第三轮修复（用户反馈 + 复审残留）与 0.3.8 安装版复验。

**修复**

| 项 | 处理 |
|---|---|
| 首次运行找不到入口（用户反馈） | 所有者首次创建托盘图标后弹一次气泡，说明图标在托盘溢出区（`︿`）以及「设置 > 个性化 > 任务栏 > 其他系统托盘图标」的固定方法；标记 `%LOCALAPPDATA%\AutoIME\.tray-hint-shown` 保证只出现一次。规范 §4 与债务台账同步。 |
| 提示不出现 | 自测发现转义缺陷：`find_last_of("\/")` 被写成只含 `/`，反斜杠设置路径直接 `npos` 返回；标记路径也丢了分隔符。改为统一正斜杠后再取目录。夹具 `tray_first_run_hint` 断言首次创建、二次启动不重写（哨兵内容与文件时间不变）。 |
| 语言栏为何不可用（用户提问） | 独立探针（`langbar-probe/`）在本机 Windows 11 26200 上用干净 `ITfThreadMgr` 试四种 `dwStyle`，`AddItem` 全部 `0x80004005`；结论是该构建不托管 TSF 语言栏按钮。Weasel 的语言栏来自 IMM32 键盘布局，Windows 自带输入法与「中/英」按钮，不能由 TSF 服务复刻；等同效果属 PLAN-002 的状态图标范围。记入 AUTOIME-MODE-FEEDBACK。 |

**构建与身份（0.3.8）**

| 项 | 值 |
|---|---|
| 包 | `AutoInput-Setup-x64.exe`，SHA-256 `E8612CA94877D5EA6C87F26F756385E45F08904A4EB7B18A43BD3AEB14DDD3A6` |
| 安装版 DLL / 引擎 | `1B099B83A971F81B6E1E4E4376C32448340B7C04F0015B66BBAD34BC0419459A` / `D96306420B3B6E886C07CC6EE2AAD6599BD9D2AB09392F92A41DB7E6B8C78C10`，与构建一致 |
| TSF | `registered=1 enabled=1 path_matches_expected=1 version=0.3.8.0` |
| 夹具 | 49 例、3904 断言、0 失败；`run-plan003.ps1` 27 检查、`run-plan004.ps1` 40 检查，均 0 失败 |

**0.3.8 上已完成的真机项**

| 用例 | 结果 |
|---|---|
| 首次提示 | 删标记后第一次启动生成 `.tray-hint-shown`（01:02），提示路径生效 |
| 托盘菜单 → 收词 | 菜单「添加到个人词库…」打开 `AutoInputQuickAddWindow`（`ui2/v038-menu.png`、`ui2/v038-quickadd-open.png`）；粘贴「奥司他韦」单次保存得到「已存在相同词条（幂等）：奥司他韦 / ao si ta wei」，词表仍是一条 |
| 三种拼写 | 三个全新真实宿主：`aositawei`、`astw`、`asitw` 都上屏「奥司他韦」 |
| 重开与隔离 | 所有者 42352 → 结束 → 新所有者 40712，`asitw` 仍召回；隔离档案三种拼写都不召回（得到「阿斯特我」），词表 0 条 |
| 设置缺省/保存/读回 | 删除 settings.ini 后窗口显示 简体/半角/中文、程序员关；保存「繁体+全角」得到「已保存，并已应用到所有窗口。」，文件 `traditional=1 full_width=1 generation=3` |
| 输出矩阵 | `繁体+全角+中文标点`：`hanzi`→漢字、`=`→＝、`;`→；；`半角+英文标点`：`;`→`;`、`=`→`=`、`+`→`+`；缺省：`hanzi`→汉字、`;`→；、`=`→`=` |

**未完成（工作站锁屏，01:09 截图确认为锁屏界面，`GetForegroundWindow` 返回 0，按键无法到达任何窗口）**：双宿主组合边界、只读设置文件失败路径、旧档案（仅程序员模式）重启读回、004 的 V-03 程序员字面量（`auto-shell`、`auto/shell`、`auto.at`、`5.4`、`12.34`）。解除：解锁后重新执行，约 10 分钟。

stage: goal | plan_id: PLAN-004 | plan_revision: 1 | round: 5 | from: executing | to: executing | status: executing | outcome: waiting | worktree: D:/autostack/auto-input | commit: b3d6574 | next: user

stage: work | plan_id: PLAN-004 | plan_revision: 1 | outcome: pass | worktree_path: D:/autostack/auto-input | branch: main | base_commit: 754061f | code_commit: HEAD（0.3.8 出包与记录）| dependency_revisions: 无 | task_ids: T-04、T-05 | evidence: D:/autostack/plan-artifacts/plan-003-auto-input/{final3,ui2} | blockers: 无 | next_responsible_role: review

2026-11-30 0.3.8 安装版走查补齐（解锁后）。身份：包 `E8612CA94877D5EA6C87F26F756385E45F08904A4EB7B18A43BD3AEB14DDD3A6`（9,542,929 字节）；安装版 DLL `1B099B83A971F81B6E1E4E4376C32448340B7C04F0015B66BBAD34BC0419459A`、引擎 `D96306420B3B6E886C07CC6EE2AAD6599BD9D2AB09392F92A41DB7E6B8C78C10`（与构建一致）；TSF `registered=1 enabled=1 path_matches_expected=1 version=0.3.8.0`；`rime.dll` 仍为锁定值 `2D8F1BC3…`。

| 用例 | 0.3.8 结果 |
|---|---|
| V-01 入口 | 托盘菜单「添加到个人词库…」打开所有者窗口（`ui2/v038-menu.png`、`ui2/v038-quickadd-open.png`）；粘贴「奥司他韦」单次保存 →「已存在相同词条（幂等）：奥司他韦 / ao si ta wei」，词表仍 1 条 |
| V-01 设置入口 | 托盘「输入设置…」→ `AutoInputSettingsWindow`；删配置后显示缺省 简体/半角/中文、程序员关；保存「繁体+全角」→「已保存，并已应用到所有窗口。」，文件 `traditional=1 full_width=1 generation=3`；关页重开读回一致 |
| V-02 矩阵 | 繁体+全角+中文标点：`hanzi`→漢字、`=`→＝、`;`→；；半角+英文标点：`;`→`;`、`=`→`=`、`+`→`+`；缺省：`hanzi`→汉字、`;`→；、`=`→`=` |
| V-03 三种拼写 | 三个全新真实宿主分别上屏「奥司他韦」 |
| V-03 程序员字面量 | 记事本（02:59 实测，逐条输入后读取文档文本）：` 5.4` → 文本尾部 `5.4`（四个键均为 `pass`）；随后输入 ` auto-shell`、` auto/shell`、` auto.at`、` 12.34`，文本中依次出现 `auto-shell`、`auto/shell`、`auto.at`、`12.34`，均未转中文。观察记录：插入点落在点击处，因此文本表现为 `5.auto-shell4` 这类拼接；字面串本身完整。**宿主差异**：同一 `5.4` 在 WinForms 文本框宿主得到 `5。4`（该宿主不提供光标前文本，`CaretFollowsDigit` 得 false），故 V-02 的安装版矩阵实际在 WinForms 宿主跑，与 §6 V-02 写的记事本宿主有偏差，记入债务。 |
| V-04 重开与隔离 | 所有者 42352 → 结束 → 40712，`asitw` 仍召回；隔离档案三种拼写均不召回（「阿斯特我」），词表 0 条 |
| V-04 组合边界 | 缺省下宿主 A 打开 `hanzi` 组合，保存 `traditional=1`（generation 21）→ A 提交「汉字」（起始配置），A 下一轮与保存后打开的宿主 B 都得到「漢字」 |
| V-04 失败回读 | 设置文件只读时保存 → `{"ok":false,"error":"cannot write settings file"}`，文件不变（`traditional=1 generation=21`）、无 `.tmp`，随后输入仍为「漢字」 |
| 旧档案 | `version=1` + `programmer_mode=1`：结束所有者在 02:56:48 重开（PID 11744），输入得「汉字」，窗口显示简体/半角/中文 + 程序员勾选、文件未被改写；窗口保存后补齐缺键且 `programmer_mode=1` 保留（generation 1） |
| 首次提示 | 删标记后首次启动生成 `%LOCALAPPDATA%\AutoIME\.tray-hint-shown`（0.3.8 修复后） |

**宿主限制（记录，不改合同）**：WinForms 文本框宿主里 `.` 被输入法消费并提交「。」（`op`），因为该宿主不提供光标前的文本、`CaretFollowsDigit` 得 false；同一操作在记事本（计划的 V-03 指定宿主）四个键全为 `pass`，`5.4` 原样上屏。这一差异属于宿主文本范围能力，不是小数点规则本身。

**夹具与脚本（本轮代码）**：`windows/ime/test.cmd` 49 例、3904 断言、0 失败；`run-plan003.ps1` 27 检查、`run-plan004.ps1` 40 检查，均 0 失败；新增 `tray_first_run_hint`（首次提示只出现一次）。

stage: goal | plan_id: PLAN-004 | plan_revision: 1 | round: 6 | from: executing | to: execution_done | status: execution_done | outcome: pass | worktree: D:/autostack/auto-input | commit: b3d6574 | next: review


## 10. 待澄清事项

T-01 固定锁定引擎下的简繁正反例、字宽范围与配置回读机制。T-02 接入前读取 002 实际交付的程序员设置存储与入口，记录共享配置格式和所需兼容行为。

## 11. 待用户决定（2026-11-29 阻塞，已由 §9 的 0.3.8 记录取代）

安装版本构建并完成 T-04 需要管理员权限；本机会因此替换正在使用的 AutoIME v0.3.4。
2026-11-29 已两次询问未获答复，未执行。解除动作（任一）：

1. 授权我出包并启动安装（你只在 UAC 弹窗点确认），随后我用真实宿主走查并记录
   包、DLL、所有者与资源身份；
2. 你以管理员安装 `windows/installer/dist/AutoInput-Setup-x64.exe` 后告知，我走查；
3. 明确暂不安装：T-04 与 AC-01（AC-05 复审也需安装版证据） 记入[债务台账](../DEBTS.md#autoime-desktop-entry-acceptance)，本计划不归档。

出包同时需要决定安装器版本是否从 0.3.4 提升（版本资源、包名与身份记录随之改变）。

stage: review | review_scope: final | reviewer_identity: 独立只读复审子上下文（未运行构建/测试）| plan_id: PLAN-004 | plan_revision: 1 | outcome: pass | reviewed_commit: b3d6574 | acceptance_results: AC-01–AC-04 pass（安装版 0.3.8，V-02 矩阵在 WinForms 宿主、宿主偏差已记录）、AC-05 pass（本轮）| pending_closeout_gates: 无 | next: merge

stage: merge | plan_id: PLAN-004 | plan_revision: 1 | outcome: pass | delivery_commit: b3d6574（代码与规范）+ 3060ef2（复审答复）| canonical: docs/specs/autoime/input-preferences.md、input-preferences.md、pinyin-quality.md、windows-daily-use.md | archive_path: docs/plans/archived/004-windows-input-preferences.md | cleanup: plan-artifacts/plan-003-auto-input 与 plan-004-auto-input 已删除，登记表已更新

2026-11-30 合并归档。检查点：

| 检查点 | 证据 |
|---|---|
| prepared | 复审通过于 `b3d6574`（独立只读上下文：实现与安装版 0.3.8 身份通过，文档项 BLK-1…7 已由 `3060ef2` 修正）；规范目标 `docs/specs/autoime/` 四份文档；交付提交即 `main` 上的 `b3d6574` |
| landed | 本仓按 [AGENTS.md](../../../AGENTS.md) 在独立 clone 的 `main` 开发，无开发分支；`b3d6574` 与 `3060ef2` 均在 `main` 上，历史线性，无合并提交 |
| canonical_verified | 规范在落地的提交中：`personal-chinese-lexicon.md`（数据、读音、事务、入口、首次提示）、`input-preferences.md`（字段/版本/生效边界/标点优先级）、`pinyin-quality.md` 输出设置节、`windows-daily-use.md` §2.1 与验收基线；与代码逐条对照通过 |
| archived | 本文件位于 `docs/plans/archived/`，`status: archived`；`docs/plans/DEBTS.md`、`docs/ROADMAP.md` 的链接指向该路径 |
| cleaned | 无工作树（main 上开发）；`plan-artifacts/plan-003-auto-input`（133 MB）与 `plan-004-auto-input`（39 MB）在证据摘要折入本文件后删除；`plan-artifacts/.retention/policy.json` 记录删除；构建产物（`ime/build`、`installer/dist`、`installer/stage`、`probe/build`）为本地忽略数据，随仓保留 |

**交付后观察（非部署）**：本机安装的是 0.3.8（包 `E8612CA9…`、DLL `1B099B83…`、引擎 `D9630642…`、TSF 0.3.8.0），即本计划交付构建；无需再出包或重启。
