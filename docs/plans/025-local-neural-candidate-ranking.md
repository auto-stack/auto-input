---
plan_id: PLAN-025
status: drafting
feature_name: 本地神经候选重排与上下文预测
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-23
plan_revision: 2
current_step: 0
total_steps: 4
depends_on: [PLAN-024]
supersedes_spec_components: [docs/specs/autoime/sentence-models.md, docs/specs/autoime/segment-selection-learning.md]
new_spec_components: []
touched_goals: []
---

# PLAN-025 本地神经候选重排与上下文预测

## 0. 变更摘要

比较本地小型 Transformer 对长句和同音词的帮助，并验证停顿后补充缺失候选的可行性。

## 1. 目标

根据当前会话上文区分「公式／公示」等同码候选，保留稳定的候选位置、个人词和分段输入。共享引擎先行，分别验证 Windows 与 Linux 的显示和提交。

## 2. 架构方案

所有者维护只读候选集合、覆盖范围与原生身份。可选本地推理工作线程或进程仅返回评分和建议。后台结果携带请求与版本信息，界面不得直接按显示索引调用原生选择。

## 3. 技术栈

C++17、Rime、ONNX Runtime／ORT，优先试水杉逐键 8M 和 25M。生成式预测另评估 CTranslate2 INT8。

## 4. 需求分析与背景调查

