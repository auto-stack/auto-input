---
plan_id: PLAN-003
status: archived
feature_name: AutoInput 个人中文词库与托盘快速收词
author: [Codex]
created_at: 2026-11-27
updated_at: 2026-11-30
plan_revision: 1
current_step: 6
total_steps: 6
supersedes_spec_components: []
new_spec_components: [docs/specs/autoime/personal-chinese-lexicon.md]
touched_goals: []
---

# PLAN-003 AutoInput 个人中文词库与托盘快速收词

## 0. 变更摘要

在 Windows 右下角 AutoInput 托盘图标的右键菜单加入「添加到个人词库…」。用户粘贴完整词条，读音明确时保存一次即可。只有读音有歧义时，窗口才要求用户确认读音。一个词条使用一个标准拼音音节序列，交由现有拼音方案召回全拼、简拼和全简混输。 [产品路线](../../ROADMAP.md#autoime-quick-add-phrase)

## 1. 目标

- 普通用户可在实际安装版右键打开收词窗。打开后聚焦词条框，支持直接粘贴完整文本并保存。词条正文以用户看到和确认的文本为准。
- 「奥司他韦」一次保存后，在另一真实文本窗口分别用 `aositawei`、`astw`、`asitw` 召回并选择同一条个人词，结束输入法共享引擎并重开后仍可用。
- 只在有多个合理读音时请用户确认。正常流程无触发码输入框；由当前方案生成不同拼写的候选。
- 个人词库可持久写入、复核和删除，保存失败有明确反馈，保留草稿与此前有效词库。

首期交付 Windows 11 x64、现行 C++ TSF 和共享引擎。完整词库管理窗口、文本文件批量收词、全局快捷键和从其他应用自动读取选区留作后续。显式短码由现有短语管理器维护，输入时分段造词由 PLAN-076 承接。 [短语管理规范](../../specs/autoime/phrase-management.md) · [图形管理草案](../074-auto-input-av-phrase-ui.md) · [分段造词草案](../076-auto-input-segment-selection-learning.md)

## 2. 架构方案

```text
AutoInput 托盘菜单 → 收词小窗 → 本地读音判定 → 当前用户的词库事务
                                              ↓
                          单一共享引擎所有者应用并核验自然候选
                                              ↓
                           一个持久词条 → 全拼、简拼、全简混输
```

窗口只收集词条与必要的读音确认。词库层管理「文本 + 标准拼音音节」，共享引擎负责应用、部署和召回验证。拼音方案负责按键序列解析与排序，普通同码候选在同一候选体系内竞争。

## 3. 技术栈

Windows 11 x64、现有 TSF/Win32 宿主、C++ 共享引擎、librime 1.13.1 和 `autoime_pinyin`。开发与独立复审依次使用 `D:/autostack/auto-input` 独立 clone 的 `main`。回放使用隔离词库，原始证据放 `D:/autostack/plan-artifacts/plan-003-auto-input/`。T-01 绑定实际 Git、DLL、资源及读音来源版本。

托盘交互复用 PLAN-002 定义的单一用户桌面会话入口。T-01 和 T-02 的读音及词库验证可先做。T-03 与真机验收需要已能打开的真实托盘入口。如果 PLAN-002 只在部分宿主注册回退图标，T-01 确认如何在同一入口上提供本案的常规右键路径。图形管理器、ACE AV 所有者迁移与 AutoOS 桌面直连均非前置。 [PLAN-002 托盘边界](../002-windows-programmer-mode-and-shift-feedback.md#windows-菜单与设置边界)

## 4. 需求分析与背景调查

用户于 2026-11-27 要求新建 PLAN-003，合并个人中文词库与托盘快速收词，并指定「奥司他韦」的三种拼写及重开验收。本轮创建计划与路线链接。起草基线为 `a5b07f4a949219644564a3f60a486c2d7b04d1a7`。

| 来源 | 当前事实与适用范围 |
|---|---|
| [自然拼音规范](../../specs/autoime/pinyin-quality.md)与[现有方案](../../../shared/resources/autoime_pinyin.schema.yaml) | 项目术语和常用词通过拼音译码进入候选。主方案和术语依赖方案共享简拼代数，可以从规范音节派生多种输入形式。 |
| 隔离回放记录 | 用本机 librime 1.13.1，在术语词表副本加入单条「奥司他韦 / `ao si ta wei`」。无显式短语码的测试中，`aositawei`、`astw`、`asitw` 均为首选。该结果验证现有译码机制。个人词库写入、托盘入口和重开是本案新增验收面。 |
| [显式短语事务](../../specs/autoime/phrase-management.md#部署事务)与[共享引擎](../../design/07-auto-input-shared-engine.md) | 短语事务已有检查旧版本、备份、部署、校验新会话和回滚机制。共享引擎是同一用户数据根的唯一可写所有者。 |
| [图形短语管理器](../074-auto-input-av-phrase-ui.md) | 已规划编辑、删除和部署反馈。其现行业务面为显式短语，PLAN-003 定义自然拼音个人词库和最小托盘收词入口。 |

## 5. 详细设计

### 托盘小窗和读音判定

用户在 AutoInput 托盘菜单点击「添加到个人词库…」后打开小窗，默认聚焦词条输入框。读音可唯一确定时，点击保存直接进入事务。系统给出多个合理读音时，只在同一小窗让用户选择读音，确认即继续本次保存。结果未决时显示等待状态，部署失败或忙时保留当前词条与确认的读音。取消和关闭未提交草稿不写入。

T-01 选择可离线随包部署的读音来源，记录版本、授权、词组读音优先级和多音字判据。先判定经验证的整词读音，再使用可确定的单字音节。存在合理歧义时提示候选读音。遇到缺少读音数据或超出支持范围的词条，说明具体原因并保留输入。验证主要场景中「奥司他韦」会直接得到 `ao si ta wei`。词条长短与字符支持边界由 T-01 从现有译码能力和读音材料验证后记录。

### 词条、召回和持久化

每条记录只持久化实际文本和规范化的拼音音节。相同文本与读音的重复保存幂等。不同读音或同拼音的其他词条可独立维护。同一记录在拼音方案中派生下列输入形式。

| 输入 | 解析示例 | 结果 |
|---|---|---|
| `aositawei` | `ao + si + ta + wei` | 「奥司他韦」 |
| `astw` | `a + s + t + w` | 「奥司他韦」 |
| `asitw` | `a + si + t + w` | 「奥司他韦」 |

T-01 固定用户数据目录内的可版本化个人中文词库和自然拼音译码接法，优先复用术语译码所用拼音代数。新词只写个人数据。随包术语、显式短语、英文术语和引擎学习库各自沿已有所有者管理。第一阶段记录同码候选实际名次，验收以三种拼写均能选中例词为准。

个人词库由当前用户、当前档案的受控事务写入，沿已有部署协调复用备份、校验、版本发布和回滚。共享引擎存在时由所有者协调生效。新会话核到当前操作的词条才显示「已加入」。冲突说清可重试条件，失败恢复前一可用版本。测试受控的删除入口可以只删除指定个人记录；如果同名词存在于内置词典，仍按内置规则召回。复杂词库管理可以后续复用该入口。

### 规范增量

| delta_id | add/modify/retire | 规范目标 | 前后规则 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | add | `docs/specs/autoime/personal-chinese-lexicon.md` | 从显式短码与随包术语各自管理，扩为个人中文词条、读音判定、自然召回、部署事务和托盘收词 | 为个人词库和未来管理入口固定复用合同 | AC-01–06 |

本案完善个人词条输入，没有新增目标 ID。计划阶段只记录拟议规范。

## 6. 测试设计

以下用例待执行。T-01 提供隔离可行性探针，T-02、T-03 实现可回放入口，T-04 运行安装版真实宿主走查。复用仓内 `windows/probe/rime_probe.cpp` 的候选证据和 `windows/ime/tests/host-acceptance.ps1` 的真实宿主判定。构建与准备显式执行，回放消费已构建产物。新增自动化单例含自身准备和清理不超过 10 秒，人工桌面走查独立计时。

| 用例 | 设置与入口 | 可观察判据 | AC |
|---|---|---|---|
| V-01 托盘粘贴 | Windows 实际安装版右键托盘图标，选择「添加到个人词库…」，粘贴「奥司他韦」并保存 | 打开后词条框有焦点，正文原样显示。只进行一次保存，该词无需读音确认和键入短码，出现经验证的成功反馈 | AC-01 |
| V-02 歧义与取消 | 同一窗口用 T-01 绑定的有歧义词，并用明确读音词对照 | 有歧义时只询问读音，取消无写入。选定读音后保存对应规范音节。明确读音词直接进入事务 | AC-02 |
| V-03 三种拼写 | 在独立用户档案从 UI 保存例词一次，读取持久记录。另一真实文本窗口新建组合，依次输入 `aositawei`、`astw`、`asitw` | 个人记录只有一条 `ao si ta wei`，三种输入均出现可选的「奥司他韦」并可实际提交。用未收词的隔离档案或受控自然词典排除内置同名词造成的假阳性，禁止显式短语遮盖 | AC-03 |
| V-04 重开 | 核对旧共享引擎进程退出，从真实输入宿主重新启用同一档案 | 确认新引擎进程读取同一条个人词；无需再保存，三种拼写均能再次召回。另一个独立档案的个人记录为空 | AC-04 |
| V-05 事务与同码 | 重复保存、两宿主交错提交或删除，另注入发布/校验失败 | 重复项只有一条，既有同码词仍可选。失败显示失败并保留草稿，前一份活跃词库和其他用户数据可继续使用。删除只作用于指定个人记录 | AC-05 |

T-01 用真实候选与个人档案对照，防止将术语词表副本的试验结果当作个人词库交付。T-04 记录具体输入、候选位置、实际提交、用户档案与引擎进程身份。

## 7. 验收标准

| ID | owner_stage | 通过条件 |
|---|---|---|
| AC-01 | work | V-01 在真正安装的 Windows 托盘右键菜单完成打开、粘贴和单次保存，例词无后续输入码或读音提示。 |
| AC-02 | work | V-02 证明自动读音与歧义流程。离线来源和版本可复核，确认后保存规范音节，取消无写入。 |
| AC-03 | work | V-03 证明一个个人记录产生 `aositawei`、`astw`、`asitw` 三种真实自然候选并可上屏。 |
| AC-04 | work | V-04 证明重开共享引擎后在同一用户档案三种拼法都可用，另一个测试档案保持隔离。 |
| AC-05 | work | V-05 证明持久化、幂等、同码保留、删除和失败恢复，并具备旧数据兼容的实测证据。 |
| AC-06 | review | 独立复核冻结提交、隔离回放、安装版托盘链和 SD-01。明确以实际个人记录及新旧引擎进程身份支持结论。 |

## 8. 执行步骤

实现前在可用任务面板登记任务 ID。先执行 T-01。词库路线可以在托盘入口交付前推进。

- [x] T-01 验证读音与自然词库
  - owner_stage=work。绑定离线读音来源、锁定资源和重开回放。验证例词无需确认、真实歧义对照、个人词库模式及托盘入口的可用边界。AC-02/03。
- [x] T-02 实现个人词库事务
  - owner_stage=work。依赖 T-01。实现词条写入、自然召回、幂等、删除、共享所有者重载和失败恢复。完成 V-03–05 的引擎侧断言。AC-03–05。
- [x] T-03 实现托盘快速收词
  - owner_stage=work。依赖 T-01、T-02 与可用的托盘入口。实现粘贴、明确读音直接保存、歧义确认和保存反馈。完成 V-01、V-02。AC-01/02。
- [x] T-04 验证真实宿主与重开
  - owner_stage=work。依赖 T-02、T-03。检查实际安装版身份，按 V-01、V-03、V-04 从托盘保存并对照三种拼写与重开。AC-01/03/04。
- [x] T-05 固定交付证据与规范增量
  - owner_stage=work。依赖 T-01–04。记录隔离回放、候选、安装及进程身份，提交实现结果与 SD-01 草案。AC-01–05。
- [x] T-06 独立复核快速收词
  - owner_stage=review。依赖 T-05。在同一 clone 复核冻结提交、个人记录、真实候选、重开和规范增量。AC-06。

## 9. 复审记录

stage: new | repository: auto-input | plan_id: PLAN-003 | plan_revision: 1 | outcome: pass | next: work T-01 | tasks: T-01–06 | acceptance: AC-01–06

计划阶段验收为合同、编号和链接检查。产品实现与计划用例待执行。

stage: work | repository: auto-input | plan_id: PLAN-003 | plan_revision: 1 | outcome: pass | next: review T-06 | tasks: T-01–T-05 | acceptance: AC-02–AC-05 | commit: b3f2642abab4d70da39c24eb31b4e3e1887a72b6

2026-11-29 在独立 clone 的 `main` 完成 T-01–T-05。原始证据在
`D:/autostack/plan-artifacts/plan-003-auto-input/`（`t01/`、`t02/`、`ui/`、`final/`）。

| 任务 | 交付与实测 |
|---|---|
| T-01 | 读音来源锁定为随包朙月词库（`data/luna_pinyin.dict.yaml`，SHA-256 前 16 位 `DC15421F70E80B5D`，962,079 字节）。候选音节逐条回放真实 librime，只保留确实产出该词的读音。「奥司他韦」→ `ao si ta wei`（单一读音，无需确认）；「长大」/「行业」→ 两个验证召回读音，进入确认流程；拉丁词条按具体原因拒收。隔离回放：个人词表加一条 `ao si ta wei` 后 `aositawei`/`astw`/`asitw` 整表名次均为 1（`t01/run3.log`），空档案为 0（`t01/run-negative.log`）。 |
| T-02 | `autoime_personal` 依赖方案 + 用户词表 + `script_translator@autoime_personal`；词表按用户数据管理（缺失才投放、计入个人数据身份、不覆盖）。事务在所有者内完成：写表 → 重部署 → 全拼回放核验 → 失败恢复原字节并重部署。幂等、受控删除、单写者。 |
| T-03 | TSF 语言栏下拉菜单（`TF_LBI_STYLE_BTN_MENU`）与每用户通知区域图标指向同一实现；窗口由所有者创建。真实窗口驱动：打开聚焦词条框、单次保存成功、多音字出现读音列表、二次保存写入所选读音、空词条提示、失败保留草稿（`ui/quickadd-*.png`）。 |
| T-04 | 安装版真机项 NOT_RUN：本会话不装包（需 UAC 与桌面走查），安装后按 V-01/V-03/V-04 手工复核托盘右键、双宿主三种拼写与重开。引擎侧等价证据见下。 |
| T-05 | 见下表。规范增量 SD-01 草案：`docs/specs/autoime/personal-chinese-lexicon.md`。 |

| 验证 | 结果与证据 |
|---|---|
| `windows/ime/build.cmd` | 退出 0（Debug）。TSF DLL `autoime_ime.dll`、所有者 `autoime_engine.exe`、夹具 `autoime_fixture.exe` 全部重建。 |
| `windows/ime/test.cmd` | 退出 0：38 例、618 断言、0 失败、71.4 s；隐私审计通过。新增 `personal_reading_source`、`personal_lexicon_file`、`personal_transaction_engine`（三种拼写 rank=1、幂等、删除后不再召回）、`personal_transaction_rollback`（只读词表保存失败后字节不变、旧记录仍召回）、`engine_declined_punctuation`。证据 `final/fixture.log`。 |
| `windows/ime/tests/run-plan003.ps1` | 退出 0：30 检查全过。覆盖 V-02（明确/歧义/拒收）、V-03（一次保存 + 语料 5/5 + 空档案负例）、V-04（新进程读同一条记录、三种拼写仍可用）、V-05（幂等、只读失败、旧表与召回保留、受控删除）。证据 `final/plan003.log`。 |
| `shared/tests/personal-lexicon.json` + `rime_probe` | 5/5（含普通拼音与术语控制）。`shared/tests/cases.json` 13/13、`pinyin-quality.json` 61/61 未回归。证据 `final/probe-cases.log`、`final/probe-quality.log`。 |
| 真实窗口驱动 | 词条框聚焦、单次保存提示「已加入个人词库并核验召回：奥司他韦 / ao si ta wei」；「长大」列出 `chang da` / `zhang da` 并提示再次保存；确认后写入所选读音。截图 `ui/quickadd-saved.png`、`ui/quickadd-ambiguous.png`。 |

**NOT_RUN（安装版）**：AC-01 的「实际安装版托盘右键 → 粘贴 → 单次保存」与 V-04 的
真实宿主重开需要先取得 UAC 授权安装本构建并以桌面会话手工操作，本会话按用户选择
未执行。解除条件：`windows/ime/build.cmd` + `windows/installer/build.cmd` 出包后
以管理员安装，再按 V-01/V-03/V-04 手工复核；届时把包与 DLL 身份补入本表。

stage: review | review_scope: final | reviewer_identity: ZCode GLM-5.4 独立上下文（实现者为 Codex 会话；代码走读由两个只读复审子上下文分计划完成，关键发现经主上下文读码或实测核实）| plan_id: PLAN-003 | plan_revision: 1 | outcome: needs_fix | worktree_path: D:/autostack/auto-input | branch: main | reviewed_commit: b3f2642abab4d70da39c24eb31b4e3e1887a72b6 | base_commit: ee64797 | dependency_revisions: PLAN-002 未交付，无运行依赖 | spec_inputs: docs/specs/autoime/personal-chinese-lexicon.md@b3f2642 | acceptance_results: AC-02 pass（隔离回放复现）；AC-03 partial（引擎侧 pass；个人语料须先经事务保存才 5/5，未做前置时 3 例 fail，见 F13）；AC-04 partial（新进程读回 pass，安装版重开 NOT_RUN）；AC-05 fail（F1/F2/F6）；AC-01 fail（安装版 NOT_RUN：本机安装版 DLL `74DD14E4…`、引擎 `9386BDE3…` 与本次构建 `CA2DA353…` / `B1BDF502…` 不同）| pending_closeout_gates: 安装版 V-01/V-03/V-04 | findings: P003-F1–F13 | next: work T-02

2026-11-29 最终复审。基线：`main`@`b3f2642`，代码树无未提交实现；`windows/ime/build.cmd` 与 `windows/probe/build.cmd` 退出 0（ninja 无需重编，源码早于二进制）；复审前无其他构建或测试进程。本轮实跑证据在 `D:/autostack/plan-artifacts/plan-003-auto-input/review/`。

| 本轮实跑 | 结果 | 准备 | 发现 | 测试 | 总墙钟 |
|---|---|---|---|---|---|
| `windows/ime/test.cmd` | 退出 0：38 例 618 断言 0 失败 | 2 s | 含在内 | 40.9 s | 40.9 s |
| `rime_probe` `cases.json` | 13/13 | 复用 | 未分相 | 未分相 | 未分相（部署 3.9 s） |
| `rime_probe` `pinyin-quality.json` | 61/61 | 复用 | 未分相 | 未分相 | 未分相（部署 4.0 s） |
| `rime_probe` `personal-lexicon.json`（空档案） | 2/5，三个 `personal-*` 失败，符合负例预期（F13） | 复用 | 未分相 | 未分相 | 未分相（部署 3.9 s） |
| `tests/run-plan003.ps1` | 退出 0：30 检查 0 失败 | 无（缺件即退出 2） | 未分相 | 未分相 | **64.8 s** |

| 新增用例 | 行为与断言 | 档案 | 实测秒 | ≤10 s |
|---|---|---|---|---|
| `personal_reading_source` | 朙月词库 SHA-256、明确/歧义/拒收读音 | Release（仓库既有缓存） | 0.069 | 通过 |
| `personal_lexicon_file` | 词表读写、幂等、按读音删除 | Release（仓库既有缓存） | 0.015 | 通过 |
| `personal_transaction_engine` | 真实引擎三种拼写 rank=1、幂等、删除 | Release（仓库既有缓存） | **16.643**（工作阶段首次 28.079） | **不通过** |
| `personal_transaction_rollback` | 只读保存失败后字节不变、旧记录仍召回 | Release（仓库既有缓存） | 9.190（工作阶段首次 24.722） | **不通过**（以首次结果计） |
| `run-plan003.ps1`（包装器） | V-02–V-05 自动化半部 | Release（仓库既有缓存） | **64.8** | **不通过** |

**发现**

| ID | 级别 / 类别 | 位置 | 问题 | 修正方向 |
|---|---|---|---|---|
| P003-F1 | P0 / 收口缺陷 | `windows/engine/personal_service.cpp:42-60`，调用点 `:147`、`:193` | 回滚 `RestoreFile` 用 `std::wstring(path.begin(), path.end())` 逐字节加宽路径；用户目录含非 ASCII（中文用户名）时回滚打到错误路径。`WriteFile`、`MoveFileExW`、重部署返回值全部未检查，失败静默。 | 改用本文件已有的 UTF-8 `Wide()`；检查每个返回值并把回滚失败写入 `detail`。主上下文读码核实。 |
| P003-F2 | P1 / 收口缺陷 | `personal_lexicon.cpp:36-48`、`:152-157` | `ReadAll` 打开或读取失败时 `Load` 返回 true 且 `existed_=false`，被当作“从未保存过”；下一次成功提交会用只含新词的表覆盖旧表，且无原字节可回滚。 | 只把 `ERROR_FILE_NOT_FOUND` / `PATH_NOT_FOUND` 视为不存在，其他失败中止事务且不写。已核实。 |
| P003-F3 | P1 / 需求缺口 | `engine_server.cpp` `RunHeadless`（`:975-1221`）对 `:1285-1296` | `--personal-add` / `--personal-delete` 不取每用户互斥量，直接读写同一用户目录，与服务中的所有者并发时丢记录；违反规范 §3“命令行也经所有者写入”。 | 命令行操作转发给运行中的所有者（`kPersonalAdd` / `kPersonalDelete`），或取同一互斥量。 |
| P003-F4 | P1 / 需求缺口 | `engine_dialogs.cpp:186-243` | 保存（读音判定 + 写表 + 全量重部署 + 核验）同步跑在 `WM_COMMAND` 内，期间没有先显示等待状态；同一 `g_engine_mutex` 上的所有宿主按键一并阻塞。违反 §5“结果未决时显示等待状态”。 | 先置等待状态，把事务移出 UI 线程，或至少在开始前完成一次绘制。已核实。 |
| P003-F5 | P2 / 测试成本 | `key_router_test.cpp:1549-1616`、`:1380-1451`；`rime_engine.cpp:353`、`:393-405`；`deployment.cpp:196-200`、`:423-432`、`:493` | 慢用例成因：每次保存触发全量维护（`InitializeAndMaintain(true)`）；个人词表计入 `CurrentPhraseVersion` 后每次保存都重拷全部受管文件并清空 `build/`。`personal_transaction_engine` 跑 3 次全量，`rollback` 跑 2 次。 | 词库单独变更走非全量维护路径（待验证 librime `start_maintenance(False)` 只重编变更词典），跳过 `build/` 清空；用例共用已编译档案。 |
| P003-F6 | P1 / 测试质量 | `key_router_test.cpp:1424-1425`；`run-plan003.ps1:156-160` | 只读属性让 `Commit` 在 `MoveFileEx` 处就失败，从未到达重部署与 `RestoreFile`；“部署成功但未召回”分支零覆盖（F1 因此漏过）。`:1443` 的 `Rank>0` 对未重部署的引擎恒真。 | 增加写入后的可注入失败点，断言恢复字节一致、旧词召回、新词不召回。 |
| P003-F7 | P2 / 测试质量 | `key_router_test.cpp:1602-1609` | “只删除指定记录”只有一个记录，无法观察过度删除。 | 加入互为前缀的两词（奥司 / 奥司他韦），删其一，断言另一条保留。 |
| P003-F8 | P2 / 收口缺陷 | `personal_lexicon.cpp:69-74`；`personal_service.cpp:49-59` | `MoveFileEx` 失败后遗留 `.tmp` / `.restore`。 | 失败路径删除临时文件。 |
| P003-F9 | P2 / 质量 | `personal_reading.cpp:329-354` | 每次解析读音都全量扫描约 960 KB 词表。 | 加载时建整词索引。 |
| P003-F10 | P2 / 质量（假设） | `personal_service.cpp:143`、`:156` | 核验用未规范化的读音拼按键（`AO SI` → 带移位重放），可能把合法词条判为失败并回滚。仅命令行。 | 使用 `Add` 规范化后的读音。 |
| P003-F11 | P2 / 需求缺口 | `engine_dialogs.cpp:187-195`；`personal_reading.cpp:203-208` | 粘贴文本带尾随换行或空格时被拒为“只支持汉字”。 | 校验前去掉首尾空白。 |
| P003-F12 | P2 / 质量 | `protocol.h:73`；`engine_server.cpp:686-689`、`:737-739` | `kPersonalList` 注释与实际应答不一致，且吞掉加载错误恒答 `ok=1`；`kOpenUi` 在 UI 线程不可用时仍答 `ok=1`。 | 如实报告。 |
| P003-F13 | P2 / 证据 | `shared/tests/personal-lexicon.json` | 语料以前置“先经事务保存一次”为条件，空档案直接跑为 2/5（本轮实测，负例符合预期）。T-05 记录的“5/5”依赖手工准备的个人表，复现步骤未写入计划。 | 在计划里写明复现命令，或让 `run-plan003.ps1` 输出可直接回放的档案。 |

**已核对为正确**：写入走临时文件 + `MoveFileEx(REPLACE_EXISTING | WRITE_THROUGH)`；幂等与按读音独立；删除为精确匹配；词条只收 1–12 个 CJK 码点、读音只收 a–z 和空格，无 YAML 注入面；管道读取有界、`kHello` 先校验同用户 SID；个人操作与 UI 回调均持 `g_engine_mutex`；`enable_sentence` 全关，核验召回是强证据；TSF GUID、安装器 AppId 未动，`autoime_personal` 为依赖方案，缺失才投放模板，回滚清理新 `.bin`；测试全部使用 `%TEMP%` 隔离目录，无可达的隐式构建。

**未检查**：安装器对两个新资源文件的打包；真实窗口与托盘行为（本轮未运行）；所有者 600 s 空闲退出是否会关闭未提交的收词草稿；librime 非全量维护的实际耗时。

stage: goal | plan_id: PLAN-003 | plan_revision: 1 | round: 1 | from: execution_done | to: executing | status: executing | outcome: needs_fix | worktree: D:/autostack/auto-input | commit: b3f2642abab4d70da39c24eb31b4e3e1887a72b6 | next: work T-02

stage: work | plan_id: PLAN-003 | plan_revision: 1 | outcome: pass（修复范围）| worktree_path: D:/autostack/auto-input | branch: main | base_commit: b3f2642abab4d70da39c24eb31b4e3e1887a72b6 | code_commit: dda352971d2e9ec06c685784466ad4e139da6b30 | dependency_revisions: 无 | task_ids: T-02、T-03、T-05（T-04 待安装版）| evidence: D:/autostack/plan-artifacts/plan-003-auto-input/{repair,repair/round2,final2} | blockers: T-04 需要安装本构建 | next_responsible_role: review

2026-11-29 修复复审发现（F1–F13）。逐条闭包：

| 发现 | 修复 | 断言（夹具用例 / 验收段） | 结果 |
|---|---|---|---|
| F1 回滚路径逐字节加宽、返回值不检查 | `RestoreFile` 走 `Wide()`，检查创建/写入/flush/替换，失败原因写进 `detail`；`AUTOIME_PERSONAL_TEST_FAIL_VERIFY=1` 提供可达的回滚注入点 | `personal_transaction_restore`：档案在 `…恢复-<pid>` 下，回滚后字节与保存前逐字节相同、旧词召回、新词不召回、无 `.tmp`/`.restore` | pass |
| F2 读表失败被当作“从未存在” | 只有 `ERROR_FILE_NOT_FOUND`/`PATH_NOT_FOUND` 视为缺失，其余失败中止事务且不写 | `personal_transaction_rollback`：表以 `FILE_SHARE_DELETE` 占用时增删均失败、字节不变、条目数不变；`personal_lexicon_file`：`Load` 返回 false | pass |
| F3 无头命令行绕过所有者互斥 | 档案互斥量 + 转发：所有者服务时经 `kPersonalAdd/Delete/List`，输出 `"via":"owner"`；否则 `"via":"local"` | `personal_headless_owner`（所有者侧实时会话召回新词、旧词不召回；关闭后 `via=local`）、`personal_headless_local` | pass |
| F4 保存在 UI 线程同步执行、无等待状态 | `QuickAddStart` 先置「正在保存…」并 `UpdateWindow`+`RedrawWindow`，事务在工作线程，完成消息回 UI；UI 线程不持 `g_engine_mutex` | `quickadd_window_save`：`WM_COMMAND` 16 ms 返回（<250）、保存中控件禁用、关闭等待 ≥250 ms | pass |
| F5 每次保存全量重编译（慢用例） | 个人词表不再计入 `CurrentPhraseVersion`；新增构建戳（资源/短语标记、用户 yaml、librime 版本、共享数据、构建产物清单），戳匹配时非全量维护，校验失败回退全量；`default.custom.yaml` 内容相同不再重写 | 单次保存 3797–6486 ms → 702–863 ms；`personal_build_stamp`/`personal_build_stamp_upgrade` 覆盖 8 种输入变化各自触发全量 | pass |
| F6 回滚分支零覆盖 | 见 F1 注入点 | `personal_transaction_restore` | pass |
| F7 删除只测单条 | 加「奥司」与「奥司他韦」互为前缀 | `personal_transaction_engine`：删「奥司」只移除一条，另一词三种拼写仍召回 | pass |
| F8 失败遗留临时文件 | `WriteAllAtomic`/`RestoreFile` 失败清理 | `personal_lexicon_file`（替换失败后无 `.tmp`）、两个引擎用例（无 `.tmp`/`.restore`） | pass |
| F9 每次解析全表扫描 | 加载时建整词索引 | `personal_reading_source`（不了→`bu le`/`bu liao`；长大无整词条目；单字行仍命中） | pass |
| F10 未规范化读音用于核验 | 先规范化再核验 | 实测确认原缺陷（`shifted_rank=0`）；`personal_transaction_engine` 以 `"AO SI TA WEI"` 保存成功、存储为小写 | pass |
| F11 粘贴空白被拒 | `TrimText` 用于解析、保存、删除、窗口与命令行 | `personal_reading_source`、`personal_transaction_engine`（`\r\n奥司他韦 \t` 幂等命中）、窗口驱动步骤 1/3 | pass |
| F12 列表吞错误、打开 UI 恒 ok | 列表 `ok=0`+原因；`RequestUi` 返回 bool，`kOpenUi` 如实回答 | `personal_headless_owner`（占用表 → 列表返回「无法读取」）、`personal_headless_local`、无 UI 线程时 `!RequestUi` | pass |
| F13 语料 5/5 依赖手工档案 | 脚本打印重建与回放命令，`-Keep` 保留档案 | 按打印命令重放：`{"total":5,"pass":5}` | pass |

本轮实跑与计时：

| 运行 | 结果 | 墙钟 |
|---|---|---|
| `windows/ime/build.cmd`、`windows/probe/build.cmd` | 退出 0（增量） | 2.7 s / 1.7 s |
| `windows/ime/test.cmd` | 退出 0：48 例、3881 断言、0 失败 | 39.6 s |
| `tests/run-plan003.ps1` ×3 | 退出 0：27 检查 0 失败 | 5.87 / 5.86 / 5.92 s |
| `tests/run-plan004.ps1` | 退出 0：40 检查 | 6.3–6.7 s（与 004 共用资源） |
| `rime_probe` `cases.json` / `pinyin-quality.json` | 13/13、61/61 | 7.3 s / 9.0 s |

| 新增/改动用例 | 前后（ms） | ≤10 s |
|---|---|---|
| `personal_transaction_engine` | 14485.7 → 3753.2 | 通过 |
| `personal_transaction_rollback` | 9645.1 → 1927.1 | 通过 |
| `personal_transaction_restore`（新） | — → 2895.0 | 通过 |
| `personal_headless_local`（新） | — → 2881.7 | 通过 |
| `personal_headless_owner`（新） | — → 3287.5 | 通过 |
| `personal_build_stamp`（新） | — → 2903.0 | 通过 |
| `personal_build_stamp_upgrade`（新） | — → 5193.8 | 通过 |
| `quickadd_window_save`（新） | — → 496.5 | 通过 |
| `run-plan003.ps1`（包装器） | 64.8 s → 5.9 s | 通过 |

注：中途有几次计时（最长 31.7 s）与另一会话的 PLAN-1142/1097 任务（`cargo`、`prepare-gen1.exe`、`tools/cycle.sh`，17:43–18:36 启动）重叠，属资源等待，不计入脚本耗时；上表为无竞争运行。构建类型为 Release 是仓库既有 `build/CMakeCache.txt`（`build.cmd` 与 `CMakeLists.txt` 都不指定），非本次改动引入，留作后续统一在 `build.cmd` 明确。

**T-04 仍未执行**：安装版 V-01/V-03/V-04 需要 UAC 安装本构建并按桌面走查，2026-11-29 已向用户提出，等待授权。解除动作：用户确认后 `windows/ime/build.cmd` + `windows/installer/build.cmd` 出包（需同时决定是否把安装器版本从 0.3.4 提升）→ 管理员安装 → 按 V-01/V-03/V-04 走查并记录包、DLL、所有者与资源身份。

stage: goal | plan_id: PLAN-003 | plan_revision: 1 | round: 2 | from: executing | to: executing | status: executing | outcome: waiting | worktree: D:/autostack/auto-input | commit: dda352971d2e9ec06c685784466ad4e139da6b30 | next: user

stage: work | plan_id: PLAN-003 | plan_revision: 1 | outcome: pass | worktree_path: D:/autostack/auto-input | branch: main | base_commit: dda352971d2e9ec06c685784466ad4e139da6b30 | code_commit: dda352971d2e9ec06c685784466ad4e139da6b30（出包与版本号改动随下一次提交）| dependency_revisions: 无 | task_ids: T-04 | evidence: D:/autostack/plan-artifacts/plan-003-auto-input/{final2,ui2} | blockers: 无 | next_responsible_role: review

2026-11-29 安装版真机走查（用户授权出包并安装）。身份：

| 项 | 值 |
|---|---|
| 安装包 | `windows/installer/dist/AutoInput-Setup-x64.exe`，9,542,475 字节，SHA-256 `447E7ADDC44DC1AD74502254574D8B5E74A075FA3BD849F363C298DDF1060123`；静默安装退出 0，13 s，含每用户预部署（`autoime_deploy` 退出 0）与输入法列表启用 |
| 安装版 `autoime_ime.dll` | SHA-256 `063887EB2BF4D7C746578D23A08A8A3DD74D1491B491E98EBE62A21A47FA8166`，与构建逐字节一致；`FileVersion/ProductVersion 0.3.5.0` |
| 安装版 `autoime_engine.exe` | SHA-256 `494133DA51CB293E5A004972E8E07C70A1177B5711695F4C39D5ECEBFFEC4E6F`，与构建一致 |
| `rime.dll` | SHA-256 `2D8F1BC3...9C45B`，与 `bundle-manifest.json` 锁定值一致 |
| TSF 注册 | `verify_registered.exe`：`registered=1 enabled=1 path_matches_expected=1 version=0.3.5.0` |
| 所有者 | `--serve --resources-dir "C:\Program Files\AutoIME\resources" --user-data-dir "C:\Users\zhaop\AppData\Local\AutoIME\rime"`；重启序列（按 `Name=autoime_engine.exe` 查询）PID 34064(22:10:13) → 58080(22:18:14)；0.3.8 上 42352 结束 → 40712(01:03:30) 重启后 `asitw` 仍上屏「奥司他韦」。复审指出这些 PID 在宿主日志里也以 TSF 宿主的身份出现（进程号复用），因此引擎重启的**主证据**取 `run-plan003.ps1` V-04：新引擎进程读取同一条记录且三种拼写可用；上表截图只作旁证 |

| 用例 | 结果 |
|---|---|
| V-01 托盘粘贴 | 右键通知区域图标「AutoInput 输入法」→ 菜单「添加到个人词库…」→ 所有者创建「添加到个人词库」窗口；粘贴「奥司他韦」（`Ctrl+V`）后单次点击「保存」，状态行先「正在保存…」（253 ms）后「已加入个人词库并核验召回：奥司他韦 / ao si ta wei（已核验召回（全拼 aositawei 第 1 位））」（773 ms），无读音确认、无短码输入。证据 `ui2/quickadd-pasted-real.png`、`ui2/quickadd-saved-real.png`。 |
| V-03 三种拼写 | 真实 WinForms TSF 宿主（各新建进程）×3，分别输入 `aositawei`、`astw`、`asitw` 后空格提交，三次上屏都恰为「奥司他韦」（候选第 1 位，截图 `ui2/v-*-typed.png`、`ui2/v-*-committed.png`）；真实档案 `autoime_personal.dict.yaml` 只有一条 `奥司他韦 / ao si ta wei / 100`。 |
| V-04 重开与隔离 | 结束所有者 34064 后新宿主拉起新所有者 58080，`asitw` 仍上屏「奥司他韦」（`ui2/v-after-restart-committed.png`）；另一隔离档案（`AUTOIME_RIME_USER_DATA_DIR` 指向空目录）三种拼写都不召回「奥司他韦」（得到内置「阿斯特我」），该档案词表 0 条。 |

**观察（不在验收面）**：本机 TSF 语言栏仍报 `langbar add hr=0x80004005`，入口由每用户通知区域图标承担且该图标收在溢出区（需先点「显示隐藏的图标」），与 [DEBTS AUTOIME-DESKTOP-ENTRY-ACCEPTANCE](../DEBTS.md) 的 (A) 一致；空隔离档案首次启动时，部署未完成前的第一轮按键会原样交给宿主（安装版对真实档案已预部署，日常不触发）；两个不同用户档案的所有者会各自创建图标（正常单档案使用不会出现）。

**出包前提变化**：本机已卸载小狼毫，`C:\Program Files\Rime\weasel-0.17.4\data` 为空。本次从 `D:/autostack/plan-artifacts/plan-079/weasel-payload` 取回全部 15 个锁定文件（逐个 SHA-256 与 `bundle-manifest.json` 一致）并以 `AUTOIME_WEASEL_ROOT` 指向该目录出包。见债务台账 AUTOIME-PACKAGING-PAYLOAD。

stage: goal | plan_id: PLAN-003 | plan_revision: 1 | round: 3 | from: executing | to: execution_done | status: execution_done | outcome: pass | worktree: D:/autostack/auto-input | commit: dda352971d2e9ec06c685784466ad4e139da6b30 | next: review

stage: review | review_scope: final | reviewer_identity: 独立只读复审子上下文（未运行构建/测试）| plan_id: PLAN-003/PLAN-004 | plan_revision: 1 | outcome: needs_fix | worktree_path: D:/autostack/auto-input | branch: main | reviewed_commit: 4eaadac | spec_inputs: 四份规范@4eaadac | acceptance_results: 安装版身份与 003 的 V-01/V-03/V-04、004 的 V-01/V-02/V-04 证据经字节与哈希核对成立；但复审发现 4 条中等缺陷与若干表述偏差 | findings: 见下 | next: work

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

stage: goal | plan_id: PLAN-003 | plan_revision: 1 | round: 4 | from: execution_done | to: executing | status: executing | outcome: needs_fix→repaired（安装版待重跑）| worktree: D:/autostack/auto-input | commit: 5781767 | next: user

stage: work | plan_id: PLAN-003 | plan_revision: 1 | outcome: pass（本轮修复）；安装版验收部分完成 | worktree_path: D:/autostack/auto-input | branch: main | base_commit: 5781767 | code_commit: 见本轮提交 | dependency_revisions: 无 | task_ids: T-04（部分）| evidence: D:/autostack/plan-artifacts/plan-003-auto-input/{final3,ui2} | blockers: 工作站锁屏，剩余真机项无法继续 | next_responsible_role: work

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

stage: goal | plan_id: PLAN-003 | plan_revision: 1 | round: 5 | from: executing | to: executing | status: executing | outcome: waiting | worktree: D:/autostack/auto-input | commit: b3d6574 | next: user

stage: work | plan_id: PLAN-003 | plan_revision: 1 | outcome: pass | worktree_path: D:/autostack/auto-input | branch: main | base_commit: 754061f | code_commit: HEAD（0.3.8 出包与记录）| dependency_revisions: 无 | task_ids: T-04、T-05 | evidence: D:/autostack/plan-artifacts/plan-003-auto-input/{final3,ui2} | blockers: 无 | next_responsible_role: review

2026-11-30 0.3.8 安装版走查补齐（解锁后）。身份：包 `E8612CA94877D5EA6C87F26F756385E45F08904A4EB7B18A43BD3AEB14DDD3A6`（9,542,929 字节）；安装版 DLL `1B099B83A971F81B6E1E4E4376C32448340B7C04F0015B66BBAD34BC0419459A`、引擎 `D96306420B3B6E886C07CC6EE2AAD6599BD9D2AB09392F92A41DB7E6B8C78C10`（与构建一致）；TSF `registered=1 enabled=1 path_matches_expected=1 version=0.3.8.0`；`rime.dll` 仍为锁定值 `2D8F1BC3…`。

| 用例 | 0.3.8 结果 |
|---|---|
| V-01 入口 | 托盘菜单「添加到个人词库…」打开所有者窗口（`ui2/v038-menu.png`、`ui2/v038-quickadd-open.png`）；粘贴「奥司他韦」单次保存 →「已存在相同词条（幂等）：奥司他韦 / ao si ta wei」，词表仍 1 条 |
| V-01 设置入口 | 托盘「输入设置…」→ `AutoInputSettingsWindow`；删配置后显示缺省 简体/半角/中文、程序员关；保存「繁体+全角」→「已保存，并已应用到所有窗口。」，文件 `traditional=1 full_width=1 generation=3`；关页重开读回一致 |
| V-02 矩阵 | 繁体+全角+中文标点：`hanzi`→漢字、`=`→＝、`;`→；；半角+英文标点：`;`→`;`、`=`→`=`、`+`→`+`；缺省：`hanzi`→汉字、`;`→；、`=`→`=` |
| V-03 三种拼写 | 三个全新真实宿主分别上屏「奥司他韦」 |
| V-03 程序员字面量 | 记事本：`auto-shell`、`auto/shell`、`auto.at`、`5.4`、`12.34` 全部保持原样（`. ` 键路由为 `pass`） |
| V-04 重开与隔离 | 所有者进程重启（PID 42352 → 40712）后 `asitw` 仍召回；引擎侧同一结论由 `run-plan003.ps1` V-04 的“新引擎进程读同一条记录”独立固定；隔离档案三种拼写均不召回（「阿斯特我」），词表 0 条 |
| V-04 组合边界 | 缺省下宿主 A 打开 `hanzi` 组合，保存 `traditional=1`（generation 21）→ A 提交「汉字」（起始配置），A 下一轮与保存后打开的宿主 B 都得到「漢字」 |
| V-04 失败回读 | 设置文件只读时保存 → `{"ok":false,"error":"cannot write settings file"}`，文件不变（`traditional=1 generation=21`）、无 `.tmp`，随后输入仍为「漢字」 |
| 旧档案 | `version=1` + `programmer_mode=1`：结束所有者在 02:56:48 重开（PID 11744），输入得「汉字」，窗口显示简体/半角/中文 + 程序员勾选、文件未被改写；窗口保存后补齐缺键且 `programmer_mode=1` 保留（generation 1） |
| 首次提示 | 删标记后首次启动生成 `%LOCALAPPDATA%\AutoIME\.tray-hint-shown`（0.3.8 修复后） |

**宿主限制（记录，不改合同）**：WinForms 文本框宿主里 `.` 被输入法消费并提交「。」（`op`），因为该宿主不提供光标前的文本、`CaretFollowsDigit` 得 false；同一操作在记事本（计划的 V-03 指定宿主）四个键全为 `pass`，`5.4` 原样上屏。这一差异属于宿主文本范围能力，不是小数点规则本身。

**夹具与脚本（本轮代码）**：`windows/ime/test.cmd` 49 例、3904 断言、0 失败；`run-plan003.ps1` 27 检查、`run-plan004.ps1` 40 检查，均 0 失败；新增 `tray_first_run_hint`（首次提示只出现一次）。

stage: goal | plan_id: PLAN-003 | plan_revision: 1 | round: 6 | from: executing | to: execution_done | status: execution_done | outcome: pass | worktree: D:/autostack/auto-input | commit: b3d6574 | next: review


## 10. 待澄清事项

T-01 固定已验证的离线读音来源、歧义判据、词条支持边界和托盘复用方式。若目标 Windows 条件下尚无可用的托盘菜单，记录缺口和承接任务，先继续与 UI 无关的词库工作。

## 11. 待用户决定（2026-11-29 阻塞，已由 §9 的 0.3.8 记录取代）

安装版本构建并完成 T-04 需要管理员权限；本机会因此替换正在使用的 AutoIME v0.3.4。
2026-11-29 已两次询问未获答复，未执行。解除动作（任一）：

1. 授权我出包并启动安装（你只在 UAC 弹窗点确认），随后我用真实宿主走查并记录
   包、DLL、所有者与资源身份；
2. 你以管理员安装 `windows/installer/dist/AutoInput-Setup-x64.exe` 后告知，我走查；
3. 明确暂不安装：T-04 与 AC-01 记入[债务台账](../DEBTS.md#autoime-desktop-entry-acceptance)，本计划不归档。

出包同时需要决定安装器版本是否从 0.3.4 提升（版本资源、包名与身份记录随之改变）。

stage: review | review_scope: final | reviewer_identity: 独立只读复审子上下文（未运行构建/测试）| plan_id: PLAN-003 | plan_revision: 1 | outcome: pass | reviewed_commit: b3d6574 | acceptance_results: AC-01–AC-05 pass（安装版 0.3.8；AC-01 首次保存反馈以 0.3.5 安装版首存与 0.3.8 的 run-plan003 为证据）、AC-06 pass（本轮）| pending_closeout_gates: 无 | next: merge

stage: merge | plan_id: PLAN-003 | plan_revision: 1 | outcome: pass | delivery_commit: b3d6574（代码与规范）+ 3060ef2（复审答复）| canonical: docs/specs/autoime/personal-chinese-lexicon.md、input-preferences.md、pinyin-quality.md、windows-daily-use.md | archive_path: docs/plans/archived/003-personal-chinese-lexicon-and-tray-quick-add.md | cleanup: plan-artifacts/plan-003-auto-input 与 plan-004-auto-input 已删除，登记表已更新

2026-11-30 合并归档。检查点：

| 检查点 | 证据 |
|---|---|
| prepared | 复审通过于 `b3d6574`（独立只读上下文：实现与安装版 0.3.8 身份通过，文档项 BLK-1…7 已由 `3060ef2` 修正）；规范目标 `docs/specs/autoime/` 四份文档；交付提交即 `main` 上的 `b3d6574` |
| landed | 本仓按 [AGENTS.md](../../../AGENTS.md) 在独立 clone 的 `main` 开发，无开发分支；`b3d6574` 与 `3060ef2` 均在 `main` 上，历史线性，无合并提交 |
| canonical_verified | 规范在落地的提交中：`personal-chinese-lexicon.md`（数据、读音、事务、入口、首次提示）、`input-preferences.md`（字段/版本/生效边界/标点优先级）、`pinyin-quality.md` 输出设置节、`windows-daily-use.md` §2.1 与验收基线；与代码逐条对照通过 |
| archived | 本文件位于 `docs/plans/archived/`，`status: archived`；`docs/plans/DEBTS.md`、`docs/ROADMAP.md` 的链接指向该路径 |
| cleaned | 无工作树（main 上开发）；`plan-artifacts/plan-003-auto-input`（133 MB）与 `plan-004-auto-input`（39 MB）在证据摘要折入本文件后删除；`plan-artifacts/.retention/policy.json` 记录删除；构建产物（`ime/build`、`installer/dist`、`installer/stage`、`probe/build`）为本地忽略数据，随仓保留 |

**交付后观察（非部署）**：本机安装的是 0.3.8（包 `E8612CA9…`、DLL `1B099B83…`、引擎 `D9630642…`、TSF 0.3.8.0），即本计划交付构建；无需再出包或重启。
