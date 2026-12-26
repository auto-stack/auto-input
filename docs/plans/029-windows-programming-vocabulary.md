---
plan_id: PLAN-029
status: executing
feature_name: Windows 个人编程词汇学习与英文补全
author: [Codex]
created_at: 2026-12-24
updated_at: 2026-12-26
plan_revision: 2
current_step: 3
total_steps: 7
supersedes_spec_components: [docs/specs/autoime/input-preferences.md, docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/profile-backup.md]
new_spec_components: [docs/specs/autoime/programming-vocabulary.md]
touched_goals: []
---

# PLAN-029 Windows 个人编程词汇学习与英文补全

## 0. 变更摘要

第一阶段 P0，第一项。在本机学会用户反复写过的名称，在另一个应用输入 `auto` 就能选到 `auto-lang`、`auto-os`。保留英文逐键上屏，给 [PLAN-030](030-windows-programming-candidates.md) 提供同一份个人词库。

## 1. 目标

无需手工建词、工程识别或模型。支持带连字符、下划线、大小写和数字的名称，保留同前缀多条及原始拼写。用户可停用、忘记和清空，可在主动备份后恢复。中文组合的候选展示交给 030。首字母简写、近期衰减、上下文排序、工程读取、Linux 前端和发行安装包不在本次交付内。

## 2. 架构方案

Windows 文本服务在已确认可学习的焦点内核实完整直输，向本机共享引擎提交一次观察。共享引擎按档案暂记、持久化、查询和确认，返回带来源的候选。英文页面与后续中文消费者使用同一份检索和计权规则。自动词、手工短语、英文别名、Rime 拼音学习分开保存。

## 3. 技术栈

Windows x64、MSVC/C++17、TSF 编辑会话和 Classic Edit、命名管道、现有共享引擎、原生设置窗口、档案事务、PowerShell 与原生夹具。沿用现有 TSF GUID、安装器 AppId、Rime 方案和用户数据根。

## 4. 需求分析与背景调查