[路线与依赖](../ROADMAP.md#智能输入与快查) · [智能输入设计 §3、§7、§8](../design/09-intelligent-input.md) · 优先级 P0。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[PLAN-024 交付报告 §1、§3–5](../reports/024-rime-grammar-and-long-sentences.md) 与[长句规范](../specs/autoime/sentence-models.md)已满足基线依赖。Windows 冷档主集 17 例首选和前五均从 12 增至 13，唯一新增命中 `ls-disable-option`，39 例确认总数 64→57。`ls-meeting-plan` 两组均未命中，须先查目标是否在可重排范围。Linux 两项均为 13→13，VmRSS 增约 221 MB。两端出厂均关闭语法，Windows 已核验用户可选，Linux 不建议启用。

[探针](../../windows/probe/quality_cases.cpp#L507)可在一次性本地会话观测完整候选。[引擎快照](../../windows/ime/rime_engine.h)只有当前页，[`CandidateCoversInput`](../../windows/ime/rime_engine.cpp#L1684) 仅本地可判定。沿用[分词合同](../specs/autoime/segment-selection-learning.md)的前缀、提交与学习约束，与 [PLAN-026](archived/026-windows-autoai-assistant.md) 共用所有者侧完整性判定，先交付的一方保留兼容接口。参考[水杉模型](https://github.com/metasequoiaime/chinese-ime-lm)和 [librime-ai-predict](https://github.com/openbankai/librime-ai-predict)。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. `sentence` 命中覆盖目标后扫完该页即停，`pool` 最多列 20 项，`pool_count` 仅计已扫范围。保留原探针复核历史。另在所有者侧按预先冻结的池宽、页限或末页取候选，采集与评分均不可见目标。只读枚举跨页，保持原页、高亮、版本和学习。记录原生位置、覆盖范围、来源、稳定选择标识和版本，映射点击、数字、空格、翻页和忘记。无法识别的来源排除。
2. 至少两个可移位的完整候选才重排。保护个人显式词、可信词典命中、单字、英文别名、标识符和分词局部态。只取本会话已确认的短上下文，切焦或撤销时作废。首帧未赶上的结果用独立建议位，当前数字键不变。
3. 原池缺词时再评估生成式预测，要求拼音一致、去重、单独标记并显式采用。评测和日志不记录真实键流。新旧协议不兼容时关闭增强，保持正常拼音。

### 规范增量

- SD-01 `docs/specs/autoime/sentence-models.md` 在已交付的语法基线上增加固定候选池、分平台对照、整句重排、上下文清理、独立预测与降级。对应 AC-01、AC-02、AC-03。
- SD-02 `docs/specs/autoime/segment-selection-learning.md` 原生选择扩展到重排视图，确认、补偿和忘记继续绑定同一原生词，新增预测无隐式学习。对应 AC-02。

交付时更新路线状态和设计中的已验证范围。草案阶段不修改已交付的行为规范。

## 6. 测试设计

扩展 `windows/ime/tests/key_router_test.cpp`，拟新增 `autoime_fixture.exe neural_rank_identity neural_rank_stale`，复跑 `autoime_fixture.exe tsf_segment_commit candidate_click_version stale_focus`。复用 [024 对照脚本](../../windows/ime/tests/run-plan024-ab.ps1)的隔离与身份校验，扩展 A/B/C/D 回放。Linux 单独运行 [`linux_grammar_probe`](../../linux/tests/linux_grammar_probe.cpp) 并复跑 `ctest --test-dir <build> -R "linux_corpus_test|linux_uds_probe|linux_fcitx5" --output-on-failure`。

- V-01（AC-01）复用[冻结语料](../../shared/tests/long-sentences.json)（39 例含 17 例主集，另有 21 例边界）。[语法选型集](../../shared/tests/grammar-selection.json)只作选型参考。8M、25M 和参数在独立样本上按预定规则比较，锁定后再正式验收。另用已提交上文「计算面积要用／拟录用名单正在」后输入同码 `gongshi` 测「公式／公示」，配无上文及 `gongsi`「公司」异码对照，单列结果。
  - 每个平台在同一构建、词库及隔离冷档／学习档副本上新跑四组。A 沿用 A1 默认模块且不设 `grammar/language`，A0 只作历史参照。B 按[清单](../../shared/resources/grammar-model.json)核验 `zh-hant` 和固定参数，Windows 查 `gram_db.cc` 加载日志，Linux 查模型映射和错误日志。C、D 分别在 A、B 上加相同重排器。记录二进制、资源、语料、模型摘要与加载证据。[024 摘要](evidence/024/manifest.json)仅供核对。缺包或摘要不符时 B/D 标未验，禁止将回退计作启用。
  - 分开记录目标文字名次 `text_rank`、完整覆盖目标名次 `rank`、首屏版本与候选原生位置。按目标在池内可移动、无竞争或受保护、遍历到底仍缺失、受限未查明分组。`not_scanned` 不算缺词，`skipped` 走提交保护，错误行须查明重跑。核对同一键流换评测目标后原池不变。简拼、混输、同音词与预测分别报告。
- V-02（AC-02）设置第一与第三候选互换且存在同形不同来源，用鼠标、空格、数字逐一确认，比较正文、学习计数、忘记和失败补偿。切页、F2、失焦、延迟倒序和跨应用不得串会话。
- V-03（AC-01、AC-03）模型缺失、推理超时、资源损坏及预测与拼音不符时保留原页。重排关闭或故障时 C 回到 A、D 回到 B。Windows 用 `rime_shared_probe` 实测预热按键到快照 IPC 3 轮，每轮 200 次，报告每轮 p50/p95 和所有者工作集峰值，保留争用批次。`-LatencyRuns 0` 仅供调试。另测两端长串逐键、首帧、建议延迟、上下文清除、推理进程及整体内存。按[复审 N3/N4](../reviews/024-rime-grammar-and-long-sentences.md)核对副本清理、退格重输、无自动提交、空格一次提交无残留与分词 Esc。

以上均为拟执行检查。使用隔离用户目录和预先构建的 Debug 工具，记录输入身份、分项时长与未验范围。新增自动用例含清理各不超过 10 秒，耗时准备单列。

## 7. 验收标准

- AC-01（work，V-01、V-03）A/B/C/D 可复跑。分别比较 C 对 A、D 对 B，列出候选池召回、可重排比例、首选与前五得失、误改数／原先首选正确数、提交成功数与确认次数。复核 024 历史口径，首选看 `text_rank=1`，Windows 前五看完整覆盖名次，Linux 旧探针前五仅看文字名次。新回放两端均单列完整覆盖结果。Windows 39 例按原 `match` 或提交判据复验。冷档、学习档保护无新增失败，边界不变量保持。
- AC-02（work，V-02）所有可见选择准确绑定原始候选，提交一次且只学习应学的词。旧页、失效和新增预测不产生错误学习。
- AC-03（work，V-03）普通输入无网络请求，晚到建议不改变已显示的键位。逐平台逐配置判断，冷档主集首选净增、前五不降、保护通过且延迟和内存均达标才建议启用。Windows 合规批次 3 轮按键 p95 均 ≤10 ms，Linux 延迟和两端内存预算在评测前冻结。另报 D 对 C 的收益与总成本。证据不足或未达标保持原配置，生成式预测单列结论。

## 8. 执行步骤

按 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行。work 负责以下任务，review 逐项核实证据，merge 核对交付范围与归档链接。

- [ ] T-01 复核 024 基线。扩展 `windows/ime/rime_engine.cpp`、`windows/probe/quality_cases.cpp`、`linux/engine/linux_rime_engine.cpp` 与 `linux_grammar_probe`，冻结候选身份、池宽、页限和保护项，先报告 A/B 中可重排的比例与缺词原因。AC-01。
- [ ] T-02 依赖 T-01。在 `core/` 增加可选本地打分适配及上下文缓存，比较两档模型，记录 CPU、内存和无模型结果。AC-01、AC-03。
- [ ] T-03 依赖 T-02。核对 `core/protocol.h`、Windows TSF 与 `linux/fcitx5/autoinput_fcitx5.cpp` 的映射、失效与学习，单独试验停顿预测。AC-02、AC-03。
- [ ] T-04 依赖 T-03。跑四组对照和真实两端选择回归，分列 Windows 安装版记事本、WinForms 与探针证据，提交分平台启用结论和规范。AC-01 至 AC-03。

## 9. 复审记录

stage: new | plan_id: PLAN-025 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

stage: new | plan_id: PLAN-025 | plan_revision: r2 | outcome: pass | next: work（待单独启动） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-23 依据 `3e5ac97` 所含 024 交付报告 §1、§3–5、长句规范与探针实现修订 §1、§4–8。依赖已交付，尚未运行神经模型评测。

## 10. 待澄清事项

T-01 负责人验证只读枚举和可信词来源可识别性。T-02 在选型前用固定硬件确定推理与内存预算。无法证明原生身份一致时只做离线评分，禁止发布改序。
