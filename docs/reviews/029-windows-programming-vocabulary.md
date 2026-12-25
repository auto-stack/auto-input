# PLAN-029 最终复审（review_scope: final）

> 第 1 轮（`reviewed_commit` `051d250`，needs_fix）正文保留于下方。**当前结论是文末
> [Round 2](#round-2final-re-review)（`reviewed_commit` `128e03c`，needs_fix）。**

- **结论（outcome）**：**needs_fix**。F-01–F-05 均需处理；不授予最终 pass，不进入 merge。
- **Plan / 修订 / 范围**：PLAN-029，`plan_revision: 1`；本次为 T-05 之后的独立最终复审（round 1），范围是全计划 AC-01–AC-04、AC-05 与 SD-01–SD-04。
- **Reviewer 身份与限制**：独立委派子代理 `pv-reviewer`（DeepSeek Harness，未参与实现）。只写本复审文档与 Plan 的复审回执/状态；未改产品、测试、构建产物或证据清单。`docs/plans/DEBTS.md` 的用户改动未读取、未暂存、未提交；未触碰日用档案。检出外的 scratch 探针/日志只写入 `D:/autostack/plan-artifacts/plan-029/auto-input/`。
- **工作区 / 分支**：`D:/autostack/auto-input`，`main`。工作树仅有用户既有的 `M docs/plans/DEBTS.md`。
- **基线 / 提交**：`base_commit` `5d535d2b0cba2146217bbdfcf6e9c1785dfd2f35`；`code_commit` 与固定的 `reviewed_commit` `051d250a58cb0318e98124bc74e1194430a797c1`；复审树 `tree_head` `1c75533c86d579fb1ba7f94ab339377b48a4e28e`。`git diff --name-only 051d250..1c75533` 只有 Plan 与 `docs/plans/evidence/029/*`，无代码/测试改动；本复审的提交也仅文档。
- **批准语义基线**：r1 的 Plan §5–§7 与四份规范（含新增 [programming-vocabulary.md](../specs/autoime/programming-vocabulary.md)，以及 `input-preferences.md`、`windows-daily-use.md`、`profile-backup.md` 的增量）保持不变；无语义修订，无 `specs.json` 写入。冻结语料 `shared/tests/programming-vocabulary.json` 自 `5f81e7a` 引入后在 `051d250` 未变。
- **依赖 / 构建**：Windows x64 MSVC C++17；使用 prepared `windows/ime/build-debug`（`CMAKE_BUILD_TYPE:STRING=Debug`，incremental），未使用 Release 或 `windows/ime/build`。产物 SHA-256 与 work 证据一致：`autoime_ime.dll` `675051A21E5EA2E6BCB489B9FE3E72A2BAD0C4FAA109C76F02169CECE05317F1`、`autoime_fixture.exe` `43D62A27...`、`autoime_engine.exe` `B72D83F2...`。

## 1. 基线与证据身份

- `docs/plans/evidence/029/manifest.json` 中 12 个文件的字节数与 SHA-256 逐项重算：**12/12 一致**；`summary.json` 的 `git_head` 为 `051d250`，三枚二进制哈希与复审用 `build-debug` 一致。
- 复核了 work 的 native/host/legacy 日志（含逐项 PASS 与三条真实 TSF 宿主阶段：WinFormsLearn 15 checks、NotepadSelectLearn 21 checks、WinFormsSelect 13 checks，failures 全 0）与 `host` 临时档/override 清理记录。**这些是 work 的观察，不是复审者的新鲜宿主观察**。
- 复审期间 `GetForegroundWindow` 为 `LockApp` PID 19484（Windows 默认锁屏界面）；一次 `run-plan029.ps1 -SkipLegacy` 的新鲜宿主尝试在三个宿主的输入前安全检查处退出（`SAFETY: self-host form is not the foreground window` / `notepad is the foreground window`），rc=1、31.158 s。未把这次尝试计为通过。之后桌面解锁，但占用检查发现另一个隔离 PLAN-029 宿主正在运行（`autoime-host-user-plan029-80324161`，PID 36284，09:43:36 起，Notepad PID 28532 之子），按机器占用规则**未启动统一宿主复跑**。
- 故真实宿主证据的身份受控（同一代码/构建/脚本哈希），但本次没有独立的新鲜宿主复跑；依赖宿主观察的 AC-03 主路径和 §9 的宿主通过主张不能当作复审者的新鲜实测。native 与全部无界面回归见 §2。

## 2. 本轮独立实测（全部为本次新跑）

**环境**：检查了 `autoime_engine`/`autoime_ime`/Notepad 占用与 HKCU staged override（不存在）；只在隔离临时档运行；scratch OutDir/日志在检外出，不入仓。

### 2.1 全新编排 `run-plan029.ps1 -SkipLegacy`

命令：`pwsh -NoProfile -File windows/ime/tests/run-plan029.ps1 -SkipLegacy -OutDir D:/autostack/plan-artifacts/plan-029/auto-input/review-pv-20261225-092825`

- `native-fixture` exit 0，wall 14053.841 ms，`SUMMARY cases=83 checks=705 failures=0 total_ms=7256.050`；用户点名的 8 个目标用例全部 exit 0 / failures=0。
- 新用例逐项耗时：`programming_vocabulary_contract` 18.139 ms、`programming_vocabulary_store` 80.593 ms、`vocabulary_learning_state` 0.418 ms、`programming_vocabulary_profile` 281.592 ms、`programming_vocabulary_owner_pipe` 3157.450 ms、`programming_vocabulary_legacy_gate` 17.294 ms、`settings_window_load_error` 97.824 ms；连同既有 `english_prefix_lookup`/`english_initials_records`/`english_phrase_profile`/`english_phrase_manager`/`english_owner_candidates`/`sensitive_unready`/`user_settings_store`/`settings_owner_pipe` 全为 failures=0，所有 CASE ≤10 s（最慢 `programming_vocabulary_owner_pipe` 3.157 s）。`PREPARE compiled_profile_base` 为准备阶段，另计。
- 三个真实宿主阶段全部 rc=1 且在任何输入前因锁屏前台退出；`override_removed=true`，HKCU override 不存在，仅安装版无关 PID 26608 留存。本次失败尝试遗留的隔离 Notepad PID 30288、profile/stage/temp 文件由复审者清理（未动无关 PID 28532）。

### 2.2 旧回归（`-BuildDir windows/ime/build-debug`）

| 命令/日志 | 结果 | 本轮回合耗时 |
|---|---|---|
| `manager/tests/profile-backup.ps1`（`review-pv-profile-backup.log`） | exit 0，`SUMMARY {"checks":134,"failures":0}`（含 v3 vocabulary round-trip/restore） | 日志 `CreationTime` 09:34:53 → `LastWriteTime` 09:41:23，约 390 s（非编译准备/运行/清理总和，未有更细计时） |
| `windows/ime/tests/run-plan004.ps1`（`review-pv-legacy/run-plan004.log`） | exit 0，`SUMMARY checks=42 failures=0` | 20.6458 s |
| `manager/tests/profile-write-coordination.ps1 -Case owner-restore` | exit 0，`checks=10 failures=0` | 5.2285 s |
| `manager/tests/profile-write-coordination.ps1 -Case stale-confirm` | exit 0，`checks=9 failures=0` | 4.7916 s |

### 2.3 区分性探针（检出外，未改仓内代码）

在 `D:/autostack/plan-artifacts/plan-029/auto-input/review-pv-probe/` 编译并运行 `probe.cpp`，直接链接已提交的 `windows/ime/vocabulary_learning.cpp` 与 `core/programming_vocabulary.cpp`。输出：

```text
type_a_at_origin: ok=1 active=1 token=a word=0
after_caret_to_other_existing_a: still_current=1
type_uto_lang_at_other_location: ok=1 completed=1 word=auto-lang
```

用途与结论见 F-01：状态只按窗口尾部文本仍承认另一个位置的既有 `a` 为当前词，随后把在那里输入的 `uto-lang ` 完成为 `auto-lang` 观察。

## 3. Findings

### F-01（阻断）批次核验丢失锚点/光标连续性，可从另一位置收尾成词

- **违反的准则**：SD-01 [programming-vocabulary.md](../specs/autoime/programming-vocabulary.md) §3：每次按键后必须核对实际字符/退格与**光标增量**，移动、换选区、无法归因即丢弃，且"不能从词中间另起一段暂记"；Plan §5"核对焦点代次、光标、空选区、按键与实际变化及左右边界"。
- **路径**：`windows/ime/textservice.cpp:1694-1701`、`:1718-1727` 的 active-token 刷新只调用 `ReadVocabularyWindow(... &fresh_anchor)`，**不传 previous anchor/delta**，随即释放 fresh anchor；`windows/ime/vocabulary_learning.cpp:185-250` 的 `ApplyObservedBatch` 只调用 `WindowEndsWithExpected`（`:47-60`）核对文本尾/边界，从不读取 `VocabularyWordWindow::caret`。原先 `5f81e7a` 的 `VerifyVocabularyPending`/pending anchor 与 delta 路径在 `051d250` 已移除（新 header 无 pending anchor 字段）。`StillCurrent`（`:179-183`）同样只比文本。
- **复现输入 / 期望 / 实际**：在位置 1 输入 `a` 后（timer 前）光标移到另一处已有的独立 `a`（左有边界、右为空格）；期望该移动被 `StillCurrent` 判为失配、状态清零、后续零观察。实际（§2.3 探针）：`still_current=1`，随后输入 `uto-lang ` 得到 `completed=1 word=auto-lang`。TSF 的 `ReadVocabularyWindow` 看到的是新光标位置的窗口，因而代码路径会接受；只有文末确认还保留 anchor/caret 复核（`:1617-1624`），学习阶段没有。
- **最小后续检查**：恢复/实现 active-token 的锚点与光标增量核验（TSF 与 Classic 都要；Test-only 路径可在 Test 时捕获锚点，或等价地证明前后位置一致）；补一条"移动光标到另一个同形 token 后不得续词"的区分性用例。仅测 `Press/Verify` 的旧纯状态用例（`programming_vocabulary_test.cpp:440-569`）不覆盖生产 `ApplyObservedBatch`。

### F-02（阻断）严格输入范围失败只挡住观察/确认，没有挡住个人词查询

- **违反的准则**：SD-01 §3"敏感或无法验证的字段**连个人词查询也不发**"；AC-01 的"敏感及不确定场景零新增"及 V-01。
- **路径**：`windows/ime/textservice.cpp:1834-1836` 只按设置与能力位决定 `learn_vocabulary`；`:1843-1848` 取词前缀后 `:1882-1892` 调用 `engine_.EnglishCandidates`。服务端在 `windows/engine/engine_server.cpp:1543-1579` 只要 `english_candidates && programming_vocabulary_learning && loaded` 就把个人词合入返回。查询路径的 `CanOfferEnglish`（`textservice.cpp:1195-1207`）仍只依赖旧的 fail-open `IsSensitiveContext`（`:994-1071`），而新的严格证明 `LearningKeyboardEnabled`/`LearningScopeSafe`（`:1348-1484`）只在 `CanLearnVocabulary` 内调用，调用点为 `:1612`、`:1691`、`:1716`、`:1738`（状态/确认），**没有任何查询路径调用**。
- **复现输入 / 期望 / 实际**：一个只通过 app/read-only `ITfInputScope` 暴露 `IS_PASSWORD`、或范围/选择读取失败但旧 `IsSensitiveContext` 返回"不敏感"的可编辑焦点（`LearningScopeSafe` 的注释本身指出必须同时查 app 与 document，旧门只查 document）；开启英文候选与学习后输入 `auto`。期望：不发个人词查询（零 `kEnglishCandidates` 词汇合入/零 `kVocabularyQuery`）。实际：旧门允许 `CanOfferEnglish`，`learn_vocabulary` 仍为 true，向 `kEnglishCandidates` 发出含词汇的查询并由服务端合入个人词；只有观察与后续确认会被严格门拒绝。正常字段与已由旧门识别的密码字段会正确拒绝，所以现有宿主用例不能区分该缺口。
- **最小后续检查**：让查询用的 `learn_vocabulary`/`allow_vocabulary_prefix` 也要求严格 scope + keyboard-disabled 证明（失败时退回既有英文路径或关闭查询），并用 app-only scope 与读取失败两类区分性用例核对零个人词查询。

### F-03（阻断，契约冲突）SD-01 仍规定 `OnTestKeyDown` 不修改学习状态，而实现依赖 Test-only 学习

- **违反的准则**：SD-01 [programming-vocabulary.md](../specs/autoime/programming-vocabulary.md) §3（`:66-69`）："同一个物理键只由 `OnKeyDown` 推进一次，`OnTestKeyDown` 不修改学习状态。"获批 Plan §5 未批准 Test-only 改变；`051d250` 与 `1c75533` 都没有修订规范。
- **路径**：`windows/ime/textservice.cpp:4393-4403` 在 `OnTestKeyDown` 调用 `ObserveVocabularyKey` 并把 `vocabulary_test_pending_=true`；`ObserveVocabularyKey`（`:1736-1775`）把 Test 的键推进 `vocabulary_queued_keys_` 并调 `ScheduleVocabularyRefresh`，之后 `:1686-1711` 的批次可产生正式观察。`OnKeyDown` 的 `same_physical_key` 去重（`:4436-4444`）更明确把 Test 当作学习的起点。work 的宿主证据（`run-plan029.ps1` 的 WinForms/Notepad 阶段）也以 Test-only 行为通过。
- **复现输入 / 期望 / 实际**：在只调用 `OnTestKeyDown`（随后宿主自己插入该键）的编辑框输入 `auto-lang `；按批准规约期望该键不推进/不产生观察（当前规约要求在 `OnKeyDown` 推进），实际会入队、timer 后核验并可能在第二次后落盘。若实际宿主确实必须 Test-only 支持（`051d250` 的审计修复目标），则这是一次**未走批准的契约语义变更**；不能以既有测试通过把它当合规。
- **最小后续检查**：二选一由 work/上级按流程决定：恢复 SD-01 的 Test-passive 行为并重跑宿主；或先按规划流程批准 SD-01/§5 的契约修订（说明 Test 队列、批核验与 dedupe），再在工作提交上落地。复审不自行改规范。

### F-04（阻断，AC-05 证据缺口）冻结的延迟/按键数预算没有任何实测或记录

- **违反的准则**：SD-01 §7 冻结预算（`:130-133`）：IPC query/observe/confirm 各 ≤100 ms；英文刷新与选词提交 p95 ≤250 ms；每个新用例 ≤10 s；AC-05（Plan §7 `:103`）要求"V-04 延迟在 T-01 预先冻结的预算内"，§6 V-04（`:90`）还要求关闭/空档/学习档的按键数与**每键 p50/p95**比较。
- **实际**：`windows/ime/tests/run-plan029.ps1:92-101` 只登记 fixture 用例与宿主脚本；`docs/plans/evidence/029/summary.json:12-49` 只有各阶段 `wall_ms`，无 IPC/每键延迟；`host-acceptance.ps1:1576-1589` 只有 1500 ms 轮询超时，不是延迟测量；全部新 native 用例（`programming_vocabulary_test.cpp`/`key_router_test.cpp`）无 p50/p95/每 IPC 计时。Plan §9 的 work 回执（`:124`）也只列总 wall/case 时间。AC-05 的可测预算因此未被验证；`key_baseline` 的算术检查（full 10 键、completion 8 键）只证明口径，不是实测比较。
- **最小后续检查**：在隔离 Debug 宿主上对每键记录 p50/p95（关闭/空档/学习档）并测 IPC query/observe/confirm（≤100 ms）、英文刷新与选词 p95（≤250 ms），把原始测量/日志与阈值门控纳入证据；同时确认每个新用例从进入到清理 ≤10 s（现有总时长不能替代）。

### F-05（阻断，V-01/V-04 负向矩阵未执行）冻结语料的观察/拒绝行未被回放

- **违反的准则**：SD-01 §7 V-01（`:124`）与 V-04（`:127`）要求普通手输对照粘贴/自动填充/语音/F4/重复通知/重复测试键、密码/PIN/只读/禁用/读取失败、路径/网址/邮箱/参数/赋值/随机串，以及 V-04 的重复确认、切焦后相同前缀、换选区、拒写、旧页、删除后迟到回执均零观察/零新增；Plan §6 的 V-01/V-04（`:87`、`:90`）同样列为待执行。
- **实际**：`shared/tests/programming-vocabulary.json:176-236` 的 `switches`、`observation_emission`（20 个操作行，含 autofill、voice、F4、duplicate_edit_notice、duplicate_test_key、PIN、read_failure、各路径/网址/邮箱/参数/随机样本）、`state_contract`、`v_cases`、`budgets` 没有消费者；`windows/ime/tests/programming_vocabulary_test.cpp:62-234` 只读 `limits`、`word_cases`、`prefix_cases`、`rank_seed`、`rank_cases`、`key_baseline`。work 的 vocabulary 宿主脚本只新增了 paste、password、read-only、WinForms/Notepad 主路径与选后空格不重复；未发现 PIN、键盘/引擎 disabled（corpus `engine_disabled`）、scope 读取失败、autofill、voice、F4、重复通知/重复测试键、路径/网址/邮箱/flag/assignment/random 的端到端零观察断言，也没有 V-04 的切焦/换选区/拒写/旧页/迟到回执零增量断言。`vocabulary_learning_state` 只测纯状态机（且测的是 F-01 未覆盖的 Press/Verify 路径）。注：owner_pipe 已测学习开关关闭时 `Observe` 被拒，但不等同于引擎 disabled 的宿主路径。
- **最小后续检查**：逐项执行并记下上述 corpus 行（或为每项建立明确断言并绑定 corpus），给出零观察/零增量/零误替换结果；补齐后重做 T-05。仅靠代码推断不能支持 AC-01"V-01 通过"。

## 4. AC 与规范增量映射

| 项 | 结论 | 依据 |
|---|---|---|
| AC-01 | **未通过** | F-01 使非连续手输也可成词；F-02 使敏感/不确定字段仍可发个人词查询；F-03 契约冲突；F-05 V-01 负向矩阵缺执行。开关组合、默认关闭、词形/敏感样例与既有敏感字段主路径有测试。 |
| AC-02 | **成立（机制/回归）** | 本轮 native store/owner_pipe/contract 全部 0 失败：首次仅内存、第二次 typed=2 落盘、重启清暂记、跨进程查询、大小写/分隔符/字面优先/排序/翻页、手工短码优先与原文去重；F-01 的假观察路径属 AC-01 前提，不否定这些机制结果。 |
| AC-03 | **未独立成立** | work 宿主证据（15/21/13 checks）覆盖 WinForms↔Notepad 学词、Ctrl+Shift+Insert/鼠标选择、计数一次、选后空格不重复；复审未获得新鲜宿主复跑（见 §1），且 V-04 必需负向子集未执行（F-05）。 |
| AC-04 | **成立** | 本轮独立 native profile/store、`profile-backup` 134 checks 0 失败、`owner-restore`/`stale-confirm` 及 plan004 均通过；v1/v2/v3、缺层清空、目标本机许可、失败回滚、old_moved/发布后恢复在测试与代码中一致（`profile_backup.cpp:1274-1310`、`:1475-1560`；`key_router_test.cpp:4304-4315`）。损坏自动词档案/成员的专项端到端样例仍可补强，但解析器与既有坏档回归覆盖。 |
| AC-05 | **未通过** | plan004/旧回归本轮通过；legacy capability gate 0 新消息通过；快捷键口径算术通过。F-04：冻结 p95/IPC/按键数比较预算未测。 |
| SD-01 | **已交付文档但不合实现** | 新规范齐全；F-01/F-02 违反其 §3，F-03 的 Test 规定与实现相反。 |
| SD-02 | **成立** | `input-preferences.md` 的学习开关/窗口说明/编程词库入口与设置默认/独立保存/读取失败禁用一致；`settings_window_load_error` 0 失败（`engine_dialogs.cpp:643-660`、测试 `:5373`/`:5394`）。 |
| SD-03 | **文档成立，行为仍受 F-01/F-02 约束** | `windows-daily-use.md` 1.1.1 已写；其"核对实际输入变化/空选区、旧页/敏感"由本复审指出缺口。 |
| SD-04 | **成立** | `profile-backup.md` 的 v3、缺层、许可、记录数、回滚/中断恢复规则与 `profile_backup.cpp` 一致，并由本轮 134 checks 覆盖。 |

## 5. 审计修复复核（逐项）

| 修复项 | 结论 | 证据/说明 |
|---|---|---|
| 每激活唯一 dedupe ID | **通过（代码/单测）** | `textservice.cpp:1577-1589` 用 rd+QPC+实例地址播种、单调自增；`key_router_test.cpp:4401` 的 `TestVocabularyIdsUnique` 经 `programming_vocabulary_legacy_gate` 0 失败。 |
| Test-only 学习 + 编辑后批核验 | **实现存在但阻断** | `OnTestKeyDown`→queue→timer→`ApplyObservedBatch`（`:4399`、`:1701`）；F-03 规范相反、F-01 丢掉锚点/光标核验。 |
| 按键回调无新增 IPC/ disk 写入 | **通过（新增词汇操作）** | 键回调只入队/安排 timer（`:1736-1775`、`:1591-1599`）；Observe 仅在 timer 的 `FlushVocabularyObservations`（`:1664-1680`），Confirm 仅在 timer 的 `FlushVocabularyConfirmation`（`:1601-1634`）。既有 `settings_.Get()` 的文件时间戳缓存路径不是本次新增、规范只禁写；未发现新词汇跨进程写入在键回调发生。 |
| timer 独立于英文窗口 | **通过（代码）** | candidate window refresh handler 在任意 vocabulary pending 时调用 `RefreshEnglishPage`（`:876-883`）；`RefreshEnglishPage` 先 `RefreshVocabulary()` 再检查英文窗（`:1826-1830`）；`learning` 不要求 `english_candidates`。但无"只开学习"的真实宿主实测（F-05）。 |
| 确认 caret/候选页/前缀重核 | **通过（代码/work 证据）** | `FlushVocabularyConfirmation:1610-1634` 重核 generation、token、anchor/caret；Classic 存 `expected_caret` 并比较（`:1962-1965`）；TSF anchor（`:1993-2007`）；engine `Confirm` 复核 revision 与 query→word 匹配（`programming_vocabulary_store.cpp:335-354`）。新鲜宿主未复跑（§1）。 |
| 设置/发布后恢复 | **通过（本轮测试）** | `profile_backup.cpp:1274-1310` 用 `.restore-settings-new` 快照与旧设置许可；`RecoverProfileJournal` target_is_new 时重放（`:1475-1560`）；本轮 `programming_vocabulary_profile` 0 失败；work host 阶段后目标许可保留。 |
| 严格 input-scope 失败 | **部分通过** | observation/confirm 的 `CanLearnVocabulary` 严格检查 `LearningKeyboardEnabled`+`LearningScopeSafe`（`:1327-1350`、`:1381-1484`）；查询路径仍缺严格门，见 F-02。 |
| manager 禁用状态 | **通过** | `engine_dialogs.cpp:646-660` 读失败时同时禁用 `programming_vocabulary` 与 `vocabulary_manager`；`key_router_test.cpp:5373/5394` 断言；本轮 fixture 0 失败。 |
| CapsLock / 小键盘 | **通过（代码），缺专项测试** | `textservice.cpp:1752-1759` 用 `GetKeyState(VK_CAPITAL)` 得大小写并仅 NumLock 开时接受小键盘数字；无专项测试行（F-05 一类的证据缺口，非新功能性反例）。 |
| 计数饱和于 uint32 | **通过（代码/解析单测）** | `programming_vocabulary_store.cpp:103-105` 的 `Increment` 对 `UINT32_MAX` 饱和；`programming_vocabulary_test.cpp:195-200` 验证耐久往返；未直接测 MAX 时再 Observe/Confirm 的增量（可补）。 |
| 面板/旧页失效 | **部分** | store 每个成功突变递增 revision（首次 pending 也递增），`SelectEnglishCandidate` 传 `vocabulary_revision`，engine Confirm 拒绝旧修订/旧页；本轮 store/owner_pipe 覆盖 stale/duplicate 确认。但无专门复查"面板显示后 forget/clear/restore 点击"的宿主负向回放（F-05）；旧页替换在确认前仍会写入显示候选文本，只保证零计数。 |

## 6. 后续与门

1. **work**：处理 F-01–F-05（修复轮次 1）；F-03 如选择保留 Test-only 行为，先走批准的语义/规范修订，否则按 SD-01 恢复 Test-passive。F-01/F-02 修好后重跑受影响的 native、宿主与负向子集，并补齐 F-04 的实测预算与 F-05 的语料行。
2. **T-04/T-05 重开**，`status: executing`、`current_step: 3`；T-01–T-03 保留。T-06 不勾选、不进入 merge。修复后的新 commit 须重新绑定 `reviewed_commit`（当前仍为 `051d250`）。
3. 证据清单 `docs/plans/evidence/029/manifest.json` 的 `overall_status: execution_done`/`task_verified` 是 work 交付时记录；本次 verdict 之后其 T-05 结论不再有效，待 work 重做证据时更新（复审者未改它）。
4. merge 仍负责归档、ROADMAP/设计 10/交付报告；本复审不动这些。

---

## Round 2（final re-review）

- **结论（outcome）**：**needs_fix**（round 2，2026-12-25）。不授予最终 pass；Plan 保持
  `executing`，不进入 merge。F-01–F-05 的原始反例/缺口部分闭合，但存在 F-06–F-09。
- **Plan / 修订 / 范围**：PLAN-029，`plan_revision: 2`；范围仍是整个 Plan 的
  AC-01–AC-05 与 SD-01–SD-04。由 work 提交的 bffa652 同时更新了 r2 的 Plan §5 与
  SD-01；批准语义变化仅限 Test 暂定队列的澄清（验收不变）、锚点/光标连续性说明、
  以及"任何可能返回个人词的查询"必须使用与学习观察相同的严格字段证明（含原有英文
  候选查询）。`input-preferences.md`、`windows-daily-use.md`、`profile-backup.md`
  本轮未改。
- **Reviewer 身份与限制**：仍是独立委派子代理 `pv-reviewer`（DeepSeek Harness，未
  参与实现），本轮为不同复核上下文。只写本复审文档与 Plan 的回执/状态；未改产品、
  测试或构建产物。`docs/plans/DEBTS.md` 的用户改动未触碰、未暂存。所有本轮
  scratch OutDir/探针位于 `D:/autostack/plan-artifacts/plan-029/auto-input/`，不入仓。
- **工作区 / 分支 / 基线**：`D:/autostack/auto-input`，`main`。`base_commit`
  `5d535d2b0cba2146217bbdfcf6e9c1785dfd2f35`；本轮修复基线（上一轮
  `reviewed_commit`）`051d250a58cb0318e98124bc74e1194430a797c1`；实现提交
  `bffa652faf190e05ce11db022041307a12f7402c`；test-only 计时提交
  `128e03c5c283139b477bd32b8f1337068297736d`；本轮固定的 **`reviewed_commit`
  `128e03c5c283139b477bd32b8f1337068297736d`**；文档/证据交接 `tree_head`
  `7dff75b3092a68772bdb417241fbe9553a922997`。`git diff --name-status
  128e03c..7dff75b` 只有 Plan 与 `docs/plans/evidence/029/*`（14 个文档/证据文件），
  无代码/测试改动。工作树开始复审时只有用户既有的 `M docs/plans/DEBTS.md`。
- **复审期间基线变脏（不计入本轮）**：17:27:26 左右（本次复审 interim 之后）工作树
  出现未提交的 `windows/ime/textservice.cpp` 与稍后的
  `windows/ime/tests/host-acceptance.ps1`（包含 bootstrap/had_anchor/invalid_key
  与 host 测试改动，非复审者所写；复审者未改任何代码/测试）。lead 已确认这些是
  未提交实验并停止编辑；它们不在 `reviewed_commit` 中，**没有纳入本轮判定**；本轮
  冻结基线仍是 `7dff75b`。若 work 提交它们，须作为新的代码提交进入下一轮复审。
- **构建 / 依赖**：仍使用 `windows/ime/build-debug`（CMake Debug，incremental），
  未用 Release 或 `windows/ime/build`。本轮二进制哈希：DLL
  `4C0839F93849EABE283750F995DB73E6B082FCCBD4BEB90B2292D6CD79963042`、fixture
  `1CB00434C5A0E48B5169E40A6E19636E1E95E48129C12F4AB930EDB442F2510E`、engine
  `18969AD6EAEB6122E19B149108F4713B1E6DB65F695963F59FBCF61AB8B67345`，与
  `docs/plans/evidence/029/summary.json` 一致；CMakeCache 为
  `CMAKE_BUILD_TYPE:STRING=Debug`。

### R2.1 证据身份与本轮独立实测

- **work final2 证据**：`docs/plans/evidence/029/manifest.json` 的 12 个文件字节数与
  SHA-256 重算 **12/12 一致**；`summary.json` 的 `git_head` 为 `128e03c`，`host.status=PASS`、
  `override_removed=true`。已读 `plan-artifacts/plan-029/auto-input/t06/final2` 的
  host 日志（WinFormsLearn 31 checks、NotepadSelectLearn 23、WinFormsSelect 15，
  failures 全 0；native 83 cases、778 checks、0 failures，total 7.040 s；`run-plan004`
  42/0；`profile-backup` 134/0；owner-restore 10/0、stale-confirm 9/0）。**这些是 work
  的观察，不是复审者的新鲜宿主观察。**
- **work 的测量值（作为待复核证据）**：IPC query/observe/confirm p95
  1.551/6.799/6.557 ms；Notepad refresh/selection p95 4.650/16.124 ms；WinForms
  refresh/selection p95 7.369/10.721 ms；WinForms key-to-edit p95：empty 94.397、
  learning-pending 31.799、learned 29.803、disabled 31.898 ms。它们记录了
  `VOCAB_TIMING`/`VOCAB_LATENCY` 原始行并被 manifest 引用（`summary.json` 的
  measurements），但 `manifest.json` 的 12 个文件只含压缩后的证据日志，完整原始
  运行日志在 plan-artifacts；这不是复审者重跑的数据。
- **独立重跑 1（完整 fresh 编排、当前 HEAD，foreground 未被锁）**：
  `pwsh -NoProfile -File windows/ime/tests/run-plan029.ps1 -SkipLegacy -OutDir
  D:/autostack/plan-artifacts/plan-029/auto-input/review-pv2-20261225-1712`，
  rc=**1**、wall 53006.5 ms。`native-fixture` exit 0：**83 cases / 778 checks /
  0 failures**，total 6715.438 ms、输出 wall 14223.012 ms；新用例均 ≤10 s，点名用例：
  contract 16.388 ms、store 83.186 ms、learning_state 0.419 ms、profile 294.402 ms、
  owner_pipe 3093.098 ms、legacy_gate 18.432 ms、settings_window_load_error 65.642 ms；
  同轮 `user_settings_store` 113.379、`settings_owner_pipe` 1861.534 等 failures=0。
  `VOCAB_LATENCY` 实测：query p95 1.654 ms、observe 7.813 ms、confirm 6.544 ms（均
  ≤100 ms，符合）。
  - `host-winforms-learn` **exit 1**：唯一失败为
    `empty_key_to_edit p95 302.096 ms > 250 ms`（`SUMMARY checks=31 failures=1`）；
    其余行为检查（含 moved-caret negative、forbidden 六形状、password、4 个
    programmatic write 词、disabled learning）均 PASS；`NATIVE_CASE WinForms
    ms=8301.456`（<10 s），`NATIVE_TOTAL ms=9785.332`，但编排 phase wall **10998.694 ms**
    （>10 s）。
  - `host-notepad-select-learn` exit 0（`checks=23 failures=0`），`NATIVE_CASE
    Notepad ms=8966.823`、`NATIVE_TOTAL ms=9913.426`、phase wall **10558.665 ms**（>10 s）；
    `host-winforms-select` exit 0（`checks=15 failures=0`），wall 5700.373 ms，refresh/
    selection p95 7.103/12.822 ms。
  - 本次运行期间机器处于 **76% 负载**（其他代理的 `cargo`/`rustc`/`cl` 等进程在跑），
    因此这不是一个干净的性能基准；但它仍是本复审在真实可交互前台上的实际观察，
    且 host 脚本自己的 250 ms gate 失败、host 状态 FAIL。`override_removed=true`、
    HKCU override 已移除、隔离 owner/Notepad/temp 已清理（最后仅安装版 PID 26608 与
    无关 Notepad 27556/43884 留存）。
- **独立重跑 2（无效，不计）**：`review-pv2b-20261225-1721`，rc=1。运行中前台被用户
  的 Chrome（PID 53044）抢走，WinFormsLearn/NotepadSelectLearn 先后在
  `timed English input retains its target` 处失败（checks 12/13），后续
  WinFormsSelect 因前一轮失败留下的 toggle 状态报
  `The prepared profile has the wrong toggle for ProgrammingVocabulary`；这是前台被抢
  导致的无效运行，不用于结论。清理后 override 不存在、无隔离引擎残留。
- **未重跑范围**：因本轮只改 `windows/ime/` 与 spec/Plan/evidence，未重跑旧档案/
  profile-backup 全量（`windows/engine/profile_backup.cpp` 与 manager 测试在
  `051d250..128e03c` 未变；Round 1 的独立 134/0、42/0、10/0、9/0 仍适用于未变
  代码；work final2 另有 134/0）。10 s 结论以各用例实际计时为准，不把 phase wall
  的进程启动开销混为内层 case；但两者超出 10 s 的数值如实列出（F-09）。

### R2.2 Round 1 findings 的闭合情况

| Round 1 | 本轮状态 | 依据 |
|---|---|---|
| F-01 锚点/光标连续性 | **原始复现已闭合，但首位批次仍有缺口 → F-06** | `ReadTsfVocabularyWindow` 现在 `caret_out` 是独立 clone（`textservice.cpp:429-435`）；refresh 用 prior anchor + `fresh caret ShiftStart(-delta)` 比较 `previous_anchor` Start（`:1516-1546`）；Classic 用 `EM_GETSEL` 偏移 `prior+delta`（`:1723-1725`）；`anchor_valid` 纯状态测试与真实 WinForms moved-caret negative（final2 host log `moved caret to another same-token suffix cannot complete an observation`）通过。原始"已核验 token 后移动光标"路径被拦住。 |
| F-02 严格字段证明缺查询门 | **主 timer 查询、selection 起始与确认已闭合；页导航仍有缺口 → F-07** | 查询 timer 在 `RefreshEnglishPage:1971-1975` 先于 `LoadEnglishPage` 检查 `LearningKeyboardEnabled + LearningScopeSafe`；`BeginEnglishSelection:1913-1915`；严格 helper 的 app-only password/PIN/value-read/list-read 失败与 malformed value 用例由 `segment_tsf_test.cpp` 新增并通过。但页导航路径见 F-07。 |
| F-03 SD-01 Test 语义冲突 | **闭合** | r2 Plan `:47` 与 SD-01 `:70-75` 明确允许 Test 仅入内存暂定队列/安排 post-edit timer、不得 IPC/写盘/产生观察/推进已验证状态，匹配 Down 去重；`ObserveVocabularyKey(..., from_test)`（`:1850-1908`）、`OnTestKeyDown :4542` 与 `OnKeyDown :4577-4584` 的去重与"仅 timer 推进"一致。审批语义 r2 已落文档，复审不再按 r1 旧句判定。 |
| F-04 延迟/按键数预算未测 | **work final2 已测并记录；本复审重跑未获干净通过 → F-09** | work final2 的 IPC/refresh/selection p95 与四组 key-to-edit p50/p95 已输出并纳入 summary measurements；本轮 native IPC 也通过。独立宿主重跑在 76% 负载下 `empty_key_to_edit p95 302.096 > 250` 且两个 phase wall >10 s；第二次重跑因前台被抢无效。没有干净独立宿主 pass 样本。 |
| F-05 V-01/V-04 负向矩阵 | **部分闭合，仍有 F-08** | 新增 `observation_emission` 遍历（19 行都读）、6 个 forbidden 形状的 host WinForms 断言、programmatic paste/autofill/voice/F4 四词、password/read-only、Pin/value failure 的 helper fixture、学习关闭与 English-off Notepad 实测；但 19 行中只有 8 行实际执行，其余 11 行的计数是读 fixture 自己的 `observe=0`（见 F-08）。 |

### R2.3 Round 2 Findings

#### F-06（阻断）首位批次无 prior anchor 仍只凭 after-window 接受，宿主未应用首键也可推进

- **违反的准则**：r2 SD-01 `:70-75` 与 Plan `:47`："若宿主未应用该编辑、匹配键未交付或批核验失败，整批丢弃"；SD-01 `:52-53` 每次按键核对实际字符/退格与光标增量。
- **路径**：`textservice.cpp:1712-1726` 在 after activation/`CancelVocabularyLearning` 后
  `vocabulary_stream_anchor_ == nullptr`，仍令 `anchor_ok = !prior_anchor || anchor_matches`
  并把 `after.anchor_valid = anchor_ok`（故为 true）；`vocabulary_learning.cpp:185-250`
  的 `ApplyObservedBatch` 对 inactive 状态只用 `key_codes` 构造 stream 并调用
  `WindowEndsWithExpected(after, stream)`，不检查编辑前文本/光标。`ReadVocabularyWindow`
  的 `delta` 在没有 previous anchor 时不起作用。`header` 注释把这种情况称为
  "first bootstrap observation with no prior anchor"。
- **复现输入 / 期望 / 实际**：在检出外编译当前已提交的 `vocabulary_learning.cpp` +
  `core/programming_vocabulary.cpp` 并运行 `review-pv2-probe/probe.cpp`（未改仓内
  文件）：状态 inactive、after window 已是带边界的独立 `a`（`anchor_valid=true`，
  模拟 textservice 在无 prior anchor 时的赋值），`ApplyObservedBatch(after, {'a'})`
  返回 `ok=1 active=1 token=a completed=0`——没有发生任何 host edit 也能进入已验证
  的 token；继续输入 `uto-lang ` 后 `ok=1 completed=1 word=auto-lang`。期望两次
  （尤其首键）都丢弃、零观察；实际可收词。这个首键缺口在原 "typed a + move caret"
  测试之后也可能出现（activation、Cancel、选择后 anchor 被清），而 real host 测试
  总是在首键后等待 anchor 已建立。
- **最小后续检查**：首键也必须有可比较的编辑前锚点/偏移（例如在 Test/Down 排队时
  仅读并保存光标范围，不发送写/IPC），或在没有 prior anchor 时不接受任何状态推进，
  仅建立 baseline；补"首键未交付/未应用、字段已有同形 standalone token"的
  distinguishing case。注意：复审结束时工作树已有未提交的同类 bootstrap 修改，
  但它不在本轮 `reviewed_commit`，且本报告不将其算作已验修复。

#### F-07（阻断）页导航仍发送未经过严格字段证明的个人词查询

- **违反的准则**：r2 SD-01 `:89-92`："学习开启时，**任何**可能返回个人词的查询都
  必须通过与学习观察相同的严格字段证明……证明失败时连原有英文候选查询也不发送"；
  Plan `:60` 的同一约束。
- **路径**：`textservice.cpp:1935-1943` 的 `EnglishSelectionKey` 在
  `english_selecting_` 中处理 PgUp/PgDn，直接调用
  `LoadEnglishPage(english_prefix_, next)`；后者 `:2025-2032` 直接发
  `engine_.EnglishCandidates`（不带任何 strict scope 参数），服务端
  `windows/engine/engine_server.cpp:1543-1579` 仍会把 vocab 合入。该分支入口
  `:1928-1930` 只有旧的 `CanOfferEnglish`（`textservice.cpp:1195-1207`，依赖 fail-open
  `IsSensitiveContext`），没有 `LearningKeyboardEnabled`/`LearningScopeSafe`；严格
  检查只加在 `RefreshEnglishPage` 的 timer 路径 `:1971-1975`、`BeginEnglishSelection`
  `:1913-1915` 和观察/确认 gate（`CanLearnVocabulary:1348-1356` 的调用点）。
- **复现输入 / 期望 / 实际**：正常字段中输入 `auto`（已学 `auto-lang`），strict proof
  成功并进入 `Ctrl+Shift+Insert` selection；随后同一 context 把 app-only input scope
  改为 `IS_PASSWORD`（或使 scope/selection 读取失败）而不换焦点/context；按 PgDn。
  期望严格证明失败，不发任何英文/个人词查询。实际旧 `CanOfferEnglish` 对 app-only
  scope 不知情，`EnglishSelectionKey` 走 PgDn 分支直接 `LoadEnglishPage`，发送
  `kEnglishCandidates` 并得到个人词；且发生在 key callback。新增 helper fixture
  只证明 `LearningScopeSafe` 自身分类正确，没有覆盖这条查询入口。
- **最小后续检查**：把严格证明放到所有 query 共同出口（如 `LoadEnglishPage` 内部
  或 PgUp/PgDn 分支）而不是只放 timer；补"selection 开始后 scope 变敏感/读取失败
  再翻页→零查询、原英文候选项也不显示"的区分性用例。

#### F-08（阻断，F-05 未完全闭合）`observation_emission` 只真正执行 8/19 行，"19 行全部 consumed" 是计数假象

- **违反的准则**：r2 Plan 测试设计 V-01 `:88` 与 SD-01 V-01 `:134`；Round 1 F-05 的
  "每一条必须有行为或明确断言，而不是仅读 fixture 的期望值"；work 回执
  `:127` 的 "all 19 frozen observation_emission rows consumed" 主张。
- **实际**：`programming_vocabulary_test.cpp:250-309` 循环读取 19 行；仅
  `type_word_plus_space`（:265-274）、6 个带 `text` 的形状（:275-292）、
  `repeat_same_test_key`（:295-304）实际调用 `ApplyObservedBatch`。其余 11 个非
  text 行进入 `else`（:293-305），**只做 `if (observe == 0) ++nontext_zero_rows`**，
  然后 :307-309 用 "`positive_rows == 1 && text_negative_rows == 6 &&
  nontext_zero_rows == 12`" 断言"19 rows consumed"。"非 text 零行"来自语料自己写的
  `observe:0`，不是执行这些操作得到的观察。注释（:235-240）称 host-only 行由宿主与
  helper fixture 回放，但本审查只在宿主中找到：4 个 programmatic write 词共用同一
  个 `$box.Text = $progWord` 循环（host-acceptance.ps1:2151-2159），password/read-only
  （:2162-2189）、selection（host 日志与计数器）、learning-off 与 English-off
  （:1740-1751, :1764-1773）以及 `segment_tsf_test` 的 `LearningScopeSafe` helper
  直接调用；`engine_disabled`（corpus `disabled`）和 `duplicate_edit_notice`
  没有任何消费者；voice/F4/autofill 只被替换成程序化 `.Text` 赋值，未走实际
  F4/voice 动作的失效路径。故"all 19 consumed"不成立，V-01 的 engine-disabled、
  duplicate-edit-notice 与若干显式动作失效仍是未验证证据。
- **最小后续检查**：为 19 行逐行给出实际入口/断言（每行一个可观察结果；host-only
  行由真实键/动作或服务端/宿主调用驱动），不把 fixture 的期望字段当作覆盖计数；
  补 engine_disabled、重复编辑通知、实际 F4/voice/autofill 的零观察断言。

#### F-09（阻断/验证限制）本机复跑未给出干净的 timing pass；host gate 在负载下失败

- **违反的准则**：SD-01 `:140-142` 冻结预算（IPC≤100 ms；英文刷新/选词提交 p95
  ≤250 ms；每个新用例 ≤10 s）与 Plan V-04 `:91` "对比关闭、空档、学习档的按键数、
  每键 p50/p95 和误替换"；work 的 `host-acceptance.ps1:1425-1431` 自己把各
  `VOCAB_TIMING` label 的 p95 门限设为 250 ms 并以 `Check` 失败退出。
- **本轮独立观察 / 期望 / 实际**：在 foreground 可用的当前 HEAD 上（第一次重跑），
  `host-winforms-learn` 唯一失败为 `empty_key_to_edit p95 302.096 ms > 250`，host
  `SUMMARY checks=31 failures=1`、phase `exit=1`；同时 WinFormsLearn/NotepadSelectLearn
  的编排 phase wall 为 **10998.694 / 10558.665 ms**（>10 s；内部
  `NATIVE_CASE` 8301.456 / 8966.823 ms、`NATIVE_TOTAL` 9785.332 / 9913.426 ms 均在
  10 s 内）。该 run 处于 **76% 机器负载**（另有 cargo/rustc/cl），不是干净性能
  样本，不能据此断言稳定回归；但它证明 work 的 final2 通过并非本机可重复的当前
  观察，尤其 host 的 250 ms gate 没有余量。第二次重跑被用户前台 Chrome 抢焦点
  （12/13 checks 失败、后继 profile toggle 错误），不计。复审者没有第三次重跑
  （用户最后输入空闲仅 235 ms）。
- **最小后续检查**：在无他人编译/前台干扰的空闲机器上重做一次完整 host-only 与
  IPC 复跑，记录余量；若仍偶发超 250 ms 或 phase/wall 超 10 s，优化实现/测量口径
  或把预算与 "case" 边界写清楚；本复审不把 work final2 日志当自己的 pass 观察。

### R2.4 验收与规范映射

| 项 | 结论 | 依据 |
|---|---|---|
| AC-01 | **未成立** | F-06 首位无 anchor 可假收词；F-07 页导航可漏严格查询；F-08 负向矩阵未全执行。核心开关/敏感/词形与新增宿主 forbidden 检查有进展。 |
| AC-02 | **保留成立** | 本轮 native 83/778/0（独立）及 work final2；store/owner_pipe/contract 覆盖 first-pending、重启清暂记、typed=2、跨进程查询、排序/分页、手工短码优先、profile 隔离。 |
| AC-03 | **未完全成立** | 本轮 fresh host 主路径（WinForms↔Notepad 学词、鼠标/键盘选择、计数一次、选后空格、moved-caret negative）基本检查通过，但 fresh run 因 F-09 timing gate rc=1；V-04 的重复确认/切焦/拒写/旧页/迟到回执等负向完整集仍未完全覆盖（F-06/F-08）。 |
| AC-04 | **保留成立** | Round 1 独立 profile-backup 134/0、run-plan004 42/0、owner-restore 10/0、stale-confirm 9/0 与 work final2 的 134/0；`profile_backup.cpp`/manager tests 在 `051d250..128e03c` 未改。 |
| AC-05 | **未成立** | legacy/legacy_gate 与 key_baseline 算术仍成立；work final2 记录了 p95/按键数测量，但本机重跑 timing gate 失败（F-09），不能声称在冻结预算内稳定通过。 |
| SD-01 (r2) | **大部分一致，但 F-06/F-07 与 r2 新增文字不符** | r2 的 Test 暂定队列措辞与实现吻合（F-03 闭合）；锚点/查询严格证明的绝对句被 F-06/F-07 打破。 |
| SD-02/SD-03/SD-04 | **保留成立** | 本轮未改其余三份规范；设置/管理入口、daily-use 说明、profile-backup v3 与既有证据一致。 |

### R2.5 后续门

1. **work**：修复 F-06、F-07、F-08；在空闲机器上复跑 F-09 并保留余量。复审结束时
   工作树未提交的 `textservice.cpp`/`host-acceptance.ps1` 修改不属于
   `reviewed_commit`，若提交则形成新的代码基线，需另轮复审；本轮只审查
   `7dff75b`/`128e03c`。
2. **状态**：Plan `status: executing`、`current_step: 3/7`，T-04/T-05 重开，T-06
   不勾选、不进入 merge；`reviewed_commit` 固定为 `128e03c5c283139b477bd32b8f1337068297736d`。
3. **merge**：仍只负责归档、ROADMAP/设计 10/交付报告；本复审不动这些。已交付的
   `manifest.json` 中 `overall_status: execution_done`/`task_verified`（work final2）
   是 work 声明，不能替代本轮的 needs_fix 结论；work 下轮更新证据。
