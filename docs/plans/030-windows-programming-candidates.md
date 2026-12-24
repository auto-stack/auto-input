---
plan_id: PLAN-030
status: drafting
feature_name: Windows 中文输入中的编程词汇候选
author: [Codex]
created_at: 2026-12-24
updated_at: 2026-12-24
plan_revision: 1
current_step: 0
total_steps: 6
depends_on: ["PLAN-029"]
supersedes_spec_components: [docs/specs/autoime/windows-daily-use.md, docs/specs/autoime/pinyin-quality.md, docs/specs/autoime/segment-selection-learning.md]
new_spec_components: []
touched_goals: []
---

# PLAN-030 Windows 中文输入中的编程词汇候选

## 0. 变更摘要

第一阶段 P0，第二项。把 [PLAN-029](029-windows-programming-vocabulary.md) 学到的工程名和标识符带进中文候选窗。用户讨论代码时可以一路保持中文模式。

## 1. 目标

「这次先改」已上屏，在其后直接键入 `auto`，能看到并选择 `auto-lang` 和 `auto-os`。选中 `auto-os` 后正文是「这次先改auto-os」，光标在词尾，下一次还能打中文。未选个人词时，拼音选字和短码与关闭功能时一致。

## 2. 架构方案

读取当前组合的原始字母，向 029 的本机共享引擎查询。候选窗增加带来源标识的独立区域，原拼音页和神经视图继续管理各自的身份。用户确认后由 TSF 完成当前组合，核实宿主写入才给个人词计一次选择。沿用现有个人库、设置、查询、确认和失效机制。

## 3. 技术栈

Windows x64、TSF、C++17、共享引擎本地 IPC、原生候选窗和 librime。使用仓内原生夹具、Rime 探针及隔离双宿主脚本。

## 4. 需求分析与背景调查

