# PLAN-029 最终复审（review_scope: final）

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