- [设计 10 §1–6](../design/10-programming-vocabulary.md) · [程序员词汇路线](../ROADMAP.md#程序员词汇) · [引擎所有权](../design/07-auto-input-shared-engine.md) · [英文词组与个人术语](../specs/autoime/phrase-management.md)。本轮用户授权为 AutoInput 设计、路线和第一阶段立项，未执行开发、安装或真实数据采集。
- 基线 `68bec80`。[EnglishPrefix / MatchEnglishCandidates](../../windows/ime/english_candidates.cpp) 接受空白或文档边界内的 2–32 个字母，完整短码优先，单词按字母序。[文本服务](../../windows/ime/textservice.cpp) 的 `CanOfferEnglish` 依赖英文候选开关。`ObserveEnglishKey` 可能从测试键和实键路径进入，`OnEndEdit` 也会看到程序写入，两者都不能直接当作学习凭据。
- [协议](../../core/protocol.h) v3 的 `kEnglishCandidates` 只返回翻页状态及文字。[引擎服务](../../windows/engine/engine_server.cpp) 和客户端都要复核准入。[档案实现](../../windows/engine/profile_backup.cpp) 仅接受 v1/v2 白名单。不能将新增自动词直接塞入手工短语或扩写旧响应。
- 不依赖 PLAN-028 上游。共享设置、协议、宿主改动与 028 以及后继 030 串行。实施开始时复核 main、新使用的能力位及其他写入者，保留无关改动。

## 5. 详细设计

### 学习条件

- 新设「学习编程词汇」，新装、旧档缺项和非法值均关闭。设置页解释本机跨应用保存，提供逐词忘记、清空并确认。开关与 `programmer_mode` 独立。只开 `english_candidates` 维持原功能，只开学习可收词但不弹英文窗，两者均开才在英文窗提供自动词。停用后拒绝在途观察和旧选择，清掉暂记，已存词可清除。
- 英文直输起点限文档开头、空白或紧邻已上屏汉字，结束以实际插入的空白为首批可验证词界。只跟踪本次连续手输的有限单词，核对焦点代次、光标、空选区、按键与实际变化及左右边界。移动、切焦、切模式、修改选区、取消、撤改或无法归因就丢弃本次观察，不能再从中间开始收后缀。重复测试键、编辑通知和同一确认回执只算一次。
- r2 澄清（验收不变）：Windows TSF 对直通键可能只调用 `OnTestKeyDown` 而不调用 `OnKeyDown`。`OnTestKeyDown` 可在内存中排队当前物理键的暂定动作并安排宿主应用后的核验，但不得发送 IPC/写盘、产生观察或改变已验证词状态；同一物理键的匹配 `OnKeyDown` 仍须去重，只有宿主应用后的批次按锚点/光标净增量、实际文本与边界核验成功才推进状态。一个词两侧只读有限窗口和空选区，核验不得只凭另一位置的相同后缀。学习开启时严格的键盘/输入范围证明同时适用于个人词查询，证明失败则不发送任何英文/个人词查询。
- 先查可编辑性和字段保护。密码、PIN、只读、禁用、查询失败及未能证明可安全读取时不采集。正常未指定特殊输入用途与读取失败分开验证。禁止用整行、全文、剪贴板或全局键盘记录补齐证据。粘贴、自动填充、F4、语音和候选写回不算手输。路径、网址、邮箱、带前导横线或赋值的参数、疑似密钥和随机串整词拒绝，不拆分学习。只能根据当前词及必要边界判断，不能保证识别所有私密名称。
- 首版拟收最多 64 个 ASCII 字符，其中至少 3 个为字母或数字。以字母开头，后接字母、数字或单个分段符 `-`、`_`，分段符后须有字母或数字。超长整体丢弃，不截断入库。纯字母也允许未收录专名。T-01 先冻结普通单词降噪、疑似敏感串规则及正负样本，不能用真实用户输入调参。

### 词库与查询

- 按原拼写区分身份。同一档案同一所有者内首次只暂记，第二次独立完整手输后持久化，初始手输数为 2。暂记有时间和数量上限，过期、退出或关闭学习即清除。完整手输再加 1，明确选中并核实写入后选择数加 1。首版建议分为手输数加两倍选择数，同分按原文逐字节稳定排序。暂记只在内存保存词与必要计数、到期信息，持久层只存版本、原词和聚合计数。
- 自动词查询至少 3 个字母或数字，总长不超过 64。按 ASCII 大小写折叠，未输分段符时可省略它们，已输则按字面前缀匹配，允许查询末尾为分段符。字面前缀优先于省略匹配，同组按分数排序。
- 共享引擎提供独立的个人词查询，受学习许可控制，供 030 直接使用。英文展示时再与原有词表合并，完整手工短码在前，再列自动词和原单词，按输出原文去重、跳过与现有前缀完全相同的文本，保持每页 5 项及跨页顺序。旧短码和单词准入不放宽。
- 只替换可验证的当前前缀，点击或 `Ctrl+Shift+Insert` 后按原选词键确认。绑定来源、原词、会话、焦点、原文字面范围、候选页版本及档案修订。成功写入才确认一次，选择后的空格不会再学一次。仅统计变化不重排已显示的页。忘记、清空或恢复后旧身份失效，旧结果不能复活。忘记不删同形手工词，再出现须重新经过两次手输。

### 所有权和故障

- 能力协商后才使用新消息，保留 v3 旧操作及旧响应。未支持、超时或失败时回到原有输入，禁用自动词路径，不补发不确定的写入。敏感或无法验证的字段连个人词查询也不发。普通字段中尚未出现 `@` 等字符时，合法前缀可能已触发本机只读查询。发现排除条件即停止，不发送该词的学习观察。诊断无词文、前后文和按键。按键回调不做磁盘写入、扫描工程或联网。
- 新数据经档案唯一写者与恢复互斥，原子发布，失败保留上一份已确认状态。新层存在时拟用 `.aipb` v3，预览列出记录数，纳入校验、确认、快照和回滚。无该层继续按 v1/v2 写。恢复缺层档案清空自动词层。学习许可留在本机，正常恢复和中断恢复都沿用恢复前目标的许可，新目标默认关闭。失败回滚保留原数据和许可。持久化失败不能抹掉宿主已成功写入的正文。

### 规范增量

| ID | 目标文件 | 现状 → 拟交付 | 验收 |
|---|---|---|---|
| SD-01 | `docs/specs/autoime/programming-vocabulary.md`（新增） | 无自动词身份 → 学习门槛、前缀、权重、隐私过滤、唯一写者与失效协议 | AC-01、AC-02、AC-03、AC-04 |
| SD-02 | `docs/specs/autoime/input-preferences.md` | 仅英文显示和标点设置 → 独立学习开关及清理入口 | AC-01、AC-04 |
| SD-03 | `docs/specs/autoime/windows-daily-use.md` | 完整短码和纯字母单词 → 可选个人编程名称及显式替换，保留原直输 | AC-02、AC-03、AC-05 |
| SD-04 | `docs/specs/autoime/profile-backup.md` | v1/v2 → 兼读旧版，新层预览、缺层清空、恢复和回滚 | AC-04 |

交付后单独更新设计 10 的已验证范围和路线 029 状态，记录供 030 使用的接口与证据。

## 6. 测试设计

以下均为待执行。Windows x64 按 [README](../../README.md) 新建同版构建，准备隔离用户目录、设置、Rime DLL、共享数据及资源。真实宿主使用匹配的注册构建和隔离所有者，不读写日用档案。T-01 冻结样本和对照，T-05 交付拟新增的 `windows/ime/tests/run-plan029.ps1` 编排。现有回归从仓根运行。

```powershell
.\windows\ime\build\autoime_fixture.exe english_prefix_lookup english_initials_records english_phrase_profile english_phrase_manager english_owner_candidates sensitive_unready user_settings_store settings_owner_pipe
pwsh -NoProfile -File windows/ime/tests/run-plan004.ps1
pwsh -NoProfile -File manager/tests/profile-backup.ps1
pwsh -NoProfile -File manager/tests/profile-write-coordination.ps1 -Case owner-restore
pwsh -NoProfile -File manager/tests/profile-write-coordination.ps1 -Case stale-confirm
```

| 用例 | 操作与观测点 | 关联 |
|---|---|---|
| V-01 | 测四种开关组合及旧设置。对照普通手输和同形粘贴、自动填充、语音、F4、重复通知、密码/PIN、读取失败、路径、网址、`auto-lang@example.test`、参数和合成随机串。敏感或不确定字段零个人词查询。事后排除的普通词可有前缀查询，零观察、暂记和持久化。诊断无词文 | AC-01 |
| V-02 | 同一空档先写一次 `auto-lang `，查无自动词，重启确认未落盘。再各写两次 `auto-lang ` 和 `auto-os `，另一进程查 `auto` 两条均入前五。确认后重启复查原文、频次和排序。另档为空 | AC-02 |
| V-03 | `auto-` 排除 `AutoUI`，`auto-l`、`autol` 命中 `auto-lang`。`parsee` 同时保留 `parse_expr` 与 `parseExpr`，`autou`、`vec` 命中 `AutoUI`、`Vec3`。检验长度 2/3/64/65、拒收 `a-b`、超过一页及无首字母展开。英文同形手工词优先且只显示一次，关闭英文窗后独立查询仍返回自动词身份 | AC-02 |
| V-04 | WinForms 和记事本互换输入、选词角色。分别点击和键选，报告精确正文与选择计数增量。重复确认、切焦后相同前缀、换选区、拒写、旧页、删除后迟到回执均零新增。对比关闭、空档、学习档的按键数、每键 p50/p95 和误替换 | AC-03、AC-05 |
| V-05 | 忘记后一次重输不返回，清空后重开为空，手工同名词仍在。v1/v2/v3 隔离往返、新旧端交叉、并发写恢复、过期确认、损坏成员、写入和发布失败。源开目标关，正常和中断恢复后目标仍关，显式开启后才可查恢复词。反向及回滚也核对目标原许可和数据，旧端收到新消息数为零 | AC-04、AC-05 |

原生夹具逐项核对实际 `CASE`、`failures=0` 和退出码。双宿主复用 [host-acceptance.ps1](../../windows/ime/tests/host-acceptance.ps1) 的 `-EnglishCase` 及各自预置档案，再加新场景，旧用例不能替代真实收词。记录基线、构建、资源、样本版本、延迟、计数和证据路径，缺项单列。

## 7. 验收标准

以下功能由 work 实测，review 独立回放。以第 9 节最新修订的实测记录为准。

- AC-01　V-01 通过。用户明确开启后才学习，非手输、敏感及不确定场景零新增。
- AC-02　V-02、V-03 通过。两次收词、跨进程和重启、拼写及排序均可复现，其他档案隔离。
- AC-03　V-04 两宿主成功提交各一次、仅目标词加权一次，失败和过期零误替换。
- AC-04　V-05 通过。忘记、清空、旧档升级、恢复、发布失败和重复回执不丢原数据或复活旧词。
- AC-05　原英文短码、普通直输、设置和档案回归通过。学习后 `auto-lang` 的前缀键选比完整手输按键少，列出快捷键口径。V-04 延迟在 T-01 预先冻结的预算内，未支持时安全退回。

## 8. 执行步骤

使用独立 clone `D:/autostack/auto-input` 的 `main`，单写者，执行与独立复审先后使用同一检出。任务按下列依赖登记。

- [x] T-01（work，起点）在 `windows/ime/textservice.cpp` 核实 TSF 和 Classic Edit 的最小读回、真实手输与安全字段判定。新增合成语料 `shared/tests/programming-vocabulary.json`，冻结 V-01–05 的筛选、暂记和容量上限、对照与预算，覆盖 AC-01–05。
- [x] T-02（work，依赖 T-01）新增词库模块，扩展 `core/protocol.h`、`windows/engine/engine_client.cpp`、`engine_server.cpp`，交付有来源的观察、查询、确认、忘记接口与旧端回退，验证 V-02、03、05。
- [x] T-03（work，依赖 T-02）接入 `core/user_settings.cpp`、`windows/engine/engine_dialogs.cpp` 和 `profile_backup.cpp`，完成设置、同档写入、清理及备份恢复，验证 V-01、05。
- [ ] T-04（work，依赖 T-03）接通 `ObserveEnglishKey`、`OnEndEdit`、`RefreshEnglishPage`、`SelectEnglishCandidate` 与 `windows/ime/english_candidates.cpp`，验证 V-01–04 的生产路径。（review round 2 重开：F-06 F-07 F-08 F-09 及复验）
- [ ] T-05（work，依赖 T-04）完成新编排、双宿主实测和旧基线回归，按 AC-01–05 记录实测与缺口，冻结供 030 消费的接口。（review round 2 重开：F-06 F-07 F-08 F-09 及复验）
- [ ] T-06（review，依赖 T-05）独立复核提交、隐私拒绝、跨应用确认与档案回滚，回放 AC-01–05，记录结论。
- [ ] T-07（merge，依赖 T-06 通过）核对 SD-01–04 落地，更新设计、路线和交付报告，归档并修正 030 引用及交接基线。

## 9. 复审记录

- 2026-12-24 · stage: new · PLAN-029 r1 · outcome: pass · next: work T-01。设计 10 §1–6（Git blob `899b3dcafcda`），产品基线 `68bec80`。仅建档，尚无执行或独立复审证据。
- 2026-12-25 · stage: work · PLAN-029 r1 · outcome: in_progress · next: T-01。在 `D:/autostack/auto-input` 的 `main` 主检出开始执行，基线 `5d535d2`；工作树已有与本次无关的 `docs/plans/DEBTS.md` 改动，保留不暂存。M0/T-01 先核实 TSF 与 Classic Edit 的有限读回、手输与安全字段，并冻结合成语料与预算。
- 2026-12-25 · stage: work · PLAN-029 r1 · outcome: partial_pass / host_blocked · next: 解锁桌面后复验 T-04 真实宿主与 T-05 编排；T-01–03 实现及非桌面检查已有证据。Frozen contract `shared/tests/programming-vocabulary.json` (v1, baseline `9fd8cf7`) and implementation for core vocabulary/store/IPC/settings/backup/TSF learner are working-tree changes. Debug build (`windows/ime/build-debug`, CMake Debug, incremental) compiled; no Release build used. Non-UI orchestrator `windows/ime/tests/run-plan029.ps1 -SkipHost` pass: `D:/autostack/plan-artifacts/plan-029/auto-input/t05/native-pass2/summary.json` (`native-fixture` 16.851 s; `run-plan004` 22.051 s; full existing `profile-backup` 519.351 s; owner-restore 5.357 s; stale-confirm 4.477 s). Native fixture `SUMMARY cases=82 checks=682 failures=0 total_ms=7301.433`; new per-case times: contract 7.979–18.062 ms, store 53.858–91.949 ms, learning state 0.162–1.639 ms, profile 191.035–294.046 ms, owner-pipe 2963.863–3190.437 ms; all ≤10 s. The cold precompiled profile preparation (9.4–14.7 s) is printed separately as `PREPARE compiled_profile_base`, not a case. `profile-backup` 134 checks 0 failures includes v3 vocabulary round-trip/restore; `run-plan004` 42 checks 0 failures; owner-restore 10 checks and stale-confirm 9 checks 0 failures. First pass saw three stale assertions in the pre-existing archive test (sixth layer, and version 2 became valid); test adjusted to version 99 and six-layer expectations with no product weakening, second pass clean.
- 2026-12-25 · blocker · T-04/T-05 real-host phases NOT_RUN。Foreground is Windows LockApp PID 19484 (`Windows 默认锁屏界面`). The staged WinForms invocation used a per-user HKCU CLSID override to the Debug staged DLL and refused before any input (`[host] SAFETY: self-host form is not the foreground window; refusing to type`); the override was removed (`staged HKCU override removed: True`), and only the unrelated installed engine PID 26608 remained. Do not count `host-winforms-learn` as pass. Repeat after the desktop is unlocked with `run-plan029.ps1` (no `-SkipHost`) and record WinFormsLearn → NotepadSelectLearn → WinFormsSelect evidence; no simulated send is a substitute for V-04 AC-03.
- 2026-12-25 · stage: work · PLAN-029 r1 · outcome: real_host_pass / full_suite_pending · next: full-suite pass then T-06 independent review。The desktop was unlocked by the user. Real staged Debug TSF phases passed in one fresh-profile orchestration (`windows/ime/tests/run-plan029.ps1 -SkipLegacy`), evidence `D:/autostack/plan-artifacts/plan-029/auto-input/t05/host-only2/summary.json`: `host-winforms-learn` 6604.064 ms (WinForms case 4214.250), `host-notepad-select-learn` 6764.914 ms (Notepad case 5423.410), `host-winforms-select` 4697.044 ms (WinForms case 3379.439). Checks 15/21/13, failures 0; exact committed text `auto-lang ` / `auto-os ` after two independent handwritten occurrences, WinForms→Notepad keyboard Ctrl+Shift+Insert selection then Notepad→WinForms mouse selection of `parse_expr`, typed/selected counters exactly `2/1`, no increment for the space after a chosen word, programmatic paste and protected password/read-only fields zero observation. `staged HKCU override removed: True`, staged override absent, no isolated owner remains; the only running engine was the unrelated installed PID 26608. The audit-driven repairs commit `051d250` is the tested code (build DLL SHA-256 `675051A21E5EA2E6BCB489B9FE3E72A2BAD0C4FAA109C76F02169CECE05317F1`), including per-activation unique IDs, deferred timer-only engine writes, post-edit batch verification, strict input-scope checks, confirmation re-binding, explicit panel invalidation, CapsLock/keypad support, saturating counters, manager-button disabled state, and post-publish settings recovery. Full `run-plan029.ps1` including v1/v2/v3 backup and old regressions is running on `051d250`; do not mark T-05 complete until its summary is recorded.
- 2026-12-25 · stage: work · PLAN-029 r1 · outcome: pass · next: T-06 independent final review. Full Debug orchestrator on exact implementation commit `051d250a58cb0318e98124bc74e1194430a797c1` completed rc=0; evidence `D:/autostack/plan-artifacts/plan-029/auto-input/t05/final/summary.json`, console `D:/autostack/plan-artifacts/plan-029/auto-input/t05-final-console.log`. `native-fixture` 15.736 s (83 cases, 705 checks, 0 failures, total 7.224353 s; `PREPARE compiled_profile_base` 8.434 s separately); `run-plan004` 19.782 s (42 checks, 0); full `manager/tests/profile-backup.ps1` 372.817 s (134 checks, 0, includes v3 vocabulary layer and permission recovery); `owner-restore` 5.090 s (10 checks); `stale-confirm` 4.406 s (9 checks). Three real TSF host phases in one fresh isolated profile: WinFormsLearn 5.692 s (NATIVE_CASE WinForms 4.052 s, 15 checks 0), NotepadSelectLearn 6.246 s (NATIVE_CASE Notepad 5.017 s, 21 checks 0), WinFormsSelect 4.601 s (NATIVE_CASE WinForms 3.366 s, 13 checks 0); all within 10 s, `host.status=PASS`, `override_removed=true`, HKCU override absent and isolated owner stopped. New native cases all ≤10 s: contract 17.308 ms, store 79.437 ms, learning state 0.448 ms, profile backup 287.552 ms, owner pipe/ranking/confirmation 3243.671 ms, legacy-endpoint gate 11.081 ms. Build was CMake Debug incremental; DLL `675051A2...`, fixture `43D62A27...`, engine `B72D83F2...`; no Release build. No semantic Plan revision; SD-01–04 delivered in specs. T-06 review remains the only work handoff gate; T-07 merge/archive pending.
- 2026-12-25 · stage: review | plan_id: PLAN-029 | plan_revision: r1 | review_scope: final | round: 1 | status: executing | outcome: needs_fix | reviewed_commit: 051d250a58cb0318e98124bc74e1194430a797c1 | base_commit: 5d535d2b0cba2146217bbdfcf6e9c1785dfd2f35 | tree_head: 1c75533c86d579fb1ba7f94ab339377b48a4e28e | reviewer: 独立委派子代理 pv-reviewer（未参与实现；真实宿主新鲜复跑受锁屏/占用阻断，仅复用并核对 work 证据身份） | task_ids: T-04 T-05 reopened (current_step=3/7), T-01–T-03 retained, T-06 not passed | acceptance_ids: AC-02 AC-04 claimable on independent evidence; AC-01 AC-03 AC-05 not established | findings: F-01 anchor/caret continuity lost; F-02 strict scope missing on query; F-03 SD-01 OnTestKeyDown contract conflict; F-04 p95/IPC latency budget unmeasured; F-05 V-01/V-04 negative matrix unexecuted | review: [docs/reviews/029-windows-programming-vocabulary.md](../reviews/029-windows-programming-vocabulary.md) | next: work（修复 F-01–F-05；F-03 若保留 Test-only 先走批准的契约修订，否则恢复 Test-passive；修复后重做受影响 native/宿主/负向证据与延迟测量） | next_responsible_role: work
- 2026-12-25 · stage: work | plan_id: PLAN-029 | plan_revision: r2 | round: 1 repair | outcome: pass | next: T-06 independent re-review | base_commit: 5d535d2b0cba2146217bbdfcf6e9c1785dfd2f35 | code_commits: bffa652 (implementation), 128e03c (test timing only) | evidence: [summary.json](evidence/029/summary.json) [manifest.json](evidence/029/manifest.json). F-01 fixed with a cloned TSF anchor and a fresh-carets-shifted-back-by-net-delta comparison to the anchor start, plus Classic `EM_GETSEL` offset delta and a moved-caret deny case; pure state now requires explicit `anchor_valid`. F-02 fixed by strict `LearningScopeSafe` + keyboard-disabled proof in the actual post-input query send, selection start and observation/confirm gates, with app-only password/PIN/read-failure negative cases; legacy English-only behavior unchanged. F-03 clarified in approved r2 Plan/§ SD-01: Test may queue a tentative key and schedule post-edit verification without IPC/disk/observation or verified-state mutation; matching Down is deduped and only a verified host-applied batch advances state (acceptance unchanged). F-04 measured in the final run: IPC query/observe/confirm p95 1.551/6.799/6.557 ms (all ≤100 ms); Notepad refresh/selection p95 4.650/16.124 ms, WinForms refresh/selection 7.369/10.721 ms (all ≤250 ms); WinForms key-to-edit p95 empty 94.397, learning-pending 31.799, learned 29.803, disabled 31.898 ms. F-05 negative matrix: all 19 frozen observation rows consumed (positive + six handwritten forbidden shapes + duplicate key), strict scope fixture negative cases, real WinForms forbidden path/url/email/flag/assignment/random shapes, English-disabled Notepad learning, programmatic paste/autofill/voice/F4 writeback, password/read-only and disabled timing, plus zero-observation pending/caret tests. Final exact-HEAD full run rc=0: native 83 cases/778 checks/0 failures, total 7.040 s (PREPARE profile 6.535 s separately); run-plan004 42/0; profile-backup 134/0; coordination owner-restore 10/0 and stale-confirm 9/0; real hosts WinFormsLearn 31/0 (NATIVE_CASE 7.600 s, orchestrator wall 8.905 s), NotepadSelectLearn 23/0 (8.148 s / 9.254 s), WinFormsSelect 15/0 (3.197 s / 4.276 s). Every new native case ≤10 s; all three host phase wall times incl. setup/cleanup <10 s. Build: windows/ime/build-debug (CMake Debug); DLL SHA-256 `4C0839F93849EABE283750F995DB73E6B082FCCBD4BEB90B2292D6CD79963042`, fixture `1CB00434...`, engine `18969AD6...`; no Release. Evidence scripts under `windows/ime/tests/run-plan029.ps1` and durable manifest verified. T-06 re-review required; no merge yet.

- 2026-12-25 · stage: review | plan_id: PLAN-029 | plan_revision: r2 | review_scope: final | round: 2 | status: executing | outcome: needs_fix | reviewed_commit: 128e03c5c283139b477bd32b8f1337068297736d | prior_reviewed_commit: 051d250a58cb0318e98124bc74e1194430a797c1 | base_commit: 5d535d2b0cba2146217bbdfcf6e9c1785dfd2f35 | tree_head: 7dff75b3092a68772bdb417241fbe9553a922997 | reviewer: 独立委派子代理 pv-reviewer（未参与实现；本轮 fresh host 重跑一项 timing gate 失败，另一重跑因前台被抢无效；work final2 身份已核对但非复审者观察） | task_ids: T-04 T-05 reopened (current_step=3/7), T-01–T-03 retained, T-06 not passed | acceptance_ids: AC-02 AC-04 retained; AC-01 AC-03 AC-05 not established | findings: F-01 original anchor case/F-02 main timer query/F-03 r2 Test wording closed; F-04 measured in work final2 but fresh rerun timing failed under load; F-05 partial (8/19 rows executed); new F-06 bootstrap/no-prior-anchor acceptance, F-07 PgDn query bypasses strict proof, F-08 observation-emission count tautology, F-09 host timing gate/flake with no clean fresh pass. Working tree acquired uncommitted textservice.cpp/host-acceptance.ps1 experiments during review (lead confirmed not part of baseline; not staged/reviewed). | review: [docs/reviews/029-windows-programming-vocabulary.md](../reviews/029-windows-programming-vocabulary.md) | next: work（修复 F-06–F-08 并在空闲机器复跑 F-09；提交后另轮复审） | next_responsible_role: work

### 2026-12-26 · 第 2 轮复审后续作

从 `main` 的 `4d39ac4` 恢复，实际工作树 `D:/autostack/auto-input`，基线仍为 `5d535d2`。上一轮先用首批输入后的状态反推起点，无法证明首键前的真实位置。翻页也没有经过与首屏一致的许可检查。旧语料检查曾把识别行名计为执行，未验证对应事件的观察数。

- F-06 · `347f55b`、`5c2511b` 在首键前保留 TSF 范围或 Classic Edit 位置，按实际增量和有限读回复核，位置不可证时拒绝，删除试探性编辑。
- F-07 · 首屏、翻页、选词、确认分别复核范围、线程及文档键盘状态。旧消息不附带个人查询，新端协商能力后仍须显式请求。读取许可失败按关闭处理。
- F-08 · 对 19 条观察语料逐条执行并断言，实际调用语音和 F4 入口的失效路径。程序赋值与粘贴在已知计数上核对。桌面脚本中的程序赋值只验证写回边界，不能代替完整语音或 AI 会话。`087c135` 增补真实个人页按下后切焦、换选区、拒写和改页的独立阶段，核对新旧词计数及正文。
- F-09 · 测试前预编译宿主助手，保留完整阶段墙钟和 10 秒门槛。两次在 `5c2511b` 的原生 16 组选测各得 798 个断言、零失败。两个 WinForms 就绪探针均未收到预期的 `ros → ROS 2`，未进入收词和跨应用选词阶段。临时注册均已撤销。前一轮 `128e03c` 的宿主数据只作历史记录，不能用于本轮签收。

12:16:24 空闲复测 `7adc9df`，`test4` 的 798 个原生断言全过，WinForms 就绪仍未收到按键，F-09 和双宿主签收保持开放。[本轮隔离验证与待验项](../reports/windows-resume-20261226.md)列出构建、命令、计时与本机证据。用户指定 PLAN-030 等到本计划交付后再接入，仓外补丁未进入主仓。

stage: work | plan_id: PLAN-029 | plan_revision: r2 | outcome: host_blocked | status: executing | task_ids: T-01–T-03 retained, T-04–T-05 open (3/7) | acceptance_ids: AC-01 AC-03 AC-05 pending | next: 真实双宿主可接收逐键输入后按同一构建与隔离档案复验，再交 T-06 独立复审

### 2026-12-26 · 按键投递对照

12:23 的四组对照均可取出自有窗口的普通消息，编辑框按下、字符、松开计数都为零。旧探针在设置 `ImeMode.Disable` 后仍加载了已安装的输入法，不能据此排除 TSF。12:25 起桌面锁定，未能复测新探针和双宿主。详见[按键投递排查与验收约束](../reports/windows-resume-20261226.md#按键投递排查与验收约束)。

`10c599d` 至 `f8393b9` 增加建窗前的线程隔离、独立档案、模块与桌面检查，修正短轮询和过期点击证据。仅窗口可见无法证明点击命中了个人词或前缀更新后确实翻到新页。现在要求真实首槽按下、更新后的页版本以及释放后的焦点、选区、正文和计数均符合预期。七组定向用例 120 个断言、16 组原生用例 798 个断言，均零失败。宿主时延和按键节省量仍缺本轮实测。未进入 T-06。

stage: work | plan_id: PLAN-029 | plan_revision: r2 | worktree: D:/autostack/auto-input | branch: main | commit: f8393b9 | outcome: blocked | status: executing | task_ids: T-04、T-05 open (3/7) | acceptance_ids: AC-01、AC-03、AC-05 pending | next: 解锁并留出前台后，先核实隔离按键投递，再在空闲时实测四个宿主阶段，复审归档通过后接入 PLAN-030

## 10. 待澄清事项

work 在 T-01 用双宿主正反例确定窄范围读取方式。现有 Classic Edit 路径可读整行，不可直接作为自动学习证据。若某宿主无法在限定范围内证明手输，保持该路径不学习，记录差距并在 T-02 前复核设计。不得用扩大读取范围或降低双宿主验收要求代替验证。