- [设计 10 §1、§3–6](../design/10-programming-vocabulary.md) · [程序员词汇路线](../ROADMAP.md#程序员词汇) · [拼音质量](../specs/autoime/pinyin-quality.md) · [分段与选择身份](../specs/autoime/segment-selection-learning.md)。用户本轮授权为设计、路线与建档。后续实施只涉及 AutoInput，不改其他仓或用户的日用输入档案。
- 建档基线 `68bec80`。中文英文别名按完整码准入。[KeyRouter](../../windows/ime/key_router.cpp) 区分活动组合和空闲标点。[文本服务](../../windows/ime/textservice.cpp) 中 `ShowCandidatePage` 记录原生可见数后可追加 F6 建议，`TrySelectCandidateByKey` 按原生页解析数字，`ApplySelectedCandidate` 还需区分神经视图。只往文字列表追加条目会导致显示、提交或忘记指向不同的词。
- 029 仍为草案。启动前核实其已交付提交、协议能力、设置及隔离双宿主证据，更新实际执行基线。与 PLAN-028 共用的候选窗、快捷键、设置或协议按 main 串行修改，快查服务与神经模型均非前置条件。

## 5. 详细设计

### 触发与展示

- 用户已开启学习，英文候选开关可关。仅在当前可编辑、安全、前台中文组合的完整原始输入为字母前缀、光标在末尾且未分段时，按 029 最短前缀和匹配规则查个人词。无需读取已提交的中文句子。无匹配、未授权、旧端、保护状态不明或超时均保留原始候选。
- 首期仅处理一轮独立组合。已提交的汉字与新组合之间无需空格。不猜测连续拼音中的英文分界，不从未选中的拼音字母造词。键入 `autol`、`parsee` 可取回 `auto-lang`、`parse_expr`。数字、连字符和下划线在输出中原样保留，中文键入时仍遵守原有选词和标点规则。`auto-` 的字面查询由英文直输提供。
- 同窗独立显示「编程词」，首批最多 5 条，更多结果按继续输入缩小范围。按 029 顺序取词，排除当前页已有的相同原文。保留用户短码、完整别名、拼音、神经视图和 F6 的来源与位置。没有原生汉字命中但组合有效时也验证个人词可达。窄窗换行，绘制、高亮、命中使用相同布局。
- 默认焦点及数字、空格、Enter、翻页仍归原组合。可直接点击个人词。键盘拟复用已有 `Ctrl+Shift+Insert`，个人词区可见时均可进入，包括与原生候选并存时。进入后提示可用键，用数字或方向键加 Enter 确认。Esc 先退出该区，保留原组合。无此区时快捷键原行为不变。处理普通按键和 `OnPreservedKey` 两个入口，事件不能重复执行。继续输入退出选词并沿原键路更新。
- F2 分段、已有确定前缀、工具面板或切模式使本区失效。F4 只读核实原生完整候选，不能把个人词槽位传给 `ReadCompleteCandidate`。选择个人词期间不把内容自动交给助手、语音、快查或预测。原生忘记与 029 的逐词忘记入口分离。

### 提交与学习

1. 对每一可见条目绑定来源、原词身份、档案修订、焦点代次、会话、原始输入、组合范围和页版本。点击与键盘确认走同一路径。当前页不得因异步查询或别处增频而替换已显示的槽位。
2. 确认时复核有效身份和完整组合。仅把所选原文一次写入该组合，清掉对应引擎组合，不触发原生选词、分段学习或重排映射。保留前文、后文及中文模式。宿主成功后向 029 确认一次。确认失败不得再次写正文或把下一次输入当成重试。
3. 切焦、改选区、过期页、变更输入、删除、停用、恢复或写入失败时拒绝旧操作，既不提交别的候选也不学习。保持仍有效的原组合或按宿主取消规则清理。正常选择原生项只走其原提交与学习路径。

### 规范增量

| ID | 目标文件 | 现状 → 拟交付 | 验收 |
|---|---|---|---|
| SD-01 | `docs/specs/autoime/windows-daily-use.md` | 中文页无个人编程词 → 增加有来源的显示、点击和显式键选，保留原键位 | AC-01、AC-02 |
| SD-02 | `docs/specs/autoime/pinyin-quality.md` | 手工英文别名完整码准入 → 保持原规则，新增独立个人词前缀和去重保护 | AC-01、AC-04 |
| SD-03 | `docs/specs/autoime/segment-selection-learning.md` | 原生、重排和预测身份 → 明确个人词成功确认、失败和忘记均不得冒用原生身份 | AC-02、AC-03 |

交付后更新设计 10、第一阶段路线状态和实测报告。029 继续负责学习规则及档案规范。

## 6. 测试设计

所有用例待执行。在 Windows x64 同版注册构建、隔离设置与用户目录中，先用 029 的真实路径学习，再在另一应用使用。不能只注入模拟候选。T-04 新增 `windows/ime/tests/run-plan030.ps1`，记录两个宿主的完整正文、光标、模式、来源和计数差。按 [Windows 验证说明](../../windows/README.md) 准备资源，以下为仓根已有回归入口。

```powershell
.\windows\ime\build\autoime_fixture.exe candidate_layout_horizontal candidate_layout_wrap_narrow candidate_click_version candidate_window_render_click stale_focus sensitive_unready programmer_mode_punctuation english_punctuation_real_engine
.\windows\ime\build\autoime_fixture.exe tsf_segment_commit segment_learning_reopen neural_rank_identity neural_rank_stale ai_commit lookup_contract
.\windows\probe\build\rime_probe.exe --schema autoime_pinyin --resources-dir shared/resources --cases shared/tests/en-admission.json
.\windows\probe\build\rime_probe.exe --schema autoime_pinyin --resources-dir shared/resources --cases shared/tests/pinyin-quality.json
pwsh -NoProfile -File windows/ime/tests/run-t05.ps1
```

| 用例 | 操作与观测点 | 关联 |
|---|---|---|
| V-01 | WinForms 英文手输各名称两次，每次以空格结束。记事本中文紧接「这次先改」输入 `auto`，换向重测。两词都可见，键选和点击分别得到完整目标，再打中文。测试关闭英文候选、窄窗、只有个人词及 `autol`、`parsee`、`autou`、`vec` | AC-01、AC-02 |
| V-02 | 关闭、空档、学习档同序回放 `a`、`s`、`al`、`nh`、`sq`、`SQ`、`autoos`、`auto`，另设同形手工词和不同原生槽。比较原生列表、首选、数字、空格、Enter、翻页、F2、F4、F6、Esc、`--help`、`auto/shell` 与英文直输 | AC-02、AC-04 |
| V-03 | 两宿主交叉确认，记录个人词选择数和 Rime 学习前后值。选择个人词只增目标一次。改选已知可学习的原生词只增其贡献。忘记个人词后重开，手工同名词和原生记录保留。验证使用 029 的恢复结果 | AC-03 |
| V-04 | 迟到查询、重复确认、切换到有相同拼写的另一文档、移光标、切模式、进分段、失焦、拒写、旧端、超时、清空或撤销学习许可。核对拒绝原因、正文、档案和旧页均无错误操作，敏感字段不发查询 | AC-03、AC-04 |
| V-05 | 同一开发版回放 029 双宿主学习、重启和忘记。按英文与中文分别记录前五命中、实际按键含选词、按键 p50/p95、误学习和误替换，比较无学习、已学习两档，拆分关闭功能对照 | AC-04 |

每个目标夹具须在输出中出现对应 `CASE` 行、零失败且退出成功。旧探针只能证明原规则仍成立，新增区域须检查真实候选窗与提交。记录源码和资源版本、配置、双宿主观测及未验范围。用可控身份夹具测试可选重排冲突，实际模型启用结果单列。

## 7. 验收标准

由 work 执行、review 独立复核，现均未验。

- AC-01　V-01 两宿主均无需切英文、无需前置空格即可从 `auto` 选到两个名称，前后文字与模式正确。
- AC-02　V-01、02 的键选和点击命中一致，默认中文键路、分段、工具栏和原始候选身份不变，窄窗可选。
- AC-03　V-03、04 成功选择仅增加正确来源一次，过期、取消、拒写无新增，跨档案或文档无串写。
- AC-04　V-02、04、05 原生首选零新增误改，强制回归全过，敏感和拒绝组零误学习、零误替换。中文补全 `auto-lang` 的实测按键少于切换英文、完整输入再切回，按键延迟满足 T-01 冻结预算。提交第一阶段对照结果。

## 8. 执行步骤

独立 clone `D:/autostack/auto-input` 的 `main`，实施和独立复审顺序使用同一检出。029 交付后再开始。

- [ ] T-01（work，依赖 029）核对 029 的已交付能力和真实词库，复演 `windows/ime/textservice.cpp` 的组合、快捷键与无原生匹配路径。扩充 029 的合成语料，冻结 V-01–05、按键基线与延迟预算，覆盖 AC-01–04。
- [ ] T-02（work，依赖 T-01）核对 `RefreshCandidateWindow` 原生列表为空时的隐藏条件，在 `ShowCandidatePage`、`windows/ime/candidate_layout.cpp` 和 `candidate_window.cpp` 加独立区域、去重与同源命中，验证 V-01、02。
- [ ] T-03（work，依赖 T-02）在普通组合路由前处理已进入的个人选词态。`OnTestKeyDown` 只判定，`OnKeyDown` 才执行，与 `OnPreservedKey` 去重。接通 `SelectCandidate`、`FinalizeComposition` 和 029 确认，保护 `TrySelectCandidateByKey` 与原生学习，验证 V-01–04。
- [ ] T-04（work，依赖 T-03）在 `windows/ime/tests/` 完成原生、双宿主及第一阶段联合回放，按 AC-01–04 记录结果。
- [ ] T-05（review，依赖 T-04）独立复核键盘、点击、来源身份、失败回退和第一阶段实测证据，判定 AC-01–04。
- [ ] T-06（merge，依赖 T-05 通过）核对 SD-01–03 落地，更新设计、路线、报告及归档引用，按两份 P0 联合结果标记第一阶段状态。

## 9. 复审记录

- 2026-12-24 · stage: new · PLAN-030 r1 · outcome: pass · next: work T-01（待 PLAN-029 交付）。设计 10 §1、§3–6（Git blob `899b3dcafcda`）与 PLAN-029 r1 §5–7。建档通过，未开始实施或独立复审。

## 10. 待澄清事项

T-01 由 work 在两个宿主验证复用 `Ctrl+Shift+Insert` 时的优先级、单次触发和 Esc 返回。若无法兼容原键路，先记录冲突并复核交互，不能抢占原生数字、F2、F4、F6 或宿主快捷键。工程索引和技术栈选择不阻塞第一阶段。
