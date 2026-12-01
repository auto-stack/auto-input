---
plan_id: PLAN-011
status: archived
completion_kind: delivered
feature_name: 单键拼音候选来源与排序
author: [Codex]
created_at: 2026-12-01
updated_at: 2026-12-01
plan_revision: 1
current_step: 5
total_steps: 5
supersedes_spec_components: [docs/specs/autoime/pinyin-quality.md]
new_spec_components: []
touched_goals: []
---

# PLAN-011 单键拼音候选来源与排序

## 0. 变更摘要

定位日用档案中单独输入 `a` 首选「的」、输入 `s` 首选「时」的原因，保持用户主动设置的短码和有效学习。 [当前复现线索](../DEBTS.md#autoime-single-letter-ranking)

## 1. 目标

用能保留现象的隔离档案或等价最小用例，解释两条输入的候选来源、匹配范围、排序及触发条件。若确认生产行为违背当前规范，修复对应路径。若属于有效个人短码或学习，交付可复核的定向解释和回放。首版限定 Windows 全拼和这两条异常及相邻回归。

## 2. 架构方案

沿「TSF 组合事件 → 所有者实际方案与会话选项 → librime 候选 → 窗口高亮和宿主提交」对照。逐层比较新档、合成控制档及能够保留现象的隔离档。T-01 确定修复落在哪一层，或确认属于既有个性化行为。

## 3. 技术栈

C++ TSF 与 librime、Rime YAML、PowerShell 隔离脚本及仓内回放语料。

## 4. 需求分析与背景调查

- 基线 `55c14f0` 和主检出的债务复现记录。 [拼音质量](../../specs/autoime/pinyin-quality.md) · [分段与学习](../../specs/autoime/segment-selection-learning.md)
- [方案](../../../shared/resources/autoime_pinyin.schema.yaml) 有自然词、个人学词、显式短码和精确英文别名等来源。[别名用例](../../../shared/tests/en-admission.json) 锁定空档 `s` 首选「是」。建档时用户反馈与空档结果不同，尚无能保留现象的日用档副本。
- 本轮授权在 AutoInput 建档。实施阶段使用隔离档案。任何涉及结束日用所有者或读取日用档案的操作由用户决定。归档证据只存合成样本或脱敏结论。

## 5. 详细设计

T-01 先比较同一构建、同一输入模式和方案下的干净组合与存在上下文的组合，核对 Windows 候选和实际提交同源。使用合成显式短码 `a → 的` 和有效简拼学习分别验证诊断能区分来源。若用户提供获准采集的档案副本，对每类干扰仅在副本中做受控对照，逐条记录正常链路和异常差异。出现来源仍不可判定时，保留现象、尝试与缺口，停在 T-01。

T-02 按 T-01 证据修复最窄的回归路径，或为合法行为保存阳性对照及复核说明。排序口径分别检查空档基线、合法短码覆盖和有效学习。现有针对已学词的忘记操作继续按实际读音及词条身份归属。

### 规范增量

| delta_id | 操作 | 规范 | 规则增量 | 理由 | 验收 |
|---|---|---|---|---|---|
| SD-01 | modify | docs/specs/autoime/pinyin-quality.md | 补记已验证的单键空档对照、合法个人贡献与实际回归边界 | 让复审能区分排序回归与个性化 | AC-01–03 |

## 6. 测试设计

| 用例 | AC | 工作入口 | 预期 |
|---|---|---|---|
| V-01 | AC-01 | 同构建 TSF 宿主与 `rime_probe`，分别输入 `a`、`s` | 逐条解释所处组合、实际方案、候选文字、来源与提交差异，定位依据可复测 |
| V-02 | AC-02 | `rime_probe --schema autoime_pinyin --cases <语料> --cases-only`，T-02 补针对性用例 | 空档 `a`→「啊」、`s`→「是」。显式短码可以把「的」带到 `a` 首选。训练后的有效 `s` 简拼排序按冻结复放可解释 |
| V-03 | AC-03 | `windows/ime/tests/run-t05.ps1`、拼音质量语料及安装版普通文本框 | 完整别名及原有召回通过，宿主高亮和实际上屏对应 |

上表为验收设计，执行证据见第 9 节。语料使用对应锁定包的 DLL、共享资源和隔离档案。

## 7. 验收标准

| ID | owner_stage | 验收 |
|---|---|---|
| AC-01 | work | 两条报告现象分别取得隔离复现或经验证的等价输入，产出足以区分来源的对照与结论 |
| AC-02 | work | 空档、个人短码与有效学习的三类对照均通过，确认回归时原样本通过修正后的复放 |
| AC-03 | review | 复审用相同包身份复放两条样本及相邻用例，至少在一个正常安装版文本宿主核对首选和提交 |
| AC-04 | merge | 合入受影响回归的通过证据和 SD-01，按两条报告各自的结论更新债务台账并归档 |

## 8. 执行步骤

若当前环境提供 TODO 面板，开工前登记本节任务 ID。

- [x] T-01 定位两条候选的来源
  - owner_stage: work。以 V-01 核对共享所有者与宿主，再跑空档及合成阳性对照。记录包、方案及档案条件。对应 AC-01。
- [x] T-02 修复或验证合法个人贡献
  - owner_stage: work。依赖 T-01 的来源结论。形成 V-02 定向用例，若须改代码，先证明它可重现原回归。对应 AC-02、SD-01。
- [x] T-03 完成相邻路径回归
  - owner_stage: work。依赖 T-02。执行 V-03，记录安装版和提交的对应关系。对应 AC-03。
- [x] T-04 独立复审排序结论
  - owner_stage: review。复核样本代表性、显式短码阳性及安装版结果。对应 AC-03。
- [x] T-05 按证据归档结论
  - owner_stage: merge。合入规范与受影响用例证据并归档。对应 AC-04。

## 9. 复审记录

stage: new | plan_id: PLAN-011 | plan_revision: r1 | outcome: pass | next: work/T-01 | task_ids: T-01–T-05 | acceptance_ids: AC-01–AC-04

拟用实施工作树 `D:/autostack/.wt/input-011/auto-input`，分支 `codex/plan-011-dev`。开工时核对实际路径、提交与依赖。当前记录为建档交接，后续由工作阶段验证并提交复审。

2026-12-01 `/goal 完成计划011` 授权 r1 范围内的实施、复审、合入归档与清理。PLAN-011 工作树已从 `55c14f08b11e8f5762022dd878f176d3b21efe4f` 建立，分支 `codex/plan-011-dev`。T-01 进行中，仅使用隔离档案。

### T-01–T-02 实施取证

- 包身份为本机已注册 AutoInput 0.3.15.0，TSF DLL SHA256 `1152B9EFD3503B66598DE531B28D5FFF394F1AC58985440CEAC6153381AA689A`，共享所有者 `3975137C311B4AF53B0DF254647EB181D4BAA92204184344428098C3B689B800`，librime 1.13.1 `2D8F1BC3737635A11D9FB1BFCA4DC9E70533633930A8A0142A81CA879C39C45B`，原安装包的拼音方案 SHA256 `C75145BBF049F220D6A81CBB82412D895575F8862E5BE0BC21E32BBB8601D26B`。测试固定中文简体和 `autoime_pinyin`，新旧资源分别部署到隔离目录。
- 用户明确同意本机采集隔离副本。官方备份在空闲释放所有者后因学习库的现存子目录返回 4。随后取得同一档案的所有者互斥量，核对路径并复制参与拼音的文件与学习库。未从验证过程写入日用档案。原始采集与所有差分仅存本地，计划保留脱敏结论。
- `a`：副本干净组合中预编辑 `a`，首选「的」。显式短语表没有 `a` 或 `s`。逐个移开短语、个人中文词、个人英文词均不改变首选，移开学习库恢复「啊」。原生文字快照中存在错误 `a → 的` 和正确 `de → 的`。全新档用现行包连续三次 `de` 选择「的」，同一快照导出两条，之后 `a` 排首选「的」。librime 以用户词典名判定能否学习，而每个 translator 用各自表的音节编号解码。主表与补充表共用 `autoime_user` 时，同次正常提交可被另一套编号解释并写错。实现把权重补充词合入主拼音表，并仅排除已证实的旧学习身份 `a → 的`。现有档案可原样升级，无需从库里删除词条；`de → 的` 可继续学习，显式 `a → 的` 仍可首选和提交。
- `s`：采集时原样本是「是」第 1、「时」第 2，空档「时」第 4。两条学习均归属 `shi`，移开学习库复归第 4。通过真实的按读音忘记入口仅撤掉隔离副本中竞争项「是」的学习后，保留的「时」升至第 1，空格提交「时」；修正前后均复现。同一首选在合成档也可由一次正常确认学习获得，并跨进程重开保留。这个对照验证了合法学习的触发条件，采集时的排序无法还原报告当时两条权重。
- 活动组合 `nia`、`nis` 会进入前缀仍在组合中的候选查询；独立单键分别消费 `a` 和 `s`，不能混用取证。相邻英文完整码和普通拼音回归使用同一锁定 DLL、共享数据和受测资源。安装版桌面宿主实测仍等待解锁。

| 实际范围 | 结果 | 准备 | 回放 | 备注 |
|---|---|---:|---:|---|
| 原包合成 `a-write.json` | 退出 5，错误的 `a → 的` 与正确 `de → 的` 均写入 | 3.898 s | 0.034 s | 受控红例，进程 4.103 s |
| `shared/tests/single-letter-ranking.json` | 2/2，退出 0 | 0.762 s 单独部署；探针启动 0.500 s | 0.025、0.026 s | 进程 0.575 s，分别断言正确读音的写入与合法学习 |
| 旧档、显式短码、重开学习 | 4/4，均退出 0 | 7.077、6.905、0.755 s 单独部署 | 各例 0.023–0.034 s | 三次进程 0.099、0.141、0.392 s |
| 日用副本的 `s` 反向对照 | 1/1，修正前后均观察第 2→1 | 修正包独立部署 0.805 s | 0.026 s | 进程 0.364 s |
| `pinyin-quality.json`、`en-admission.json`、`cases.json` | 61/61、20/20、13/13，均退出 0 | 1.410 s 单独部署 | 2.328、0.347、0.098 s | 空档、`--require-prepared` |
| 等价 `run-t05.ps1` 安装包链路 | 2 次 CLI 写入退出 0，英文个人术语语料 8/8 | 两次收词并部署共 19.364 s | 0.071 s | 显式给包内 DLL 与数据，使用原语料 |
| `segment-selection.json` | 15/15，退出 0 | 初始词库准备见探针日志 | 整次 6.619 s | 覆盖分段、提交、学习和忘记 |
| 已装 DLL 的 WinForms | 等待，桌面锁定阻止测试取得焦点 | 探针程序构建 0.729 s | 未执行按键 | 自动等待 45.410 s 后退出 |

仓库新增两条用例，均用 Debug 探针；同次进程从入口至退出 0.575 s，未观测到单列的发现和清理时间。原包红例日志 `D:/autostack/plan-artifacts/plan-011/a-write.log` SHA256 `F650CF7502EC8821FA3BC90B5067B8BB073799C4C4A2F41BAEB64936EF4474B4`。原包 T-01 首次事件样本故意使用未知名次占位，按真实结果修正后空档控制通过；一次运行在复制档案后未刷新部署戳，显式部署后按原语料复验通过。

当前实现提交 `bfb8c445f6f877be0391be82fdcb5cbabc737564`。T-03 的语料回归已通过，安装版宿主需在交互会话解锁后验证。T-04、T-05 等待。

补充证据：从低噪的合成旧档升级后，用同一锁定 DLL 全表检查 `a` 首选「啊」且「的」缺席，保留有效 `de → 的` 与已学 `s → 时`，重开探针 3/3、0.083 s。对应探针准备日志和截图入口已留在证据目录。当前工作树原生 Debug 夹具构建退出 0。定向命令 `autoime_fixture.exe supplement_learning_shared_db segment_selection_real_engine tsf_segment_commit segment_learning_reopen` 四例、297 检查、退出 0，逐例 8.634、0.260、0.176、1.311 s，外层墙钟 19.252 s。摘要的 56 为可选目录总数。新增两例的冻结探针日志 `D:/autostack/plan-artifacts/plan-011/frozen-ranking.log` SHA256 `89F414580D631A3E50AA8A2B5239977C1089364B364E5CEBA6F5C42767076320`。

stage: work | plan_id: PLAN-011 | plan_revision: r1 | outcome: blocked | worktree_path: D:/autostack/.wt/input-011/auto-input | branch: codex/plan-011-dev | base_commit: 55c14f08b11e8f5762022dd878f176d3b21efe4f | code_commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | dependency_revisions: installed AutoInput 0.3.15.0, librime 1.13.1 and bundled Luna | task_ids: T-01, T-02 complete; T-03 pending | evidence: isolated source controls, corpus, four TSF fixtures above | blockers: actual interactive Windows session reports WTS_SESSIONSTATE_LOCK, normal installed WinForms host cannot take foreground | next_responsible_role: user unlocks Windows; resume T-03

stage: goal | plan_id: PLAN-011 | plan_revision: r1 | round: 1 | from: work | to: user | status: executing | outcome: blocked | worktree: D:/autostack/.wt/input-011/auto-input | commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | next: user

stage: goal | plan_id: PLAN-011 | plan_revision: r1 | round: 2 | from: work | to: user | status: executing | outcome: waiting | worktree: D:/autostack/.wt/input-011/auto-input | commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | next: user

自动续轮直接查询 Windows 会话，仍为 WTS_SESSIONSTATE_LOCK。实现树及提交仍在，等待桌面解锁后恢复 T-03。

stage: goal | plan_id: PLAN-011 | plan_revision: r1 | round: 3 | from: work | to: user | status: executing | outcome: blocked | worktree: D:/autostack/.wt/input-011/auto-input | commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | next: user

Windows 会话连续三轮报告锁定。恢复条件为解锁交互桌面并在原计划工作树继续 T-03。

2026-12-01 恢复轮。WTS 确认桌面解锁。安装版 WinForms 加载 `C:/Program Files/AutoIME/autoime_ime.dll`，已注册 DLL、所有者及 librime 的哈希与 T-01 一致；所有者进程命令行绑定本计划冻结资源和合成隔离档。档案的源方案 SHA256 `FF48A2A961B0A032CD8A576B8F8DD8BC263026E1913994CBDAC1BA16B0677D3C`、Lua SHA256 `CF743D34DE3129CB901D0FA7D2170E561B88B44BE61C3FD5933E6FF26A60BEF0` 与提交一致。第一轮启动时 TSF 第一键早于所有者就绪，候选不可见，程序退出 1；以同档案和同一已就绪的所有者重跑，4/4，退出 0。空框与前文「前文」两种场景的实拍中，`a` 第 1 项高亮「啊」，`s` 第 1 项高亮「时」并显示「忘记学习」。按空格分别上屏「啊」「时」「前文啊」「前文时」，每次候选窗均关闭。所有者就绪检查 0.029 s，宿主进程 1.440 s，四例墙钟 0.267、0.250、0.250、0.261 s。本轮无新增仓库用例。

证据 `D:/autostack/plan-artifacts/plan-011/winforms-paired-ready.log` SHA256 `5BCA865C2A47AF65EC770338794BD13C847294510997FEE85686699E8B8031DD`。四张同名前缀截图中，`a`、`s`、`a-prefix`、`s-prefix` SHA256 前缀分别为 `8EDC031DAD13`、`2FDB1E604199`、`D3ED83E497AF`、`2FDB1E604199`。

stage: work | plan_id: PLAN-011 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-011/auto-input | branch: codex/plan-011-dev | base_commit: 55c14f08b11e8f5762022dd878f176d3b21efe4f | code_commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | dependency_revisions: installed AutoInput 0.3.15.0, librime 1.13.1 and bundled Luna | task_ids: T-01–T-03 | evidence: AC-01 and AC-02 source controls, V-03 Windows host and affected corpus | blockers: none | next_responsible_role: review

stage: goal | plan_id: PLAN-011 | plan_revision: r1 | round: 4 | from: work | to: review | status: execution_done | outcome: pass | worktree: D:/autostack/.wt/input-011/auto-input | commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | next: review

### T-04 正式复审

按冻结提交与原始证据在同一会话重新取证，未另派独立复审人。AC-01 确认日用副本的异常 `a` 来源于错误读音学习，`s` 用隔离副本只撤掉竞争的合法「是」学习得到等价输入。该对照证明「时」升到首选的来源和触发条件，报告当时的精确权重仍未知。AC-02 在同一安装包 librime、朙月共享数据和新的隔离档中检查生产候选与实际学习身份。旧资源对仓库新增 `a` 用例退出 5，同一用例在冻结资源下通过，`de → 的` 的计数为 3 且从空档出发从未写出 `a → 的`。原版生成的合成旧档升级后正确回放，显式 `a → 的` 仍能上屏。合法学到 `shi → 時` 后，`s` 的「时」成为首选。

| 本轮实际范围 | 退出码与结果 | 独立部署 | 探针或宿主墙钟 | 逐例执行 |
|---|---|---:|---:|---|
| 同包旧资源，`--segment-case single-a-after-learning-de` | 5，预期红例 | 3.388 s | 0.093 s | 0.015 s |
| 冻结提交，`--segment-cases shared/tests/single-letter-ranking.json` | 0，2/2 | 5.474 s | 0.610 s | 正确读音且无错误写入 0.025 s，合法学习与提交 0.027 s |
| 旧学习档、显式短码档、日用隔离副本的 `s` 等价对照 | 0，1/1、2/2、1/1 | 5.130、0.594、0.793 s | 0.088、0.586、0.447 s | 约 0.023、0.023、0.023、0.025 s |
| 已安装 0.3.15.0 WinForms，`a`、`s`、`de`、`sqlite` | 0，4/4 | 既有配对档；就绪核对 0.046 s | 2.309 s | 0.265、0.279、0.389、0.893 s |

AC-03 见宿主原始日志和截图。已安装 DLL 和所有者加载与实施阶段相同的冻结资源；`a` 高亮「啊」且上屏「啊」，`s` 高亮「时」且上屏「时」，相邻 `de` 提交「的」，完整英文码 `sqlite` 提交原样「SQLite」。复审第一次额外宿主尝试收到组合事件但未显示候选，退出 1，未计入通过项；第二次实测四项与实施宿主结果一致。独立部署、发现及收尾按可观测范围计时，未单列发现和清理时间。本轮复用同一冻结资源的空档 61/61 拼音质量、20/20 英文准入、13/13 基线、8/8 英文个人术语、15/15 分段回放和四项框架夹具，未重复全量运行这些语料。

旧资源复审记录 `review/native-red.log` SHA256 `FFC9FAF35377E268A1097A70EE92609EE1BE7EFA4791850B95BD6F1AC43E6547`，新资源 `review/native-green.log` 为 `2FFA501F4E202DBB23B1AE01086A07248B86EB62A47FFC83696528909A275489`。同一证据目录下的 `winforms-review-confirm.log` 为 `28F607A5C19B687FFF4C9A3913CC31421C6FDAB986FD8F58342CC2A2985437A5`，两张首选截图的 SHA256 前缀为 `8B43AA273CA7`、`2FDB1E604199`。

SD-01 的版本绑定文件是 `docs/specs/autoime/pinyin-quality.md`，SHA256 `B25067C041181E63C1CE7157C6CFAF6A040F197305838429F5F8A4AEB74E60AA`。规则覆盖空档首选、合法显式短码、按真实读音学习、旧错误候选过滤以及学习库兼容。复查工作树和依赖身份无变更，`git diff HEAD^ HEAD --check` 通过。AC-04 留给合入阶段。

stage: review | review_scope: final | reviewer_identity/limitations: same session, independent replay; no separately assigned reviewer | plan_id: PLAN-011 | plan_revision: r1 | outcome: pass | worktree_path: D:/autostack/.wt/input-011/auto-input | branch: codex/plan-011-dev | reviewed_commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | base_commit: 55c14f08b11e8f5762022dd878f176d3b21efe4f | dependency_revisions: AutoInput 0.3.15.0, librime 1.13.1 and bundled Luna | spec_inputs: SD-01 B25067C041181E63C1CE7157C6CFAF6A040F197305838429F5F8A4AEB74E60AA | acceptance_results: AC-01–AC-03 pass | pending_closeout_gates: AC-04, default-branch smoke, archive and cleanup | findings: none open in scope | evidence: native red and green, legacy and personal controls, installed WinForms | next: merge

stage: goal | plan_id: PLAN-011 | plan_revision: r1 | round: 5 | from: review | to: merge | status: reviewed | outcome: pass | worktree: D:/autostack/.wt/input-011/auto-input | commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | next: merge

stage: merge | plan_id: PLAN-011 | plan_revision: r1 | checkpoint: prepared | reviewed_commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | delivery_commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | canonical: docs/specs/autoime/pinyin-quality.md SHA256 B25067C041181E63C1CE7157C6CFAF6A040F197305838429F5F8A4AEB74E60AA | rebase: already up to date | worktree_guard: clean

stage: merge | plan_id: PLAN-011 | plan_revision: r1 | checkpoint: landed | delivery_commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | method: git merge --ff-only | smoke: main source legacy replay and reopen

主分支冒烟使用 `main` 的资源、同一安装包 DLL 与合成旧学习档。显式部署 0.605 s；`--segment-case single-s-keeps-reading-based-learning` 1/1，进程 0.519 s、单例 0.022 s；`--cases-only --require-prepared` 新进程 0.063 s，3/3（`a` 首选「啊」且全表无「的」、`s` 首选「时」、`de` 第 1 位「的」）。均退出 0。重开原始日志 `landing-reopen.log` SHA256 2EA192F779B51D75650167A0358E373F07A7C422ACCA8255647B60B74A0C886A。发现及清理时间未分别采集。本轮未新增仓库用例，复用冻结提交的受影响语料与宿主证据。

stage: merge | plan_id: PLAN-011 | plan_revision: r1 | checkpoint: canonical_verified | delivery_commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | canonical: docs/specs/autoime/pinyin-quality.md | SHA256: B25067C041181E63C1CE7157C6CFAF6A040F197305838429F5F8A4AEB74E60AA

stage: merge | plan_id: PLAN-011 | plan_revision: r1 | checkpoint: archived | archive: docs/plans/archived/011-single-letter-candidate-ranking.md | completion_kind: delivered | pending: worktree and evidence cleanup

合入归档提交 `3d51eebe31f78204923c155c24ef0b2226c557a4`。归档的相对链接、任务和交付状态已验证。只提交计划自己的台账和路线条目；主检出原有的 PLAN-012、PLAN-013 草稿与取号编辑仍保留。隔离宿主所有者通过官方备份入口正常退出，之后工作树和证据目录各自通过路径与 reparse point 检查，计划工作树、分支、空组目录和 3,121 个暂存文件已移除；其中包括获准采集的日用副本。证据文件删除用时约 0.698 s，留存索引核对 0.049 s。持久证据汇总在本计划，无额外保留项。

安装状态核对：现有 0.3.15.0 安装目录仍含 2026-11-30 的旧拼音方案（SHA256 `C75145BBF049F220D6A81CBB82412D895575F8862E5BE0BC21E32BBB8601D26B`）。安装版宿主验收通过隔离目录加载冻结的新资源。此轮交付至仓库，未重新出包。

stage: merge | plan_id: PLAN-011 | plan_revision: r1 | checkpoint: cleaned | worktree: removed | branch: deleted | group: removed | guard: clean | artifacts: scope deleted and registry refreshed | archive_commit: 3d51eebe31f78204923c155c24ef0b2226c557a4 | deployment: installed resources predate delivery

stage: merge | plan_id: PLAN-011 | plan_revision: r1 | outcome: pass | delivery_commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | canonical: docs/specs/autoime/pinyin-quality.md | archive: docs/plans/archived/011-single-letter-candidate-ranking.md | tasks: 5/5 | acceptance: AC-01–AC-04 pass | next: done

stage: goal | plan_id: PLAN-011 | plan_revision: r1 | round: 6 | from: merge | to: done | status: archived | outcome: pass | worktree: removed | commit: bfb8c445f6f877be0391be82fdcb5cbabc737564 | next: done

## 10. 待澄清事项

无待处理的交付事项。
