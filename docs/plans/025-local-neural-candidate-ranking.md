---
plan_id: PLAN-025
status: drafting
feature_name: 本地神经候选重排与上下文预测
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-13
plan_revision: 1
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

根据当前会话上文区分「公司／公式／公示」，保留稳定的候选位置、个人词和分段输入。共享引擎先行，分别验证 Windows 与 Linux 的显示和提交。

## 2. 架构方案

所有者维护只读候选集合、覆盖范围与原生身份。可选本地推理工作线程或进程仅返回评分和建议。后台结果携带请求与版本信息，界面不得直接按显示索引调用原生选择。

## 3. 技术栈

C++17、Rime、ONNX Runtime／ORT，优先试水杉逐键 8M 和 25M。生成式预测另评估 CTranslate2 INT8。

## 4. 需求分析与背景调查

[路线与依赖](../ROADMAP.md#智能输入与快查) · [智能输入设计 §3、§7、§8](../design/09-intelligent-input.md) · 优先级 P0。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

先取得 [PLAN-024](archived/024-rime-grammar-and-long-sentences.md) 的语料、原版 A 和语法版 B，可复现实验即可，不要求 B 成为默认。[引擎快照](../../windows/ime/rime_engine.h)只有当前页，`CandidateCoversInput` 可判断完整覆盖。现有[分词合同](../specs/autoime/segment-selection-learning.md)要求前缀、提交与学习一致。参考[水杉模型](https://github.com/metasequoiaime/chinese-ime-lm)和 [librime-ai-predict](https://github.com/openbankai/librime-ai-predict)。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. 从引擎只读枚举多于一页的合理范围，验证枚举不改变页号、高亮或学习。带上覆盖范围、来源、稳定选择标识和候选版本。原生索引重映射覆盖点击、数字、空格、翻页和忘记。不稳定的来源先排除。
2. 仅当至少两个完整候选竞争时允许重排。用「成立一家」「计算面积要用」加同一拼音 `gongshi` 检查相反的排序倾向。保护个人显式词、可信词典命中、单字、标识符和分词局部态。只取本会话已确认的短上下文，切焦或撤销时作废。Windows 逐键往返沿用 [PLAN-024](archived/024-rime-grammar-and-long-sentences.md) 同口径 p95 10 ms，Linux 独立冻结预算。首帧未赶上的结果用独立建议位，当前数字键不变。
3. 原池缺词时再评估生成式预测，要求拼音一致、去重、单独标记并显式采用。评测和日志不记录真实键流。新旧协议不兼容时关闭增强，保持正常拼音。

### 规范增量

- SD-01 `docs/specs/autoime/sentence-models.md` 在 [PLAN-024](archived/024-rime-grammar-and-long-sentences.md) 拟新增的语法基线之上增加整句重排、上下文清理、独立预测与降级。对应 AC-01、AC-02、AC-03。
- SD-02 `docs/specs/autoime/segment-selection-learning.md` 原生选择扩展到重排视图，确认、补偿和忘记继续绑定同一原生词，新增预测无隐式学习。对应 AC-02。

交付时更新路线状态和设计中的已验证范围。草案阶段不修改已交付的行为规范。

## 6. 测试设计

扩展 `windows/ime/tests/key_router_test.cpp`，拟新增 `autoime_fixture.exe neural_rank_identity neural_rank_stale`，复跑 `autoime_fixture.exe tsf_segment_commit candidate_click_version stale_focus`。使用 [PLAN-024](archived/024-rime-grammar-and-long-sentences.md) 回放入口，Linux 运行 `ctest --test-dir <build> -R "linux_corpus_test|linux_uds_probe|linux_fcitx5" --output-on-failure`。

- V-01（AC-01）固定 A（原版）和 B（仅语法模型），分别加同一重排模型得到 C（仅神经重排）和 D（语法与重排叠加）。8M 与 25M 逐键模型分别评测，有无上下文、简拼、混输、无正确候选分开计数。
- V-02（AC-02）设置第一与第三候选互换且存在同形不同来源，用鼠标、空格、数字逐一确认，比较正文、学习计数、忘记和失败补偿。切页、F2、失焦、延迟倒序和跨应用不得串会话。
- V-03（AC-03）模型缺失、推理超时、资源损坏及预测与拼音不符时保留原页。检查按键 p95、首帧、建议延迟、上下文清除及内存。

以上均为拟执行检查。使用隔离用户目录和预先构建的 Debug 工具，记录输入身份、分项时长与未验范围。新增自动用例含清理各不超过 10 秒，耗时准备单列。

## 7. 验收标准

- AC-01（work，V-01）A/B/C/D 可按语料和模型摘要复跑，候选池召回与排序收益分开，保护项不退化。
- AC-02（work，V-02）所有可见选择准确绑定原始候选，提交一次且只学习应学的词。旧页、失效和新增预测不产生错误学习。
- AC-03（work，V-03）普通输入无网络请求，晚到建议不改变已显示的键位。与对应的无重排组相比，首选命中净增、前五命中不降且按键 p95 和内存达标才启用。生成式预测单列结论。

## 8. 执行步骤

按 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行。work 负责以下任务，review 逐项核实证据，merge 核对交付范围与归档链接。

- [ ] T-01 依赖 [PLAN-024](archived/024-rime-grammar-and-long-sentences.md) 基线。扩展 `windows/ime/rime_engine.cpp` 与共享候选回放，冻结候选身份、池宽和保护项。AC-01。
- [ ] T-02 依赖 T-01。在 `core/` 增加可选本地打分适配及上下文缓存，比较两档模型，记录 CPU、内存和无模型结果。AC-01、AC-03。
- [ ] T-03 依赖 T-02。核对 `core/protocol.h`、Windows TSF 与 `linux/fcitx5/autoinput_fcitx5.cpp` 的映射、失效与学习，单独试验停顿预测。AC-02、AC-03。
- [ ] T-04 依赖 T-03。跑四组对照和真实两端选择回归，提交模型启用结论和规范。AC-01 至 AC-03。

## 9. 复审记录

stage: new | plan_id: PLAN-025 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

## 10. 待澄清事项

T-01 负责人验证只读枚举和可信词来源可识别性，T-02 用固定硬件确定推理与内存预算。无法证明原生身份一致时只做离线评分，禁止发布改序。
