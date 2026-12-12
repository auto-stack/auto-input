---
plan_id: PLAN-024
status: drafting
feature_name: Rime 万象语法模型与长句组词
author: [Codex]
created_at: 2026-12-13
updated_at: 2026-12-13
plan_revision: 1
current_step: 0
total_steps: 4
supersedes_spec_components: [docs/specs/autoime/pinyin-quality.md]
new_spec_components: [docs/specs/autoime/sentence-models.md]
touched_goals: []
---

# PLAN-024 Rime 万象语法模型与长句组词

## 0. 变更摘要

先找出长句在哪一步丢失正确答案，再把万象语法数据作为可回退的本地资源接到现有拼音方案。

## 1. 目标

连续输入「我们需要重新构建项目」等句子时，提高整句召回与首选命中。保留原词库、个人学习、简拼和显式短码。Windows x64 先验，变更共享方案时同时验 Linux。

## 2. 架构方案

原版 A 与语法版 B 使用同版本引擎和词库、相同初态的独立档案副本和相同输入序列。仅 B 启用 Octagram。先探测注册、真实模型读取和分数变化，再决定部署配置。模型缺失或加载失败时恢复原方案。

## 3. 技术栈

librime、Octagram、万象 .gram、Rime YAML、C++ 探针、PowerShell 与 Linux CTest。

## 4. 需求分析与背景调查

[路线与依赖](../ROADMAP.md#智能输入与快查) · [智能输入设计 §2、§3、§7、§8](../design/09-intelligent-input.md) · 优先级 P0。立项依据为设计提交 `2df080b` 和产品基线 `5fc3370`。

[拼音质量规范](../specs/autoime/pinyin-quality.md)原先排除了整句模型。`shared/resources/autoime_pinyin.schema.yaml` 当前无独立语法模型，配置码长 32、页长 5。Windows 使用清单锁定的 1.13.1，Linux 1.16.1 见[设计](../design/08-auto-input-linux.md)。现有 `essay.txt` 参与排序，不能删掉后冒充对照。参考[万象数据](https://github.com/amzxyz/rime-wanxiang-data)。本计划不替换整套万象输入方案。

本轮授权限 AutoInput 文档与立项。实施时复核 main 基线和上游版本，跨仓接口只读对照。保留原注册、方案、安装标识与用户数据兼容。

## 5. 详细设计

1. 在空档和固定学习档逐键记录 31、32、33 字母和更长的合法全拼、简拼、混输。追踪原始串、预编辑、截断、自动提交与候选覆盖。仅在证实存在阻断时调整边界，同时验证退格、分词和长词部署兼容。
2. 准备配对的上下文、目标、可接受同义项和保护样例。冻结评测集后再调参，调参集与验收集分离。记录硬件、DLL、方案、模型版本和摘要，按平台独立统计。至少记录候选池召回、首选和前五命中、原本正确却被改错的比例、更正次数、延迟和内存。
3. 建立可选资源清单、完整性检查、启停及重新部署回退。核验许可后才纳入分发。保持旧方案键、档案路径和原生学习库。Windows 按键往返 p95 沿用[共享引擎 §7](../design/07-auto-input-shared-engine.md#7-计时与实测证据)同口径 10 ms 上限，冷部署另计。

### 规范增量

- SD-01 `docs/specs/autoime/pinyin-quality.md` 现有术语与组句断言继续强制执行，新增与长句评测的分界和交叉引用。对应 AC-01、AC-03。
- SD-02 `docs/specs/autoime/sentence-models.md` 新增可选语法包加载、整句边界、分组评分、回退和启用条件。对应 AC-01、AC-02、AC-03。

交付时更新路线状态和设计中的已验证范围。草案阶段不修改已交付的行为规范。

## 6. 测试设计

先用对应资源部署一次性隔离档副本并验证构建戳，再使用已准备的 `rime_probe.exe --rime-dll <DLL> --shared-data-dir <data> --user-data-dir <隔离档> --require-prepared --schema autoime_pinyin --cases shared/tests/pinyin-quality.json --cases-only`。复用 `windows/ime/tests/run-plan018.ps1` 的 Prepare、Replay、Upgrade 和独立基线目录，新增长句回放入口，按独立格式读取新语料。Linux 运行 `ctest --test-dir <build> -R linux_corpus_test --output-on-failure`。

- V-01（AC-01）同一拼音分别经探针与真实键路逐键输入，比较退格再输入和整句一次提交，检查各平台有无截断或重复。
- V-02（AC-02）固定原版、正确模型、缺失及损坏模型。用可区分的分词例和模型实际加载记录排除“配置已写但模型未用”。
- V-03（AC-03）逐条对照 A/B 的前五、首选、整句覆盖、误改及时间。覆盖配置容器镜像、增量编译、jiu/guo、个人词、显式短码、英文路径、学习后重开与旧档升级。

以上均为拟执行检查。使用隔离用户目录和预先构建的 Debug 工具，记录输入身份、分项时长与未验范围。新增自动用例含清理各不超过 10 秒，耗时准备单列。

## 7. 验收标准

- AC-01（work，V-01）提交可重复验证的边界结论和冻结语料，区分候选未召回、排序错误和歧义。基线正常的编辑和上屏无丢键或重复。
- AC-02（work，V-02）真实读取模型证据齐全。关闭、缺包、坏包和升级回退均能重现原输入和档案。
- AC-03（work，V-03）给出 A/B 分组计数、延迟及内存。只有首选净增、前五不降、保护样例没有新增失败且延迟达标才建议启用。否则保持原默认并明确实验结论。

## 8. 执行步骤

按 AGENTS.md 在 `D:/autostack/auto-input` 主检出 `main` 执行。work 负责以下任务，review 逐项核实证据，merge 核对交付范围与归档链接。

- [ ] T-01 冻结 `shared/tests/long-sentences.json`（新）与 `windows/probe/quality_cases.cpp` 边界回放，核对 31/32/33。AC-01。
- [ ] T-02 依赖 T-01。探测 Windows/Linux 模块与模型，设计资源锁定、可选配置和 `windows/ime/deployment.cpp` 回退，验证 AC-02。
- [ ] T-03 依赖 T-02。接通 `shared/resources/autoime_pinyin.schema.yaml` 的可选语法配置和真实部署，执行 A/B、升级和原语料回归，覆盖 AC-01 至 AC-03。
- [ ] T-04 依赖 T-03。固化判据、基线身份与规范，向后续重排交付候选池观测办法，复核 AC-01 至 AC-03。

## 9. 复审记录

stage: new | plan_id: PLAN-024 | plan_revision: r1 | outcome: pass | next: work（待单独启动，按 §8 依赖执行） | task_ids: T-01–T-04 | acceptance_ids: AC-01–AC-03

2026-12-13 已登记 §1–8，尚未实施或完成产品验收。

## 10. 待澄清事项

T-01 负责人核实码长真实语义。T-02 负责人固定适配无调拼音的模型版本、平台能力和可分发性。模块不兼容时先提交证据，运行库升级需另评兼容范围。
